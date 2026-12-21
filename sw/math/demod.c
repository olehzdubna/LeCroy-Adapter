/*
 * Demodulation of one modulated carrier (demod.h, docs/23). The steps, all on one record:
 *  1. the carrier, with auto_fc: the centroid of the signal's hump in the record's spectrum, a few times round;
 *  2. down to complex baseband: mixed with the carrier, a low pass (windowed sinc) that keeps the signal and drops
 *     the carrier's image, decimated to 4..8 samples a symbol;
 *  3. the matched filter (root raised cosine), then the carrier's frequency error from the spectral line of the
 *     M-th power (M = 2 BPSK, 4 QPSK and 16-QAM, 8 8PSK); the baseband turned back by it, filtered again;
 *  4. the symbol timing from the line of |y|^2 at the symbol rate (Oerder & Meyr); with auto_rs that line's
 *     frequency is the symbol rate; the symbols interpolated (cubic) at the instants found;
 *  5. the carrier phase from the M-th power of the symbols in a sliding window (Viterbi & Viterbi), unwrapped,
 *     then twice from the decisions in the same window (the M-th power of 16-QAM is noisy);
 *  6. the gain and the last rotation by least squares against the decisions, then the errors.
 */
#include <complex.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "demod.h"
#include "fft.h"

#define PI		3.14159265358979323846
#ifndef RRC_SPAN
#define RRC_SPAN	16		/* the matched filter: symbols each side */
#endif
#define SPS_MIN		8.0		/* samples a symbol after the decimation: SPS_MIN up to twice that */
#ifndef PH_WIN
#define PH_WIN		32		/* the carrier phase: symbols each side */
#endif
#define TAPS_MAX	16383		/* the low pass */
#define RS_RANGE	0.02		/* auto_rs: the symbol rate within this of the guess */
#define REC_SYMBOLS	2000		/* dm_record */

typedef float complex cf;

struct dm_state {
	cf *mix, *z, *y, *s;
	float *h, *mf, *pw, *sel;
	struct fft_cpx *fa, *fb;
	size_t mix_n, z_n, y_n, s_n, h_n, mf_n, pw_n, sel_n, fa_n, fb_n;
	struct fft_plan *plan;
	unsigned plan_n;
};

