/*
 * Waveform math for the traces A-D (wmath.h, docs/22). Written from the LC series' operator's manual's
 * description of each function (its scaling rules and tables), not from LeCroy's code.
 */
#include "wmath.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fft.h"

#define ERES_TAPS_MAX	117

struct wm_state {
	double *acc;			/* summed: the sums; continuous: the running value; FFT average: power sums */
	float *roof, *floor;		/* extrema */
	uint32_t count;			/* frames accumulated */
	uint32_t acc_n;			/* the source's points and spacing the accumulation belongs to */
	double acc_dx;
	bool acc_freq;
	bool skip, first;		/* this frame: not to be taken in; it was the first */
	struct fft_plan *plan;
	struct fft_cpx *fin, *fout;
	float *win;
	unsigned win_n;
	int win_kind;
	float eres_h[ERES_TAPS_MAX];
	unsigned eres_taps;
	int eres_k;
	int mark;			/* in wm_eval: 0 not yet, 1 being computed, 2 done */
};

const char *const wm_type_names[WM_TYPES] = {
	"Zoom", "Arithmetic", "Average", "Enh.Res", "Extrema", "FFT", "FFTAVG", "Functions", "Rescale",
};
const char *const wm_func_names[WM_FUNCS] = {
	"Negate", "Absolute", "Square", "Sqrt", "Reciprocal", "Exp", "Exp10", "Ln", "Log10", "Derivative", "Integral",
};
const char *const wm_fft_out_names[WM_FFT_OUTS] = {
	"Power Spect", "Power Dens", "Magnitude", "Phase", "Real", "Imag",
};
const char *const wm_window_names[WM_WINDOWS] = {
	"Rectangular", "von Hann", "Hamming", "Flat Top", "Blk-Harris",
};
const char *const wm_ext_view_names[WM_EXT_VIEWS] = { "Envelope", "Roof", "Floor" };
const char wm_arith_symbols[WM_ARITHS] = { '+', '-', '*', '/' };

/* the windows as sums of cosines, a0 + a1 cos(2 pi j / n) + a2 cos(4 pi j / n) (the manual's table) */
static const double win_coef[WM_WINDOWS][3] = {
	{ 1.0, 0, 0 }, { 0.5, -0.5, 0 }, { 0.54, -0.46, 0 }, { 0.281, -0.521, 0.198 }, { 0.423, -0.497, 0.079 },
};

/* ERES: taps and the -3 dB point in parts of Nyquist for 0.5 .. 3 bits (the manual's table) */
static const unsigned eres_taps[WM_ERES_STEPS] = { 2, 5, 10, 24, 51, 117 };
static const double eres_f3[WM_ERES_STEPS] = { 0.5, 0.241, 0.121, 0.058, 0.029, 0.016 };

static void def_default(struct wm_def *d, int k)
{
	memset(d, 0, sizeof(*d));
	d->type = WM_ZOOM;
	d->src[0] = k;
	d->src[1] = (k + 1) % WM_CHANNELS;
	d->arith = WM_ADD;
	d->avg = WM_AVG_SUMMED;
	d->sweeps = 10;
	d->weight = 4;
	d->eres = 2;
	d->func = WM_F_NEG;
	d->fft_out = WM_FFT_PS;
	d->window = WM_W_HANN;
	d->ext_view = WM_EXT_ENVELOPE;
	d->a = 1;
	d->b = 0;
}

int wm_init(struct wm_engine *e)
{
	int k;

	memset(e, 0, sizeof(*e));
	for (k = 0; k < WM_TRACES; k++) {
		struct wm_state *s = calloc(1, sizeof(*s));

		def_default(&e->def[k], k);
		e->st[k] = s;
		e->out[k].y = malloc(sizeof(float) * WM_POINTS_MAX);
		e->out[k].y2 = malloc(sizeof(float) * WM_POINTS_MAX);
		if (s == NULL || e->out[k].y == NULL || e->out[k].y2 == NULL)
			goto fail;
		s->acc = malloc(sizeof(double) * WM_POINTS_MAX);
		s->roof = malloc(sizeof(float) * WM_POINTS_MAX);
		s->floor = malloc(sizeof(float) * WM_POINTS_MAX);
		s->fin = malloc(sizeof(struct fft_cpx) * WM_POINTS_MAX);
		s->fout = malloc(sizeof(struct fft_cpx) * WM_POINTS_MAX);
		s->win = malloc(sizeof(float) * WM_POINTS_MAX);
		if (s->acc == NULL || s->roof == NULL || s->floor == NULL || s->fin == NULL || s->fout == NULL ||
		    s->win == NULL)
			goto fail;
		s->win_kind = -1;
	}
	return 0;
fail:
	wm_free(e);
	return -1;
}

