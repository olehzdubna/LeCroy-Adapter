#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wmeas.h"

#define BINS		100	/* of the amplitude histogram */
#define MODE_SPREAD	3	/* bins either side of a peak that make its level */
#define MODE_RATIO	5	/* a level holds this many times what an even spread would put there */
#define MAX_PERIODS	100

#define A	WP_CAT_AMPL
#define T	WP_CAT_TIME
#define C	WP_CAT_CYCLIC
#define TWO	WP_CAT_TWO
#define DELTA	"\xce\x94"

const struct wp_info wp_infos[WP_PARAMS] = {
	[WP_NONE] = { "--", 0, 0 },
	[WP_AMPL] = { "ampl", A, 0 },
	[WP_AREA] = { "area", A, 0 },
	[WP_BASE] = { "base", A, 0 },
	[WP_CMEAN] = { "cmean", A | C, 0 },
	[WP_CMEDIAN] = { "cmedian", A | C, 0 },
	[WP_CRMS] = { "crms", A | C, 0 },
	[WP_CSDEV] = { "csdev", A | C, 0 },
	[WP_CYCLES] = { "cycles", T | C, 0 },
	[WP_C2D_MINUS] = { DELTA "c2d-", T | TWO, WP_SET_LEVELS | WP_SET_EDGES | WP_SET_HYST | WP_SET_TO },
	[WP_C2D_PLUS] = { DELTA "c2d+", T | TWO, WP_SET_LEVELS | WP_SET_EDGES | WP_SET_HYST | WP_SET_TO },
	[WP_DDLY] = { DELTA "dly", T | TWO, 0 },
	[WP_DT_LEVEL] = { DELTA "t@lv", T | TWO, WP_SET_LEVELS | WP_SET_EDGES | WP_SET_HYST | WP_SET_TO },
	[WP_DELAY] = { "delay", T, 0 },
	[WP_DUTY] = { "duty", T | C, 0 },
	[WP_F8020] = { "f80-20%", T, 0 },
	[WP_F_LEVEL] = { "f@level", T, WP_SET_LEVELS | WP_SET_TO },
	[WP_FALL] = { "fall", T, 0 },
	[WP_FIRST] = { "first", T, 0 },
	[WP_FREQ] = { "freq", T | C, 0 },
	[WP_LAST] = { "last", T, 0 },
	[WP_MAX] = { "maximum", A, 0 },
	[WP_MEAN] = { "mean", A, 0 },
	[WP_MEDIAN] = { "median", A, 0 },
	[WP_MIN] = { "minimum", A, 0 },
	[WP_OVER_MINUS] = { "over-", A, 0 },
	[WP_OVER_PLUS] = { "over+", A, 0 },
	[WP_PERIOD] = { "period", T | C, 0 },
	[WP_PHASE] = { "phase", T | TWO, 0 },
	[WP_PKPK] = { "pkpk", A, 0 },
	[WP_POINTS] = { "points", T, 0 },
	[WP_R2080] = { "r20-80%", T, 0 },
	[WP_R_LEVEL] = { "r@level", T, WP_SET_LEVELS | WP_SET_TO },
	[WP_RISE] = { "rise", T, 0 },
	[WP_RMS] = { "rms", A, 0 },
	[WP_SDEV] = { "sdev", A, 0 },
	[WP_T_LEVEL] = { "t@level", T, WP_SET_LEVELS | WP_SET_EDGES | WP_SET_HYST },
	[WP_TOP] = { "top", A, 0 },
	[WP_WIDTH] = { "width", T | C, 0 },
};
#undef A
#undef T
#undef C
#undef TWO

void wp_default(struct wp_def *d, enum wp_param p)
{
	memset(d, 0, sizeof(*d));
	d->param = p;
	d->src2 = 1;
	d->hyst = 0.5;
	d->level[0] = p == WP_R_LEVEL ? 10 : p == WP_F_LEVEL ? 90 : 50;
	d->level[1] = p == WP_R_LEVEL ? 90 : p == WP_F_LEVEL ? 10 : 50;
}

static double x_of(const struct wm_wave *w, double i)
{
	return w->x0 + i * w->dx;
}

/* the values the amplitudes are from, one by one, and how often each is there: the histogram's codes, or the points */
static uint32_t values(const struct wp_src *s)
{
	return s->all ? WP_CODES : s->i1 - s->i0;
}

