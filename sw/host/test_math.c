/*
 * Host tests for the waveform math (sw/math, docs/22): the FFT against a plain DFT, the LC series' scaling rules
 * for spectra (a sine of 1 V peak reads 1 V, 0.316 V peak is 0 dBm, the windows' gains), the ERES filters
 * against their table, the accumulating functions, chaining and loops.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fft.h"
#include "wmath.h"

static int *nchecks, *nfail;

#define CHECK(cond) do { \
	(*nchecks)++; \
	if (!(cond)) { \
		(*nfail)++; \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

#define NEAR(a, b, tol)	(fabs((double)(a) - (double)(b)) <= (tol))

static float chbuf[WM_CHANNELS][WM_POINTS_MAX];

/* channel k: n points dt apart, the trigger at point tp, in volts */
static void wave(struct wm_wave *w, int k, unsigned n, double dt, double tp)
{
	memset(w, 0, sizeof(*w));
	w->y = chbuf[k];
	w->n = n;
	w->dx = dt;
	w->x0 = -tp * dt;
	w->valid = true;
	w->sweeps = 1;
	w->div_hint = 0.5f;
	strcpy(w->unit, "V");
}

static void test_fft_dft(void)
{
	static const unsigned sizes[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 16, 25, 60, 97, 100, 128, 1000, 1024, 1072,
		2000, 2500 };
	static struct fft_cpx in[2500], out[2500];
	unsigned s, n, j, k;

	for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
		struct fft_plan *p;
		double err = 0, rms = 0;

		n = sizes[s];
		srand(n);
		for (j = 0; j < n; j++) {
			in[j].re = (float)(rand() / (double)RAND_MAX - 0.5);
			in[j].im = (float)(rand() / (double)RAND_MAX - 0.5);
		}
		p = fft_plan_new(n);
		CHECK(p != NULL && fft_plan_size(p) == n);
		if (p == NULL)
			continue;
		fft_forward(p, in, out);
		for (k = 0; k < n; k++) {
			double re = 0, im = 0;

			for (j = 0; j < n; j++) {
				const double a = -2 * M_PI * (double)((unsigned long)j * k % n) / n;

				re += in[j].re * cos(a) - in[j].im * sin(a);
				im += in[j].re * sin(a) + in[j].im * cos(a);
			}
			err = fmax(err, hypot(out[k].re - re, out[k].im - im));
			rms += re * re + im * im;
		}
		rms = sqrt(rms / n);
		CHECK(err <= 2e-5 * rms * (1 + log2(n)));
		if (err > 2e-5 * rms * (1 + log2(n)))
			fprintf(stderr, "  fft %u: error %g against rms %g\n", n, err, rms);
		fft_plan_free(p);
	}
	CHECK(fft_smooth_size(1000) == 1000 && fft_smooth_size(997) == 972 && fft_smooth_size(1072) == 1024);
	CHECK(fft_smooth_size(1) == 1 && fft_smooth_size(7) == 6);
}

/* FFT(1) of channel 1, the screen = the whole 1000 points */
static const struct wm_wave *fft_of(struct wm_engine *e, struct wm_wave *ch, enum wm_fft_out out, enum wm_window w,
    bool dc)
{
	struct wm_def d = e->def[0];

	d.type = WM_FFT;
	d.src[0] = 0;
	d.fft_out = out;
	d.window = w;
	d.dc_suppress = dc;
	wm_set(e, 0, &d);
	e->show[0] = true;
	e->x_left = ch[0].x0;
	e->x_span = ch[0].n * ch[0].dx;
	wm_eval(e, ch);
	return &e->out[0];
}

