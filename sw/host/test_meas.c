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

void test_meas(int *checks, int *failures)
{
	nchecks = checks;
	nfail = failures;
	test_pulses();
	test_sine();
	test_clock_data();
	test_odd();
}
