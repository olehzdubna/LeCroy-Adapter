/* Host tests for the waveform parameters (sw/math/wmeas.c, docs/24) against signals whose values are known */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wmeas.h"

static int *nchecks, *nfail;

#define CHECK(cond) do { \
	(*nchecks)++; \
	if (!(cond)) { \
		(*nfail)++; \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

#define N	2000
static float buf[2][N];
static struct wm_wave wv[2];
static struct wp_src sr[2];

static double noise(double a)
{
	return a * (rand() / (double)RAND_MAX - 0.5);
}

/* trapezoid pulses: period, width and edges (0 to 100 %) in s, from lo to hi, the first rising 50 % point at t0 */
static double trap(double t, double per, double wid, double edge, double lo, double hi)
{
	double p = t / per, y;

	p = (p - floor(p + edge / per / 2)) * per;
	y = fmin((p + edge / 2) / edge, (wid + edge / 2 - p) / edge);
	return lo + (hi - lo) * fmin(fmax(y, 0), 1);
}

static void start(int k, double dt, double tp)
{
	wv[k] = (struct wm_wave){ .y = buf[k], .n = N, .dx = dt, .x0 = -tp * dt, .valid = true, .unit = "V" };
	sr[k] = (struct wp_src){ .w = &wv[k], .from = -tp * dt, .to = (N - 1 - tp) * dt, .clip_lo = NAN, .clip_hi = NAN,
	    .div = 0.5 };
}

static struct wp_value get(struct wp_def *d)
{
	struct wp_value v;

	wp_prepare(&sr[0]);
	wp_prepare(&sr[1]);
	wp_compute(d, &sr[0], &sr[1], &v);
	return v;
}

static double val(enum wp_param p)
{
	struct wp_def d;
	struct wp_value v;

	wp_default(&d, p);
	v = get(&d);
	return v.valid ? v.v : NAN;
}

static unsigned flags(enum wp_param p)
{
	struct wp_def d;

	wp_default(&d, p);
	return get(&d).flags;
}

static double step(enum wp_param p)
{
	struct wp_def d;

	wp_default(&d, p);
	return get(&d).step;
}

#define IS(p, want, tol)	CHECK(fabs(val(p) - (want)) <= (tol))

static void test_pulses(void)
{
	const double dt = 5e-9, per = 1e-6, wid = 0.3e-6, edge = 50e-9;
	int i, neg;

	for (neg = 0; neg < 2; neg++) {
		start(0, dt, 1000);
		start(1, dt, 1000);
		srand(1);
		/* 1 V low, 3 V high, the first rising edge 123 ns after the trigger; 10 mV of noise */
		for (i = 0; i < N; i++)
			buf[0][i] = (float)((neg ? -1 : 1) * trap((i - 1000) * dt - 123e-9, per, wid, edge, 1, 3) + noise(0.01));
		memcpy(buf[1], buf[0], sizeof(buf[0]));
		IS(WP_TOP, neg ? -1 : 3, 0.002);
		IS(WP_BASE, neg ? -3 : 1, 0.002);
		IS(WP_AMPL, 2, 0.003);
		IS(WP_MEDIAN, neg ? -2 : 2, 0.002);
		IS(WP_PKPK, 2.01, 0.002);
		IS(WP_PERIOD, per, 0.2e-9);
		IS(WP_FREQ, 1e6, 200);
		IS(neg ? WP_FALL : WP_RISE, 0.8 * edge, 0.5e-9);
		IS(neg ? WP_RISE : WP_FALL, 0.8 * edge, 0.5e-9);
		IS(WP_R2080, 0.6 * edge, 0.5e-9);
		IS(WP_F8020, 0.6 * edge, 0.5e-9);
		IS(WP_CMEAN, (neg ? -1 : 1) * 1.6, 0.01);
		IS(WP_CSDEV, sqrt(4 * 0.3 * 0.7 - 4 * edge / per / 3), 0.01);
		IS(WP_CMEDIAN, neg ? -1.0 : 1.0, 0.01);
		IS(WP_CYCLES, 9, 0);
		CHECK(flags(WP_PERIOD) == WP_F_PERIODS && flags(WP_CMEAN) == WP_F_CYCLIC && flags(WP_AMPL) == 0);
		/* between the first rising edges after the trigger: the pulse, its delay */
		sr[0].from = 0;
		IS(WP_DELAY, 123e-9, 0.2e-9);
		IS(WP_WIDTH, wid, 0.2e-9);
		IS(WP_DUTY, 30, 0.05);
		IS(WP_FIRST, 0, 0);
		IS(WP_LAST, 999 * dt, 1e-15);
		IS(WP_POINTS, 1000, 0);
		/* from inside a pulse the others are measured: the pauses */
		sr[0].from = 200e-9;
		IS(WP_DELAY, 423e-9, 0.2e-9);
		IS(WP_WIDTH, per - wid, 0.2e-9);
		/* the cursors in the other order are the same */
		sr[0].to = 0;
		sr[0].from = 999 * dt;
		IS(WP_DELAY, 123e-9, 0.2e-9);
		/* one edge only: no period */
		sr[0].from = 0;
		sr[0].to = 250e-9;
		CHECK(isnan(val(WP_PERIOD)) && isnan(val(WP_CMEAN)) && isnan(val(WP_WIDTH)) && val(WP_CYCLES) == 0);
		CHECK(isnan(val(WP_OVER_MINUS)) == !neg && isnan(val(WP_OVER_PLUS)) == neg);
		sr[0].to = 1e-12;		/* one point: nothing */
		CHECK(isnan(val(WP_MEAN)) && isnan(val(WP_AMPL)));
	}
}

static void test_sine(void)
{
	const double f = 1e6;
	int i;

	start(0, 2e-9, 500);
	start(1, 2e-9, 500);
	for (i = 0; i < N; i++) {
		buf[0][i] = (float)(0.25 + 0.4 * sin(2 * M_PI * f * (i - 500) * 2e-9));
		buf[1][i] = (float)(3 * sin(2 * M_PI * f * (i - 500) * 2e-9 - M_PI / 3));
	}
	/* no two levels: minimum and maximum */
	CHECK((flags(WP_AMPL) & WP_F_FLAT) != 0);
	IS(WP_AMPL, 0.8, 1e-3);
	IS(WP_TOP, 0.65, 1e-3);
	IS(WP_CMEAN, 0.25, 1e-3);
	IS(WP_CSDEV, 0.4 / sqrt(2), 1e-3);
	IS(WP_CRMS, sqrt(0.0625 + 0.08), 1e-3);
	IS(WP_CMEDIAN, 0.25, 3e-3);
	IS(WP_MEAN, 0.25, 1e-3);
	IS(WP_FREQ, f, 10);
	IS(WP_AREA, 0.25 * N * 2e-9, 1e-11);
	/* the first trace is 60 degrees ahead of the second, that is 1/6 us */
	IS(WP_PHASE, 60, 0.1);
	sr[0].from = sr[1].from = -0.25e-6;
	IS(WP_DDLY, 1e-6 / 6, 0.2e-9);
	/* rising to 0.5 V, then falling back to it */
	{
		struct wp_def d;
		const double up = asin(0.25 / 0.4) / (2 * M_PI * f);

		wp_default(&d, WP_T_LEVEL);
		d.absolute = true;
		d.volts[0] = 0.5;
		d.hyst = 0.1;
		CHECK(fabs(get(&d).v - up) < 0.1e-9);
		d.edge[0] = WP_NEG;
		CHECK(fabs(get(&d).v - (0.5e-6 - up)) < 0.1e-9);
		d.volts[0] = 0.7;			/* never there */
		CHECK(!get(&d).valid);
		d.volts[0] = 0.5;
		d.hyst = 1;				/* 0.25 V above: not reached either */
		CHECK(!get(&d).valid);
		wp_default(&d, WP_DT_LEVEL);
		CHECK(fabs(get(&d).v - 1e-6 / 6) < 0.2e-9);
		d.edge[1] = WP_FIRST_EDGE;
		CHECK(fabs(get(&d).v - 1e-6 / 6) < 0.2e-9);
		d.edge[1] = WP_NEG;
		CHECK(fabs(get(&d).v - 1e-6 * (1 / 6. + 0.5)) < 0.2e-9);
		/* 80 % and 20 % of the rising edge of a sine */
		wp_default(&d, WP_R_LEVEL);
		d.level[0] = 20;
		d.level[1] = 80;
		CHECK(fabs(get(&d).v - 2 * asin(0.6) / (2 * M_PI * f)) < 0.2e-9);
		CHECK(fabs(val(WP_R2080) - get(&d).v) < 1e-15);
		d.level[1] = 10;			/* a rising edge does not get from 20 to 10 % */
		CHECK(!get(&d).valid);
	}
}

static void test_clock_data(void)
{
	struct wp_def d;
	struct wp_value v;
	int i;

	/* data changes 30 ns after the falling clock edge; period 200 ns, the data's twice that */
	start(0, 0.5e-9, 100);
	start(1, 0.5e-9, 100);
	for (i = 0; i < N; i++) {
		buf[0][i] = (float)trap((i - 100) * 0.5e-9, 200e-9, 100e-9, 4e-9, 0, 2);
		buf[1][i] = (float)trap((i - 100) * 0.5e-9 - 130e-9, 400e-9, 200e-9, 4e-9, 0, 2);
	}
	wp_default(&d, WP_C2D_PLUS);
	d.edge[1] = WP_FIRST_EDGE;
	v = get(&d);
	CHECK(v.valid && fabs(v.v - 130e-9) < 0.1e-9 && (v.flags & WP_F_PERIODS));
	d.param = WP_C2D_MINUS;
	v = get(&d);
	CHECK(v.valid && fabs(v.v - 70e-9) < 0.1e-9);
	d.edge[0] = WP_NEG;			/* the falling edges: 170 ns after the last change */
	v = get(&d);
	CHECK(v.valid && fabs(v.v - 170e-9) < 0.1e-9);
	d.hyst = 100;
	CHECK(!get(&d).valid);
}

static void test_odd(void)
{
	struct wp_def d;
	struct wp_value v;
	struct wp_stat t = { 0 };
	int i, p;

	/* a step with one point on neither side: only an upper limit for its time */
	start(0, 1e-9, 0);
	start(1, 1e-9, 0);
	for (i = 0; i < N; i++)
		buf[0][i] = buf[1][i] = i < 500 ? 0 : 1;
	CHECK((flags(WP_RISE) & WP_F_LESS) && val(WP_RISE) == 1e-9 && isnan(val(WP_FALL)));
	CHECK(fabs(val(WP_DELAY) - 499.5e-9) < 1e-15);
	/* one point on it: a limit too; two: a time */
	buf[0][500] = 0.5;
	CHECK((flags(WP_RISE) & WP_F_LESS) && fabs(val(WP_RISE) - 1.6e-9) < 1e-15 && step(WP_RISE) == 0);
	buf[0][500] = 0.3f;
	buf[0][501] = 0.7f;
	CHECK(!(flags(WP_RISE) & WP_F_LESS) && fabs(val(WP_RISE) - (1 + 4 / 3.0) * 1e-9) < 1e-15);
	buf[0][500] = buf[0][501] = 1;
	/* overshoot 20 % for a few points; overflow */
	for (i = 500; i < 510; i++)
		buf[0][i] = 1.2f;
	IS(WP_OVER_PLUS, 20, 1e-3);
	IS(WP_TOP, 1, 1e-6);
	sr[0].clip_hi = 1.2 - 1e-6;
	CHECK(flags(WP_TOP) == WP_F_OVER);
	sr[0].clip_lo = 0;
	CHECK(flags(WP_PKPK) == (WP_F_OVER | WP_F_UNDER));
	/* noise about the middle: one crossing, not many */
	srand(3);
	for (i = 0; i < N; i++)
		buf[0][i] = (float)(i / (double)N + noise(0.1));
	CHECK(val(WP_CYCLES) == 0 && fabs(val(WP_DELAY) - 1000e-9) < 100e-9);
	/* nothing to measure: no value and no crash, for every parameter */
	for (p = 0; p < WP_PARAMS; p++) {
		CHECK(wp_infos[p].name != NULL);
		for (i = 0; i < N; i++)
			buf[0][i] = 0.5f;
		v.v = val((enum wp_param)p);
		CHECK((wp_infos[p].cat & WP_CAT_TIME) == 0 || isnan(v.v) || p == WP_FIRST || p == WP_LAST || p == WP_POINTS);
		buf[0][77] = NAN;		/* a gap */
		CHECK(isnan(val((enum wp_param)p)));
		wp_default(&d, (enum wp_param)p);
		wp_compute(&d, NULL, NULL, &v);
		CHECK(!v.valid);
		wv[0].valid = false;
		CHECK(isnan(val((enum wp_param)p)));
		wv[0].valid = true;
	}
	/* a spectrum's axis is in Hz */
	for (i = 0; i < N; i++)
		buf[0][i] = (float)i;
	wv[0].freq = true;
	wp_default(&d, WP_LAST);
	CHECK(strcmp(get(&d).unit, "Hz") == 0);
	wp_default(&d, WP_AREA);
	CHECK(strcmp(get(&d).unit, "VHz") == 0);
	wv[0].freq = false;
	CHECK(strcmp(get(&d).unit, "Vs") == 0);

	CHECK(wp_at(&wv[0], 10.25e-9) == 10.25 && isnan(wp_at(&wv[0], -1e-9)) && isnan(wp_at(&wv[0], N * 1e-9)));
	for (i = 1; i <= 4; i++) {
		v = (struct wp_value){ .valid = i != 3, .v = i };
		wp_stat_add(&t, &v);
	}
	CHECK(t.n == 3 && t.lo == 1 && t.hi == 4 && fabs(t.mean - 7 / 3.) < 1e-12);
	CHECK(fabs(wp_stat_sigma(&t) - sqrt(14 / 9.)) < 1e-12);
}

/*
 * The amplitudes from a histogram of all samples: the same as from the points when those are all; and from a record of 50
 * samples a point what the points do not have, while the times stay theirs.
 */
static void test_hist(void)
{
	static const enum wp_param same[] = { WP_MEAN, WP_RMS, WP_SDEV, WP_AMPL, WP_TOP, WP_BASE, WP_MEDIAN, WP_PKPK, WP_MIN, WP_MAX,
	    WP_AREA, WP_OVER_PLUS, WP_OVER_MINUS, WP_POINTS, WP_PERIOD, WP_RISE, WP_WIDTH };
	const double dt = 5e-9, per = 1e-6, wid = 0.3e-6, edge = 50e-9, q = 1 / 64.0;
	static uint32_t n[WP_CODES];
	double v[2][sizeof(same) / sizeof(same[0])], sum = 0, sq = 0, y;
	unsigned k, turn, i;
	int code;

	memset(n, 0, sizeof(n));
	start(0, dt, 500);
	start(1, dt, 500);
	for (i = 0; i < N; i++) {
		code = (int)lround((trap((i - 500.0) * dt, per, wid, edge, -0.5, 1.0) + noise(0.05)) / q);
		buf[0][i] = (float)(code * q);
		n[code + 128]++;
	}
	for (turn = 0; turn < 2; turn++) {
		if (turn == 1)
			sr[0].hist = (struct wp_hist){ n, -128 * q, q, 0, N };
		for (k = 0; k < sizeof(same) / sizeof(same[0]); k++)
			v[turn][k] = val(same[k]);
		CHECK(sr[0].all == (turn == 1) && sr[0].n == N);
	}
	for (k = 0; k < sizeof(same) / sizeof(same[0]); k++)
		CHECK(fabs(v[0][k] - v[1][k]) <= 1e-6 * fabs(v[0][k]) + 1e-15);
	/* one point off is the trigger between two of them; two are another part */
	sr[0].hist.i0 = 1;
	sr[0].hist.i1 = N - 1;
	IS(WP_MEAN, v[0][0], 1e-6);
	CHECK(sr[0].all);
	sr[0].hist.i1 = N - 2;
	IS(WP_MEAN, v[0][0], 1e-6);
	CHECK(!sr[0].all);

	/* 50 samples a point: spikes of 2 V, a sample long, between the points of a level at 0.25 V */
	memset(n, 0, sizeof(n));
	for (i = 0; i < 50 * N; i++) {
		y = i % 1000 == 777 ? 2 - q : 0.25;
		sum += y;
		sq += y * y;
		n[(int)lround(y / q) + 128]++;
		if (i % 50 == 0)
			buf[0][i / 50] = (float)y;
	}
	IS(WP_PKPK, 0, 0);
	IS(WP_POINTS, N, 0);
	sr[0].hist = (struct wp_hist){ n, -128 * q, q, 0, N };
	IS(WP_PKPK, 1.75 - q, 1e-9);
	IS(WP_MAX, 2 - q, 1e-9);
	IS(WP_BASE, 0.25, 1e-9);
	IS(WP_TOP, 2 - q, 1e-9);
	IS(WP_MEAN, sum / (50 * N), 1e-9);
	IS(WP_RMS, sqrt(sq / (50 * N)), 1e-9);
	IS(WP_SDEV, sqrt(sq / (50 * N) - sum * sum / (50.0 * N) / (50.0 * N)), 1e-9);
	IS(WP_AREA, sum / (50 * N) * N * dt, 1e-15);
	IS(WP_POINTS, 50 * N, 0);
	CHECK(isnan(val(WP_FREQ)));
	/* the ends of the ADC as the samples have them */
	sr[0].clip_hi = 1.9;
	CHECK(flags(WP_MEAN) & WP_F_OVER);
	sr[0].hist.n = NULL;
	CHECK(!(flags(WP_MEAN) & WP_F_OVER));
}

/* the crossings of the middle in codes, by the adapter's rule: places in samples * 128 */
static unsigned cross(const int8_t *s, unsigned n, const uint32_t *hist, uint32_t *at, unsigned max)
{
	double base, top, lv, half, a = 0;
	unsigned i, k = 0;
	int side = 0, d;

	CHECK(wp_levels(hist, &base, &top));
	lv = (base + top) / 2;
	half = WP_HYST * (top - base) / 2;
	for (i = 0; i < n && k < max; i++) {
		if (i > 0 && (s[i] >= lv) != (s[i - 1] >= lv))
			a = i - 1 + (lv - s[i - 1]) / (s[i] - s[i - 1]);
		d = s[i] >= lv + half ? 1 : s[i] < lv - half ? -1 : 0;
		if (d == 0 || d == side)
			continue;
		if (side != 0)
			at[k++] = (uint32_t)(a * 128 + 0.5) | (d > 0 ? WP_CROSS_UP : 0);
		side = d;
	}
	return k;
}

/*
 * The times from the crossings of all samples: those of the points when these are all; with 40 samples a point what the
 * points cannot have. The rise time stays the points', and a list without its histogram is not used.
 */
static void test_cross(void)
{
	static const enum wp_param same[] = { WP_PERIOD, WP_FREQ, WP_WIDTH, WP_DUTY, WP_DELAY, WP_CYCLES, WP_CMEAN, WP_CRMS, WP_CSDEV,
	    WP_CMEDIAN, WP_RISE, WP_FALL, WP_DDLY, WP_PHASE, WP_OVER_PLUS };
	enum { MANY = 40 };
	static int8_t s[2][MANY * N];
	static uint32_t n[2][WP_CODES], at[2][201];
	const double q = 1 / 64.0, dt = 5e-9;
	double v[2][sizeof(same) / sizeof(same[0])], base, top;
	unsigned i, k, t, turn, c[2], m;

	for (m = 1; m <= MANY; m += MANY - 1) {
		/* m 1: 100 samples a period; 40: 60 samples a period, one and a half points */
		const double per = m == 1 ? 100 : 60, wid = m == 1 ? 30 : 20;

		memset(n, 0, sizeof(n));
		for (t = 0; t < 2; t++) {
			start((int)t, dt * m, 500);
			for (i = 0; i < m * N; i++) {
				s[t][i] = (int8_t)lround((trap(i - 7.3 - 10 * t, per, wid, 5, -0.5, 1.0) + noise(0.05)) / q);
				n[t][s[t][i] + 128]++;
				if (i % m == 0)
					buf[t][i / m] = (float)(s[t][i] * q);
			}
			c[t] = cross(s[t], m * N, n[t], at[t], 201);
			CHECK(m == 1 ? c[t] > 30 && c[t] < 45 : c[t] == 201);
		}
		for (turn = 0; turn < 2; turn++) {
			for (t = 0; t < 2; t++) {
				sr[t].hist = (struct wp_hist){ n[t], -128 * q, q, 0, N };
				if (turn == 1)
					sr[t].cross = (struct wp_cross){ at[t], c[t], 128.0 * m };
			}
			for (k = 0; k < sizeof(same) / sizeof(same[0]); k++)
				v[turn][k] = val(same[k]);
			CHECK(sr[0].times == (turn == 1) && sr[0].all);
		}
		if (m == 1) {
			for (k = 0; k < sizeof(same) / sizeof(same[0]); k++)
				CHECK(fabs(v[0][k] - v[1][k]) <= 1e-3 * fabs(v[0][k]) + 1e-12);
			continue;
		}
		CHECK(!(fabs(v[0][0] - per * dt) < 0.02 * per * dt));	/* aliased */
		IS(WP_PERIOD, per * dt, 1e-3 * per * dt);
		IS(WP_WIDTH, wid * dt, 0.01 * wid * dt);
		IS(WP_DUTY, 100 * wid / per, 0.4);
		IS(WP_DELAY, 7.3 * dt - 500 * MANY * dt, 0.3 * dt);
		IS(WP_DDLY, 10 * dt, 0.4 * dt);
		IS(WP_PHASE, 60, 2);
		IS(WP_CYCLES, 100, 0);
		CHECK(flags(WP_PERIOD) & WP_F_PERIODS);
		/* a tenth of a sample over 100 periods; one edge; of the points where they are the source */
		CHECK(fabs(step(WP_PERIOD) - 0.1 * dt / 100) < 1e-3 * dt / 100);
		CHECK(fabs(step(WP_FREQ) - 0.1 / 100 / dt / per / per) < 1e-5 / dt / per / per);
		CHECK(fabs(step(WP_DUTY) - 100 * 0.1 / 100 / per) < 1e-3 / per);
		CHECK(fabs(step(WP_DELAY) - 0.1 * dt) < 1e-3 * dt && fabs(step(WP_DDLY) - 0.1 * dt) < 1e-3 * dt);
		CHECK(fabs(step(WP_PHASE) - 36 / per) < 0.05 && fabs(step(WP_T_LEVEL) - 0.1 * dt * MANY) < 1e-3 * dt);
		CHECK(step(WP_CYCLES) == 0 && step(WP_MEAN) == 0 && step(WP_FIRST) == 0);
		/* the levels are those of wp_prepare() */
		CHECK(wp_levels(n[0], &base, &top) && fabs(base * q - sr[0].base) < 1e-9 && fabs(top * q - sr[0].top) < 1e-9);
		/* another part of the record: neither is used */
		sr[0].hist.i0 = 5;
		IS(WP_PERIOD, v[0][0], 0.2 * v[0][0]);
		CHECK(!sr[0].times && !sr[0].all);
		sr[0].hist.i0 = 0;
		/* one period within a point: no points in it for its mean */
		sr[0].cross.n = 3;
		at[0][0] = (100 * 128 * MANY + 640) | WP_CROSS_UP;
		at[0][1] = 100 * 128 * MANY + 1280;
		at[0][2] = (100 * 128 * MANY + 1920) | WP_CROSS_UP;
		IS(WP_PERIOD, 10 * dt, 1e-15);
		CHECK(isnan(val(WP_CMEAN)) && isnan(val(WP_CRMS)) && isnan(val(WP_CMEDIAN)));
		/* none at all */
		sr[0].cross.n = 0;
		CHECK(isnan(val(WP_PERIOD)) && isnan(val(WP_DELAY)) && isnan(val(WP_PHASE)) && val(WP_CYCLES) == 0);
	}
	memset(n, 0, sizeof(n));
	n[0][100] = 7;
	CHECK(!wp_levels(n[0], &base, &top));
	CHECK(wp_uses_cross(WP_PERIOD) && wp_uses_cross(WP_PHASE) && !wp_uses_cross(WP_RISE) && !wp_uses_cross(WP_AMPL) &&
	    !wp_uses_cross(WP_NONE));
}

/* a record to read from, every read counted; bad: the read that fails */
struct rec {
	const int8_t *s;
	uint32_t n, reads, bad;
};

static int rec_read(void *ctx, uint32_t first, unsigned step, unsigned n, int8_t *out)
{
	struct rec *r = ctx;
	unsigned i;

	CHECK(step > 0 && n > 0 && first + (uint64_t)(n - 1) * step < r->n);
	if (++r->reads == r->bad)
		return -5;
	for (i = 0; i < n; i++)
		out[i] = r->s[first + i * step];
	return 0;
}

/* by a look at each sample from the middle out: where the samples i, i + dir... to end first pass lv; -1: nowhere */
static double first_at(const int8_t *s, long i, long end, int dir, double lv)
{
	for (; i != end; i += dir) {
		const double a = s[i] - lv, b = s[i + dir] - lv;

		if (a == 0 || (a < 0) != (b < 0))
			return i + dir * (a == 0 ? 0 : a / (a - b));
	}
	return s[i] == lv ? i : -1;
}

/*
 * The edges at the crossings against a look at each sample: edges from less than a sample to 3000 long, straight and round,
 * with noise and without; the parts of the record's ends; what it reads; an error of the read; and as the parameters
 */
static void test_edges(void)
{
	enum { LEN = 400000 };
	static const double edge[] = { 0.4, 1, 3, 12, 40, 300, 3000 };
	static const enum wp_param par[] = { WP_RISE, WP_FALL, WP_R2080, WP_F8020 };
	static int8_t s[LEN];
	static uint32_t n[WP_CODES], at[201];
	static const double lo_part[] = { 0.1, 0.2 };
	struct wp_edges e;
	struct rec r = { s, LEN, 0, 0 };
	double base, top;
	unsigned i, j, k, c, round, noisy;

	for (k = 0; k < sizeof(edge) / sizeof(edge[0]); k++)
		for (round = 0; round < 2; round++)
			for (noisy = 0; noisy < 2; noisy++) {
				const double per = edge[k] < 100 ? 1517.3 : 40 * edge[k], amp = 160, nse = noisy ? 3 : 0;
				const uint32_t first = 777, end = LEN - 555;
				double sum[4] = { 0 }, tol;
				unsigned cnt[4] = { 0 }, less = 0, up_n[2] = { 0, 0 };

				memset(n, 0, sizeof(n));
				for (i = 0; i < LEN; i++) {
					double y = trap(i - 211.7, per, 0.4 * per, edge[k], 0, 1);

					if (round)
						y = (1 - cos(M_PI * y)) / 2;
					s[i] = (int8_t)lround(-80 + amp * y + noise(nse));
					if (i >= first && i < end)
						n[s[i] + 128]++;
				}
				c = cross(s + first, end - first, n, at, 201);
				CHECK(wp_levels(n, &base, &top) && c > 4);
				for (i = 0; i < c; i++)
					at[i] += first * 128;
				r.reads = r.bad = 0;
				CHECK(wp_edges_find(at, c, 128, c == 201, first, end, base, top, rec_read, &r, &e) == 0);
				CHECK(r.reads <= c * 25);
				for (i = 0; i < c; i++) {
					const bool up = at[i] & WP_CROSS_UP;
					const long lo = i > 0 ? (long)((at[i - 1] & ~WP_CROSS_UP) / 128) : (long)first;
					const long hi = i + 1 < c ? (long)((at[i + 1] & ~WP_CROSS_UP) / 128) + 1 : (long)end - 1;
					const long m = (long)((at[i] & ~WP_CROSS_UP) / 128);

					if (up_n[up]++ >= 100 || (c == 201 && i + 1 == c))
						continue;
					for (j = 0; j < 2; j++) {
						const double l = base + lo_part[j] * (top - base), h = top - lo_part[j] * (top - base);
						const double a = first_at(s, m + 1, lo, -1, up ? l : h), b = first_at(s, m, hi, 1, up ? h : l);

						if (a < 0 || b < a)
							continue;
						sum[2 * j + !up] += b - a;
						cnt[2 * j + !up]++;
						if (floor(b) - floor(a) < 2)
							less |= 1u << (2 * j + !up);
					}
				}
				for (j = 0; j < 4; j++) {
					CHECK(e.n[j] == cnt[j] && cnt[j] > 1);
					/* steps of an eighth of the way: exact up to 16 samples a side */
					tol = edge[k] < 20 ? 1e-9 : noisy ? 0.04 * edge[k] : 0.01 * edge[k];
					CHECK(fabs(e.mean[j] - sum[j] / cnt[j]) <= tol);
					/* and what the edge is; noise makes it shorter, the first sample past a level ends it */
					if (!round && !noisy && edge[k] >= 3)
						CHECK(fabs(e.mean[j] - (j < 2 ? 0.8 : 0.6) * edge[k]) < 0.02 * edge[k] + 0.3);
				}
				CHECK(e.less == less && (edge[k] > 1 || less != 0));
				/* each read can fail */
				for (i = 1; i <= r.reads && i < 40; i++) {
					struct rec f = { s, LEN, 0, i };
					struct wp_edges x;

					CHECK(wp_edges_find(at, c, 128, false, first, end, base, top, rec_read, &f, &x) == -5);
				}
				/* the parameters: with 50 samples a point; not without the histogram; other levels: the points' */
				start(0, 50e-9, 0);
				for (i = 0; i < N; i++)
					buf[0][i] = (float)(s[i * 50] / 64.0);
				sr[0].hist = (struct wp_hist){ n, -2, 1 / 64.0, 0, N };
				sr[0].edges = e;
				sr[0].edge_points = 1 / 50.0;
				for (j = 0; j < 4; j++) {
					if (e.less & (1u << j)) {
						IS(par[j], fmax(1, e.mean[j]) * 1e-9, 1e-15);
						CHECK((flags(par[j]) & WP_F_LESS) && step(par[j]) == 0);
					} else {
						IS(par[j], e.mean[j] * 1e-9, 1e-15);
						CHECK(!(flags(par[j]) & WP_F_LESS) && fabs(step(par[j]) - 1e-10 / e.n[j]) < 1e-15);
					}
				}
				sr[0].edges.n[0] = 0;
				CHECK(isnan(val(WP_RISE)));
				sr[0].hist.n = NULL;
				CHECK(!isnan(val(WP_FALL)) == (step(WP_FALL) > 1e-9 / 100 || (flags(WP_FALL) & WP_F_LESS)));
			}
	/*
	 * levels -80 and 80, edges of -40, 0, 40: a dip to -40, which has no edge to or from 10 or 20 %; and a list that ends in
	 * a rise to 40, after which there is a dip that it does not have. The middle is met at a sample: the place is that one.
	 */
	{
		static const int8_t shape[] = { -80, -80, -40, 0, 40, 80, 80, 80, -40, -40, 80, 80, 40, 0, -40, -80, -80, 0, 40, 40, -80,
		    -80, 80, 80 };
		static const uint32_t place[] = { 3 * 128 | WP_CROSS_UP, 7 * 128 + 85, (9 * 128 + 43) | WP_CROSS_UP, 13 * 128,
		    17 * 128 | WP_CROSS_UP };
		struct rec q = { shape, sizeof(shape), 0, 0 };

		CHECK(wp_edges_find(place, 5, 128, true, 0, sizeof(shape), -80, 80, rec_read, &q, &e) == 0 && e.less == 0);
		for (j = 0; j < 4; j++)
			CHECK(e.n[j] == 1 && fabs(e.mean[j] - (j < 2 ? 3.2 : 2.4)) < 1e-12);
		CHECK(wp_edges_find(place, 4, 128, false, 0, sizeof(shape), -80, 80, rec_read, &q, &e) == 0 && e.n[0] == 1 && e.n[1] == 1);
		/* the part starts in the edge: not a whole one */
		CHECK(wp_edges_find(place, 2, 128, false, 2, 9, -80, 80, rec_read, &q, &e) == 0 && e.n[0] == 0 && e.n[2] == 0);
	}
	/* nothing to look at */
	CHECK(wp_edges_find(at, 0, 128, false, 0, LEN, 0, 100, rec_read, &r, &e) == 0 && e.n[0] == 0 && e.less == 0);
	CHECK(wp_edges_find(at, 5, 128, false, 9, 10, 0, 100, rec_read, &r, &e) == 0 && e.n[0] == 0);
	{
		struct wp_def d;

		wp_default(&d, WP_RISE);
		CHECK(wp_edge_kind(&d) == WP_RISE_1090);
		wp_default(&d, WP_F8020);
		CHECK(wp_edge_kind(&d) == WP_FALL_8020);
		wp_default(&d, WP_PERIOD);
		CHECK(wp_edge_kind(&d) < 0);
		wp_default(&d, WP_R_LEVEL);
		d.absolute = false;
		d.level[0] = 10;
		d.level[1] = 90;
		CHECK(wp_edge_kind(&d) == WP_RISE_1090);
		d.level[1] = 85;
		CHECK(wp_edge_kind(&d) < 0);
		d.level[1] = 90;
		d.absolute = true;
		CHECK(wp_edge_kind(&d) < 0);
	}
}

void test_meas(int *checks, int *failures)
{
	nchecks = checks;
	nfail = failures;
	test_pulses();
	test_hist();
	test_cross();
	test_edges();
	test_sine();
	test_clock_data();
	test_odd();
}