void wm_free(struct wm_engine *e)
{
	int k;

	for (k = 0; k < WM_TRACES; k++) {
		struct wm_state *s = e->st[k];

		free(e->out[k].y);
		free(e->out[k].y2);
		e->out[k].y = e->out[k].y2 = NULL;
		if (s == NULL)
			continue;
		free(s->acc);
		free(s->roof);
		free(s->floor);
		free(s->fin);
		free(s->fout);
		free(s->win);
		fft_plan_free(s->plan);
		free(s);
		e->st[k] = NULL;
	}
}

void wm_set(struct wm_engine *e, int k, const struct wm_def *d)
{
	if (k < 0 || k >= WM_TRACES)
		return;
	e->def[k] = *d;
	e->st[k]->count = 0;
}

void wm_clear(struct wm_engine *e)
{
	int k;

	for (k = 0; k < WM_TRACES; k++)
		e->st[k]->count = 0;
}

/* --- names --- */

const char *wm_source_name(int src)
{
	static const char *const n[WM_SOURCES] = { "1", "2", "3", "4", "A", "B", "C", "D" };

	return src >= 0 && src < WM_SOURCES ? n[src] : "?";
}

const char *wm_name(const struct wm_def *d, char *buf, size_t size)
{
	static const char *const fn[WM_FUNCS] = {
		"-", "ABS", "SQR", "SQRT", "1/", "EXP", "EXP10", "LN", "LOG10", "DERI", "INTG",
	};
	static const char *const tn[WM_TYPES] = {
		"ZOOM", "", "AVG", "ERES", "EXTR", "FFT", "FFTAVG", "", "RESC",
	};
	const char *a = wm_source_name(d->src[0]);

	if (d->type == WM_ARITH)
		snprintf(buf, size, "%s%c%s", a, wm_arith_symbols[d->arith % WM_ARITHS], wm_source_name(d->src[1]));
	else if (d->type == WM_FUNCTION)
		snprintf(buf, size, "%s(%s)", fn[d->func % WM_FUNCS], a);
	else
		snprintf(buf, size, "%s(%s)", tn[d->type % WM_TYPES], a);
	return buf;
}

/* --- small helpers --- */

double wm_step125(double v, int dir)
{
	static const double m[3] = { 1, 2, 5 };
	double best = dir > 0 ? INFINITY : 0, c;
	int e, i;

	if (!(v > 0) || !isfinite(v))
		return 1;
	for (e = (int)floor(log10(v)) - 1; e <= (int)floor(log10(v)) + 1; e++)
		for (i = 0; i < 3; i++) {
			c = m[i] * pow(10, e);
			if (dir > 0 && c > v * (1 + 1e-9) && c < best)
				best = c;
			if (dir < 0 && c < v * (1 - 1e-9) && c > best)
				best = c;
		}
	return best > 0 && isfinite(best) ? best : v;
}

/* u = a sep b, cut to fit (a long chain of products just loses its tail) */
static void unit_join(char *u, const char *a, const char *sep, const char *b)
{
	char t[3 * WM_UNIT_MAX] = "";
	size_t n;

	strncat(t, a, sizeof(t) - 1);
	strncat(t, sep, sizeof(t) - 1 - strlen(t));
	strncat(t, b, sizeof(t) - 1 - strlen(t));
	n = strlen(t);
	if (n >= WM_UNIT_MAX)
		n = WM_UNIT_MAX - 1;
	memcpy(u, t, n);
	u[n] = '\0';
}

static void unit_set(char *u, const char *s)
{
	unit_join(u, s, "", "");
}

