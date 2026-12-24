/*
 * Waveform parameters as the LC series has them (operator's manual, chapter 14 and appendix D; docs/24): amplitudes from
 * the two most probable levels (top, base), times from the 50 % crossings with a hysteresis, the cyclic ones over
 * whole periods, and the differences between two traces. Portable: no allocation, no Qt.
 * All are computed on the points of a struct wm_wave between two times, as the screen has them.
 */
#ifndef WMEAS_H
#define WMEAS_H

#include <stdbool.h>
#include <stdint.h>

#include "wmath.h"

#ifdef __cplusplus
extern "C" {
#endif

enum wp_param {
	WP_NONE,
	WP_AMPL, WP_AREA, WP_BASE, WP_CMEAN, WP_CMEDIAN, WP_CRMS, WP_CSDEV, WP_CYCLES, WP_C2D_MINUS, WP_C2D_PLUS, WP_DDLY,
	WP_DT_LEVEL, WP_DELAY, WP_DUTY, WP_F8020, WP_F_LEVEL, WP_FALL, WP_FIRST, WP_FREQ, WP_LAST, WP_MAX, WP_MEAN,
	WP_MEDIAN, WP_MIN, WP_OVER_MINUS, WP_OVER_PLUS, WP_PERIOD, WP_PHASE, WP_PKPK, WP_POINTS, WP_R2080, WP_R_LEVEL,
	WP_RISE, WP_RMS, WP_SDEV, WP_T_LEVEL, WP_TOP, WP_WIDTH,
	WP_PARAMS
};

/* a parameter's kind, for the menus; a parameter can be of several */
#define WP_CAT_AMPL	1u
#define WP_CAT_TIME	2u
#define WP_CAT_CYCLIC	4u
#define WP_CAT_TWO	8u	/* takes a second source */

/* what its set-up menu has */
#define WP_SET_LEVELS	1u	/* from and to a level, percent or absolute */
#define WP_SET_EDGES	2u	/* and the edge at each */
#define WP_SET_HYST	4u
#define WP_SET_TO	8u	/* the second level (else only the first is there) */

struct wp_info {
	const char *name;		/* UTF-8 */
	unsigned cat, set;
};
extern const struct wp_info wp_infos[WP_PARAMS];

enum wp_edge { WP_POS, WP_NEG, WP_FIRST_EDGE, WP_EDGES };

struct wp_def {
	enum wp_param param;
	int src, src2;			/* WM_SOURCES indices; src2 only for WP_CAT_TWO */
	bool absolute;			/* the levels are volts, else percent from base to top */
	double level[2];		/* from, to: percent */
	double volts[2];		/* and absolute */
	enum wp_edge edge[2];
	double hyst;			/* the whole band, in divisions of the source */
};

/* the default set-up of a parameter: 50 % and rising edges, 10 and 90 % for r@level, 90 and 10 % for f@level */
void wp_default(struct wp_def *d, enum wp_param p);

/* wp_value.flags, the manual's symbols */
#define WP_F_PERIODS	0x01u	/* averaged over several periods or edges */
#define WP_F_CYCLIC	0x02u	/* over whole periods */
#define WP_F_FLAT	0x04u	/* no two levels: minimum and maximum are base and top */
#define WP_F_LESS	0x08u	/* an upper limit: the edge has no point inside */
#define WP_F_OVER	0x10u	/* points at the top end of the ADC */
#define WP_F_UNDER	0x20u

struct wp_value {
	bool valid;
	double v;
	unsigned flags;
	char unit[WM_UNIT_MAX + 2];
};

/* a trace between two times */
struct wp_src {
	const struct wm_wave *w;
	double from, to;		/* its x axis: s from the trigger, Hz; in any order */
	double clip_lo, clip_hi;	/* values at or beyond are over- or underflow; NAN: none */
	double div;			/* units per division, for the hysteresis */
	/* wp_prepare() */
	bool ok;
	uint32_t i0, i1;		/* the points: i0 <= i < i1 */
	double min, max, top, base, sum;
	unsigned flags;
};

/* the points of the interval, their extremes and levels. ok false: no trace or fewer than 2 points. */
void wp_prepare(struct wp_src *s);
/* one parameter; b: the second trace, prepared too, or NULL */
void wp_compute(const struct wp_def *d, const struct wp_src *a, const struct wp_src *b, struct wp_value *v);

/* the statistics of a parameter over the sweeps */
struct wp_stat {
	uint32_t n;
	double mean, m2, lo, hi;
	char unit[WM_UNIT_MAX + 2];
};
void wp_stat_add(struct wp_stat *t, const struct wp_value *v);
double wp_stat_sigma(const struct wp_stat *t);

/* The value of a trace at x, on the line between its two points there; NAN outside. */
double wp_at(const struct wm_wave *w, double x);

#ifdef __cplusplus
}
#endif

#endif