/* the buffer f of st at least n long (tmp: a void * in the caller) */
#define GROW(st, f, n) \
	((size_t)(n) <= (st)->f##_n || ((tmp = realloc((st)->f, (size_t)(n) * sizeof(*(st)->f))) != NULL && \
	    ((st)->f = tmp, (st)->f##_n = (size_t)(n), 1)))

static const char *const mod_names[DM_MODS] = { "BPSK", "QPSK", "8PSK", "16-QAM" };
static const unsigned mod_power[DM_MODS] = { 2, 4, 8, 4 };

struct dm_state *dm_new(void)
{
	return calloc(1, sizeof(struct dm_state));
}

void dm_free(struct dm_state *st)
{
	if (st == NULL)
		return;
	free(st->mix);
	free(st->z);
	free(st->y);
	free(st->s);
	free(st->h);
	free(st->mf);
	free(st->pw);
	free(st->sel);
	free(st->fa);
	free(st->fb);
	fft_plan_free(st->plan);
	free(st);
}

unsigned dm_points(enum dm_mod m, float *i, float *q)
{
	unsigned k;

	switch (m) {
	case DM_BPSK:
		i[0] = 1;
		q[0] = 0;
		i[1] = -1;
		q[1] = 0;
		return 2;
	case DM_QPSK:
		for (k = 0; k < 4; k++) {
			i[k] = (float)((k & 1 ? -1 : 1) / sqrt(2));
			q[k] = (float)((k & 2 ? -1 : 1) / sqrt(2));
		}
		return 4;
	case DM_8PSK:
		for (k = 0; k < 8; k++) {
			i[k] = (float)cos(k * PI / 4);
			q[k] = (float)sin(k * PI / 4);
		}
		return 8;
	case DM_16QAM:
		for (k = 0; k < 16; k++) {
			i[k] = (float)((2.0 * (k & 3) - 3) / sqrt(10));
			q[k] = (float)((2.0 * (k >> 2) - 3) / sqrt(10));
		}
		return 16;
	default:
		return 0;
	}
}

const char *dm_name(enum dm_mod m)
{
	return (unsigned)m < DM_MODS ? mod_names[m] : "?";
}

/* the sample rate a setup needs: the carrier and its image clear of the signal, 8 samples a symbol at least */
static double rate_needed(const struct dm_setup *s)
{
	const double b = (1 + s->alpha) * s->rs_hz;

	return fmax(fmax(2.5 * (s->fc_hz + b / 2), 2 * s->fc_hz + 2.5 * b), 8 * s->rs_hz);
}

double dm_period(const struct dm_setup *s, double min_s)
{
	static const double m125[] = { 5, 2, 1 };
	double need, d, p;
	unsigned k;

	if (!(s->rs_hz > 0) || !(s->fc_hz >= 0))
		return 0;
	need = rate_needed(s);
	for (d = 1e-3; d > 1e-11; d /= 10)
		for (k = 0; k < 3; k++) {
			p = m125[k] * d;
			if (1 / p >= need * (1 - 1e-9))
				return p >= min_s * (1 - 1e-6) ? p : 0;
		}
	return 0;
}

unsigned dm_record(const struct dm_setup *s, double p, unsigned max_points)
{
	double n = (REC_SYMBOLS + 2 * RRC_SPAN + 4) / (p * s->rs_hz);

	if (!(n < max_points))
		return max_points;
	return n < 256 ? (256 < max_points ? 256 : max_points) : (unsigned)ceil(n);
}

static double rrc(double t, double b)
{
	const double x = 4 * b * t;

	if (fabs(t) < 1e-9)
		return 1 - b + 4 * b / PI;
	if (fabs(fabs(x) - 1) < 1e-9)
		return b / sqrt(2) * ((1 + 2 / PI) * sin(PI / (4 * b)) + (1 - 2 / PI) * cos(PI / (4 * b)));
	return (sin(PI * t * (1 - b)) + x * cos(PI * t * (1 + b))) / (PI * t * (1 - x * x));
}

/* the root raised cosine at sps samples a symbol into h (2 ceil(RRC_SPAN sps) + 1 taps, unit sum); the taps */
static unsigned rrc_taps(float *h, double sps, double alpha)
{
	const unsigned half = (unsigned)ceil(RRC_SPAN * sps), n = 2 * half + 1;
	double sum = 0;
	unsigned k;

	for (k = 0; k < n; k++)
		sum += h[k] = (float)rrc(((double)k - half) / sps, alpha);
	for (k = 0; k < n; k++)
		h[k] = (float)(h[k] / sum);
	return n;
}

/* a low pass: n taps (odd), cut-off fcut (cycles a sample), Blackman window, unit gain at 0 */
static void lowpass(float *h, unsigned n, double fcut)
{
	const double m = (n - 1) / 2.0;
	double sum = 0, t, w;
	unsigned k;

	for (k = 0; k < n; k++) {
		t = k - m;
		w = 0.42 - 0.5 * cos(2 * PI * k / (n - 1)) + 0.08 * cos(4 * PI * k / (n - 1));
		sum += h[k] = (float)(w * (t == 0 ? 2 * fcut : sin(2 * PI * fcut * t) / (PI * t)));
	}
	for (k = 0; k < n; k++)
		h[k] = (float)(h[k] / sum);
}

/* out[m] = sum of h[k] in[m + k], m = 0 .. n - nh; the outputs */
static unsigned filter(cf *out, const cf *in, unsigned n, const float *h, unsigned nh)
{
	unsigned m, k;

	if (n < nh)
		return 0;
	for (m = 0; m + nh <= n; m++) {
		cf acc = 0;

		for (k = 0; k < nh; k++)
			acc += h[k] * in[m + k];
		out[m] = acc;
	}
	return n - nh + 1;
}

/* the k-th smallest of a[0..n-1] (reorders a) */
static float kth(float *a, long n, long k)
{
	long lo = 0, hi = n - 1, i, j;
	float piv, t;

	while (lo < hi) {
		piv = a[(lo + hi) / 2];
		i = lo;
		j = hi;
		while (i <= j) {
			while (a[i] < piv)
				i++;
			while (a[j] > piv)
				j--;
			if (i <= j) {
				t = a[i];
				a[i++] = a[j];
				a[j--] = t;
			}
		}
		if (k <= j)
			hi = j;
		else if (k >= i)
			lo = i;
		else
			break;
	}
	return a[k];
}

/* |sum of v[m] e^(-2 pi i f (m - c))|, and the sum into *out */
static double dtft(const cf *v, unsigned n, double f, double c, double complex *out)
{
	const double complex rot = cexp(-2 * PI * I * f);
	double complex ph = cexp(2 * PI * I * f * c), acc = 0;
	unsigned m;

	for (m = 0; m < n; m++) {
		acc += v[m] * ph;
		ph *= rot;
		if ((m & 1023) == 1023)
			ph /= cabs(ph);
	}
	if (out != NULL)
		*out = acc;
	return cabs(acc);
}

/* the f in [a, b] where dtft() peaks (golden section; one peak in there) */
static double peak(const cf *v, unsigned n, double a, double b, double c)
{
	const double g = (sqrt(5) - 1) / 2;
	double x1 = b - g * (b - a), x2 = a + g * (b - a), f1 = dtft(v, n, x1, c, NULL), f2 = dtft(v, n, x2, c, NULL);
	int it;

	for (it = 0; it < 40; it++) {
		if (f1 < f2) {
			a = x1;
			x1 = x2;
			f1 = f2;
			x2 = a + g * (b - a);
			f2 = dtft(v, n, x2, c, NULL);
		} else {
			b = x2;
			x2 = x1;
			f2 = f1;
			x1 = b - g * (b - a);
			f1 = dtft(v, n, x1, c, NULL);
		}
	}
	return (a + b) / 2;
}

/* step 1: the carrier from the record's spectrum, starting at *fc; false: no memory or no signal there */
static bool coarse_fc(struct dm_state *st, const float *x, unsigned n, double mean, double fs, double b, double rs,
    double *fc)
{
	const unsigned L = fft_smooth_size(n), h = L / 2;
	double fl, num, den, p, f = *fc, w;
	unsigned k, lo, hi, it;
	void *tmp;

	if (st->plan == NULL || st->plan_n != L) {
		fft_plan_free(st->plan);
		st->plan = fft_plan_new(L);
		st->plan_n = st->plan != NULL ? L : 0;
	}
	if (st->plan == NULL || !GROW(st, fa, L) || !GROW(st, fb, L) || !GROW(st, pw, h + 1) || !GROW(st, sel, h))
		return false;
	for (k = 0; k < L; k++) {
		st->fa[k].re = (float)((x[k] - mean) * (0.5 - 0.5 * cos(2 * PI * k / L)));
		st->fa[k].im = 0;
	}
	fft_forward(st->plan, st->fa, st->fb);
	for (k = 0; k <= h; k++)
		st->pw[k] = st->fb[k].re * st->fb[k].re + st->fb[k].im * st->fb[k].im;
	memcpy(st->sel, st->pw + 1, h * sizeof(float));
	fl = kth(st->sel, h, h / 2) / log(2);	/* the noise's mean: a periodogram's median is ln 2 of it */
	for (it = 0; it < 8; it++) {
		w = it == 0 ? b / 2 + rs : b / 2 * 1.25;
		lo = (unsigned)fmax(1, floor((f - w) * L / fs));
		hi = (unsigned)fmin(h, ceil((f + w) * L / fs));
		num = den = 0;
		for (k = lo; k <= hi; k++) {
			p = st->pw[k] - fl;
			num += p * k;
			den += p;
		}
		if (!(den > 0))
			return false;
		f = num / den * fs / L;
	}
	*fc = f;
	return true;
}

/* the nearest ideal point */
static cf decide(cf s, const float *pi, const float *pq, unsigned np)
{
	unsigned k, best = 0;
	float d, dmin = INFINITY;

	for (k = 0; k < np; k++) {
		d = (crealf(s) - pi[k]) * (crealf(s) - pi[k]) + (cimagf(s) - pq[k]) * (cimagf(s) - pq[k]);
		if (d < dmin) {
			dmin = d;
			best = k;
		}
	}
	return pi[best] + I * pq[best];
}

static int fail(struct dm_result *res, const char *why)
{
	res->n = 0;
	res->err = why;
	return -1;
}

int dm_run(struct dm_state *st, const struct dm_setup *s, const float *x, unsigned n, double fs,
    struct dm_result *res)
{
	float pi[16], pq[16];
	unsigned np, M, D, nt, nz, nmf, ny, ns, k, j, skip;
	double mean = 0, var = 0, fc, rs, b, fsd, fp, fstop, fi, sps, f, f0, df, S, t0 = 0, mc, ref, theta, prev = 0, d;
	double complex c, acc, g, num, den, sum;
	double e2 = 0, d2 = 0, emax = 0, mag2 = 0, ph2 = 0;
	long kmin, kmax;
	void *tmp;

	res->n = 0;
	res->err = NULL;
	res->evm_rms = res->evm_peak = res->mer_db = res->mag_err = res->phase_err_deg = 0;
	res->origin_db = -99;
	res->fc_hz = s->fc_hz;
	res->rs_hz = s->rs_hz;
	res->sps = 0;
	res->level_v = 0;
	if ((unsigned)s->mod >= DM_MODS || !(s->rs_hz > 0) || !(fs > 0) || !(s->alpha >= 0.05 && s->alpha <= 1))
		return fail(res, "bad setup");
	M = mod_power[s->mod];
	np = dm_points(s->mod, pi, pq);
	fc = s->fc_hz;
	rs = s->rs_hz;
	b = (1 + s->alpha) * rs;
	if (n < 64 || n * rs / fs < DM_SYMBOLS_MIN + 2 * RRC_SPAN + 4)
		return fail(res, "too few symbols in the record");
	for (k = 0; k < n; k++)
		mean += x[k];
	mean /= n;
	for (k = 0; k < n; k++)
		var += (x[k] - mean) * (x[k] - mean);
	res->level_v = sqrt(var / n);
	if (!(res->level_v > 0))
		return fail(res, "no signal");
	if (s->auto_fc && !coarse_fc(st, x, n, mean, fs, b, rs, &fc))
		return fail(res, "no carrier found");
	if (fc < b / 2)
		return fail(res, "carrier below half the signal's bandwidth");
	if (fc + b / 2 >= fs / 2)
		return fail(res, "carrier above half the sample rate");

	/* step 2: mixed down, low pass, decimated */
	D = (unsigned)fmax(1, floor(fs / (SPS_MIN * rs)));
	fsd = fs / D;
	fp = b / 2 + 0.25 * rs;
	fstop = fsd - fp;			/* what folds onto the pass band in the decimation */
	fi = fmod(2 * fc, fs);
	fi = fmin(fi, fs - fi) - b / 2;		/* the carrier's image */
	fstop = fmin(fstop, fi);
	if (fstop <= fp * 1.05)
		return fail(res, "the carrier's image too close: a faster sample rate");
	nt = (unsigned)ceil(5.5 * fs / (fstop - fp)) | 1;
	nt = nt < TAPS_MAX ? nt : TAPS_MAX;
	if (n < nt + 16 * D)
		return fail(res, "too few symbols in the record");
	nz = (n - nt) / D + 1;
	if (!GROW(st, h, nt) || !GROW(st, mix, n) || !GROW(st, z, nz) || !GROW(st, y, nz) ||
	    !GROW(st, mf, 2 * (unsigned)ceil(RRC_SPAN * fsd / rs * (1 + 2 * RS_RANGE)) + 3) || !GROW(st, pw, nz) ||
	    !GROW(st, s, nz))
		return fail(res, "no memory");
	lowpass(st->h, nt, (fp + fstop) / 2 / fs);
	for (k = 0; k < n; k++) {
		const double ph = 2 * PI * fmod(fc / fs * k, 1.0);

		st->mix[k] = (float)(x[k] - mean) * (float)cos(ph) - I * ((float)(x[k] - mean) * (float)sin(ph));
	}
	for (j = 0; j < nz; j++) {
		const cf *p = st->mix + (size_t)j * D;
		cf a = 0;

		for (k = 0; k < nt; k++)
			a += st->h[k] * p[k];
		st->z[j] = a;
	}

	/* step 3: matched filter, the frequency error from the M-th power's line, turned back, filtered again */
	sps = fsd / rs;		/* (fixed: the search below needs it before the step) */
	nmf = rrc_taps(st->mf, sps, s->alpha);
	ny = filter(st->y, st->z, nz, st->mf, nmf);
	if (ny < 16)
		return fail(res, "too few symbols in the record");
	{
		const unsigned L = fft_smooth_size(4 * ny);

		if (st->plan == NULL || st->plan_n != L) {
			fft_plan_free(st->plan);
			st->plan = fft_plan_new(L);
			st->plan_n = st->plan != NULL ? L : 0;
		}
		if (st->plan == NULL || !GROW(st, fa, L) || !GROW(st, fb, L))
			return fail(res, "no memory");
		for (j = 0; j < L; j++) {
			cf v = 0;

			if (j < ny) {
				const float a = cabsf(st->y[j]);

				v = cpowf(st->y[j], (float)M) / (a > 0 ? powf(a, (float)M - 2) : 1);
				st->s[j] = v;
			}
			st->fa[j].re = crealf(v);
			st->fa[j].im = cimagf(v);
		}
		fft_forward(st->plan, st->fa, st->fb);
		/* within half a symbol rate: the M-th power also has lines a symbol rate either side */
		k = 0;
		for (j = 1; j < L; j++)
			if (fabs((j <= L / 2 ? (double)j : (double)j - L) / L) < 0.45 / sps &&
			    st->fb[j].re * st->fb[j].re + st->fb[j].im * st->fb[j].im >
			    st->fb[k].re * st->fb[k].re + st->fb[k].im * st->fb[k].im)
				k = j;
		f = (k <= L / 2 ? (double)k : (double)k - L) / L;
		f = peak(st->s, ny, f - 1.0 / L, f + 1.0 / L, ny / 2.0);
		df = f / M * fsd;
	}
	fc += df;
	for (j = 0; j < nz; j++)
		st->z[j] *= (float)cos(2 * PI * df / fsd * j) - I * (float)sin(2 * PI * df / fsd * j);
	ny = filter(st->y, st->z, nz, st->mf, nmf);

	/* step 4: the symbol timing (and rate) from the line of |y|^2 */
	f0 = 1 / sps;
	S = sps;
	for (int pass = 0; pass < 2; pass++) {
		mc = ny / 2.0;
		sum = 0;
		for (j = 0; j < ny; j++)
			sum += st->pw[j] = crealf(st->y[j]) * crealf(st->y[j]) + cimagf(st->y[j]) * cimagf(st->y[j]);
		for (j = 0; j < ny; j++)
			st->s[j] = st->pw[j] - (float)(creal(sum) / ny);
		f = f0;
		if (s->auto_rs && pass == 0) {
			const double step = 0.25 / ny;
			double best = -1, v;

			for (d = f0 * (1 - RS_RANGE); d <= f0 * (1 + RS_RANGE); d += step) {
				v = dtft(st->s, ny, d, mc, NULL);
				if (v > best) {
					best = v;
					f = d;
				}
			}
			f = peak(st->s, ny, f - step, f + step, mc);
		} else if (s->auto_rs) {
			f = 1 / S;
		}
		dtft(st->s, ny, f, mc, &c);
		S = 1 / f;
		t0 = mc - carg(c) / (2 * PI * f);
		if (!s->auto_rs || pass == 1 || fabs(S / sps - 1) < 1e-3)
			break;
		/* a symbol rate off the guess: the matched filter for the one found */
		nmf = rrc_taps(st->mf, S, s->alpha);
		ny = filter(st->y, st->z, nz, st->mf, nmf);
		if (ny < 16)
			return fail(res, "too few symbols in the record");
	}
	rs = fsd / S;
	kmin = (long)ceil((1 - t0) / S);
	kmax = (long)floor((ny - 3 - t0) / S);
	if (kmax - kmin + 1 < DM_SYMBOLS_MIN)
		return fail(res, "too few symbols in the record");
	ns = (unsigned)(kmax - kmin + 1);
	skip = ns > DM_SYMBOLS_MAX ? (ns - DM_SYMBOLS_MAX) / 2 : 0;
	ns = ns > DM_SYMBOLS_MAX ? DM_SYMBOLS_MAX : ns;
	for (j = 0; j < ns; j++) {
		const double t = t0 + (double)(kmin + (long)(j + skip)) * S;
		const long i0 = (long)floor(t);
		const float u = (float)(t - i0);
		const cf *p = st->y + i0;

		st->s[j] = -u * (u - 1) * (u - 2) / 6 * p[-1] + (u + 1) * (u - 1) * (u - 2) / 2 * p[0] -
		    (u + 1) * u * (u - 2) / 2 * p[1] + (u + 1) * u * (u - 1) / 6 * p[2];
	}

	/* step 5: the carrier phase, M-th power in a sliding window; the M-fold ambiguity stays */
	sum = 0;
	for (k = 0; k < np; k++)
		sum += cpow(pi[k] + I * pq[k], M);
	ref = carg(sum);
	for (j = 0; j < ns; j++) {
		const float a = cabsf(st->s[j]);

		st->z[j] = cpowf(st->s[j], (float)M) / (a > 0 ? powf(a, (float)M - 2) : 1);
	}
	acc = 0;
	for (j = 0; j <= PH_WIN && j < ns; j++)
		acc += st->z[j];
	for (j = 0; j < ns; j++) {
		theta = (carg(acc) - ref) / M;
		if (j > 0) {
			d = theta - prev;
			d -= 2 * PI / M * round(d / (2 * PI / M));
			theta = prev + d;
		}
		prev = theta;
		st->y[j] = st->s[j] * (float)cos(theta) - I * (st->s[j] * (float)sin(theta));
		if (j + PH_WIN + 1 < ns)
			acc += st->z[j + PH_WIN + 1];
		if (j >= PH_WIN)
			acc -= st->z[j - PH_WIN];
	}

	/*
	 * The phase again from the decisions (the symbols scaled to rms 1 for them), twice: the whole phase, from the
	 * symbols as interpolated (s), in place of the M-th power's, whose jitter from symbol to symbol (16-QAM) would
	 * otherwise stay in them.
	 */
	sum = 0;
	for (j = 0; j < ns; j++)
		sum += cabsf(st->y[j]) * cabsf(st->y[j]);
	g = sqrt(creal(sum) / ns);
	for (int it = 0; it < 2; it++) {
		for (j = 0; j < ns; j++)
			st->z[j] = st->s[j] * conjf(decide(st->y[j] / (float complex)g, pi, pq, np));
		acc = 0;
		for (j = 0; j <= PH_WIN && j < ns; j++)
			acc += st->z[j];
		for (j = 0; j < ns; j++) {
			st->y[j] = st->s[j] * (float complex)cexp(-I * carg(acc));
			if (j + PH_WIN + 1 < ns)
				acc += st->z[j + PH_WIN + 1];
			if (j >= PH_WIN)
				acc -= st->z[j - PH_WIN];
		}
	}

	/* step 6: the gain and rotation against the decisions, three times; the errors */
	for (int it = 0; it < 3; it++) {
		num = den = 0;
		for (j = 0; j < ns; j++) {
			const cf v = st->y[j] / (float complex)g, dd = decide(v, pi, pq, np);

			num += conjf(dd) * st->y[j];
			den += crealf(dd) * crealf(dd) + cimagf(dd) * cimagf(dd);
		}
		if (cabs(num) > 0)
			g = num / den;
	}
	sum = 0;
	for (j = 0; j < ns; j++) {
		const cf v = st->y[j] / (float complex)g, dd = decide(v, pi, pq, np), e = v - dd;
		const double ae = cabsf(e);

		res->i[j] = crealf(v);
		res->q[j] = cimagf(v);
		sum += e;			/* the origin offset: the errors' mean, not the data's */
		e2 += ae * ae;
		d2 += crealf(dd) * crealf(dd) + cimagf(dd) * cimagf(dd);
		emax = fmax(emax, ae);
		mag2 += (cabsf(v) - cabsf(dd)) * (cabsf(v) - cabsf(dd));
		ph2 += pow(cargf(v * conjf(dd)), 2);
	}
	res->n = ns;
	res->fc_hz = fc;
	res->rs_hz = rs;
	res->sps = S * D;
	res->evm_rms = 100 * sqrt(e2 / d2);
	res->evm_peak = 100 * emax / sqrt(d2 / ns);
	res->mer_db = e2 > 0 ? 10 * log10(d2 / e2) : 99;
	res->mag_err = 100 * sqrt(mag2 / ns) / sqrt(d2 / ns);
	res->phase_err_deg = sqrt(ph2 / ns) * 180 / PI;
	res->origin_db = cabs(sum) / ns > 1e-5 ? 20 * log10(cabs(sum) / ns / sqrt(d2 / ns)) : -99;
	return 0;
}