static double value(const struct wp_src *s, uint32_t k, uint32_t *often)
{
	*often = s->all ? s->hist.n[k] : 1;
	return s->all ? s->hist.y0 + k * s->hist.dy : s->w->y[s->i0 + k];
}

/* the level most points of the half from bin b0 to b1 are at; false: none stands out */
static bool mode(const struct wp_src *s, const uint32_t *hist, int b0, int b1, double *level)
{
	const double width = (s->max - s->min) / BINS;
	uint32_t all = 0, best = 0, sum;
	double acc = 0, lo, hi, y;
	uint32_t n = 0, i, m;
	int b, k, at = b0;

	for (b = b0; b < b1; b++) {
		all += hist[b];
		for (sum = 0, k = b - 1; k <= b + 1; k++)
			sum += k >= b0 && k < b1 ? hist[k] : 0;
		if (sum > best) {
			best = sum;
			at = b;
		}
	}
	if (all == 0 || (double)best * (b1 - b0) < MODE_RATIO * 3.0 * all)
		return false;
	lo = s->min + (at - MODE_SPREAD) * width;
	hi = s->min + (at + 1 + MODE_SPREAD) * width;
	for (i = 0; i < values(s); i++) {
		y = value(s, i, &m);
		if (y >= lo && y <= hi) {
			acc += y * m;
			n += m;
		}
	}
	*level = acc / n;
	return true;
}

/* base and top between the extremes, which differ */
static void levels(struct wp_src *s)
{
	uint32_t hist[BINS] = { 0 }, i, m;
	double y;

	for (i = 0; i < values(s); i++) {
		int k;

		y = value(s, i, &m);
		if (m == 0)
			continue;
		k = (int)((y - s->min) / (s->max - s->min) * BINS);
		hist[k < BINS ? k : BINS - 1] += m;
	}
	if (!mode(s, hist, 0, BINS / 2, &s->base))
		s->flags |= WP_F_FLAT;
	if (!mode(s, hist, BINS / 2, BINS, &s->top))
		s->flags |= WP_F_FLAT;
}

/* extremes, sum and number from the histogram */
static void from_hist(struct wp_src *s)
{
	uint32_t i, m;

	s->all = true;
	s->min = INFINITY;
	s->max = -INFINITY;
	s->sum = s->n = 0;
	for (i = 0; i < WP_CODES; i++) {
		const double y = value(s, i, &m);

		if (m == 0)
			continue;
		s->min = fmin(s->min, y);
		s->max = fmax(s->max, y);
		s->sum += y * m;
		s->n += m;
	}
	s->base = s->min;
	s->top = s->max;
}

bool wp_levels(const uint32_t n[WP_CODES], double *base, double *top)
{
	struct wp_src s = { .hist = { n, -128, 1, 0, 0 } };

	from_hist(&s);
	if (!(s.max > s.min))
		return false;
	levels(&s);
	*base = s.base;
	*top = s.top;
	return true;
}

bool wp_uses_cross(enum wp_param p)
{
	return p == WP_DELAY || p == WP_DDLY || p == WP_PHASE || (wp_infos[p].cat & WP_CAT_CYCLIC) != 0;
}

int wp_edge_kind(const struct wp_def *d)
{
	const double a = d->level[0], b = d->level[1];

	switch (d->param) {
	case WP_RISE:
		return WP_RISE_1090;
	case WP_FALL:
		return WP_FALL_9010;
	case WP_R2080:
		return WP_RISE_2080;
	case WP_F8020:
		return WP_FALL_8020;
	case WP_R_LEVEL:
		return d->absolute ? -1 : a == 10 && b == 90 ? WP_RISE_1090 : a == 20 && b == 80 ? WP_RISE_2080 : -1;
	case WP_F_LEVEL:
		return d->absolute ? -1 : a == 90 && b == 10 ? WP_FALL_9010 : a == 80 && b == 20 ? WP_FALL_8020 : -1;
	default:
		return -1;
	}
}

/*
 * An edge from place a to b with fewer than two samples inside: where it starts and ends beside them is not known, only that
 * it takes no longer than the lines between the samples say.
 */
static bool short_edge(double a, double b)
{
	return floor(b) - floor(a) < 2;
}