static void unit_mul(char *u, const char *a, const char *b)
{
	if (a[0] == '\0' || b[0] == '\0')
		unit_set(u, a[0] != '\0' ? a : b);
	else if (strcmp(a, b) == 0 && strchr(a, '^') == NULL && strchr(a, '*') == NULL)
		unit_join(u, a, "^2", "");
	else
		unit_join(u, a, "*", b);
}

static void unit_div(char *u, const char *a, const char *b)
{
	if (strcmp(a, b) == 0)
		unit_set(u, "");
	else if (b[0] == '\0')
		unit_set(u, a);
	else
		unit_join(u, a[0] != '\0' ? a : "1", "/", b);
}

static void bad(struct wm_wave *o, const char *why)
{
	o->valid = false;
	o->n = 0;
	o->err = why;
}

/* the output's frame from its source: same axis and unit, n points */
static void start(struct wm_wave *o, const struct wm_wave *s, uint32_t n)
{
	o->n = n;
	o->x0 = s->x0;
	o->dx = s->dx;
	o->freq = s->freq;
	o->envelope = false;
	o->valid = true;
	o->sweeps = 1;
	o->div_hint = s->div_hint;
	o->err = NULL;
	unit_set(o->unit, s->unit);
}

/* an accumulation goes on only over frames of the same length and spacing */
static void acc_check(struct wm_state *st, const struct wm_wave *s)
{
	if (st->count != 0 && (st->acc_n != s->n || st->acc_freq != s->freq ||
	    fabs(st->acc_dx - s->dx) > 1e-9 * fabs(s->dx)))
		st->count = 0;
	if (st->count == 0) {
		st->acc_n = s->n;
		st->acc_dx = s->dx;
		st->acc_freq = s->freq;
	}
	st->first = st->count == 0;
}

/* does it take this frame in? max: how many it does */
static bool acc_takes(const struct wm_state *st, uint32_t max)
{
	return st->first || (!st->skip && st->count < (max != 0 ? max : 1));
}

/* --- the functions --- */

static void f_arith(struct wm_wave *o, const struct wm_def *d, const struct wm_wave *a, const struct wm_wave *b)
{
	long shift, i0, i1, i;

	if (a->freq != b->freq || fabs(a->dx - b->dx) > 1e-6 * fabs(a->dx)) {
		bad(o, "different time bases");
		return;
	}
	/* point i of a lies at point i - shift of b */
	shift = lround((b->x0 - a->x0) / a->dx);
	i0 = shift > 0 ? shift : 0;
	i1 = (long)b->n + shift < (long)a->n ? (long)b->n + shift : (long)a->n;
	if (i1 - i0 < 2) {
		bad(o, "no overlap");
		return;
	}
	start(o, a, (uint32_t)(i1 - i0));
	o->x0 = a->x0 + (double)i0 * a->dx;
	for (i = i0; i < i1; i++) {
		const float x = a->y[i], y = b->y[i - shift];
		float *r = &o->y[i - i0];

		switch (d->arith) {
		case WM_ADD:
			*r = x + y;
			break;
		case WM_SUB:
			*r = x - y;
			break;
		case WM_MUL:
			*r = x * y;
			break;
		default:
			*r = y != 0 ? x / y : NAN;
			break;
		}
	}
	if (d->arith == WM_MUL) {
		unit_mul(o->unit, a->unit, b->unit);
		o->div_hint = a->div_hint * b->div_hint;
	} else if (d->arith == WM_DIV) {
		unit_div(o->unit, a->unit, b->unit);
		o->div_hint = b->div_hint > 0 ? a->div_hint / b->div_hint : 0;
	}
}

static void f_average(struct wm_wave *o, const struct wm_def *d, struct wm_state *st, const struct wm_wave *s)
{
	const double w = (double)((1u << (d->weight >= 1 && d->weight <= WM_WEIGHTS ? d->weight : 4)) - 1);
	uint32_t i;

	acc_check(st, s);
	start(o, s, s->n);
	if (d->avg == WM_AVG_CONTINUOUS) {
		if (acc_takes(st, UINT32_MAX)) {
			for (i = 0; i < s->n; i++)
				st->acc[i] = st->count == 0 ? s->y[i] : (w * st->acc[i] + s->y[i]) / (w + 1);
			st->count++;
		}
		for (i = 0; i < s->n; i++)
			o->y[i] = (float)st->acc[i];
	} else {
		if (acc_takes(st, d->sweeps)) {		/* a summed average stops at its count */
			for (i = 0; i < s->n; i++)
				st->acc[i] = (st->count == 0 ? 0 : st->acc[i]) + s->y[i];
			st->count++;
		}
		for (i = 0; i < s->n; i++)
			o->y[i] = (float)(st->acc[i] / st->count);
	}
	o->sweeps = st->count;
}