static void test_fft_scaling(void)
{
	struct wm_engine e;
	struct wm_wave ch[WM_CHANNELS];
	const struct wm_wave *o;
	const double dt = 10e-9;
	double cg, enbw;
	unsigned j;

	CHECK(wm_init(&e) == 0);
	for (j = 0; j < WM_CHANNELS; j++)
		wave(&ch[j], (int)j, 1000, dt, 500);
	/* 1 V peak at 5 MHz: bin 50 of 1000 points at 100 MS/s */
	for (j = 0; j < 1000; j++)
		chbuf[0][j] = (float)cos(2 * M_PI * 5e6 * j * dt);
	o = fft_of(&e, ch, WM_FFT_MAG, WM_W_RECT, false);
	CHECK(o->valid && o->freq && o->n == 500 && NEAR(o->dx, 100e3, 1e-3) && o->x0 == 0);
	CHECK(NEAR(o->y[50], 1.0, 1e-4) && o->y[49] < 1e-4 && o->y[51] < 1e-4 && strcmp(o->unit, "V") == 0);
	o = fft_of(&e, ch, WM_FFT_PS, WM_W_RECT, false);
	CHECK(NEAR(o->y[50], 10.0, 1e-3) && strcmp(o->unit, "dBm") == 0 && o->div_hint == 10);
	o = fft_of(&e, ch, WM_FFT_MAG, WM_W_HANN, false);		/* the coherent gain is taken out */
	CHECK(NEAR(o->y[50], 1.0, 1e-4) && NEAR(o->y[49], 0.5, 1e-4));
	o = fft_of(&e, ch, WM_FFT_PHASE, WM_W_RECT, false);		/* a cosine at the left edge: 0 degrees */
	CHECK(NEAR(o->y[50], 0, 0.01) && o->y[10] == 0 && strcmp(o->unit, "deg") == 0);
	for (j = 0; j < 1000; j++)
		chbuf[0][j] = (float)(0.316228 * sin(2 * M_PI * 5e6 * j * dt));
	o = fft_of(&e, ch, WM_FFT_PS, WM_W_HANN, false);		/* 0.316 V peak is 0 dBm */
	CHECK(NEAR(o->y[50], 0.0, 1e-3));
	o = fft_of(&e, ch, WM_FFT_PHASE, WM_W_RECT, false);		/* a sine lags a cosine by 90 degrees */
	CHECK(NEAR(o->y[50], -90, 0.01));
	wm_window_gains(WM_W_HANN, 1000, &cg, &enbw);
	o = fft_of(&e, ch, WM_FFT_PSD, WM_W_HANN, false);
	CHECK(NEAR(o->y[50], -10 * log10(enbw * 100e3), 1e-3) && strcmp(o->unit, "dBm/Hz") == 0);
	/* between two bins: the rectangular window loses 3.92 dB, the flat top almost nothing */
	for (j = 0; j < 1000; j++)
		chbuf[0][j] = (float)cos(2 * M_PI * 5.05e6 * j * dt);
	o = fft_of(&e, ch, WM_FFT_PS, WM_W_RECT, false);
	CHECK(NEAR(fmax(o->y[50], o->y[51]), 10 - 3.92, 0.06));		/* with the image's leakage */
	o = fft_of(&e, ch, WM_FFT_PS, WM_W_FLATTOP, false);
	CHECK(NEAR(fmax(o->y[50], o->y[51]), 10, 0.05));
	/* DC is doubled as on the LC series; suppressed, it is gone */
	for (j = 0; j < 1000; j++)
		chbuf[0][j] = 0.5f;
	o = fft_of(&e, ch, WM_FFT_MAG, WM_W_RECT, false);
	CHECK(NEAR(o->y[0], 1.0, 1e-5) && o->y[1] < 1e-5);
	o = fft_of(&e, ch, WM_FFT_MAG, WM_W_RECT, true);
	CHECK(o->y[0] < 1e-6);
	/* the screen window picks the points: the right half, 500 points, gives 200 kHz bins */
	e.x_left = 0;
	e.x_span = 500 * dt;
	wm_eval(&e, ch);
	CHECK(e.out[0].valid && e.out[0].n == 250 && NEAR(e.out[0].dx, 200e3, 1e-3));
	/* the screen's 900 points at any fraction of a point: always 900 (not 899, which would be an FFT of 864) */
	e.x_left = ch[0].x0 + 30.4 * dt;
	e.x_span = 900 * dt;
	wm_eval(&e, ch);
	CHECK(e.out[0].valid && e.out[0].n == 450);
	e.x_left = ch[0].x0 + 30.6 * dt;
	wm_eval(&e, ch);
	CHECK(e.out[0].valid && e.out[0].n == 450);
	e.x_left = 10e-6;				/* off the record */
	wm_eval(&e, ch);
	CHECK(!e.out[0].valid && strcmp(e.out[0].err, "too few points") == 0);
	/* the windows against the manual's table: coherent gain (dB) and noise bandwidth (bins); its Blackman-Harris
	   gain, -7.53 dB, fits a0 = 0.42 rather than the 0.423 it lists */
	{
		static const double tab[WM_WINDOWS][2] = {
			{ 0.0, 1.0 }, { -6.02, 1.5 }, { -5.35, 1.37 }, { -11.05, 2.96 }, { -7.53, 1.71 },
		};
		int w;

		for (w = 0; w < WM_WINDOWS; w++) {
			wm_window_gains((enum wm_window)w, 1000, &cg, &enbw);
			CHECK(NEAR(20 * log10(cg), tab[w][0], 0.06) && NEAR(enbw, tab[w][1], 0.015));
		}
	}
	wm_free(&e);
}