#define NEAR	8			/* samples a side that are read at once, and the most in a step */

struct look {
	wp_read_fn rd;
	void *ctx;
	uint32_t first;			/* the samples at hand */
	unsigned n;
	int8_t y[2 * NEAR + 2];
};

static int look_at(struct look *l, uint32_t first, unsigned step, unsigned n, int8_t *out)
{
	if (step == 1 && first >= l->first && first + n <= l->first + l->n) {
		memcpy(out, l->y + (first - l->first), n);
		return 0;
	}
	return l->rd(l->ctx, first, step, n, out);
}

/* where the samples from sample m on, upwards or downwards (dir), up to span away, first cross each level; -1: nowhere */
static int outwards(struct look *l, uint32_t m, int dir, uint32_t span, const double lv[2], double at[2])
{
	int8_t y[NEAR], y0;
	uint32_t d = 0;
	unsigned step, n, i, k;
	int rv = look_at(l, m, 1, 1, &y0);

	at[0] = at[1] = -1;
	while (rv == 0 && d < span && (at[0] < 0 || at[1] < 0)) {
		for (step = 1; d >= 2 * NEAR * step; step *= 2)
			;
		n = (span - d) / step < NEAR ? (span - d) / step : NEAR;
		if (n == 0) {			/* the end is less than a step away */
			step = 1;
			n = span - d < NEAR ? span - d : NEAR;
		}
		rv = look_at(l, dir > 0 ? m + d + step : m - d - n * step, step, n, y);
		for (i = 0; rv == 0 && i < n; i++, d += step) {
			const int y1 = y[dir > 0 ? i : n - 1 - i];

			for (k = 0; k < 2; k++) {
				const double a = y0 - lv[k], b = y1 - lv[k];

				if (at[k] < 0 && ((a < 0) != (b < 0) || a == 0))
					at[k] = (double)m + dir * (d + step * (a == b ? 0 : a / (a - b)));
			}
			y0 = (int8_t)y1;
		}
	}
	return rv;
}

int wp_edges_find(const uint32_t *at, unsigned n, unsigned frac, bool cut, uint32_t first, uint32_t end, double base, double top,
    wp_read_fn rd, void *ctx, struct wp_edges *e)
{
	const double ampl = top - base;
	const double low[2] = { base + 0.1 * ampl, base + 0.2 * ampl }, high[2] = { top - 0.1 * ampl, top - 0.2 * ampl };
	struct look l = { .rd = rd, .ctx = ctx };
	unsigned k, j, seen[2] = { 0, 0 };
	int rv;

	memset(e, 0, sizeof(*e));
	if (end < first + 2)
		return 0;
	for (k = 0; k < n; k++) {
		const bool up = at[k] & WP_CROSS_UP;
		const uint32_t lo = k > 0 ? (at[k - 1] & ~WP_CROSS_UP) / frac : first;
		/* the edge passes the middle between samples m and m + 1, or, rounded, at m */
		const uint32_t m = (at[k] & ~WP_CROSS_UP) / frac;
		uint32_t hi = k + 1 < n ? (at[k + 1] & ~WP_CROSS_UP) / frac + 1 : end - 1;
		double before[2], after[2];

		hi = hi < end - 1 ? hi : end - 1;
		if (seen[up]++ >= MAX_PERIODS || (cut && k + 1 == n) || m < lo || m + 1 > hi)
			continue;
		l.first = m > lo + NEAR ? m - NEAR : lo;
		l.n = (m + 1 + NEAR < hi ? m + 1 + NEAR : hi) - l.first + 1;
		if ((rv = rd(ctx, l.first, 1, l.n, l.y)) != 0)
			return rv;
		if ((rv = outwards(&l, m + 1, -1, m + 1 - lo, up ? low : high, before)) != 0 ||
		    (rv = outwards(&l, m, 1, hi - m, up ? high : low, after)) != 0)
			return rv;
		for (j = 0; j < 2; j++) {
			const unsigned kind = 2 * j + (up ? WP_RISE_1090 : WP_FALL_9010);

			if (before[j] < 0 || after[j] < before[j])
				continue;
			e->mean[kind] += after[j] - before[j];
			e->n[kind]++;
			if (short_edge(before[j], after[j]))
				e->less |= 1u << kind;
		}
	}
	for (k = 0; k < WP_EDGE_KINDS; k++)
		if (e->n[k] != 0)
			e->mean[k] /= e->n[k];
	return 0;
}

