/*
 * Mixed-radix FFT (fft.h), in the manner of the well-known KISS FFT, written anew. n = r1 r2 ... rk; each stage
 * splits a transform of length r m into r transforms of length m over the samples j, j + r, j + 2r, ...
 * (decimation in time), done by recursion with the input stride growing by r, then combines them with r-point
 * butterflies: radix 2, 3, 4 and 5 of their own, any other through the generic one. The output of every sub-transform
 * lands in place, so there is no bit reversal and no scratch beyond one r-point column for the generic butterfly.
 */
#include "fft.h"

#include <math.h>
#include <stdlib.h>

#define FFT_STAGES_MAX	32

struct fft_plan {
	unsigned n;
	unsigned fac[2 * FFT_STAGES_MAX];	/* per stage: the radix, then the length that is left */
	unsigned rmax;				/* the largest radix: the generic butterfly's column */
	struct fft_cpx *tw;			/* e^(-2 pi i k / n), k < n */
	struct fft_cpx *col;
};

static struct fft_cpx cmul(struct fft_cpx a, struct fft_cpx b)
{
	struct fft_cpx c = { a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re };

	return c;
}

/* radix 4 first (fewer stages), then 2, 3, 5 and whatever primes are left */
static void factor(struct fft_plan *p)
{
	unsigned n = p->n, r = 4, k = 0;

	p->rmax = 1;
	while (n > 1) {
		while (n % r != 0) {
			r = r == 4 ? 2 : r == 2 ? 3 : r + 2;
			if (r * r > n)
				r = n;
		}
		n /= r;
		p->fac[k++] = r;
		p->fac[k++] = n;
		if (r > p->rmax)
			p->rmax = r;
	}
	if (k == 0) {			/* n = 1: one stage of radix 1 */
		p->fac[0] = 1;
		p->fac[1] = 1;
	}
}

struct fft_plan *fft_plan_new(unsigned n)
{
	struct fft_plan *p;
	unsigned k;

	if (n == 0 || (p = calloc(1, sizeof(*p))) == NULL)
		return NULL;
	p->n = n;
	factor(p);
	p->tw = malloc(sizeof(*p->tw) * n);
	p->col = malloc(sizeof(*p->col) * p->rmax);
	if (p->tw == NULL || p->col == NULL) {
		fft_plan_free(p);
		return NULL;
	}
	for (k = 0; k < n; k++) {
		const double a = -2.0 * M_PI * (double)k / (double)n;

		p->tw[k].re = (float)cos(a);
		p->tw[k].im = (float)sin(a);
	}
	return p;
}

void fft_plan_free(struct fft_plan *p)
{
	if (p == NULL)
		return;
	free(p->tw);
	free(p->col);
	free(p);
}

unsigned fft_plan_size(const struct fft_plan *p)
{
	return p->n;
}

/* out[u] and out[u + m] for u < m: the two halves of a length-2m transform */
static void bfly2(const struct fft_plan *p, struct fft_cpx *out, unsigned fstride, unsigned m)
{
	unsigned u;

	for (u = 0; u < m; u++) {
		const struct fft_cpx t = cmul(out[u + m], p->tw[u * fstride]);

		out[u + m].re = out[u].re - t.re;
		out[u + m].im = out[u].im - t.im;
		out[u].re += t.re;
		out[u].im += t.im;
	}
}

/*
 * Radix 4: bin u + j m is a0 + w^u (-i)^j a1 + w^2u (-1)^j a2 + w^3u (i)^j a3, the four quarter transforms at u
 * (w = tw[fstride]).
 */
static void bfly4(const struct fft_plan *p, struct fft_cpx *out, unsigned fstride, unsigned m)
{
	unsigned u;

	for (u = 0; u < m; u++) {
		struct fft_cpx *o = out + u;
		const struct fft_cpx b1 = cmul(o[m], p->tw[u * fstride]);
		const struct fft_cpx b2 = cmul(o[2 * m], p->tw[2 * u * fstride]);
		const struct fft_cpx b3 = cmul(o[3 * m], p->tw[3 * u * fstride]);
		const struct fft_cpx d02 = { o[0].re - b2.re, o[0].im - b2.im };
		const struct fft_cpx s02 = { o[0].re + b2.re, o[0].im + b2.im };
		const struct fft_cpx s13 = { b1.re + b3.re, b1.im + b3.im };
		const struct fft_cpx d13 = { b1.re - b3.re, b1.im - b3.im };

		o[0].re = s02.re + s13.re;
		o[0].im = s02.im + s13.im;
		o[2 * m].re = s02.re - s13.re;
		o[2 * m].im = s02.im - s13.im;
		o[m].re = d02.re + d13.im;		/* d02 - i d13 */
		o[m].im = d02.im - d13.re;
		o[3 * m].re = d02.re - d13.im;		/* d02 + i d13 */
		o[3 * m].im = d02.im + d13.re;
	}
}

