/*
 * Waveform math for the processing traces A-D (docs/22), after the LC series' Math Types: zoom, arithmetic,
 * average (summed, continuous), enhanced resolution, extrema, FFT, FFT average, functions and rescale. A trace's
 * sources are the four channels or other traces, so the functions chain (A = 1 - 2, B = FFT of A, C = average of
 * B). Portable C (the AI-64 screen today, the adapter's own HDMI screen later); wm_eval() allocates only when an
 * FFT changes its size.
 *
 * Waves are in their units (volts, not ADC counts): the host converts each channel's frame. A time-domain wave's x
 * is in seconds from the trigger, a spectrum's in Hz from 0.
 */
#ifndef MATH_WMATH_H
#define MATH_WMATH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WM_CHANNELS	4
#define WM_TRACES	4
#define WM_SOURCES	(WM_CHANNELS + WM_TRACES)	/* 0..3 the channels, 4..7 traces A..D */
#define WM_SRC_TRACE(k)	(WM_CHANNELS + (k))
#define WM_POINTS_MAX	8192				/* a wave's capacity */
#define WM_UNIT_MAX	12

struct wm_wave {
	float *y;			/* the values; NAN where a function has none (ln of a negative value) */
	float *y2;			/* the floor of an extrema envelope (envelope set), else unused */
	uint32_t n;
	double x0, dx;			/* the first point and the spacing: s from the trigger, or Hz (freq) */
	bool freq;			/* a spectrum */
	bool envelope;			/* y the roof, y2 the floor */
	bool valid;
	char unit[WM_UNIT_MAX];		/* "V", "V^2", "V/s", "Vs", "dBm", "dBm/Hz", "deg", "" ... */
	uint32_t sweeps;		/* frames in it: 1 for an instant function, the count for an average */
	float div_hint;			/* a scale to start the display with (units/div); 0: none */
	const char *err;		/* why not valid */
};

enum wm_type {
	WM_ZOOM,			/* the source as it is ("use Math? No") */
	WM_ARITH, WM_AVERAGE, WM_ERES, WM_EXTREMA, WM_FFT, WM_FFTAVG, WM_FUNCTION, WM_RESCALE,
	WM_TYPES
};
enum wm_arith { WM_ADD, WM_SUB, WM_MUL, WM_DIV, WM_ARITHS };
enum wm_avg { WM_AVG_SUMMED, WM_AVG_CONTINUOUS };
enum wm_func {
	WM_F_NEG, WM_F_ABS, WM_F_SQUARE, WM_F_SQRT, WM_F_RECIP, WM_F_EXP, WM_F_EXP10, WM_F_LN, WM_F_LOG10,
	WM_F_DERIV, WM_F_INTEG, WM_FUNCS
};
enum wm_fft_out { WM_FFT_PS, WM_FFT_PSD, WM_FFT_MAG, WM_FFT_PHASE, WM_FFT_REAL, WM_FFT_IMAG, WM_FFT_OUTS };
enum wm_window { WM_W_RECT, WM_W_HANN, WM_W_HAMMING, WM_W_FLATTOP, WM_W_BH, WM_WINDOWS };
enum wm_ext_view { WM_EXT_ENVELOPE, WM_EXT_ROOF, WM_EXT_FLOOR, WM_EXT_VIEWS };

#define WM_ERES_STEPS	6		/* 0.5 .. 3 bits */
#define WM_WEIGHTS	10		/* continuous average 1:1 .. 1:1023 */

struct wm_def {
	enum wm_type type;
	int src[2];			/* WM_SOURCES index; src[1] for arithmetic only */
	enum wm_arith arith;
	enum wm_avg avg;
	uint32_t sweeps;		/* summed average, extrema, FFT average: stop at this count */
	int weight;			/* continuous average: 1 .. WM_WEIGHTS, new = (w old + latest) / (w + 1), w = 2^k - 1 */
	int eres;			/* 1 .. WM_ERES_STEPS: 0.5 bit steps */
	enum wm_func func;
	enum wm_fft_out fft_out;
	enum wm_window window;
	bool dc_suppress;		/* FFT: the mean off first */
	enum wm_ext_view ext_view;
	double a, b;			/* rescale: a x + b */
};

struct wm_state;

struct wm_engine {
	struct wm_def def[WM_TRACES];
	bool show[WM_TRACES];		/* displayed: computed, with every trace it needs */
	struct wm_wave out[WM_TRACES];
	/* the screen's time window, s from the trigger: the FFT takes its points from there (as the LC series takes
	   them from the left screen edge) */
	double x_left, x_span;
	/* the frame is only shown: no accumulation takes it in (it can be from before a setting changed). One that has none yet
	   shows it as its first, and starts with the next */
	bool skip;
	struct wm_state *st[WM_TRACES];
};

/* the traces as zooms of channels 1..4, nothing shown. 0 or -1 (no memory). */
int wm_init(struct wm_engine *e);
void wm_free(struct wm_engine *e);
/* a new definition for trace k; its accumulation starts again */
void wm_set(struct wm_engine *e, int k, const struct wm_def *d);
/* CLEAR SWEEPS: every accumulation starts again */
void wm_clear(struct wm_engine *e);
/*
 * One new frame: compute the shown traces and what they need, in their order of dependence. ch[] are the
 * channels (valid false when not in the frame). A trace in a loop gets err "circular".
 */
void wm_eval(struct wm_engine *e, const struct wm_wave ch[WM_CHANNELS]);

/* the channels (bit 0 = channel 1) the shown traces take, through other traces too: the frames must hold them */
unsigned wm_channels_needed(const struct wm_engine *e);

/* "1-2", "FFT(1)", "AVG(A)", "ERES(2)", "ABS(B)" ... into buf */
const char *wm_name(const struct wm_def *d, char *buf, size_t size);
/* the names for menus: "1".."4", "A".."D" */
const char *wm_source_name(int src);
extern const char *const wm_type_names[WM_TYPES];
extern const char *const wm_func_names[WM_FUNCS];
extern const char *const wm_fft_out_names[WM_FFT_OUTS];
extern const char *const wm_window_names[WM_WINDOWS];
extern const char *const wm_ext_view_names[WM_EXT_VIEWS];
extern const char wm_arith_symbols[WM_ARITHS];

/* ERES k (1..WM_ERES_STEPS): its taps into h (at most 117), the count; the -3 dB point in parts of Nyquist */
unsigned wm_eres_kernel(int k, float *h, double *f3_nyquist);
/* a window's coherent gain (its mean) and equivalent noise bandwidth in bins, for n points */
void wm_window_gains(enum wm_window w, unsigned n, double *cg, double *enbw);

/* 1-2-5 steps: the next value up (dir > 0) or down from v, e.g. 2 -> 5 -> 10 */
double wm_step125(double v, int dir);

/*
 * sin(x)/x interpolation of ADC samples for the fast time bases: out[k] is s at sample `from` + k / up, for k from 0
 * to (to - from) * up. from <= to < n, up 1..WM_INTERP_MAX. A 16-tap kernel with a Kaiser window and a gain of 1 at
 * DC; the samples themselves come out unchanged. Beyond the record the end samples repeat.
 */
#define WM_INTERP_MAX	64
void wm_interp(const int8_t *s, uint32_t n, uint32_t from, uint32_t to, unsigned up, float *out);

#ifdef __cplusplus
}
#endif

#endif