void wp_prepare(struct wp_src *s)
{
	const struct wm_wave *w = s->w;
	const double x0 = fmin(s->from, s->to), x1 = fmax(s->from, s->to);
	uint32_t i, n = 0;
	double a, b, y;

	s->ok = s->all = s->times = false;
	s->n = 0;
	s->flags = 0;
	s->i0 = s->i1 = 0;
	s->sum = 0;
	if (w == NULL || !w->valid || w->n < 2 || !(w->dx > 0))
		return;
	a = ceil((x0 - w->x0) / w->dx - 1e-6);
	b = floor((x1 - w->x0) / w->dx + 1e-6) + 1;
	s->i0 = (uint32_t)fmin(fmax(a, 0), w->n);
	s->i1 = (uint32_t)fmin(fmax(b, s->i0), w->n);
	s->min = INFINITY;
	s->max = -INFINITY;
	for (i = s->i0; i < s->i1; i++) {
		y = w->y[i];
		if (!isfinite(y))
			continue;
		s->min = fmin(s->min, y);
		s->max = fmax(s->max, y);
		s->sum += y;
		n++;
	}
	/* a gap in it: the times and sums would be of something else */
	if (n < 2 || n != s->i1 - s->i0)
		return;
	s->ok = true;
	s->n = n;
	/* the adapter took its part before it knew the trigger's place between two samples */
	if (s->hist.n != NULL && fabs((double)s->hist.i0 - s->i0) <= 1 && fabs((double)s->hist.i1 - s->i1) <= 1) {
		from_hist(s);
		s->times = s->cross.at != NULL && s->cross.per_point > 0;
	}
	if (s->max >= s->clip_hi)
		s->flags |= WP_F_OVER;
	if (s->min <= s->clip_lo)
		s->flags |= WP_F_UNDER;
	s->base = s->min;
	s->top = s->max;
	if (s->max > s->min)
		levels(s);
}

/*
 * The crossings of a level: one counts when the trace has left the band of `hyst` around it on the other side; its
 * time is that of the last crossing of the level itself before that.
 */
struct walk {
	const struct wp_src *s;
	double level, half;
	uint32_t i;
	int side;			/* where it was outside the band last: -1, 1; 0 not yet */
	double at;			/* the last crossing of the level, points */
	bool list;			/* the crossings that came with the frame instead, i counts them */
};

static void walk_start(struct walk *k, const struct wp_src *s, double level, double hyst)
{
	*k = (struct walk){ .s = s, .level = level, .half = hyst / 2, .i = s->i0, .at = -1 };
}

/* the next crossing: 1 rising, -1 falling, its place in points; 0 none */
static int walk_next(struct walk *k, double *at)
{
	const float *y = k->s->w->y;

	if (k->list) {
		const struct wp_cross *c = &k->s->cross;

		if (k->i >= c->n)
			return 0;
		*at = (c->at[k->i] & ~WP_CROSS_UP) / c->per_point;
		return c->at[k->i++] & WP_CROSS_UP ? 1 : -1;
	}
	for (; k->i < k->s->i1; k->i++) {
		const double b = y[k->i] - k->level;
		int side;

		if (k->i > k->s->i0) {
			const double a = y[k->i - 1] - k->level;

			if ((a < 0) != (b < 0))
				k->at = k->i - 1 + a / (a - b);
		}
		side = b >= k->half ? 1 : b < -k->half || (k->half == 0 && b < 0) ? -1 : 0;
		if (side == 0 || side == k->side)
			continue;
		if (k->side == 0) {
			k->side = side;
			continue;
		}
		k->side = side;
		k->i++;
		*at = k->at;
		return side;
	}
	return 0;
}

static void walk_mid_points(struct walk *k, const struct wp_src *s)
{
	walk_start(k, s, (s->top + s->base) / 2, WP_HYST * (s->top - s->base));
}

/* the 50 % crossings, of all samples where they are there */
static void walk_mid(struct walk *k, const struct wp_src *s)
{
	walk_mid_points(k, s);
	if (s->times) {
		k->list = true;
		k->i = 0;
	}
}

