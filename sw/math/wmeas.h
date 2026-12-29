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
#define WP_F_LESS	0x08u	/* an upper limit: an edge has fewer than two samples (points) inside */
#define WP_F_OVER	0x10u	/* points at the top end of the ADC */
#define WP_F_UNDER	0x20u

struct wp_value {
	bool valid;
	double v;
	unsigned flags;
	double step;			/* a time, or what is made of times: how finely it is known, for its digits; 0: not said */
	char unit[WM_UNIT_MAX + 2];
};

/*
 * How often each ADC code came up in all samples of the record from point i0 to point i1 - 1 (wave_proto.h): value
 * y0 + k * dy for n[k]. n NULL: not there.
 */
#define WP_CODES	256
struct wp_hist {
	const uint32_t *n;
	double y0, dy;
	uint32_t i0, i1;
};

/*
 * The base and top of a signal from its counts by code (n[0]: code -128), in codes, as wp_prepare() finds them. false: it is
 * flat, all of one code. Where all samples cross the middle between them, with a band of WP_HYST of the amplitude, is what
 * struct wp_cross takes.
 */
#define WP_HYST		0.2
bool wp_levels(const uint32_t n[WP_CODES], double *base, double *top);

/*
 * The crossings of that middle in all samples of the record, in the histogram's part (wave_proto.h): the place in points is
 * (at[k] without bit 31) / per_point, bit 31 set: upwards. at NULL: not there. Used only with the histogram.
 */
#define WP_CROSS_UP	0x80000000u
struct wp_cross {
	const uint32_t *at;
	unsigned n;
	double per_point;
};
/* does a parameter use them? */
bool wp_uses_cross(enum wp_param p);

/*
 * The edges at those crossings, in all samples: how long they take between two levels, the mean of up to 100 of each kind.
 * From the two samples that the middle lies between, the samples are looked at outwards, no further than the edges beside it:
 * each of the first 16, then steps that grow with the distance, an eighth of it at most, and the line between two of them.
 */
enum wp_edge_kind { WP_RISE_1090, WP_FALL_9010, WP_RISE_2080, WP_FALL_8020, WP_EDGE_KINDS };
struct wp_edges {
	unsigned n[WP_EDGE_KINDS];
	double mean[WP_EDGE_KINDS];	/* samples */
	unsigned less;			/* bit k: of kind k, an edge had fewer than two samples between the levels: a limit */
};
/* n samples, every step-th from sample first on, as ADC codes; not 0: an error, which ends the search */
typedef int (*wp_read_fn)(void *ctx, uint32_t first, unsigned step, unsigned n, int8_t *out);
/*
 * at, n: the crossings, 1/frac samples and WP_CROSS_UP, in order; cut: there can be more after them. first, end: the samples to
 * look at, end not included. base and top in codes. 0, or the error of rd.
 */
int wp_edges_find(const uint32_t *at, unsigned n, unsigned frac, bool cut, uint32_t first, uint32_t end, double base, double top,
    wp_read_fn rd, void *ctx, struct wp_edges *e);

/* the kind of edge a parameter is the time of, -1: none of them (another parameter, or other levels) */
int wp_edge_kind(const struct wp_def *d);

/* a trace between two times */
struct wp_src {
	const struct wm_wave *w;
	double from, to;		/* its x axis: s from the trigger, Hz; in any order */
	double clip_lo, clip_hi;	/* values at or beyond are over- or underflow; NAN: none */
	double div;			/* units per division, for the hysteresis */
	struct wp_hist hist;
	struct wp_cross cross;
	struct wp_edges edges;		/* used with the histogram too, if edge_points is not 0: the points a sample is apart */
	double edge_points;
	/* wp_prepare() */
	bool ok;
	uint32_t i0, i1;		/* the points: i0 <= i < i1 */
	bool all;			/* min to sum are from the histogram: it is of these points, give or take one */
	bool times;			/* and the 50 % crossings are those of all samples */
	double n;			/* the samples they are from: its own, or the points */
	double min, max, top, base, sum;
	unsigned flags;
};

/*
 * The points of the interval, their extremes and levels. With the histogram those, the mean, rms and sdev and what
 * follows from them are of every sample; with the crossings too, so are the period and what else comes from the 50 % crossings.
 * The other times are the points'. ok false: no trace or fewer than 2 points.
 */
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