static void test_eres(void)
{
	float h[117];
	double f3, s, s2, g;
	unsigned taps, j;
	int k;

	for (k = 1; k <= WM_ERES_STEPS; k++) {
		static const unsigned want[WM_ERES_STEPS] = { 2, 5, 10, 24, 51, 117 };

		taps = wm_eres_kernel(k, h, &f3);
		CHECK(taps == want[k - 1]);
		for (s = 0, s2 = 0, g = 0, j = 0; j < taps; j++) {
			s += h[j];
			s2 += (double)h[j] * h[j];
			g += h[j] * cos(2 * M_PI * f3 * 0.5 * (j - (taps - 1) / 2.0));
		}
		CHECK(NEAR(s, 1.0, 1e-5));				/* unity at DC */
		CHECK(NEAR(g, M_SQRT1_2, 1e-3));			/* -3 dB where the table says */
		CHECK(NEAR(-0.5 * log2(s2), 0.5 * k, 0.2));		/* white noise down by the bits */
		if (!NEAR(-0.5 * log2(s2), 0.5 * k, 0.2))
			fprintf(stderr, "  eres %d: %.3f bits\n", k, -0.5 * log2(s2));
	}
	/* ERES of a step: shorter by the taps, centred, unity gain far from the edge */
	{
		struct wm_engine e;
		struct wm_wave ch[WM_CHANNELS];
		struct wm_def d;

		CHECK(wm_init(&e) == 0);
		for (j = 0; j < WM_CHANNELS; j++)
			wave(&ch[j], (int)j, 1000, 1e-9, 0);
		for (j = 0; j < 1000; j++)
			chbuf[1][j] = j < 500 ? 0.0f : 1.0f;
		d = e.def[0];
		d.type = WM_ERES;
		d.src[0] = 1;
		d.eres = 3;					/* 1.5 bits, 10 taps */
		wm_set(&e, 0, &d);
		e.show[0] = true;
		wm_eval(&e, ch);
		CHECK(e.out[0].valid && e.out[0].n == 991 && NEAR(e.out[0].x0, 4.5e-9, 1e-15));
		CHECK(NEAR(e.out[0].y[0], 0, 1e-6) && NEAR(e.out[0].y[990], 1, 1e-6));
		/* the step's middle stays at t = 499.5 ns */
		CHECK(NEAR(e.out[0].y[495], 0.5, 1e-6));
		wm_free(&e);
	}
}

static void frame_set(struct wm_wave *ch, float a, float b)
{
	chbuf[0][0] = a;
	chbuf[0][1] = b;
	ch[0].n = 2;
}