/*
 * One step of a family of smoothing filters, the narrowest first: p 0..1 the window alone, from a box (every tap
 * the same) to a Hann shape; p 1..2 a Hann-windowed sinc with its cut-off rising from 0 to Nyquist. The response at
 * a given frequency grows with p, so a bisection finds the filter whose -3 dB point is the table's.
 */
static double eres_design(unsigned taps, double p, double ft, double *t)
{
	const double c = (taps - 1) / 2.0, alpha = p < 1 ? p : 1, fc = p > 1 ? (p - 1) * 0.5 : 0;
	double sum = 0, g = 0;
	unsigned j;

	for (j = 0; j < taps; j++) {
		const double x = j - c;
		const double w = 1 - alpha * (0.5 + 0.5 * cos(2 * M_PI * (j + 1) / (taps + 1)));

		t[j] = (fc == 0 ? 1 : x == 0 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x)) * w;
		sum += t[j];
	}
	for (j = 0; j < taps; j++) {
		t[j] /= sum;
		g += t[j] * cos(2 * M_PI * ft * (j - c));
	}
	return g;
}

unsigned wm_eres_kernel(int k, float *h, double *f3_nyquist)
{
	double lo = 0, hi = 2, t[ERES_TAPS_MAX];
	unsigned taps, j;
	int it;

	if (k < 1 || k > WM_ERES_STEPS)
		k = 1;
	taps = eres_taps[k - 1];
	if (f3_nyquist != NULL)
		*f3_nyquist = eres_f3[k - 1];
	for (it = 0; it < 60; it++) {
		if (eres_design(taps, (lo + hi) / 2, eres_f3[k - 1] * 0.5, t) < M_SQRT1_2)
			lo = (lo + hi) / 2;
		else
			hi = (lo + hi) / 2;
	}
	eres_design(taps, (lo + hi) / 2, eres_f3[k - 1] * 0.5, t);
	for (j = 0; j < taps; j++)
		h[j] = (float)t[j];
	return taps;
}

static void f_eres(struct wm_wave *o, const struct wm_def *d, struct wm_state *st, const struct wm_wave *s)
{
	uint32_t i, j, n;

	if (st->eres_k != d->eres || st->eres_taps == 0) {
		st->eres_taps = wm_eres_kernel(d->eres, st->eres_h, NULL);
		st->eres_k = d->eres;
	}
	if (s->n < st->eres_taps + 1) {
		bad(o, "record too short");
		return;
	}
	n = s->n - st->eres_taps + 1;		/* the record shrinks by the filter */
	start(o, s, n);
	o->x0 = s->x0 + (st->eres_taps - 1) / 2.0 * s->dx;	/* no delay: the output sits at the taps' middle */
	for (i = 0; i < n; i++) {
		double a = 0;

		for (j = 0; j < st->eres_taps; j++)
			a += st->eres_h[j] * s->y[i + j];
		o->y[i] = (float)a;
	}
}

static void f_extrema(struct wm_wave *o, const struct wm_def *d, struct wm_state *st, const struct wm_wave *s)
{
	uint32_t i;

	acc_check(st, s);
	if (st->count == 0) {
		memcpy(st->roof, s->y, sizeof(float) * s->n);
		memcpy(st->floor, s->y, sizeof(float) * s->n);
		st->count = 1;
	} else if (acc_takes(st, d->sweeps)) {
		for (i = 0; i < s->n; i++) {
			if (s->y[i] > st->roof[i])
				st->roof[i] = s->y[i];
			if (s->y[i] < st->floor[i])
				st->floor[i] = s->y[i];
		}
		st->count++;
	}
	start(o, s, s->n);
	o->sweeps = st->count;
	memcpy(o->y, d->ext_view == WM_EXT_FLOOR ? st->floor : st->roof, sizeof(float) * s->n);
	if (d->ext_view == WM_EXT_ENVELOPE) {
		memcpy(o->y2, st->floor, sizeof(float) * s->n);
		o->envelope = true;
	}
}