/* the 50 % crossings: the first one, whole periods from it, the pulses that start as it does */
struct cyc {
	int dir;			/* the first crossing's direction, 0: none */
	double first, last;		/* points: the first crossing and the end of the last whole period */
	unsigned periods, pulses;
	double width;			/* the pulses' mean, points */
};

static void cycles(const struct wp_src *s, struct cyc *c)
{
	struct walk k;
	double at, start = 0;
	int d;

	memset(c, 0, sizeof(*c));
	walk_mid(&k, s);
	while (c->periods < MAX_PERIODS && (d = walk_next(&k, &at)) != 0) {
		if (c->dir == 0) {
			c->dir = d;
			c->first = c->last = start = at;
		} else if (d == c->dir) {
			c->periods++;
			c->last = start = at;
		} else {
			c->width += at - start;
			c->pulses++;
		}
	}
	if (c->pulses != 0)
		c->width /= c->pulses;
}

/* where the trace crosses a level between two points, walking from i towards `end`; -1 none */
static double seek(const float *y, double level, long i, long end)
{
	const int step = end > i ? 1 : -1;

	for (; i != end; i += step) {
		const double a = y[i] - level, b = y[i + step] - level;

		if ((a < 0) != (b < 0) || a == 0)
			return (double)i + step * (a == b ? 0 : a / (a - b));
	}
	return -1;
}

/* the mean time of the edges of direction dir between two levels, in the order they are crossed; points, < 0 none */
static double edge_time(const struct wp_src *s, int dir, double from, double to, unsigned *edges, bool *less)
{
	const float *y = s->w->y;
	struct walk k;
	double at[3] = { -1, -1, -1 }, sum = 0;
	int d[3] = { 0, 0, 0 };

	*edges = 0;
	*less = false;
	if ((to > from) != (dir > 0) || to == from)
		return -1;
	walk_mid_points(&k, s);			/* the levels beside it are looked for among the points */
	d[1] = walk_next(&k, &at[1]);
	while (d[1] != 0 && *edges < MAX_PERIODS) {
		d[2] = walk_next(&k, &at[2]);
		if (d[1] == dir) {
			/* from the middle out, no further than the edges beside it */
			const long lo = d[0] != 0 ? (long)at[0] : (long)s->i0;
			const long hi = d[2] != 0 ? (long)at[2] + 1 : (long)s->i1 - 1, m = (long)at[1];
			const double mid = (s->top + s->base) / 2;
			const bool from_first = dir > 0 ? from <= mid : from >= mid, to_last = dir > 0 ? to >= mid : to <= mid;
			const double a = from_first ? seek(y, from, m + 1, lo) : seek(y, from, m, hi);
			const double b = to_last ? seek(y, to, m, hi) : seek(y, to, m + 1, lo);

			if (a >= 0 && b >= 0 && b >= a) {
				sum += b - a;
				(*edges)++;
				if (short_edge(a, b))
					*less = true;
			}
		}
		at[0] = at[1];
		d[0] = d[1];
		at[1] = at[2];
		d[1] = d[2];
	}
	return *edges != 0 ? sum / *edges : -1;
}

static bool edge_ok(enum wp_edge e, int dir)
{
	return e == WP_FIRST_EDGE || (e == WP_POS) == (dir > 0);
}

static double level_of(const struct wp_def *d, const struct wp_src *s, int k)
{
	return d->absolute ? d->volts[k] : s->base + d->level[k] / 100 * (s->top - s->base);
}

/* the first crossing of the level k of d on s after time t (x units): its time, NAN none */
static double level_after(const struct wp_def *d, const struct wp_src *s, int k, double t)
{
	struct walk w;
	double at;
	int dir;

	walk_start(&w, s, level_of(d, s, k), d->hyst * s->div);
	while ((dir = walk_next(&w, &at)) != 0)
		if (edge_ok(d->edge[k], dir) && x_of(s->w, at) >= t)
			return x_of(s->w, at);
	return NAN;
}