static void test_accumulate(void)
{
	struct wm_engine e;
	struct wm_wave ch[WM_CHANNELS];
	struct wm_def d;
	int k;

	CHECK(wm_init(&e) == 0);
	for (k = 0; k < WM_CHANNELS; k++)
		wave(&ch[k], k, 2, 1e-9, 0);
	/* A summed average of 2 sweeps: stops at its count */
	d = e.def[0];
	d.type = WM_AVERAGE;
	d.avg = WM_AVG_SUMMED;
	d.sweeps = 2;
	wm_set(&e, 0, &d);
	/* B continuous 1:1 */
	d.avg = WM_AVG_CONTINUOUS;
	d.weight = 1;
	wm_set(&e, 1, &d);
	/* C extrema, envelope */
	d.type = WM_EXTREMA;
	d.sweeps = 100;
	wm_set(&e, 2, &d);
	e.show[0] = e.show[1] = e.show[2] = true;
	frame_set(ch, 1, 0);
	wm_eval(&e, ch);
	frame_set(ch, 3, 2);
	wm_eval(&e, ch);
	CHECK(e.out[0].y[0] == 2 && e.out[0].y[1] == 1 && e.out[0].sweeps == 2);
	CHECK(e.out[1].y[0] == 2 && e.out[1].y[1] == 1);
	frame_set(ch, 5, -4);
	wm_eval(&e, ch);
	CHECK(e.out[0].y[0] == 2 && e.out[0].sweeps == 2);		/* done at 2 */
	CHECK(e.out[1].y[0] == 3.5f && e.out[1].y[1] == -1.5f);
	CHECK(e.out[2].envelope && e.out[2].y[0] == 5 && e.out[2].y2[0] == 1 && e.out[2].y[1] == 2 &&
	    e.out[2].y2[1] == -4 && e.out[2].sweeps == 3);
	/* the view changes without a restart; CLEAR SWEEPS restarts */
	e.def[2].ext_view = WM_EXT_FLOOR;
	frame_set(ch, 0, 0);
	wm_eval(&e, ch);
	CHECK(!e.out[2].envelope && e.out[2].y[0] == 0 && e.out[2].y[1] == -4 && e.out[2].sweeps == 4);
	wm_clear(&e);
	frame_set(ch, 7, 7);
	wm_eval(&e, ch);
	CHECK(e.out[0].y[0] == 7 && e.out[0].sweeps == 1 && e.out[2].y[1] == 7 && e.out[1].y[0] == 7);
	/* a frame of another length starts again by itself */
	ch[0].n = 1;
	chbuf[0][0] = 1;
	wm_eval(&e, ch);
	CHECK(e.out[0].n == 1 && e.out[0].y[0] == 1 && e.out[0].sweeps == 1);
	/* a hidden trace does not accumulate */
	e.show[1] = false;
	wm_eval(&e, ch);
	wm_eval(&e, ch);
	e.show[1] = true;
	CHECK(e.out[0].sweeps == 2);
	wm_free(&e);
}

/* Frames that are only shown: summed, continuous, extrema and FFT average go on, or start, as if there had been none */
static void test_skip(void)
{
	static const int plan[] = { 1, 0, 0, 1, 0, 1, 1, 0 };		/* 1: skipped */
	struct wm_engine e[2];
	struct wm_wave ch[WM_CHANNELS];
	struct wm_def d;
	unsigned turn, i, j;
	int k, m;

	for (m = 0; m < 2; m++) {
		CHECK(wm_init(&e[m]) == 0);
		d = e[m].def[0];
		d.type = WM_AVERAGE;
		d.avg = WM_AVG_SUMMED;
		d.sweeps = 3;
		wm_set(&e[m], 0, &d);
		d.avg = WM_AVG_CONTINUOUS;
		d.weight = 2;
		wm_set(&e[m], 1, &d);
		d.type = WM_EXTREMA;
		d.ext_view = WM_EXT_ENVELOPE;
		d.sweeps = 100;
		wm_set(&e[m], 2, &d);
		d = e[m].def[3];
		d.type = WM_ZOOM;
		d.src[0] = 0;
		wm_set(&e[m], 3, &d);
		for (k = 0; k < WM_TRACES; k++)
			e[m].show[k] = true;
	}
	/* twice, the second time after CLEAR SWEEPS; e[1] sees only the frames that e[0] is to take in */
	for (turn = 0; turn < 2; turn++) {
		unsigned taken = 0;

		for (i = 0; i < sizeof(plan) / sizeof(plan[0]); i++) {
			const float a = plan[i] ? 1000 + i : (float)(i * i), b = plan[i] ? -1000 : -(float)i;

			for (k = 0; k < WM_CHANNELS; k++)
				wave(&ch[k], k, 2, 1e-9, 0);
			frame_set(ch, a, b);
			e[0].skip = plan[i];
			wm_eval(&e[0], ch);
			CHECK(e[0].out[3].y[0] == chbuf[0][0] && e[0].out[3].y[1] == chbuf[0][1]);	/* a zoom shows each */
			if (!plan[i]) {
				wm_eval(&e[1], ch);
				taken++;
			}
			for (k = 0; k < 3; k++) {
				CHECK(e[0].out[k].valid && e[0].out[k].sweeps == (taken == 0 ? 1 : k == 0 && taken > 3 ? 3 : taken));
				for (j = 0; j < 2; j++)
					CHECK(e[0].out[k].y[j] == (taken == 0 ? chbuf[0][j] : e[1].out[k].y[j]));
			}
			CHECK(e[0].out[2].y2[1] == (taken == 0 ? chbuf[0][1] : e[1].out[2].y2[1]));
		}
		CHECK(taken == 4);
		wm_clear(&e[0]);
		wm_clear(&e[1]);
	}
	/* a skipped frame of another length: shown, and the next one starts */
	for (k = 0; k < WM_CHANNELS; k++)
		wave(&ch[k], k, 2, 1e-9, 0);
	frame_set(ch, 1, 1);
	e[0].skip = false;
	wm_eval(&e[0], ch);
	e[0].skip = true;
	ch[0].n = 1;
	chbuf[0][0] = 50;
	wm_eval(&e[0], ch);
	CHECK(e[0].out[0].n == 1 && e[0].out[0].y[0] == 50);
	e[0].skip = false;
	chbuf[0][0] = 4;
	wm_eval(&e[0], ch);
	CHECK(e[0].out[0].y[0] == 4 && e[0].out[0].sweeps == 1 && e[0].out[1].y[0] == 4 && e[0].out[2].y[0] == 4);
	wm_free(&e[0]);
	wm_free(&e[1]);
}