void wm_window_gains(enum wm_window w, unsigned n, double *cg, double *enbw)
{
	const double *a = win_coef[w % WM_WINDOWS];
	double s1 = 0, s2 = 0, v;
	unsigned j;

	for (j = 0; j < n; j++) {
		v = a[0] + a[1] * cos(2 * M_PI * j / n) + a[2] * cos(4 * M_PI * j / n);
		s1 += v;
		s2 += v * v;
	}
	if (cg != NULL)
		*cg = s1 / n;
	if (enbw != NULL)
		*enbw = s1 != 0 ? n * s2 / (s1 * s1) : 0;
}

/*
 * The manual's steps: the points from the left screen edge, the window, the transform, scaled so that a sine of
 * 1 V peak gives 1 V (1/N, the window's coherent gain, the bins below Nyquist doubled; DC is doubled too, as
 * there), then the result type. 0 dBm is 1 mW into 50 ohms, 0.316 V peak.
 */
static void f_fft(struct wm_wave *o, const struct wm_def *d, struct wm_state *st, const struct wm_wave *s,
    const struct wm_engine *e)
{
	long i0 = 0, i1 = (long)s->n;
	unsigned n, j, half;
	double mean = 0, cg, enbw, scale, df, mmax = 0;

	if (s->freq) {
		bad(o, "FFT of a spectrum");
		return;
	}
	/* the screen's span in points from its left edge: its count does not change with the trigger's fraction of a
	   point, so the FFT keeps its size from frame to frame */
	if (e->x_span > 0 && s->dx > 0) {
		i0 = (long)ceil((e->x_left - s->x0) / s->dx - 1e-6);
		i1 = i0 + lround(e->x_span / s->dx);
		i0 = i0 < 0 ? 0 : i0 > (long)s->n ? (long)s->n : i0;
		i1 = i1 > (long)s->n ? (long)s->n : i1;
	}
	if (i1 - i0 < 16) {
		bad(o, "too few points");
		return;
	}
	n = fft_smooth_size((unsigned)(i1 - i0));
	if (st->plan == NULL || fft_plan_size(st->plan) != n) {
		fft_plan_free(st->plan);
		if ((st->plan = fft_plan_new(n)) == NULL) {
			bad(o, "no memory");
			return;
		}
	}
	if (st->win_n != n || st->win_kind != (int)d->window) {
		const double *a = win_coef[d->window % WM_WINDOWS];

		for (j = 0; j < n; j++)
			st->win[j] = (float)(a[0] + a[1] * cos(2 * M_PI * j / n) + a[2] * cos(4 * M_PI * j / n));
		st->win_n = n;
		st->win_kind = d->window;
	}
	wm_window_gains(d->window, n, &cg, &enbw);
	if (d->dc_suppress) {
		for (j = 0; j < n; j++)
			mean += isfinite(s->y[i0 + j]) ? s->y[i0 + j] : 0;
		mean /= n;
	}
	for (j = 0; j < n; j++) {
		const float v = s->y[i0 + j];

		st->fin[j].re = (float)((isfinite(v) ? v - mean : 0) * st->win[j]);
		st->fin[j].im = 0;
	}
	fft_forward(st->plan, st->fin, st->fout);
	half = n / 2;
	scale = 2.0 / (n * cg);
	df = 1.0 / (n * s->dx);
	start(o, s, half);
	o->x0 = 0;
	o->dx = df;
	o->freq = true;
	for (j = 0; j < half; j++) {
		const double re = st->fout[j].re * scale, im = st->fout[j].im * scale, m = sqrt(re * re + im * im);
		double v;

		if (m > mmax)
			mmax = m;
		switch (d->fft_out) {
		case WM_FFT_MAG:
			v = m;
			break;
		case WM_FFT_REAL:
			v = re;
			break;
		case WM_FFT_IMAG:
			v = im;
			break;
		case WM_FFT_PHASE:
			v = atan2(im, re) * 180 / M_PI;
			break;
		default:		/* power spectrum, power density */
			v = m > 1e-15 ? 20 * log10(m) + 10 : -290;
			if (d->fft_out == WM_FFT_PSD)
				v -= 10 * log10(enbw * df);
			break;
		}
		o->y[j] = (float)v;
	}
	if (d->fft_out == WM_FFT_PHASE)		/* no phase where there is no signal: below 1/1000 of the largest bin */
		for (j = 0; j < half; j++) {
			const double re = st->fout[j].re * scale, im = st->fout[j].im * scale;

			if (sqrt(re * re + im * im) < 1e-3 * mmax)
				o->y[j] = 0;
		}
	switch (d->fft_out) {
	case WM_FFT_PS:
		unit_set(o->unit, "dBm");
		o->div_hint = 10;
		break;
	case WM_FFT_PSD:
		unit_set(o->unit, "dBm/Hz");
		o->div_hint = 10;
		break;
	case WM_FFT_PHASE:
		unit_set(o->unit, "deg");
		o->div_hint = 45;
		break;
	default:
		break;
	}
}