/* radix 3: with c = e^(-2 pi i / 3), bins u, u + m, u + 2m are a0 + b1 + b2, a0 + c b1 + c^2 b2, a0 + c^2 b1 + c b2 */
static void bfly3(const struct fft_plan *p, struct fft_cpx *out, unsigned fstride, unsigned m)
{
	const float si = p->tw[fstride * m].im;		/* sin(-2 pi / 3) */
	unsigned u;

	for (u = 0; u < m; u++) {
		struct fft_cpx *o = out + u;
		const struct fft_cpx b1 = cmul(o[m], p->tw[u * fstride]);
		const struct fft_cpx b2 = cmul(o[2 * m], p->tw[2 * u * fstride]);
		const struct fft_cpx s = { b1.re + b2.re, b1.im + b2.im };
		const struct fft_cpx d = { (b1.re - b2.re) * si, (b1.im - b2.im) * si };
		const struct fft_cpx h = { o[0].re - 0.5f * s.re, o[0].im - 0.5f * s.im };

		o[0].re += s.re;
		o[0].im += s.im;
		o[m].re = h.re - d.im;
		o[m].im = h.im + d.re;
		o[2 * m].re = h.re + d.im;
		o[2 * m].im = h.im - d.re;
	}
}

/* radix 5, with a = e^(-2 pi i / 5) and b = a^2: the sums and differences of the pairs b1, b4 and b2, b3 */
static void bfly5(const struct fft_plan *p, struct fft_cpx *out, unsigned fstride, unsigned m)
{
	const struct fft_cpx a = p->tw[fstride * m], b = p->tw[2 * fstride * m];
	unsigned u;

	for (u = 0; u < m; u++) {
		struct fft_cpx *o = out + u;
		const struct fft_cpx x0 = o[0];
		const struct fft_cpx b1 = cmul(o[m], p->tw[u * fstride]);
		const struct fft_cpx b2 = cmul(o[2 * m], p->tw[2 * u * fstride]);
		const struct fft_cpx b3 = cmul(o[3 * m], p->tw[3 * u * fstride]);
		const struct fft_cpx b4 = cmul(o[4 * m], p->tw[4 * u * fstride]);
		const struct fft_cpx s14 = { b1.re + b4.re, b1.im + b4.im }, d14 = { b1.re - b4.re, b1.im - b4.im };
		const struct fft_cpx s23 = { b2.re + b3.re, b2.im + b3.im }, d23 = { b2.re - b3.re, b2.im - b3.im };
		const struct fft_cpx c1 = { x0.re + s14.re * a.re + s23.re * b.re, x0.im + s14.im * a.re + s23.im * b.re };
		const struct fft_cpx e1 = { d14.im * a.im + d23.im * b.im, -(d14.re * a.im + d23.re * b.im) };
		const struct fft_cpx c2 = { x0.re + s14.re * b.re + s23.re * a.re, x0.im + s14.im * b.re + s23.im * a.re };
		const struct fft_cpx e2 = { -d14.im * b.im + d23.im * a.im, d14.re * b.im - d23.re * a.im };

		o[0].re = x0.re + s14.re + s23.re;
		o[0].im = x0.im + s14.im + s23.im;
		o[m].re = c1.re - e1.re;
		o[m].im = c1.im - e1.im;
		o[4 * m].re = c1.re + e1.re;
		o[4 * m].im = c1.im + e1.im;
		o[2 * m].re = c2.re + e2.re;
		o[2 * m].im = c2.im + e2.im;
		o[3 * m].re = c2.re - e2.re;
		o[3 * m].im = c2.im - e2.im;
	}
}

/*
 * Any radix r: for each u < m the column out[u + q m], q < r, holds the r sub-transforms at bin u. Bin u + k m of
 * the whole is the sum over q of column[q] times w^(q (u + k m)), w = e^(-2 pi i / (r m)) = tw[fstride].
 */
static void bfly_generic(const struct fft_plan *p, struct fft_cpx *out, unsigned fstride, unsigned r, unsigned m)
{
	struct fft_cpx *col = p->col;
	unsigned u, q, k, idx, step;

	for (u = 0; u < m; u++) {
		for (q = 0; q < r; q++)
			col[q] = out[u + q * m];
		for (k = 0; k < r; k++) {
			struct fft_cpx s = col[0];

			step = (u + k * m) * fstride % p->n;
			idx = 0;
			for (q = 1; q < r; q++) {
				idx += step;
				if (idx >= p->n)
					idx -= p->n;
				const struct fft_cpx t = cmul(col[q], p->tw[idx]);

				s.re += t.re;
				s.im += t.im;
			}
			out[u + k * m] = s;
		}
	}
}

/* the transform of in[0], in[s], in[2s], ... (s = fstride) into out[0 .. r m - 1] */
static void work(const struct fft_plan *p, struct fft_cpx *out, const struct fft_cpx *in, unsigned fstride,
    const unsigned *fac)
{
	const unsigned r = fac[0], m = fac[1];
	unsigned j;

	if (m == 1) {
		for (j = 0; j < r; j++)
			out[j] = in[j * fstride];
	} else {
		for (j = 0; j < r; j++)
			work(p, out + j * m, in + j * fstride, fstride * r, fac + 2);
	}
	if (r == 2)
		bfly2(p, out, fstride, m);
	else if (r == 3)
		bfly3(p, out, fstride, m);
	else if (r == 4)
		bfly4(p, out, fstride, m);
	else if (r == 5)
		bfly5(p, out, fstride, m);
	else if (r > 1)
		bfly_generic(p, out, fstride, r, m);
}

void fft_forward(const struct fft_plan *p, const struct fft_cpx *in, struct fft_cpx *out)
{
	work(p, out, in, 1, p->fac);
}

unsigned fft_smooth_size(unsigned n)
{
	unsigned m, k;

	for (; n > 1; n--) {
		m = n;
		for (k = 2; k <= 5; k++)
			while (m % k == 0)
				m /= k;
		if (m == 1)
			return n;
	}
	return 1;
}