static void test_arith_functions(void)
{
	struct wm_engine e;
	struct wm_wave ch[WM_CHANNELS];
	struct wm_def d;
	char name[32];
	unsigned j;

	CHECK(wm_init(&e) == 0);
	for (j = 0; j < WM_CHANNELS; j++)
		wave(&ch[j], (int)j, 10, 1e-6, 0);
	for (j = 0; j < 10; j++) {
		chbuf[0][j] = (float)j;
		chbuf[1][j] = 2.0f;
	}
	/* A = 1 - 2, with 2 starting two points later */
	ch[1].x0 = 2e-6;
	d = e.def[0];
	d.type = WM_ARITH;
	d.arith = WM_SUB;
	d.src[0] = 0;
	d.src[1] = 1;
	wm_set(&e, 0, &d);
	e.show[0] = true;
	wm_eval(&e, ch);
	CHECK(e.out[0].valid && e.out[0].n == 8 && NEAR(e.out[0].x0, 2e-6, 1e-12) && e.out[0].y[0] == 0 &&
	    e.out[0].y[7] == 7);
	CHECK(strcmp(wm_name(&d, name, sizeof(name)), "1-2") == 0 && strcmp(e.out[0].unit, "V") == 0);
	d.arith = WM_MUL;
	wm_set(&e, 0, &d);
	wm_eval(&e, ch);
	CHECK(strcmp(e.out[0].unit, "V^2") == 0 && e.out[0].y[1] == 6 && NEAR(e.out[0].div_hint, 0.25, 1e-6));
	d.arith = WM_DIV;
	wm_set(&e, 0, &d);
	wm_eval(&e, ch);
	CHECK(e.out[0].unit[0] == '\0' && e.out[0].y[2] == 2);
	ch[1].x0 = 0;
	ch[1].dx = 2e-6;				/* another time base */
	wm_eval(&e, ch);
	CHECK(!e.out[0].valid && strcmp(e.out[0].err, "different time bases") == 0);
	ch[1].dx = 1e-6;
	/* functions of channel 1 (a ramp of 1 V a microsecond) */
	d.type = WM_FUNCTION;
	d.src[0] = 0;
	d.func = WM_F_DERIV;
	wm_set(&e, 0, &d);
	wm_eval(&e, ch);
	CHECK(e.out[0].n == 9 && NEAR(e.out[0].y[4], 1e6, 1) && NEAR(e.out[0].x0, 0.5e-6, 1e-12) &&
	    strcmp(e.out[0].unit, "V/s") == 0);
	d.func = WM_F_INTEG;
	wm_set(&e, 0, &d);
	wm_eval(&e, ch);
	CHECK(e.out[0].n == 10 && e.out[0].y[0] == 0 && NEAR(e.out[0].y[2], 2e-6, 1e-12) &&
	    strcmp(e.out[0].unit, "Vs") == 0);
	chbuf[0][3] = -4;
	d.func = WM_F_SQRT;
	wm_set(&e, 0, &d);
	wm_eval(&e, ch);
	CHECK(e.out[0].y[3] == 2 && strcmp(e.out[0].unit, "V^.5") == 0);
	d.func = WM_F_LN;
	wm_set(&e, 0, &d);
	wm_eval(&e, ch);
	CHECK(isnan(e.out[0].y[3]) && isnan(e.out[0].y[0]) && NEAR(e.out[0].y[1], 0, 1e-7) &&
	    e.out[0].unit[0] == '\0');
	CHECK(strcmp(wm_name(&d, name, sizeof(name)), "LN(1)") == 0);
	d.type = WM_RESCALE;
	d.a = -2;
	d.b = 1;
	wm_set(&e, 0, &d);
	wm_eval(&e, ch);
	CHECK(e.out[0].y[3] == 9 && e.out[0].y[1] == -1 && NEAR(e.out[0].div_hint, 1.0, 1e-6));
	wm_free(&e);
}