/* the power average of a spectrum: dB values in power, a magnitude squared, back to the source's unit */
static void f_fftavg(struct wm_wave *o, const struct wm_def *d, struct wm_state *st, const struct wm_wave *s)
{
	const bool db = strncmp(s->unit, "dB", 2) == 0;
	uint32_t i;

	if (!s->freq) {
		bad(o, "needs an FFT trace");
		return;
	}
	if (!db && strcmp(s->unit, "V") != 0) {
		bad(o, "needs power or magnitude");
		return;
	}
	acc_check(st, s);
	if (acc_takes(st, d->sweeps)) {
		for (i = 0; i < s->n; i++) {
			const double p = db ? pow(10, s->y[i] / 10.0) : (double)s->y[i] * s->y[i];

			st->acc[i] = (st->count == 0 ? 0 : st->acc[i]) + p;
		}
		st->count++;
	}
	start(o, s, s->n);
	o->sweeps = st->count;
	for (i = 0; i < s->n; i++) {
		const double p = st->acc[i] / st->count;

		o->y[i] = (float)(db ? (p > 0 ? 10 * log10(p) : -290) : sqrt(p));
	}
}

static void f_function(struct wm_wave *o, const struct wm_def *d, const struct wm_wave *s)
{
	char u[WM_UNIT_MAX];
	uint32_t i;
	double a;

	if (d->func == WM_F_DERIV) {
		if (s->n < 2) {
			bad(o, "record too short");
			return;
		}
		start(o, s, s->n - 1);
		o->x0 = s->x0 + s->dx / 2;
		for (i = 0; i + 1 < s->n; i++)
			o->y[i] = (float)((s->y[i + 1] - s->y[i]) / s->dx);
		unit_div(o->unit, s->unit, s->freq ? "Hz" : "s");
		o->div_hint = 0;
		return;
	}
	start(o, s, s->n);
	if (d->func == WM_F_INTEG) {
		for (a = 0, i = 0; i < s->n; i++) {
			if (i != 0)
				a += 0.5 * ((double)s->y[i - 1] + s->y[i]) * s->dx;
			o->y[i] = (float)a;
		}
		unit_mul(o->unit, s->unit, s->freq ? "Hz" : "s");
		if (!s->freq && strcmp(s->unit, "V") == 0)
			unit_set(o->unit, "Vs");
		o->div_hint = 0;
		return;
	}
	for (i = 0; i < s->n; i++) {
		const double x = s->y[i];
		double v;

		switch (d->func) {
		case WM_F_NEG:
			v = -x;
			break;
		case WM_F_ABS:
			v = fabs(x);
			break;
		case WM_F_SQUARE:
			v = x * x;
			break;
		case WM_F_SQRT:
			v = sqrt(fabs(x));		/* of the absolute value, as on the LC series */
			break;
		case WM_F_RECIP:
			v = x != 0 ? 1 / x : NAN;
			break;
		case WM_F_EXP:
			v = exp(x);
			break;
		case WM_F_EXP10:
			v = pow(10, x);
			break;
		case WM_F_LN:
			v = x > 0 ? log(x) : NAN;
			break;
		default:
			v = x > 0 ? log10(x) : NAN;
			break;
		}
		o->y[i] = (float)v;
	}
	switch (d->func) {
	case WM_F_NEG:
	case WM_F_ABS:
		break;
	case WM_F_SQUARE:
		unit_mul(u, s->unit, s->unit);
		unit_set(o->unit, u);
		o->div_hint = s->div_hint * s->div_hint;
		break;
	case WM_F_SQRT:
		if (s->unit[0] != '\0')
			unit_join(o->unit, s->unit, "^.5", "");
		o->div_hint = sqrtf(s->div_hint);
		break;
	case WM_F_RECIP:
		unit_div(u, "", s->unit);
		unit_set(o->unit, u);
		o->div_hint = 0;
		break;
	default:			/* exp and log take the number without its unit */
		unit_set(o->unit, "");
		o->div_hint = 0;
		break;
	}
}

