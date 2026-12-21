/*
 * A complex FFT of any length (docs/22 §3): mixed radix, recursive decimation in time, radix-2 and generic
 * butterflies. Fast when the length has only small factors (the LC series' 1-2-5 sizes such as 1000, 2500 or
 * 5000, and powers of two); a large prime factor p costs p operations a point. Portable C, no allocation after
 * fft_plan_new(). Single precision, twiddles computed in double.
 */
#ifndef MATH_FFT_H
#define MATH_FFT_H

#ifdef __cplusplus
extern "C" {
#endif

struct fft_cpx {
	float re, im;
};

struct fft_plan;

/* a plan for n points (n >= 1), or NULL (no memory) */
struct fft_plan *fft_plan_new(unsigned n);
void fft_plan_free(struct fft_plan *p);
unsigned fft_plan_size(const struct fft_plan *p);

/* out[k] = sum over j of in[j] e^(-2 pi i j k / n), unscaled; in and out must not overlap */
void fft_forward(const struct fft_plan *p, const struct fft_cpx *in, struct fft_cpx *out);

/* the largest m <= n whose prime factors are all 2, 3 or 5 (n >= 1) */
unsigned fft_smooth_size(unsigned n);

#ifdef __cplusplus
}
#endif

#endif