static void test_chain(void)
{
	struct wm_engine e;
	struct wm_wave ch[WM_CHANNELS];
	struct wm_def d;
	char name[32];
	unsigned j;

	CHECK(wm_init(&e) == 0);
	for (j = 0; j < WM_CHANNELS; j++)
		wave(&ch[j], (int)j, 1000, 10e-9, 0);
	for (j = 0; j < 1000; j++) {
		chbuf[0][j] = (float)cos(2 * M_PI * 5e6 * j * 10e-9);
		chbuf[1][j] = 0;
	}
	e.x_left = 0;
	e.x_span = 10e-6;
	/* A = 1 - 2 (hidden), B = FFT(A), C = FFTAVG(B) */
	d = e.def[0];
	d.type = WM_ARITH;
	d.arith = WM_SUB;
	d.src[0] = 0;
	d.src[1] = 1;
	wm_set(&e, 0, &d);
	d.type = WM_FFT;
	d.src[0] = WM_SRC_TRACE(0);
	d.fft_out = WM_FFT_PS;
	d.window = WM_W_RECT;
	wm_set(&e, 1, &d);
	d.type = WM_FFTAVG;
	d.src[0] = WM_SRC_TRACE(1);
	d.sweeps = 10;
	wm_set(&e, 2, &d);
	e.show[1] = e.show[2] = true;
	wm_eval(&e, ch);
	CHECK(e.out[0].valid && e.out[1].valid && NEAR(e.out[1].y[50], 10, 1e-3));
	/* the power average of 1 V and 0 V peak: half the power, 3 dB down */
	for (j = 0; j < 1000; j++)
		chbuf[0][j] = 0;
	e.skip = true;				/* only shown: no part of it */
	wm_eval(&e, ch);
	CHECK(e.out[2].sweeps == 1 && NEAR(e.out[2].y[50], 10, 1e-3) && e.out[1].y[50] < 0);
	e.skip = false;
	wm_eval(&e, ch);
	CHECK(e.out[2].valid && e.out[2].sweeps == 2 && NEAR(e.out[2].y[50], 10 - 10 * log10(2), 1e-3) &&
	    strcmp(e.out[2].unit, "dBm") == 0);
	CHECK(strcmp(wm_name(&e.def[2], name, sizeof(name)), "FFTAVG(B)") == 0);
	/* FFT of a spectrum and FFTAVG of a time trace are refused */
	d = e.def[3];
	d.type = WM_FFT;
	d.src[0] = WM_SRC_TRACE(1);
	wm_set(&e, 3, &d);
	e.show[3] = true;
	wm_eval(&e, ch);
	CHECK(!e.out[3].valid && strcmp(e.out[3].err, "FFT of a spectrum") == 0);
	d.type = WM_FFTAVG;
	d.src[0] = 0;
	wm_set(&e, 3, &d);
	wm_eval(&e, ch);
	CHECK(!e.out[3].valid && strcmp(e.out[3].err, "needs an FFT trace") == 0);
	/* a loop: A = B + 1, B = FFT(A) */
	d = e.def[0];
	d.src[0] = WM_SRC_TRACE(1);
	d.src[1] = 0;
	wm_set(&e, 0, &d);
	e.show[3] = false;
	wm_eval(&e, ch);
	CHECK(!e.out[0].valid && !e.out[1].valid && strcmp(e.out[1].err, "circular") == 0 &&
	    strcmp(e.out[0].err, "circular") == 0 && !e.out[2].valid);
	CHECK(wm_channels_needed(&e) == 0x1);		/* A takes channel 1, B and C only A, the loop ends */
	e.show[1] = e.show[2] = false;
	e.show[3] = true;
	e.def[3].type = WM_ARITH;
	e.def[3].src[0] = 3;
	e.def[3].src[1] = 2;
	CHECK(wm_channels_needed(&e) == 0xc);
	e.def[3].type = WM_FFT;				/* src[1] only counts for arithmetic */
	CHECK(wm_channels_needed(&e) == 0x8);
	e.show[3] = false;
	/* zoom: the source as it is */
	d = e.def[3];
	d.type = WM_ZOOM;
	d.src[0] = 2;
	wm_set(&e, 3, &d);
	e.show[0] = e.show[1] = e.show[2] = false;
	e.show[3] = true;
	wm_eval(&e, ch);
	CHECK(e.out[3].valid && e.out[3].n == 1000 && strcmp(wm_name(&d, name, sizeof(name)), "ZOOM(3)") == 0);
	/* 1-2-5 steps */
	CHECK(wm_step125(1, 1) == 2 && wm_step125(2, 1) == 5 && NEAR(wm_step125(5, 1), 10, 1e-9) &&
	    NEAR(wm_step125(1, -1), 0.5, 1e-12) && wm_step125(3, 1) == 5 && wm_step125(3, -1) == 2);
	wm_free(&e);
}