static void f_rescale(struct wm_wave *o, const struct wm_def *d, const struct wm_wave *s)
{
	uint32_t i;

	start(o, s, s->n);
	for (i = 0; i < s->n; i++)
		o->y[i] = (float)(d->a * s->y[i] + d->b);
	o->div_hint = (float)(fabs(d->a) * s->div_hint);
}

/* --- evaluation --- */

static const struct wm_wave *compute(struct wm_engine *e, const struct wm_wave *ch, int k);

static const struct wm_wave *source(struct wm_engine *e, const struct wm_wave *ch, int src)
{
	if (src >= 0 && src < WM_CHANNELS)
		return &ch[src];
	if (src >= WM_CHANNELS && src < WM_SOURCES)
		return compute(e, ch, src - WM_CHANNELS);
	return NULL;
}

static const struct wm_wave *compute(struct wm_engine *e, const struct wm_wave *ch, int k)
{
	struct wm_state *st = e->st[k];
	struct wm_wave *o = &e->out[k];
	const struct wm_def *d = &e->def[k];
	const struct wm_wave *a, *b = NULL;

	if (st->mark == 2)
		return o;
	if (st->mark == 1) {		/* reached again while being computed: a loop */
		bad(o, "circular");
		return o;
	}
	st->mark = 1;
	a = source(e, ch, d->src[0]);
	if (d->type == WM_ARITH)
		b = source(e, ch, d->src[1]);
	if (a == NULL || !a->valid || a->n == 0 || (d->type == WM_ARITH && (b == NULL || !b->valid || b->n == 0))) {
		const struct wm_wave *w = a == NULL || !a->valid ? a : b;

		bad(o, w != NULL && w->err != NULL && strcmp(w->err, "circular") == 0 ? "circular" : "no source");
	} else if (a->n > WM_POINTS_MAX || (b != NULL && b->n > WM_POINTS_MAX)) {
		bad(o, "record too long");
	} else {
		switch (d->type) {
		case WM_ARITH:
			f_arith(o, d, a, b);
			break;
		case WM_AVERAGE:
			f_average(o, d, st, a);
			break;
		case WM_ERES:
			f_eres(o, d, st, a);
			break;
		case WM_EXTREMA:
			f_extrema(o, d, st, a);
			break;
		case WM_FFT:
			f_fft(o, d, st, a, e);
			break;
		case WM_FFTAVG:
			f_fftavg(o, d, st, a);
			break;
		case WM_FUNCTION:
			f_function(o, d, a);
			break;
		case WM_RESCALE:
			f_rescale(o, d, a);
			break;
		default:
			start(o, a, a->n);
			memcpy(o->y, a->y, sizeof(float) * a->n);
			if (a->envelope) {
				memcpy(o->y2, a->y2, sizeof(float) * a->n);
				o->envelope = true;
			}
			o->sweeps = a->sweeps;
			break;
		}
	}
	st->mark = 2;
	return o;
}