/* clock to data: the mean over the clock's edges of the time to the next (plus) or from the last data edge */
static double clock_data(const struct wp_def *d, const struct wp_src *a, const struct wp_src *b, bool plus, unsigned *n)
{
	struct walk c, q;
	double at, clk, dat = NAN, prev = NAN, sum = 0;
	int dir;
	bool more = true;

	*n = 0;
	walk_start(&c, a, level_of(d, a, 0), d->hyst * a->div);
	walk_start(&q, b, level_of(d, b, 1), d->hyst * b->div);
	while (*n < MAX_PERIODS && (dir = walk_next(&c, &at)) != 0) {
		if (!edge_ok(d->edge[0], dir))
			continue;
		clk = x_of(a->w, at);
		/* the data edges on both sides of it */
		while (more && !(dat >= clk)) {
			prev = isnan(dat) ? prev : dat;
			while ((dir = walk_next(&q, &at)) != 0 && !edge_ok(d->edge[1], dir))
				;
			more = dir != 0;
			dat = more ? x_of(b->w, at) : NAN;
		}
		if (plus && dat >= clk) {
			sum += dat - clk;
			(*n)++;
		} else if (!plus && (dat == clk || !isnan(prev))) {
			sum += clk - (dat == clk ? dat : prev);
			(*n)++;
		}
	}
	return *n != 0 ? sum / *n : NAN;
}

/* the n-th smallest, 0 <= n < len, of y[] between lo and hi: halving on the value, no memory needed */
static double nth(const float *y, uint32_t len, uint32_t n, double lo, double hi)
{
	double best = hi;
	int j;

	for (j = 0; j < 60 && hi > lo; j++) {
		const double m = (lo + hi) / 2;
		uint32_t i, below = 0;

		for (i = 0; i < len; i++)
			below += y[i] <= m;
		if (below > n)
			best = hi = m;
		else
			lo = m;
	}
	return best;
}

static void unit(struct wp_value *v, const char *a, const char *b)
{
	snprintf(v->unit, sizeof(v->unit), "%.*s%s", WM_UNIT_MAX - 1, a, b);
}

static void put(struct wp_value *v, double x, const char *u, unsigned flags)
{
	v->v = x;
	v->valid = isfinite(x);
	v->flags |= flags;
	unit(v, u, "");
}

/*
 * How finely the place of one edge is known: about a tenth of the spacing of the samples, or of the points, that it is from.
 * A mean over n periods is better by n; sweeps of a square wave scatter by about that much, a rare one by a whole sample
 * over n (docs/24 §3).
 */
static double edge_step(const struct wp_src *s, bool cross)
{
	const double dx = s->w->dx;

	return 0.1 * (cross && s->times && s->n > 1 ? dx * (s->i1 - s->i0 - 1) / (s->n - 1) : dx);
}