/* sin(x)/x between the samples: a constant, the samples themselves, sines up to 0.3 of the sample rate, the ends */
static void test_interp(void)
{
	static int8_t in[96];
	static float out[95 * 50 + 1];
	const double f[] = { 0.05, 0.2, 0.3 };
	double e, worst;
	unsigned i, k;

	memset(in, 77, sizeof(in));
	wm_interp(in, 96, 0, 95, 50, out);
	for (worst = 0, i = 0; i <= 95 * 50; i++)
		worst = fmax(worst, fabs(out[i] - 77.0));
	CHECK(worst < 1e-4);
	for (k = 0; k < 3; k++) {
		for (i = 0; i < 96; i++)
			in[i] = (int8_t)lround(100 * sin(2 * M_PI * f[k] * i + 0.3));
		wm_interp(in, 96, 20, 75, 50, out);
		for (worst = 0, i = 0; i <= 55 * 50; i++) {
			e = fabs(out[i] - 100 * sin(2 * M_PI * f[k] * (20 + i / 50.0) + 0.3));
			worst = fmax(worst, e);
			CHECK(i % 50 != 0 || out[i] == in[20 + i / 50]);
		}
		CHECK(worst < 1.5);				/* the rounding to whole codes is up to 0.5 each */
	}
	/* the whole record: it stays inside, and nothing is written past the end */
	out[95 * 2 + 1] = 1234;
	wm_interp(in, 96, 0, 95, 2, out);
	CHECK(out[0] == in[0] && out[95 * 2] == in[95] && out[95 * 2 + 1] == 1234);
	out[0] = 1234;
	wm_interp(in, 96, 0, 96, 2, out);
	wm_interp(in, 96, 0, 95, WM_INTERP_MAX + 1, out);
	CHECK(out[0] == 1234);
}

void test_math(int *checks, int *failures)
{
	nchecks = checks;
	nfail = failures;
	test_fft_dft();
	test_fft_scaling();
	test_eres();
	test_accumulate();
	test_skip();
	test_arith_functions();
	test_chain();
	test_interp();
}