static unsigned needed(const struct wm_engine *e, int k, unsigned seen)
{
	const struct wm_def *d = &e->def[k];
	unsigned m = 0;
	int i, s;

	for (i = 0; i < (d->type == WM_ARITH ? 2 : 1); i++) {
		s = d->src[i];
		if (s >= 0 && s < WM_CHANNELS)
			m |= 1u << s;
		else if (s >= WM_CHANNELS && s < WM_SOURCES && !(seen & (1u << (s - WM_CHANNELS))))
			m |= needed(e, s - WM_CHANNELS, seen | 1u << (s - WM_CHANNELS));
	}
	return m;
}

unsigned wm_channels_needed(const struct wm_engine *e)
{
	unsigned m = 0;
	int k;

	for (k = 0; k < WM_TRACES; k++)
		if (e->show[k])
			m |= needed(e, k, 1u << k);
	return m;
}

void wm_eval(struct wm_engine *e, const struct wm_wave ch[WM_CHANNELS])
{
	int k;

	for (k = 0; k < WM_TRACES; k++) {
		e->st[k]->mark = 0;
		e->st[k]->skip = e->skip;
		e->st[k]->first = false;
	}
	for (k = 0; k < WM_TRACES; k++)
		if (e->show[k])
			compute(e, ch, k);
	for (k = 0; k < WM_TRACES; k++)
		if (e->skip && e->st[k]->first)
			e->st[k]->count = 0;
}

/* the modified Bessel function I0, for the Kaiser window */
static double bessel_i0(double x)
{
	double t = 1, sum = 1;
	int k;

	for (k = 1; k < 40 && t > 1e-12 * sum; k++) {
		t *= (x / (2 * k)) * (x / (2 * k));
		sum += t;
	}
	return sum;
}

#define INTERP_HALF	8
#define INTERP_BETA	5.0
#define INTERP_PART	64u

/* for the points at p / up after a sample i: the taps on the samples i - HALF + 1 .. i + HALF */
static void interp_taps(unsigned up, float h[][2 * INTERP_HALF])
{
	const double pi = 3.14159265358979323846;
	double sum, w[2 * INTERP_HALF];
	unsigned p;
	int j;

	for (p = 0; p < up; p++) {
		for (sum = 0, j = 0; j < 2 * INTERP_HALF; j++) {
			const double x = j - (INTERP_HALF - 1) - (double)p / up, r = x / INTERP_HALF;

			w[j] = p == 0 ? j == INTERP_HALF - 1 : sin(pi * x) / (pi * x) *
			    bessel_i0(INTERP_BETA * sqrt(fmax(0, 1 - r * r)));
			sum += w[j];
		}
		for (j = 0; j < 2 * INTERP_HALF; j++)
			h[p][j] = (float)(w[j] / sum);
	}
}

void wm_interp(const int8_t *s, uint32_t n, uint32_t from, uint32_t to, unsigned up, float *out)
{
	static _Thread_local struct { unsigned up; float h[WM_INTERP_MAX][2 * INTERP_HALF]; } taps;
	float in[INTERP_PART + 2 * INTERP_HALF], v[INTERP_PART];
	uint32_t i, m, q;
	unsigned p;
	int j;

	if (n == 0 || to >= n || from > to || up < 1 || up > WM_INTERP_MAX)
		return;
	if (taps.up != up) {			/* kept: many sweeps come with the same factor */
		interp_taps(up, taps.h);
		taps.up = up;
	}
	/* the last point is a sample; before it, some samples at a time: a tap for all of them, then the next one */
	for (i = from; i < to; i += m, out += (size_t)m * up) {
		m = to - i < INTERP_PART ? to - i : INTERP_PART;
		for (q = 0; q < m + 2 * INTERP_HALF; q++) {
			const int64_t k = (int64_t)i + q - (INTERP_HALF - 1);

			in[q] = s[k < 0 ? 0 : k >= (int64_t)n ? n - 1 : (uint32_t)k];
		}
		for (p = 0; p < up; p++) {
			memset(v, 0, sizeof(v));
			for (j = 0; j < 2 * INTERP_HALF; j++)
				for (q = 0; q < m; q++)
					v[q] += taps.h[p][j] * in[q + j];
			for (q = 0; q < m; q++)
				out[(size_t)q * up + p] = v[q];
		}
	}
	*out = s[to];
}