void wp_compute(const struct wp_def *d, const struct wp_src *a, const struct wp_src *b, struct wp_value *v)
{
	const struct wm_wave *w = a != NULL ? a->w : NULL;
	const bool two = (wp_infos[d->param].cat & WP_CAT_TWO) != 0;
	const char *xu;
	double ampl, n, sum = 0, mean, t;
	unsigned many = 0, i, i0, i1;
	uint32_t m;
	bool less = false;
	struct cyc c, c2;

	memset(v, 0, sizeof(*v));
	if (d->param == WP_NONE || a == NULL || !a->ok || (two && (b == NULL || !b->ok)))
		return;
	xu = w->freq ? "Hz" : "s";
	ampl = a->top - a->base;
	n = a->n;
	mean = a->sum / n;
	v->flags = a->flags & (WP_F_OVER | WP_F_UNDER);
	if (two)
		v->flags |= b->flags & (WP_F_OVER | WP_F_UNDER);

	switch (d->param) {			/* what needs no levels */
	case WP_AREA:
		put(v, mean * (a->i1 - a->i0) * w->dx, w->unit, 0);
		unit(v, w->unit, xu);
		return;
	case WP_FIRST:
		put(v, fmin(a->from, a->to), xu, 0);
		return;
	case WP_LAST:
		put(v, fmax(a->from, a->to), xu, 0);
		return;
	case WP_POINTS:
		put(v, n, "", 0);
		return;
	case WP_MAX:
		put(v, a->max, w->unit, 0);
		return;
	case WP_MIN:
		put(v, a->min, w->unit, 0);
		return;
	case WP_PKPK:
		put(v, a->max - a->min, w->unit, 0);
		return;
	case WP_MEAN:
		put(v, mean, w->unit, 0);
		return;
	case WP_RMS:
	case WP_SDEV:
		t = d->param == WP_SDEV ? mean : 0;
		for (i = 0; i < values(a); i++) {
			const double y = value(a, i, &m) - t;

			sum += y * y * m;
		}
		put(v, sqrt(sum / n), w->unit, 0);
		return;
	case WP_T_LEVEL:
		put(v, level_after(d, a, 0, -INFINITY), xu, 0);
		v->step = edge_step(a, false);
		return;
	case WP_DT_LEVEL:
		if (w->freq != b->w->freq)
			return;
		t = level_after(d, a, 0, -INFINITY);
		put(v, isnan(t) ? NAN : level_after(d, b, 1, t) - t, xu, 0);
		v->step = fmax(edge_step(a, false), edge_step(b, false));
		return;
	case WP_C2D_MINUS:
	case WP_C2D_PLUS:
		if (w->freq != b->w->freq)
			return;
		t = clock_data(d, a, b, d->param == WP_C2D_PLUS, &many);
		put(v, t, xu, many > 1 ? WP_F_PERIODS : 0);
		v->step = many != 0 ? fmax(edge_step(a, false), edge_step(b, false)) / many : 0;
		return;
	default:
		break;
	}
	v->flags |= a->flags & WP_F_FLAT;
	switch (d->param) {
	case WP_AMPL:
		put(v, ampl, w->unit, 0);
		return;
	case WP_TOP:
		put(v, a->top, w->unit, 0);
		return;
	case WP_BASE:
		put(v, a->base, w->unit, 0);
		return;
	case WP_MEDIAN:
		put(v, (a->top + a->base) / 2, w->unit, 0);
		return;
	default:
		break;
	}
	if (!(ampl > 0))
		return;
	cycles(a, &c);
	switch (d->param) {
	case WP_OVER_PLUS:
	case WP_OVER_MINUS:
		/* it takes an edge of its kind */
		if (c.dir == 0 || (c.dir != (d->param == WP_OVER_PLUS ? 1 : -1) && c.pulses == 0))
			return;
		put(v, 100 * (d->param == WP_OVER_PLUS ? a->max - a->top : a->base - a->min) / ampl, "%", 0);
		return;
	case WP_RISE:
	case WP_FALL:
	case WP_R2080:
	case WP_F8020:
	case WP_R_LEVEL:
	case WP_F_LEVEL: {
		const bool up = d->param == WP_RISE || d->param == WP_R2080 || d->param == WP_R_LEVEL;
		const bool set = d->param == WP_R_LEVEL || d->param == WP_F_LEVEL;
		const double p = d->param == WP_RISE || d->param == WP_FALL ? 0.1 : 0.2;
		const double lo = a->base + p * ampl, hi = a->top - p * ampl;
		const int kind = wp_edge_kind(d);

		if (a->all && a->edge_points > 0 && kind >= 0) {	/* of all samples */
			const double dt = a->edge_points * w->dx;

			many = a->edges.n[kind];
			less = a->edges.less & (1u << kind);
			t = a->edges.mean[kind] * dt;
			put(v, many == 0 ? NAN : less ? fmax(t, dt) : t, xu, (many > 1 ? WP_F_PERIODS : 0) | (less ? WP_F_LESS : 0));
			v->step = many == 0 || less ? 0 : 0.1 * dt / many;
			return;
		}
		t = edge_time(a, up ? 1 : -1, set ? level_of(d, a, 0) : up ? lo : hi, set ? level_of(d, a, 1) : up ? hi : lo,
		    &many, &less);
		put(v, t < 0 ? NAN : t * w->dx, xu, (many > 1 ? WP_F_PERIODS : 0) | (less ? WP_F_LESS : 0));
		if (less)			/* as much as the spacing of the points, no more is known */
			v->v = fmax(v->v, w->dx);
		else if (many != 0)
			v->step = edge_step(a, false) / many;
		return;
	}
	case WP_DELAY:
		put(v, c.dir != 0 ? x_of(w, c.first) : NAN, xu, 0);
		v->step = edge_step(a, true);
		return;
	case WP_DDLY:
	case WP_PHASE:
		if (w->freq != b->w->freq || !(b->top > b->base) || c.dir == 0)
			return;
		if (d->param == WP_DDLY) {
			cycles(b, &c2);
			put(v, c2.dir != 0 ? x_of(b->w, c2.first) - x_of(w, c.first) : NAN, xu, 0);
			v->step = fmax(edge_step(a, true), edge_step(b, true));
			return;
		} else {
			/* the second trace is the reference: how far a is ahead of it, from their first rising edges */
			struct walk k;
			double at[2];
			int e;

			for (e = 0; e < 2; e++) {
				walk_mid(&k, e == 0 ? a : b);
				do
					i = (unsigned)(walk_next(&k, &at[e]) + 1);
				while (i == 0);
				if (i == 1)
					return;
				at[e] = x_of(e == 0 ? w : b->w, at[e]);
			}
			cycles(b, &c2);
			if (c2.periods == 0)
				return;
			n = (c2.last - c2.first) / c2.periods * b->w->dx;
			t = (at[1] - at[0]) / n;
			put(v, 360 * (t - floor(t + 0.5)), "\xc2\xb0", 0);
			v->step = 360 * fmax(edge_step(a, true), edge_step(b, true)) / n;
			return;
		}
	case WP_WIDTH:
		put(v, c.pulses != 0 ? c.width * w->dx : NAN, xu, c.pulses > 1 ? WP_F_PERIODS : 0);
		v->step = c.pulses != 0 ? edge_step(a, true) / c.pulses : 0;
		return;
	case WP_CYCLES:
		put(v, c.periods, "", 0);
		return;
	default:
		break;
	}
	if (c.periods == 0)
		return;
	t = (c.last - c.first) / c.periods * w->dx;
	many = c.periods > 1 ? WP_F_PERIODS : 0;
	i0 = (unsigned)ceil(c.first);
	i1 = (unsigned)ceil(c.last);		/* the points of whole periods */
	if ((wp_infos[d->param].cat & WP_CAT_AMPL) && i1 <= i0)
		return;				/* there are none: periods shorter than the spacing of the points */
	for (i = i0, sum = 0; i < i1; i++)
		sum += w->y[i];
	mean = sum / (i1 - i0);
	switch (d->param) {
	case WP_PERIOD:
		put(v, t, xu, many);
		v->step = edge_step(a, true) / c.periods;
		return;
	case WP_FREQ:
		put(v, 1 / t, w->freq ? "s" : "Hz", many);
		v->step = edge_step(a, true) / c.periods / (t * t);
		return;
	case WP_DUTY:
		put(v, 100 * c.width * w->dx / t, "%", many);
		v->step = 100 * edge_step(a, true) / c.periods / t;
		return;
	case WP_CMEAN:
		put(v, mean, w->unit, WP_F_CYCLIC);
		return;
	case WP_CRMS:
	case WP_CSDEV:
		t = d->param == WP_CSDEV ? mean : 0;
		for (i = i0, sum = 0; i < i1; i++)
			sum += (w->y[i] - t) * (w->y[i] - t);
		put(v, sqrt(sum / (i1 - i0)), w->unit, WP_F_CYCLIC);
		return;
	case WP_CMEDIAN:
		put(v, nth(w->y + i0, i1 - i0, (i1 - i0) / 2, a->min, a->max), w->unit, WP_F_CYCLIC);
		return;
	default:
		return;
	}
}

void wp_stat_add(struct wp_stat *t, const struct wp_value *v)
{
	double d;

	if (!v->valid)
		return;
	if (t->n == 0) {
		t->lo = t->hi = v->v;
		t->mean = t->m2 = 0;
		memcpy(t->unit, v->unit, sizeof(t->unit));
	}
	t->n++;
	d = v->v - t->mean;
	t->mean += d / t->n;
	t->m2 += d * (v->v - t->mean);
	t->lo = fmin(t->lo, v->v);
	t->hi = fmax(t->hi, v->v);
}

double wp_stat_sigma(const struct wp_stat *t)
{
	return t->n > 0 ? sqrt(t->m2 / t->n) : 0;
}

double wp_at(const struct wm_wave *w, double x)
{
	const double p = w->valid && w->n > 0 && w->dx > 0 ? (x - w->x0) / w->dx : -1;
	const uint32_t i = (uint32_t)fmax(p, 0);

	if (!(p >= 0) || p > w->n - 1)
		return NAN;
	return i + 1 >= w->n ? w->y[w->n - 1] : w->y[i] + (p - i) * (w->y[i + 1] - w->y[i]);
}
