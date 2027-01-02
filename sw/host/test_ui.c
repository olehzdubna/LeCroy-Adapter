/*
 * Host tests: the screen's core (sw/ui/ui.c, autoset.c) with the simulated adapter (wave_sim.c).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model.h"
#include "ui.h"
#include "wave_sim.h"
#include "wmeas.h"
#include "test.h"

struct smart_sent { int type, n; double lt, gt; };
static void smart_host(void *ctx, int type, double lt, double gt)
{
	struct smart_sent *q = ctx;

	*q = (struct smart_sent){ type, q->n + 1, lt, gt };
}

/* the screen's SMART settings, and the simulator's pulses against the limits */
void test_ui_smart(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t buf[sizeof(struct wave_hdr) + 4 * 1024];
	struct smart_sent sent = { 0, 0, 0, 0 };
	struct ui_host host = { &sent, NULL, NULL, NULL, NULL, smart_host, NULL, NULL };
	const struct wave_req req = { .points = 512, .ch_mask = 1, .trig_pct = 50, .timeout_ms = 1 };
	const struct wave_hdr *h = (const struct wave_hdr *)buf;
	struct ui_limits *q;
	double v, last;
	int i;

	ui_init(&u, &host);
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	CHECK(u.s.trig_type == UI_TRIG_EDGE && ui_limits(&u) == NULL);	/* not without smart_ok */
	u.smart_ok = true;
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	q = ui_limits(&u);
	CHECK(q == &u.s.lim[0] && sent.type == UI_TRIG_WIDTH && sent.lt == 1e-6 && sent.gt == 0);
	ui_limit_turn(&u, false, -1);
	CHECK(fabs(sent.lt - 999e-9) < 1e-15);
	ui_limit_turn(&u, false, 1);
	CHECK(fabs(sent.lt - 1e-6) < 1e-15);
	ui_limit_turn(&u, false, 1);
	CHECK(fabs(sent.lt - 1.01e-6) < 1e-15);
	ui_limit_turn(&u, false, 3);
	CHECK(fabs(sent.lt - 1.31e-6) < 1e-15);
	i = sent.n;
	ui_limit_turn(&u, true, 5);			/* off: nothing to send */
	CHECK(sent.n == i && fabs(q->gt_s - 1.5e-6) < 1e-15);
	ui_limit_press(&u, true);
	CHECK(sent.n == i + 1 && fabs(sent.gt - 1.5e-6) < 1e-15 && sent.lt > 0);
	for (i = 0, last = q->lt_s; i < 9000 && q->lt_s < 20; i++, last = v) {
		ui_limit_turn(&u, false, 1);
		v = q->lt_s;
		CHECK(v > last && v < last * 1.0101);
	}
	CHECK(q->lt_s == 20);
	for (i = 0, last = q->lt_s; i < 12000 && q->lt_s > 600.1e-12; i++, last = v) {
		ui_limit_turn(&u, false, -1);
		v = q->lt_s;
		CHECK(v < last && last - v < fmax(last * 0.0101, 10.1e-12));
	}
	CHECK(fabs(q->lt_s - 600e-12) < 1e-16);
	ui_limit_turn(&u, false, 1);
	CHECK(fabs(q->lt_s - 610e-12) < 1e-16);
	ui_trig_type_set(&u, UI_TRIG_INTERVAL);
	CHECK(sent.type == UI_TRIG_INTERVAL && sent.lt == 1e-6 && sent.gt == 0);	/* its own limits */
	ui_trig_type_set(&u, UI_TRIG_DROPOUT);
	CHECK(sent.type == UI_TRIG_DROPOUT && sent.lt == 0 && sent.gt == 1e-6);
	for (i = 0; i < 200; i++)
		ui_limit_turn(&u, true, -50);
	CHECK(fabs(sent.gt - 2e-9) < 1e-15);		/* 2 ns; a width 600 ps */
	ui_limits(&u)->gt_s = 1e-6;
	i = sent.n;
	ui_limit_press(&u, true);			/* its time is never off */
	CHECK(sent.n == i && ui_limits(&u)->gt_on);
	ui_limit_turn(&u, true, 1);
	CHECK(sent.n == i + 1 && fabs(sent.gt - 1.01e-6) < 1e-15);
	/* a runt: any width at first, the upper level stays above the lower one */
	ui_trig_type_set(&u, UI_TRIG_RUNT);
	CHECK(sent.type == UI_TRIG_RUNT && sent.lt == 0 && sent.gt == 0 && UI_SRC(u.s).upper_div == 1.5f);
	ui_limit_press(&u, true);
	CHECK(sent.gt == 1e-6 && sent.lt == 0);
	ui_limit_press(&u, true);
	ui_upper_turn(&u, 5);
	CHECK(fabsf(UI_SRC(u.s).upper_div - 1.7f) < 1e-4f);
	ui_upper_turn(&u, -500);
	CHECK(fabsf(UI_SRC(u.s).upper_div - UI_SRC(u.s).level_div - UI_RUNT_GAP) < 1e-4f);
	ui_knob(&u, "LEVEL", 10);
	CHECK(fabsf(UI_SRC(u.s).level_div - 0.9f) < 1e-4f && fabsf(UI_SRC(u.s).upper_div - 0.9f - UI_RUNT_GAP) < 1e-4f);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(UI_SRC(u.s).upper_div <= 4.801f && UI_SRC(u.s).upper_div - UI_SRC(u.s).level_div > UI_RUNT_GAP - 1e-4f);
	ui_trig_type_set(&u, UI_TRIG_SLEW);
	CHECK(sent.type == UI_TRIG_SLEW && sent.lt == 0 && sent.gt == 0 && ui_two_levels(&u));
	ui_limit_press(&u, false);
	CHECK(fabs(sent.lt - 100e-9) < 1e-15);
	for (i = 0; i < 300; i++)
		ui_limit_turn(&u, false, -50);
	CHECK(fabs(sent.lt - 600e-12) < 1e-15);
	ui_trig_type_set(&u, UI_TRIG_TYPES);
	CHECK(u.s.trig_type == UI_TRIG_SLEW);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	CHECK(sent.type == UI_TRIG_EDGE && sent.lt == 0 && sent.gt == 0);

	/* the simulator's 1 MHz sine: pulses of 460 ns at 0.1 division, 1 us periods */
	{
		static const struct { int type; double lt, gt; bool trig; } t[] = {
			{ UI_TRIG_WIDTH, 0, 300e-9, true }, { UI_TRIG_WIDTH, 0, 700e-9, false }, { UI_TRIG_WIDTH, 300e-9, 0, false },
			{ UI_TRIG_WIDTH, 700e-9, 0, true }, { UI_TRIG_WIDTH, 700e-9, 300e-9, true },
			{ UI_TRIG_WIDTH, 300e-9, 700e-9, false }, { UI_TRIG_INTERVAL, 0, 900e-9, true },
			{ UI_TRIG_INTERVAL, 900e-9, 0, false }, { UI_TRIG_INTERVAL, 1100e-9, 900e-9, true },
			{ UI_TRIG_DROPOUT, 0, 900e-9, true }, { UI_TRIG_DROPOUT, 0, 1100e-9, false },
		};

		wave_sim_init(&w);
		for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++) {
			wave_sim_trigger(&w, 0, 0, 0, 0.1f);
			wave_sim_smart(&w, t[i].type, t[i].lt, t[i].gt);
			wave_sim_frame(&w, &req, 1, buf, sizeof(buf));
			CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == t[i].trig);
		}
		/* its edges from -0.2 to 0.5 division: some 10 to 300 ns; none to a level it does not reach */
		for (i = 0; i < 8; i++) {
			const bool neg = i & 1;

			wave_sim_trigger(&w, 0, neg, 0, -0.2f);
			wave_sim_upper(&w, i >= 6 ? 7.f : 0.5f);
			wave_sim_smart(&w, UI_TRIG_SLEW, i / 2 == 1 ? 10e-9 : 0, i / 2 == 0 ? 10e-9 : i / 2 == 2 ? 300e-9 : 0);
			wave_sim_frame(&w, &req, 1, buf, sizeof(buf));
			CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == (i < 2));
		}
		/* its pulses are runts to a level they do not reach, from below and from above */
		for (i = 0; i < 6; i++) {
			const bool neg = i & 1;

			wave_sim_trigger(&w, 0, neg, 0, neg ? (i < 2 ? -7.f : -0.5f) : 0.1f);
			wave_sim_upper(&w, neg ? 0.1f : i < 2 ? 7.f : 0.5f);
			wave_sim_smart(&w, UI_TRIG_RUNT, 0, i >= 4 ? 700e-9 : 0);
			wave_sim_frame(&w, &req, 1, buf, sizeof(buf));
			CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == (i < 2));
		}
	}
}

static void ris_tb(void *ctx, double ns, uint32_t n)
{
	((double *)ctx)[0] = ns;
	((double *)ctx)[1] = n;
}

/* RIS on the screen: the periods, the time/div it has, what it excludes, progress and SINGLE */
void test_ui_ris(void)
{
	static struct ui u;
	static int8_t data[4096];
	double tb[2] = { 0, 0 };
	struct ui_host host = { tb, NULL, ris_tb, NULL, NULL, NULL, NULL, NULL };
	struct wave_req req;
	struct wave_hdr h;
	int i;

	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.comb_ok = u.seq_ok = true;
	u.roll_from_s = 0.1;
	u.s.chan_use = UI_USE_1;
	ui_ris_set(&u, true);
	CHECK(!u.s.ris);				/* not without ris_ok */
	u.ris_ok = true;
	u.s.tdiv = 0;
	/* a single shot: 200 ps/div at 8 GS/s, 500 ps with two inputs, 1 ns with four */
	ui_knob(&u, "TIME/DIV", 1);
	CHECK(u.s.tdiv == -1 && fabs(tb[0] - 0.125) < 1e-12 && fabs(ui_samples(&u) - 40) < 1e-6);
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == -2 && fabs(ui_tdiv_s(&u) - 200e-12) < 1e-20 && fabs(ui_samples(&u) - 16) < 1e-6);
	CHECK(tb[1] >= 16 + 32 && tb[1] < 60);	/* the interpolation's samples on both sides */
	u.s.chan_use = UI_USE_2;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(u.s.tdiv == -1 && fabs(tb[0] - 0.25) < 1e-12 && fabs(ui_samples(&u) - 20) < 1e-6);
	u.s.chan_use = UI_USE_AUTO;
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = i == 2;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == -2 && fabs(tb[0] - 0.125) < 1e-12);
	u.s.ch[0].on = u.s.ch[1].on = true;	/* by a trace key: with the next request */
	CHECK(ui_next_request(&u, &req) && u.s.tdiv == 0 && fabs(tb[0] - 0.5) < 1e-12);
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = true;
	u.s.chan_use = UI_USE_1;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	u.tdiv_min = 4;				/* a screen that does not interpolate */
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == 4);
	u.tdiv_min = 0;
	u.s.tdiv = 0;
	ui_ris_set(&u, true);
	CHECK(u.s.ris && ui_ris_bins(&u) == 25 && ui_inputs(&u) == 0xf && fabs(tb[0] - 0.02) < 1e-12);
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == UI_TDIV_RIS && fabs(ui_tdiv_s(&u) - 100e-12) < 1e-20 && fabs(ui_samples(&u) - 50) < 1e-6);
	CHECK(tb[1] >= 50 + 32 && tb[1] < 100);
	for (i = UI_TDIV_RIS; i < 25; i++) {
		u.s.tdiv = i;
		ui_changed(&u, UI_CHG_TIMEBASE, 0);
		if (ui_ris_bins(&u) != 0) {
			CHECK(ui_tdiv_s(&u) < 1.01e-6 && fabs(tb[0] * ui_ris_bins(&u) - 0.5) < 1e-9 && ui_samples(&u) < 10001);
			CHECK(tb[1] * tb[0] >= 10 * ui_tdiv_s(&u) * 1e9 && ui_points(&u) <= 4096);
		} else {
			CHECK(ui_tdiv_s(&u) > 499e-9 && tb[0] >= 0.124);	/* 10 k: 250 ps up to 200 ns/div */
		}
	}
	u.s.tdiv = -1;
	/* AUTO within a second, SINGLE until all is there */
	CHECK(ui_next_request(&u, &req) && req.flags == WAVE_REQ_AUTO && req.timeout_ms == 1000);
	ui_key(&u, "SNGL");
	CHECK(ui_next_request(&u, &req) && req.flags == 0);
	wave_hdr_init(&h, 0, 0);
	h.status = WAVE_ST_RIS | WAVE_ST_TIMEOUT;
	h.seg_done = 7;
	h.seg = 25;
	ui_frame(&u, &h, data);
	CHECK(u.ris_have == 7 && u.ris_need == 25 && !u.single_done && !u.have_frame);
	h.status = WAVE_ST_RIS | WAVE_ST_TRIGGERED;
	h.seg_done = 25;
	h.points = 300;
	h.ch_mask = 1;
	h.decim = 1;
	h.sample_ns = 0.02;
	ui_frame(&u, &h, data);
	CHECK(u.ris_have == 25 && u.single_done && u.have_frame && !ui_next_request(&u, &req));
	/* Sequence is single shot: the time/div stays where the inputs allow it, 1 ns with four */
	ui_seq_set(&u, true, 10);
	CHECK(!u.s.ris && u.s.seq && u.s.tdiv == -1 && ui_ris_bins(&u) == 0);
	ui_seq_set(&u, false, 10);
	ui_ris_set(&u, true);
	u.s.tdiv = UI_TDIV_RIS;
	ui_ris_set(&u, false);
	CHECK(!u.s.ris && u.s.tdiv == -2);
	u.s.chan_use = UI_USE_4;
	ui_seq_set(&u, true, 10);
	CHECK(u.s.seq && u.s.tdiv == 0);
	ui_ris_set(&u, true);
	CHECK(!u.s.ris);
}

static void seq_host(void *ctx, int count, double auto_s)
{
	((int *)ctx)[0] = count;
	((int *)ctx)[1] = (int)lround(auto_s * 1000);
}

/* one request and its frame; false when the screen asks for nothing */
static bool sim_turn(struct ui *u, struct wave_sim *w, struct wave_req *req, uint8_t *frame, size_t max)
{
	size_t n;

	if (!ui_next_request(u, req))
		return false;
	n = wave_sim_frame(w, req, 0, frame, max);
	CHECK(n >= sizeof(struct wave_hdr));
	ui_frame(u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
	return true;
}

/* Peak Detect on the screen: which requests ask for it, what the simulator answers, and what the core keeps of it */
void test_ui_peak(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	struct wave_req req;
	int i, k, t, g, n = 0, bad, seen = 0;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.seq_ok = u.ris_ok = true;
	ui_apply_all(&u);
	CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_PEAK));	/* off */
	u.peak = true;
	for (t = 0; t < 31; t++)
		for (k = 0; k < 2; k++) {
			u.fine = k;
			u.s.tdiv = t;
			ui_changed(&u, UI_CHG_TIMEBASE, 0);
			CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_PEAK) == ui_rolling(&u));
			if (ui_rolling(&u))
				continue;
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
			CHECK((h->status & WAVE_ST_TRIGGERED) && !(h->status & WAVE_ST_PEAK) == (h->decim == 1));
			n = ui_peaks(&u, &g);
			if (h->decim == 1) {
				CHECK(n == 0);
				continue;
			}
			/* a pair over 4 samples or more, and pairs enough for the screen where there are the samples */
			CHECK(n == h->seg && g == h->seg_done && n <= (int)WAVE_PEAKS_MAX && g * h->decim >= 4);
			CHECK(n >= 1000 || (n >= 500 && h->decim < 4));
			CHECK((n - 1) * g < h->points && n * g >= h->points);
			for (bad = 0, i = 0; i < UI_CHANNELS * h->points; i++) {
				const int c = i / h->points, p = i % h->points;
				const int8_t *e = &u.peaks[c][2 * (p / g)];

				bad += u.data[c][p] < e[0] || u.data[c][p] > e[1];
			}
			CHECK(bad == 0);
			seen++;
		}
	CHECK(seen > 20);
	/* 1 ms/div: a point each 10 us says nothing of ch2's 1 MHz square wave of one division, its extremes do */
	u.fine = false;
	u.s.tdiv = 18;
	u.s.rec = 7;					/* 100 k: ten samples a period */
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && ui_tdiv_s(&u) == 1e-3 && h->sample_ns * h->decim > 5000);
	n = ui_peaks(&u, &g);
	for (bad = 0, i = 0; i < n; i++)
		bad += u.peaks[1][2 * i + 1] - u.peaks[1][2 * i] < 20;
	CHECK(n >= 1000 && bad == 0);
	/* a request without a trigger keeps the traces and their pairs; Sequence and RIS have none */
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_TIMEOUT) && ui_peaks(&u, &g) == n);
	ui_seq_set(&u, true, 10);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_SEQ) && !(req.flags & WAVE_REQ_PEAK));
	ui_seq_set(&u, false, 10);
	u.s.tdiv = 5;
	ui_ris_set(&u, true);
	CHECK(ui_ris_bins(&u) != 0 && ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_PEAK));
}

/* ch2, the source: a rising crossing of the level between the two points beside the trigger's place, to the simulator's 0.5 ns */
static bool trig_at(const int8_t *d, unsigned points, float at, double level)
{
	const int i = (int)floorf(at);

	return i >= 0 && i + 1 < (int)points && d[i] < level + 5 && d[i + 1] > level - 5 && d[i + 1] > d[i];
}

/* Bursts: which requests ask for one, and its sweeps as frames of their own behind everything else in the frame */
void test_ui_burst(void)
{
	static uint8_t frame[WAVE_FRAME_MAX], small[20000];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	const int8_t *points = (const int8_t *)frame + sizeof(*h), *d = points;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	struct wave_hdr one;
	struct wave_req req;
	float at = -1;
	unsigned k, n, bad = 0, same = 0;
	int from, to;

	wave_req_init(&req);
	CHECK(wave_burst_more(&req) == 0);
	req.roll_pos = 77;					/* a roll's */
	CHECK(wave_burst_more(&req) == 0);
	wave_req_burst(&req, 255, 200);
	CHECK(req.flags == WAVE_REQ_BURST && wave_burst_more(&req) == 255 && wave_burst_ms(&req) == 200);

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.seq_ok = u.ris_ok = true;
	u.s.tdiv = 2;						/* 5 ns: 100 points */
	ui_apply_all(&u);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(req.flags & WAVE_REQ_BURST));	/* not asked for */
	CHECK(wave_sweeps(h) == 1 && wave_sweep(h, points, 0, &one) == points && memcmp(&one, h, sizeof(one)) == 0);
	u.burst = 30;
	u.burst_ms = 25;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && wave_burst_more(&req) == 30 && wave_burst_ms(&req) == 25);
	n = wave_sweeps(h);
	CHECK(n == 31 && (h->status & WAVE_ST_BURST));
	CHECK(wave_frame_size(h) == sizeof(*h) + 4u * h->points + 30 * (4 + 4u * h->points));
	for (k = 0; k < n; k++) {
		d = wave_sweep(h, points, k, &one);
		CHECK((k + 1 == n) == (d == points) && (one.status & WAVE_ST_TRIGGERED) && one.points == h->points && one.ch_mask == 0xf);
		CHECK(k + 1 == n || wave_frame_size(&one) == sizeof(*h) + 4u * h->points);
		bad += !trig_at(d + h->points, h->points, one.trig_pos, h->trig_level_div * 32);
		same += one.trig_pos == at;
		at = one.trig_pos;
	}
	CHECK(bad == 0 && same == 0 && at == h->trig_pos);
	/* the core takes each of them, and the whole frame as its last one */
	k = u.fresh;
	ui_frame(&u, &one, d);
	d = wave_sweep(h, points, 3, &one);
	ui_frame(&u, &one, d);
	CHECK(u.fresh == k + 2 && u.hdr.trig_pos == one.trig_pos && memcmp(u.data[3], d + 3 * h->points, h->points) == 0);

	/* the time and the room in the frame end it */
	u.burst = 255;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && wave_sweeps(h) > 20 && wave_sweeps(h) < 60);
	u.burst_ms = 200;
	CHECK(ui_next_request(&u, &req));
	CHECK(wave_sim_frame(&w, &req, 0, small, sizeof(small)) <= sizeof(small));
	h = (const struct wave_hdr *)small;
	CHECK(wave_sweeps(h) > 20 && wave_frame_size(h) + wave_sweep_size(h) > sizeof(small));
	h = (const struct wave_hdr *)frame;

	/* behind a histogram, crossings and edges */
	u.s.tdiv = 14;
	u.burst = 5;
	u.hist = true;
	u.hist_div[1] = 10;
	u.cross = u.edges = 2;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));	/* the adapter's version is known from the frame before */
	CHECK((h->status & WAVE_ST_EDGES) && wave_sweeps(h) == 6 && h->decim > 1);
	CHECK(ui_hist(&u, 1, &from, &to) != NULL && ui_cross(&u, 1) != NULL && ui_edges(&u, 1) != NULL);
	for (k = bad = 0; k < 6; k++) {
		d = wave_sweep(h, points, k, &one);
		bad += !trig_at(d + h->points, h->points, one.trig_pos, h->trig_level_div * 32);
		ui_frame(&u, &one, d);
		CHECK((ui_hist(&u, 1, &from, &to) != NULL) == (k == 5));
	}
	CHECK(bad == 0);

	/* pairs of extremes, SINGLE, no trigger, a roll, Sequence and RIS: none */
	u.peak = true;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_PEAK) && wave_sweeps(h) == 1);
	u.s.tdiv = 3;						/* every sample is a point */
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(h->status & WAVE_ST_PEAK) && wave_sweeps(h) == 6);
	ui_key(&u, "SNGL");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(req.flags & WAVE_REQ_BURST) && u.single_done);
	ui_key(&u, "AUTO");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && wave_sweeps(h) == 6);
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && h->status == WAVE_ST_AUTO && wave_sweeps(h) == 1);
	ui_seq_set(&u, true, 10);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_SEQ) && !(req.flags & WAVE_REQ_BURST) && req.roll_pos == 0);
	ui_seq_set(&u, false, 10);
	ui_ris_set(&u, true);
	CHECK(ui_ris_bins(&u) != 0 && ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_BURST));
	ui_ris_set(&u, false);
	u.s.tdiv = 24;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(ui_rolling(&u) && ui_next_request(&u, &req) && req.flags == WAVE_REQ_ROLL);
}

/* The histogram on the screen: its part of the record in the request, what the simulator answers and the core keeps */
void test_ui_hist(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	static const double gates[][2] = { { 0, 10 }, { 2.5, 7.5 }, { 9.99, 0.01 }, { 3, 3.5 } };
	struct wave_req req;
	int t, i, k, from, to, seen = 0;
	uint32_t sum;

	wave_req_init(&req);
	CHECK(req.version == 1 && wave_req_size(&req) == 16);
	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.seq_ok = u.ris_ok = u.fine = u.delay_ok = true;
	u.s.rec = 7;
	u.s.tdiv = 14;
	ui_apply_all(&u);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && req.version == 1 && ui_hist(&u, 0, &from, &to) == NULL);
	u.hist = true;
	u.hist_div[1] = 10;
	/* an adapter of version 1 is not asked */
	u.hdr.version = 1;
	CHECK(ui_next_request(&u, &req) && req.version == 1);
	u.hdr.version = WAVE_VERSION;
	for (t = 0; t < 30; t++)
		for (k = 0; k < 4; k++) {
			u.s.tdiv = t;
			u.peak = k & 1;
			u.hist_div[0] = gates[k][0];
			u.hist_div[1] = gates[k][1];
			u.s.trig_pct = 20 * k;
			u.s.delay_div = k == 0 ? 3 : 0;
			w.delay_s = u.s.delay_div * ui_tdiv_s(&u);
			ui_changed(&u, UI_CHG_TIMEBASE, 0);
			if (ui_rolling(&u)) {
				CHECK(ui_next_request(&u, &req) && req.version == 1);
				continue;
			}
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(h->status & (WAVE_ST_ERROR | WAVE_ST_TIMEOUT)));
			CHECK((req.version == 2) == (h->decim > 1) && wave_frame_size(h) <= sizeof(frame));
			if (h->decim == 1) {
				CHECK(ui_hist(&u, 0, &from, &to) == NULL);
				continue;
			}
			/* the points between the two places, as the screen finds them once the trigger is known; one off at most */
			{
				const double per_div = ui_tdiv_s(&u) * 1e9 / ui_point_ns(&u), tp = ui_trace_tp(&u), td = ui_trig_div(&u);
				const double a = ceil(tp + (fmin(gates[k][0], gates[k][1]) - td) * per_div - 1e-6);
				const double b = floor(tp + (fmax(gates[k][0], gates[k][1]) - td) * per_div + 1e-6) + 1;

				for (i = 0; i < UI_CHANNELS; i++) {
					const uint32_t *n = ui_hist(&u, i, &from, &to);
					int c;

					CHECK(n != NULL && fabs(from - fmax(a, 0)) <= 1 && fabs(to - fmin(b, h->points)) <= 1);
					for (sum = 0, c = 0; n != NULL && c < 256; c++)
						sum += n[c];
					CHECK(sum == (uint32_t)(to - 1 - from) * h->decim + 1);
				}
			}
			CHECK(!(h->status & WAVE_ST_PEAK) == !(k & 1));
			seen++;
		}
	CHECK(seen > 40);
	u.s.tdiv = 14;
	ui_seq_set(&u, true, 10);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_SEQ) && !(req.flags & WAVE_REQ_HIST));
	ui_seq_set(&u, false, 10);
	/* no data: the held traces keep theirs */
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && ui_hist(&u, 1, &from, &to) != NULL);
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_TIMEOUT) && ui_hist(&u, 1, &from, &to) != NULL);
}

/* The level crossings on the screen: asked for by channel, only beside the histogram; they fit the points of the frame */
void test_ui_cross(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	struct wave_req req;
	int t, i, k, from, to, seen = 0, full = 0, timed = 0;
	unsigned j;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.s.rec = 7;
	u.hist_div[0] = 1;
	u.hist_div[1] = 9;
	u.cross = u.edges = 0xf;
	ui_apply_all(&u);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_CROSS));	/* no histogram, no crossings */
	u.hist = true;
	for (t = 3; t < 24; t += 2)
		for (k = 0; k < 3; k++) {
			u.s.tdiv = t;
			u.cross = k == 0 ? 0 : k == 1 ? 0x5 : 0xf;
			u.edges = k == 0 ? 0 : k == 1 ? 0x3 : 0xf;
			u.peak = k == 2;
			ui_changed(&u, UI_CHG_TIMEBASE, 0);
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(h->status & (WAVE_ST_ERROR | WAVE_ST_TIMEOUT)));
			CHECK(!(req.flags & WAVE_REQ_CROSS) == (k == 0 || h->decim == 1) && wave_frame_size(h) <= sizeof(frame));
			CHECK(!(h->status & WAVE_ST_CROSS) == !(req.flags & WAVE_REQ_CROSS));
			for (i = 0; i < UI_CHANNELS; i++) {
				const struct wave_cross *x = ui_cross(&u, i);
				const struct wave_edges *e = ui_edges(&u, i);
				const uint32_t *n = ui_hist(&u, i, &from, &to);
				double p, last = -1, base, top;
				const bool two = n != NULL && wp_levels(n, &base, &top);

				CHECK((x != NULL) == (two && ((u.cross | u.edges) & (1u << i))));
				CHECK((e != NULL) == (two && (u.edges & (1u << i))));
				for (j = 0; e != NULL && i == 1 && j < 4; j++) {	/* ch2: edges of 3 ns, straight; noise */
					const double ns = e->mean[j] * h->sample_ns, want = j < 2 ? 2.4 : 1.8;

					CHECK(e->n[j] > 0 && e->n[j] <= 100 && !(e->less & (1u << j)) == (h->sample_ns < 1));
					CHECK(h->sample_ns > 3 || fabs(ns - want) < 0.2 + 0.4 * h->sample_ns);
					timed++;
				}
				if (x == NULL)
					continue;
				full += x->n == WAVE_CROSS_MAX;
				for (j = 0; j < x->n; j++) {
					p = (double)(x->at[j] & ~WAVE_CROSS_UP) / WAVE_CROSS_FRAC / h->decim;
					CHECK(p > last && p >= from - 0.01 && p <= to);
					CHECK(j == 0 || ((x->at[j] ^ x->at[j - 1]) & WAVE_CROSS_UP));
					last = p;
				}
				seen += x->n > 2;
			}
		}
	CHECK(seen > 10 && full > 0 && timed > 20);
	u.s.tdiv = 13;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && ui_cross(&u, 1) != NULL);
	/* no data: the held traces keep theirs */
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_TIMEOUT) && ui_cross(&u, 1) != NULL &&
	    ui_edges(&u, 1) != NULL);
}

/* Sequence on the screen: what the memory leaves, the modes, a segment or all of them */
void test_ui_seq(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static const int counts[] = { 2, 3, 7, 10, 20, 100, 333, 1000, 2000, 3000, 4096 };
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	int sent[2] = { -1, -1 }, i, k, t, use, n, bad = 0, c0;
	struct ui_host host = { sent, NULL, NULL, NULL, seq_host, NULL, NULL, NULL };
	struct lc584_regs r = { 0 };
	struct wave_req req;
	uint32_t rec;
	double s;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.comb_ok = true;
	u.roll_from_s = 0.1;
	ui_seq_set(&u, true, 10);
	CHECK(!u.s.seq && sent[0] == -1);		/* not without seq_ok */
	u.seq_ok = true;
	r.mam_st = MAM_ST_256K;
	for (use = 0; use < 3; use++) {
		u.s.chan_use = use;
		r.comb = (uint8_t)(1u << use);
		for (i = 0; i < 11; i++) {
			ui_seq_set(&u, true, counts[i]);
			CHECK(u.s.seq_count == counts[i] && sent[0] == counts[i] && sent[1] == 1000);
			for (k = 0; k < UI_RECORDS; k++)
				for (t = 0; t < 31; t++) {
					u.s.rec = k;
					u.s.tdiv = t;
					ui_timebase(&u, &s, &rec);
					bad += rec > lc584_seq_max(&r, (unsigned)counts[i]);
					bad += ui_rolling(&u);
				}
		}
		ui_seq_set(&u, true, 100000);
		CHECK(u.s.seq_count == ui_seq_max(&u) && u.s.seq_count >= 4096 && lc584_seq_max(&r, (unsigned)u.s.seq_count) > 130);
	}
	CHECK(bad == 0);
	u.s.chan_use = 0;
	ui_seq_set(&u, true, 2);
	CHECK(ui_record_max(&u) == 1000000);
	/* the knob: up and down again over the same numbers */
	for (i = 0; i < 200; i++) {
		c0 = u.s.seq_count;
		ui_seq_step(&u, 1);
		if (u.s.seq_count == c0)
			break;
		n = u.s.seq_count;
		ui_seq_step(&u, -1);
		bad += u.s.seq_count != c0 && n != ui_seq_max(&u);
		ui_seq_set(&u, true, n);
	}
	CHECK(bad == 0 && i > 60 && i < 150 && u.s.seq_count == ui_seq_max(&u));

	/* SINGLE: one sequence, then nothing more; a segment and all of them again while stopped */
	ui_init(&u, NULL);
	u.host.ctx = &w;
	u.host.vert = wave_sim_vert;
	u.host.timebase = wave_sim_timebase;
	u.host.trigger = wave_sim_trigger;
	u.host.sequence = wave_sim_sequence;
	u.seq_ok = true;
	u.rec_max = 2000000;
	u.sample_min_ns = 0.5;
	ui_apply_all(&u);
	ui_seq_set(&u, true, 20);
	ui_key(&u, "SNGL");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	CHECK((req.flags & (WAVE_REQ_SEQ | WAVE_REQ_AUTO)) == WAVE_REQ_SEQ && req.roll_pos == 0);
	CHECK(u.seq_running && u.seq_done > 0 && u.seq_done < 20 && !u.have_frame);
	for (i = 0; i < 20 && sim_turn(&u, &w, &req, frame, sizeof(frame)); i++)
		;
	CHECK(i < 10 && u.single_done && u.seq_have && u.seq_done == 20 && u.hdr.seg == 0 && u.hdr.points == 20 * 204);
	/* 5 periods of ch2 in each of the 20 segments, to its end */
	for (i = 1, k = 0; i < 20 * 204; i++)
		k += i % 204 != 0 && u.data[1][i - 1] <= 6 && u.data[1][i] > 6;
	CHECK(k >= 20 * 5 && k <= 20 * 6);
	/* all over the 10 divisions, from the left edge */
	CHECK(fabs(u.hdr.roll_first * ui_point_ns(&u) * 1e-9 - 10 * ui_tdiv_s(&u)) < 1e-15);
	CHECK(fabs(ui_trace_tp(&u) * ui_point_ns(&u) * 1e-9 / ui_tdiv_s(&u) - ui_trig_div(&u)) < 1e-9);
	ui_seq_show(&u, 7);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && req.roll_pos == 7 && u.hdr.seg == 7);
	CHECK(u.hdr.seg_time > 0.005f && fabs(ui_trace_tp(&u) - u.hdr.trig_pos) < 1e-6);
	CHECK(!sim_turn(&u, &w, &req, frame, sizeof(frame)));
	ui_seq_show(&u, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && req.roll_pos == WAVE_SEQ_ALL && u.hdr.seg == 0);
	ui_seq_show(&u, 99);
	CHECK(u.seq_view == 20);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && u.hdr.seg == 20 && !sim_turn(&u, &w, &req, frame, sizeof(frame)));
	/* NORMAL: one after the other, each time that segment */
	ui_key(&u, "NORM");
	CHECK(u.s.trig_mode == UI_TRIG_NORM);
	for (i = k = n = 0; i < 60; i++) {
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
		k += req.roll_pos == 0 && (h->status & WAVE_ST_TRIGGERED);
		n += req.roll_pos == 20;
		bad += u.hdr.seg != 20;
	}
	CHECK(bad == 0 && k >= 5 && (n == k || n == k - 1));
	/* STOP in the middle: the segments so far */
	ui_seq_show(&u, 0);
	while (!(u.seq_running && u.seq_done > 0 && u.seq_done < 20))
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	n = u.seq_done;
	ui_key(&u, "STOP");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (req.flags & WAVE_REQ_FORCE));
	CHECK(u.hdr.seg == 0 && u.hdr.seg_done == n && u.hdr.points == n * 204 && u.hdr.roll_first == 20 * 204);
	CHECK(!sim_turn(&u, &w, &req, frame, sizeof(frame)));
	/* a new time base: the old one is gone */
	ui_knob(&u, "TIME/DIV", 1);
	ui_seq_show(&u, 3);
	CHECK(!u.seq_have && !sim_turn(&u, &w, &req, frame, sizeof(frame)));
	/* every number of segments: the shares fit, nothing of a segment is left out, not too much is read */
	for (n = 2; n <= UI_SEQ_MAX; n++)
		for (i = 100; i <= WAVE_POINTS_MAX; i += 333) {
			unsigned group, step, per = wave_seq_share((unsigned)n, (unsigned)i, &group, &step), m = (unsigned)i / step;

			bad += ((unsigned)n + group - 1) / group * per > WAVE_POINTS_MAX || per > (unsigned)i;
			bad += per > 2 && (m < per || (m != per && per % 2 != 0) || (unsigned)i - m * step > (unsigned)i / 50 ||
			    m > WAVE_SEQ_READ * per);
		}
	CHECK(bad == 0);
	/* a spike of one point and its order stay */
	{
		static int8_t in[1024], out[408];

		in[700] = 50;
		in[701] = -60;
		in[1023] = 7;
		wave_extremes(out, 408, in, 1024);
		for (i = k = 0; i < 408; i++)
			k += out[i] == 50 || out[i] == -60;
		CHECK(k == 2 && (out[406] == 7 || out[407] == 7));
		for (i = 0; out[i] != 50; i++)
			;
		CHECK(out[i + 1] == -60 || out[i + 2] == -60);
	}
	/* a segment's part on the screen moves with its trigger, but not out of the segment */
	{
		struct wave_req r;
		unsigned from = 9;

		wave_req_init(&r);
		r.hist_from = 16;
		r.hist_to = 32;
		CHECK(wave_seq_part(&r, 49, 1, &from) == 49 && from == 0);		/* version 1 */
		r.version = 2;
		CHECK(wave_seq_part(&r, 49, 0, &from) == 16 && from == 16);
		CHECK(wave_seq_part(&r, 49, 2.6, &from) == 16 && from == 19);
		CHECK(wave_seq_part(&r, 49, -1.4, &from) == 16 && from == 15);
		CHECK(wave_seq_part(&r, 49, -40, &from) == 16 && from == 0);
		CHECK(wave_seq_part(&r, 49, 40, &from) == 16 && from == 33);
		CHECK(wave_seq_part(&r, 49, NAN, &from) == 16 && from == 0);
		CHECK(wave_seq_part(&r, 31, 0, &from) == 31 && from == 0);		/* another frame's */
		r.hist_to = 17;
		CHECK(wave_seq_part(&r, 49, 0, &from) == 49 && from == 0);
	}
	/* all segments: of each only what its own frame has on the grid */
	{
		static const int tdivs[] = { -2, -1, 0, 3, 7, 12 }, counts[] = { 2, 10, 60, 300, 3000 };
		static int8_t all[WAVE_POINTS_MAX];
		unsigned t, c, per, m, x0, j;

		u.tdiv_min = 0;
		u.comb_ok = true;
		for (t = 0; t < 6; t++)
			for (c = 0; c < 5; c++) {
				u.s.chan_use = t == 0 ? UI_USE_1 : t == 1 ? UI_USE_2 : UI_USE_4;
				u.s.trig_mode = UI_TRIG_NORM;
				ui_seq_set(&u, true, counts[c]);
				u.s.tdiv = tdivs[t];
				ui_changed(&u, UI_CHG_TIMEBASE, 0);
				ui_key(&u, "SNGL");
				for (i = 0; i < 20 && sim_turn(&u, &w, &req, frame, sizeof(frame)); i++)
					;
				CHECK(u.single_done && u.hdr.seg == 0 && u.hdr.seg_done == counts[c] && u.s.tdiv == tdivs[t]);
				m = (unsigned)(req.hist_to - req.hist_from);
				CHECK(req.version == 2 && fabs(m * u.hdr.sample_ns * u.hdr.decim - ui_tdiv_s(&u) * 1e10) <=
				    0.5001 * u.hdr.sample_ns * u.hdr.decim);
				CHECK(fabs(req.hist_from + ui_trig_div(&u) * m / 10 - req.points * req.trig_pct / 100) < 1);
				per = u.hdr.roll_first / (unsigned)counts[c];
				CHECK(u.hdr.points == u.hdr.roll_first && (t != 0 || c != 1 || (m == 16 && per == 16)));
				memcpy(all, u.data[1], u.hdr.points);
				bad = 0;
				for (k = 1; k <= counts[c] && per > 2; k += counts[c] / 7 + 1) {
					int lo = 127, hi = -128, alo = 127, ahi = -128;

					ui_seq_show(&u, k);
					CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && u.hdr.seg == k);
					wave_seq_part(&req, req.points, (double)u.hdr.trig_pos - req.points * req.trig_pct / 100, &x0);
					for (j = 0; j < m; j++) {
						lo = u.data[1][x0 + j] < lo ? u.data[1][x0 + j] : lo;
						hi = u.data[1][x0 + j] > hi ? u.data[1][x0 + j] : hi;
						/* its noise is new in each frame */
						bad += per == m && abs(all[((unsigned)k - 1) * per + j] - u.data[1][x0 + j]) > 1;
					}
					for (j = 0; j < per; j++) {
						alo = all[((unsigned)k - 1) * per + j] < alo ? all[((unsigned)k - 1) * per + j] : alo;
						ahi = all[((unsigned)k - 1) * per + j] > ahi ? all[((unsigned)k - 1) * per + j] : ahi;
					}
					bad += abs(alo - lo) > 2 || abs(ahi - hi) > 2;
				}
				CHECK(bad == 0);
			}
		ui_seq_set(&u, false, 20);
		u.s.chan_use = UI_USE_4;
		u.s.tdiv = 8;
		u.s.trig_mode = UI_TRIG_NORM;
		ui_changed(&u, UI_CHG_TIMEBASE, 0);
	}
	/* thousands: minimum and maximum; and off again */
	ui_seq_set(&u, true, 3000);
	ui_key(&u, "SNGL");
	for (i = 0; i < 20 && sim_turn(&u, &w, &req, frame, sizeof(frame)); i++)
		;
	CHECK(u.single_done && u.hdr.points == 3000 && u.hdr.roll_first == 3000);
	for (i = 0, k = 0; i < 3000; i += 2)
		k += u.data[1][i] < u.data[1][i + 1];
	CHECK(k == 1500);
	ui_seq_set(&u, false, u.s.seq_count);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(req.flags & WAVE_REQ_SEQ) && !(u.hdr.status & WAVE_ST_SEQ));
}

/* the screen core (docs/20 §3) on simulated frames: requests, trigger alignment, rendering */
static void write_ppm(const char *path, const struct ui_canvas *c)
{
	FILE *f = fopen(path, "wb");
	int x, y;
	ui_color p;

	if (f == NULL)
		return;
	fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
	for (y = 0; y < c->h; y++)
		for (x = 0; x < c->w; x++) {
			p = c->px[y * c->stride + x];
			fputc((p >> 11) << 3, f);
			fputc(((p >> 5) & 0x3f) << 2, f);
			fputc((p & 0x1f) << 3, f);
		}
	fclose(f);
}

/* roll (WAVE_REQ_ROLL) through the simulator: the request, the points shifted in from the right, a new start */
void test_ui_roll(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];
	static int8_t before[20];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct wave_req req;
	size_t len;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	ui_apply_all(&u);
	CHECK(!ui_rolling(&u));				/* never without roll_from_s */
	u.roll_from_s = 0.1;
	while (ui_tdiv_s(&u) < 0.1)
		ui_knob(&u, "TIME/DIV", -1);
	CHECK(ui_tdiv_s(&u) == 0.1 && ui_rolling(&u) && w.sample_ns == 1e6 && w.rec == 1072);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_ROLL) && req.roll_pos == 0 && req.points == 1072);
	len = wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(h->status == (WAVE_ST_ROLL | WAVE_ST_ROLL_START) && h->points == 20 && h->roll_first == 0 &&
	    len == sizeof(struct wave_hdr) + 20u * (unsigned)__builtin_popcount(h->ch_mask));
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 20 && u.roll_next == 20 && u.roll_points == 1072);
	CHECK(fabs(ui_trace_tp(&u) - (19 - 500)) < 1e-9);	/* the newest point at the right edge */
	CHECK(memcmp(u.data[1], frame + sizeof(struct wave_hdr) + 20, 20) == 0);	/* ch2 */
	memcpy(before, u.data[1], 20);
	CHECK(ui_next_request(&u, &req) && req.roll_pos == 20);
	wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_ROLL && h->roll_first == 20 && h->points == 20);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 40 && memcmp(u.data[1], before, 20) == 0 &&
	    memcmp(u.data[1] + 20, frame + sizeof(struct wave_hdr) + 20, 20) == 0);
	/* a slow client gets the newest points only */
	for (i = 0; i < 100; i++)
		wave_sim_frame(&w, &req, 2, frame, sizeof(frame));
	CHECK(ui_next_request(&u, &req) && req.roll_pos == 40);
	wave_sim_frame(&w, &req, 3, frame, sizeof(frame));
	CHECK(h->points == 1072 && h->roll_first == w.roll_wr - 1072 && !(h->status & WAVE_ST_ROLL_START));
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 1072 && u.roll_next == w.roll_wr &&
	    memcmp(u.data[1], frame + sizeof(struct wave_hdr) + 1072, 1072) == 0);
	/* a new time base starts again; STOP holds the trace; 1 ms/div is frames again */
	ui_knob(&u, "TIME/DIV", -1);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_ROLL));
	wave_sim_frame(&w, &req, 4, frame, sizeof(frame));
	CHECK((h->status & WAVE_ST_ROLL_START) && h->points == 10);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 10);
	ui_key(&u, "STOP");
	CHECK(!ui_next_request(&u, &req) && u.hdr.points == 10);
	ui_key(&u, "AUTO");
	while (ui_tdiv_s(&u) > 1e-3)
		ui_knob(&u, "TIME/DIV", 1);
	CHECK(!ui_rolling(&u) && ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_ROLL));
	wave_sim_frame(&w, &req, 5, frame, sizeof(frame));
	CHECK(!(h->status & WAVE_ST_ROLL) && !w.roll_on);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(!(u.hdr.status & WAVE_ST_ROLL) && u.hdr.points == req.points);
}

/* COUPLING: 50 ohm's V/div, Grounded, the probe's attenuation, ECL and TTL, what the adapter says of the inputs */
/* AUTO SETUP to its end; the frames it took, or -1 */
static int auto_run(struct ui *u, struct wave_sim *w)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	struct wave_req req;
	int n;

	ui_key(u, "AUTO SETUP");
	CHECK(ui_auto_running(u) && strcmp(u->message, "AUTO SETUP ...") == 0);
	for (n = 0; ui_auto_running(u) && n < 100; n++)
		if (!sim_turn(u, w, &req, frame, sizeof(frame)))
			return -1;
	return ui_auto_running(u) ? -1 : n;
}

/* what is wrong with the settings for the simulator's own signal on channel ch, the source; NULL: nothing */
static const char *auto_wrong(const struct ui *u, const struct wave_sim *w, int ch, bool source)
{
	const struct wave_sim_own *o = &w->own[ch];
	const struct ui_channel *c = &u->s.ch[ch];
	const double v = ui_vdiv_bnc(c), height = (o->hi - o->lo) / v, mid = (o->hi + o->lo) / 2 / v + c->offset_div;
	const double pulse = (o->duty > 0.5 ? 1 - o->duty : o->duty) / o->hz, t = ui_tdiv_s(u);
	/* a pulse alone from 1:100 on; near it the measured width decides */
	const bool lone = o->kind == WAVE_SIM_PULSE && (pulse * o->hz < 0.007 || (pulse * o->hz < 0.014 && 10 * t * o->hz < 1));

	/* 6 divisions at most, but for 4 counts, and no less than the next V/div has no room for, with the noise; not with 2 mV or a
	   far offset */
	if (height > 6 + 4 / w->cpd + 0.01 || (height < 2.0 && c->range > 0 && fabs(o->hi + o->lo) / 2 < 9.9 * ui_ranges[c->range - 1]))
		return "V/div";
	if (fabs(mid) > 0.45 || fabs(mid) + height / 2 > 3.6)
		return "offset";
	if (!source)
		return NULL;
	if (u->s.trig_src != ch || u->s.trig_mode != UI_TRIG_AUTO || u->s.trig_type != UI_TRIG_EDGE || u->s.trig_pct != 50 || u->s.delay_div != 0)
		return "trigger";
	if (fabs(UI_SRC(u->s).level_div - mid) > 0.1 * height + 0.05)
		return "level";
	if (UI_SRC(u->s).slope != (lone && o->duty > 0.5))
		return "slope";
	if (lone)
		return pulse / t > 3.3 || (pulse / t < 1.15 && u->s.tdiv > ui_tdiv_low(u)) ? "time/div for a pulse" : NULL;
	/* 2.5 periods or more, and fewer than at the next time/div; 1 ns/div is the fastest */
	if (10 * t * o->hz < 2.45 || (10 * t * o->hz > 6.4 && u->s.tdiv > ui_tdiv_low(u)))
		return "time/div";
	return NULL;
}

/* AUTO SETUP: signals up to the manual's limits and beyond, on both kinds of adapter, and everything it must leave alone */
void test_ui_auto(void)
{
	static const struct wave_sim_own sigs[] = {
		{ WAVE_SIM_PULSE, 1e3, 0.5, 0, 1, 14e-3 },		/* the CAL signal: 5 divisions, with the noise of 500 mV/div */
		{ WAVE_SIM_PULSE, 1e6, 0.5, -0.5, 0.5, 1e-3 },
		{ WAVE_SIM_SINE, 5e3, 0, -2.5, 2.5, 0.01 },
		{ WAVE_SIM_SINE, 50, 0, -20, 20, 0.05 },		/* 40 V, 50 Hz */
		{ WAVE_SIM_SINE, 12, 0, -1, 1, 0 },
		{ WAVE_SIM_SINE, 1e6, 0, -3e-3, 3e-3, 0.17e-3 },	/* 6 mV with the LC584's noise */
		{ WAVE_SIM_SINE, 100e6, 0, -0.1, 0.1, 1e-3 },
		{ WAVE_SIM_SINE, 333e6, 0, -0.1, 0.1, 1e-3 },
		{ WAVE_SIM_PULSE, 60, 0.001, 0, 5, 0.01 },		/* 0.1 % at its slowest and fastest */
		{ WAVE_SIM_PULSE, 1e3, 0.001, 0, 5, 0.01 },
		{ WAVE_SIM_PULSE, 1e3, 0.999, 0, 5, 0.01 },
		{ WAVE_SIM_PULSE, 7.3e4, 0.0013, 0, 0.8, 1e-3 },
		{ WAVE_SIM_PULSE, 5e5, 0.002, -1, 0, 1e-3 },
		{ WAVE_SIM_PULSE, 1e4, 0.03, 0, 3.3, 0.01 },
		{ WAVE_SIM_PULSE, 1e4, 0.9, 0, 3.3, 0.01 },
		{ WAVE_SIM_SINE, 1e4, 0, 0.7, 0.9, 1e-3 },		/* a ripple as far off as the offset goes */
		{ WAVE_SIM_PULSE, 1e5, 0.5, 0, 30, 0.05 },		/* beyond the screen at 2 V/div */
		{ WAVE_SIM_PULSE, 1e5, 0.5, -24, -12, 0.05 },
		{ WAVE_SIM_PULSE, 1e5, 0.5, 20, 60, 0.05 },		/* and beyond it at 10 V/div */
	};
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, wave_sim_smart, wave_sim_holdoff, NULL };
	struct wave_req req;
	const char *why;
	unsigned i, bad = 0, k;
	int n, most = 0, ch;

	srand(584);
	for (i = 0; i < sizeof(sigs) / sizeof(sigs[0]) + 60; i++) {
		wave_sim_init(&w);
		ui_init(&u, &host);
		u.tdiv_min = 0;
		u.sample_min_ns = 0.5;
		u.range_max = UI_RANGES - 1;
		u.rec_max = 2000000;
		u.roll_from_s = 0.1;
		u.comb_ok = u.ris_ok = u.seq_ok = u.smart_ok = u.delay_ok = u.var_ok = true;
		u.fine = i & 1;
		w.cpd = 32;
		ch = (int)i % 4;
		w.rng = i + 1;
		for (k = 0; k < 4; k++)
			u.s.ch[k].on = (int)k == ch;
		if (i < sizeof(sigs) / sizeof(sigs[0])) {
			w.own[ch] = sigs[i];
		} else {
			/* 20 Hz to 200 MHz, 10 mV to 30 V, an offset up to twice the height; pulses of 1 ns or more */
			const double hz = 20 * pow(1e7, rand() / (double)RAND_MAX), pp = 0.01 * pow(3000, rand() / (double)RAND_MAX);
			const double lo = (rand() / (double)RAND_MAX * 4 - 2.5) * pp;

			w.own[ch] = (struct wave_sim_own){ i % 3 == 0 ? WAVE_SIM_SINE : WAVE_SIM_PULSE, hz,
			    fmin(fmax(rand() / (double)RAND_MAX, 1e-9 * hz), 1 - 1e-9 * hz), lo, lo + pp, 0.01 * pp };
			if (w.own[ch].kind == WAVE_SIM_PULSE && i % 3 == 1)
				w.own[ch].duty = fmax(0.001 + 0.01 * w.own[ch].duty, 1e-9 * hz);
		}
		ui_apply_all(&u);
		/* settings that hide it */
		u.s.trig_pct = 10;
		u.s.delay_div = 100;
		u.s.tdiv = (int)i % 20;
		u.s.trig_type = UI_TRIG_WIDTH;
		u.s.trig_mode = i % 4;
		u.s.seq = i & 1;
		u.s.ch[ch].offset_div = 5;
		ui_apply_all(&u);
		n = auto_run(&u, &w);
		most = n > most ? n : most;
		why = n < 0 ? "no end" : auto_wrong(&u, &w, ch, true);
		if (why != NULL) {
			const struct wave_sim_own *o = &w.own[ch];

			printf("auto setup, signal %u: %s: kind %d %g Hz duty %g, %g to %g V: %g V/div %+.2f, %g s/div level %.2f, %s\n", i, why,
			    o->kind, o->hz, o->duty, o->lo, o->hi, ui_vdiv_bnc(&u.s.ch[ch]), u.s.ch[ch].offset_div, ui_tdiv_s(&u),
			    UI_SRC(u.s).level_div, u.message);
			bad++;
		}
		CHECK(!u.s.seq && u.s.rec == 4 && strstr(u.message, "about") != NULL);
		CHECK(i != 0 || ui_vdiv_bnc(&u.s.ch[ch]) == (double)0.2f);
		for (k = 0; k < 4; k++)
			CHECK(u.s.ch[k].on == ((int)k == ch));
		/* and what it set is what the next frame shows: triggered, nothing clipped */
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (u.hdr.status & WAVE_ST_TRIGGERED));
		for (n = 0, k = 0; k < u.hdr.points; k++)
			n += u.data[ch][k] >= 127 || u.data[ch][k] <= -127;
		CHECK(n == 0);
	}
	CHECK(bad == 0);
	CHECK(most <= 30);
}

/* the trigger coupling: one for each source, HF as the manual has it, and what the simulator's comparator makes of it */
void test_ui_trig_cpl(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, wave_sim_smart, wave_sim_holdoff, NULL };
	struct wave_req req;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.smart_ok = true;
	CHECK(ui_trig_cpl(&u) == UI_TCPL_DC && ui_trig_cpls(&u) == 5);
	ui_trig_cpl_next(&u);
	CHECK(ui_trig_cpl(&u) == UI_TCPL_AC && w.trig_cpl == UI_TCPL_AC);
	u.s.trig_src = 3;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(ui_trig_cpl(&u) == UI_TCPL_DC && w.trig_cpl == UI_TCPL_DC && w.trig_src == 3);
	UI_SRC(u.s).slope = 1;
	for (i = 0; i < 3; i++)
		ui_trig_cpl_next(&u);
	CHECK(w.trig_cpl == UI_TCPL_HFREJ && w.trig_slope == 1);
	/* HF: rising edges alone, and AC with a SMART trigger, whose couplings end before it */
	ui_trig_cpl_next(&u);
	CHECK(w.trig_cpl == UI_TCPL_HF && w.trig_slope == 0 && UI_SRC(u.s).slope == 0);
	UI_SRC(u.s).slope = 1;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(w.trig_slope == 0 && UI_SRC(u.s).slope == 0);
	ui_trig_type_set(&u, UI_TRIG_INTERVAL);
	CHECK(w.trig_cpl == UI_TCPL_AC && ui_trig_cpl(&u) == UI_TCPL_AC && ui_trig_cpls(&u) == 4);
	ui_trig_cpl_next(&u);
	ui_trig_cpl_next(&u);
	ui_trig_cpl_next(&u);
	CHECK(w.trig_cpl == UI_TCPL_DC);
	/* a source left with HF, taken again by a SMART trigger */
	u.s.trig_in[0].cpl = UI_TCPL_HF;
	u.s.trig_src = 0;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(w.trig_cpl == UI_TCPL_AC && ui_trig_cpl(&u) == UI_TCPL_AC);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	u.s.trig_src = 1;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(ui_trig_cpl(&u) == UI_TCPL_AC);

	/* 1 to 2 V at 0.5 V/div, half a division down: 1.5 to 3.5 divisions. 0 of AC is its middle, whatever the offset */
	wave_sim_init(&w);
	ui_init(&u, &host);
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_SINE, 1e3, 0, 1, 2, 0 };
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 0;
	u.s.ch[1].offset_div = -0.5f;
	u.s.tdiv = 18;				/* 1 ms/div */
	ui_apply_all(&u);
	for (i = 0; i < 5; i++) {
		static const bool fires[] = { false, true, true, false, true };
		const int8_t *d = (const int8_t *)(h + 1);
		int k;

		CHECK(ui_trig_cpl(&u) == i && sim_turn(&u, &w, &req, frame, sizeof(frame)));
		CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == fires[i]);
		d += (h->ch_mask & 1) != 0 ? h->points : 0;		/* channel 2's points */
		k = (int)lroundf(h->trig_pos);
		CHECK(!fires[i] || (k > 0 && k < h->points && abs(d[k] - (int)lround(2.5 * w.cpd)) <= 4));
		ui_trig_cpl_next(&u);
	}
	CHECK(ui_trig_cpl(&u) == UI_TCPL_DC);
}

struct hold_sent { double s; int events, n; };

static void hold_host(void *ctx, double s, int events)
{
	struct hold_sent *h = ctx;

	*h = (struct hold_sent){ s, events, h->n + 1 };
}

/* the hold-off's menu, and level and slope of each source for itself; the simulator's sequence keeps the hold-off */
struct window_sent {
	int slope, cpl, n;
	float level, window;
	struct ui *u;
};

static void window_host(void *ctx, int src, int slope, int cpl, float level_div)
{
	struct window_sent *s = ctx;

	(void)src;
	*s = (struct window_sent){ slope, cpl, s->n + 1, level_div, UI_SRC(s->u->s).window_div, s->u };
}

struct src_sent { int src, slope, cpl, type, n, ext50; float level; };

static void src_host(void *ctx, int src, int slope, int cpl, float level_div)
{
	struct src_sent *s = ctx;

	s->src = src;
	s->slope = slope;
	s->cpl = cpl;
	s->level = level_div;
	s->n++;
}

static void src_smart(void *ctx, int type, double lt_s, double gt_s)
{
	(void)lt_s;
	(void)gt_s;
	((struct src_sent *)ctx)->type = type;
}

static void src_ext50(void *ctx, bool on)
{
	((struct src_sent *)ctx)->ext50 = on;
}

/* the sources Ext, Ext5 and Line: what there is to set for each, in volts, and what the simulator makes of them */
void test_ui_sources(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct wave_hdr *h = (struct wave_hdr *)frame;
	struct src_sent sent = { .ext50 = -1 };
	struct ui_host host = { .ctx = &sent, .trigger = src_host, .smart = src_smart, .ext50 = src_ext50 };
	struct wave_req req = { .points = 500, .ch_mask = 2, .trig_pct = 50, .timeout_ms = 1 };
	/* level, V, of a sine of +-1 V at the external input */
	static const struct { int src; float volts; bool trig; } ext[] = {
		{ UI_SRC_EXT, 0, true }, { UI_SRC_EXT, 0.9f, true }, { UI_SRC_EXT, -1.1f, false }, { UI_SRC_EXT5, 0.9f, true }, { UI_SRC_EXT5, 1.1f, false },
	};
	float first = 0;
	int i, k, n, moved;

	ui_init(&u, &host);
	u.smart_ok = u.window_ok = true;
	for (i = 0; i < 4; i++)
		ui_trig_src_next(&u);
	CHECK(ui_trig_srcs(&u) == 4 && u.s.trig_src == 1 && sent.src == 1);	/* not without ext_ok */
	ui_apply_all(&u);
	CHECK(sent.ext50 == -1);
	u.ext_ok = true;
	ui_apply_all(&u);
	CHECK(sent.ext50 == 0 && ui_trig_srcs(&u) == 7);
	for (i = 2; i < 9; i++) {
		ui_trig_src_next(&u);
		CHECK(u.s.trig_src == i % 7 && sent.src == i % 7 && ui_src_shown(&u) == (i % 7 < 4));
	}
	/* Ext: 5 mV a click to 1.2 V, all slopes and couplings; from 0 V */
	u.s.trig_src = UI_SRC_EXT;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sent.level == 0 && ui_level_volts(&u, sent.level) == 0 && ui_slopes(&u) == 3 && ui_trig_cpls(&u) == 5);
	ui_knob(&u, "LEVEL", 1);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 0.005) < 1e-6);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 1.2) < 1e-6);
	ui_knob(&u, "LEVEL", -1200);
	CHECK(fabs(ui_level_volts(&u, sent.level) + 1.2) < 1e-6);
	UI_SRC(u.s).slope = UI_SLOPE_WINDOW;
	ui_window_turn(&u, -1000);
	CHECK(ui_window(&u) && fabs((double)UI_SRC(u.s).window_div * ui_src_vdiv(&u) - 0.1) < 1e-6);
	ui_window_turn(&u, 1);						/* at the end there is no room for more */
	CHECK(fabs((double)UI_SRC(u.s).window_div * ui_src_vdiv(&u) - 0.1) < 1e-6 && fabs(ui_level_volts(&u, sent.level) + 1.1) < 1e-6);
	ui_knob(&u, "LEVEL", 1);
	ui_window_turn(&u, 1);
	CHECK(fabs((double)UI_SRC(u.s).window_div * ui_src_vdiv(&u) - 0.105) < 1e-6 && fabs(ui_level_volts(&u, sent.level) + 1.095) < 1e-6);
	/* behind the divider, with settings of its own */
	ui_trig_src_next(&u);
	CHECK(sent.src == UI_SRC_EXT5 && sent.level == 0 && sent.slope == 0);
	ui_knob(&u, "LEVEL", 2);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 0.05) < 1e-6);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 6) < 1e-6 && ui_level_pos(&u, 1) == 1);
	/* the mains: a slope, and nothing else */
	ui_trig_src_next(&u);
	n = sent.n;
	ui_knob(&u, "LEVEL", 10);
	CHECK(sent.src == UI_SRC_LINE && sent.n == n && sent.level == 0 && ui_slopes(&u) == 2 && ui_trig_cpls(&u) == 1 && u.message[0] != 0);
	ui_trig_cpl_next(&u);
	CHECK(sent.cpl == UI_TCPL_DC && ui_level_volts(&u, 3) == 0);
	ui_slope_next(&u);
	CHECK(sent.slope == 1);
	/* a SMART trigger has no use for it */
	u.active_ch = 2;
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	CHECK(sent.src == 2 && sent.type == UI_TRIG_WIDTH && ui_trig_srcs(&u) == 6);
	for (i = 0; i < 4; i++)
		ui_trig_src_next(&u);
	CHECK(sent.src == 0);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	/* 50 ohm, and the adapter's word that it was too much; not from a frame of before */
	ui_ext50_set(&u, true);
	CHECK(sent.ext50 == 1 && u.s.ext50);
	memset(h, 0, sizeof(*h));
	for (i = 0; i < 4; i++)
		h->ch[i].counts_per_div = 32;
	CHECK(ui_front_end(&u, h, true) == 0 && u.s.ext50);
	h->ch[1].flags = WAVE_CH_EXT_OVERLOAD;
	CHECK(ui_front_end(&u, h, true) == 0);
	h->ch[1].flags = 0;
	h->ch[0].flags = WAVE_CH_EXT_OVERLOAD;
	CHECK(ui_front_end(&u, h, false) == 0 && u.s.ext50);
	CHECK(ui_front_end(&u, h, true) == 1u << UI_SRC_EXT && !u.s.ext50 && ui_front_end(&u, h, true) == 0);

	wave_sim_init(&w);
	wave_sim_vert(&w, 1, &u.s.ch[1]);
	wave_sim_timebase(&w, 4, 500);
	wave_sim_trigger(&w, UI_SRC_EXT, 0, UI_TCPL_DC, 0);
	wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_TIMEOUT && h->trig_src == 5 && isnan(h->trig_level_div));	/* nothing there */
	w.ext = (struct wave_sim_own){ WAVE_SIM_SINE, 1003, 0, -1, 1, 0 };
	for (k = 0; k < (int)(sizeof(ext) / sizeof(ext[0])); k++) {
		wave_sim_trigger(&w, ext[k].src, k % 2, UI_TCPL_DC, ext[k].volts / (float)(ext[k].src == UI_SRC_EXT ? UI_EXT_VDIV : UI_EXT5_VDIV));
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
		CHECK(h->status == (ext[k].trig ? WAVE_ST_TRIGGERED : WAVE_ST_TIMEOUT) && h->trig_src == 5);
		CHECK(!ext[k].trig || fabs(sin(2 * M_PI * (w.tc[0] * 1003 + 0.7)) - (double)ext[k].volts) < 1e-3);
	}
	/* the mains triggers, and channel 2 is somewhere else each time; a sequence has its periods */
	wave_sim_trigger(&w, UI_SRC_LINE, 0, UI_TCPL_DC, 0);
	for (i = moved = 0; i < 20; i++) {
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
		CHECK(h->status == WAVE_ST_TRIGGERED && h->trig_src == 6);
		const float now = ((const int8_t *)(h + 1))[250];

		moved += i > 0 && fabsf(now - first) > 5;
		first = now;
	}
	CHECK(moved >= 3);
	wave_sim_sequence(&w, 50, 1);
	req.flags = WAVE_REQ_SEQ;
	for (i = 0; i < 100 && w.seq_done < 50; i++)
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(w.seq_done == 50);
	for (i = 1, k = 0; i < 50; i++)
		k += fabs(remainder((w.seq_t[i] - w.seq_t[i - 1]) * 59.98, 1)) > 1e-6 || w.seq_t[i] <= w.seq_t[i - 1];
	CHECK(k == 0);
}

/* the slope Window: where it is offered, its size and its level; and the simulator's triggers, both ways out of it */
void test_ui_window(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	const int8_t *d = (const int8_t *)(h + 1);
	struct window_sent sent = { .u = &u };
	struct ui_host host = { .ctx = &sent, .trigger = window_host, NULL };
	struct wave_req req = { .points = 500, .ch_mask = 2, .trig_pct = 50, .timeout_ms = 1 };
	/* level, size; the ways out a sine of 2 divisions either way takes */
	static const struct { float level, size; bool up, down; } way[] = {
		{ 0, 1, true, true }, { 0.5f, 1, true, true }, { 1.5f, 1, false, true }, { -1.5f, 1, true, false }, { 0, 2.5f, false, false },
		{ 3.5f, 1, false, false }, { -1, 0.5f, true, true },
	};
	int i, k, up, down, bad;

	ui_init(&u, &host);
	u.smart_ok = true;
	CHECK(ui_slopes(&u) == 2);				/* not without window_ok */
	ui_slope_next(&u);
	CHECK(sent.slope == 1);
	ui_slope_next(&u);
	CHECK(sent.slope == 0 && !ui_window(&u));
	u.window_ok = true;
	CHECK(ui_slopes(&u) == 3);
	ui_slope_next(&u);
	ui_slope_next(&u);
	CHECK(sent.slope == UI_SLOPE_WINDOW && ui_window(&u) && sent.level == 0.5f && sent.window == 1);
	ui_window_turn(&u, 5);
	CHECK(fabsf(sent.window - 1.2f) < 1e-4f && sent.level == 0.5f);
	ui_window_turn(&u, -1000);
	CHECK(sent.window == UI_WINDOW_MIN);
	ui_window_turn(&u, 1000);
	CHECK(fabsf(sent.window - 4.3f) < 1e-4f);
	ui_knob(&u, "LEVEL", 10);				/* no room left: it stays where it is */
	CHECK(fabsf(sent.level - 0.5f) < 1e-4f && fabsf(sent.window - 4.3f) < 1e-4f);
	ui_window_turn(&u, -1000);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(fabsf(sent.level - 4.4f) < 1e-4f && sent.window == UI_WINDOW_MIN);
	ui_knob(&u, "LEVEL", -1000);
	CHECK(fabsf(sent.level + 4.4f) < 1e-4f);
	/* each source its own; HF has the rising slope alone, a SMART trigger two */
	u.s.trig_src = 3;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sent.slope == 0 && !ui_window(&u) && UI_SRC(u.s).window_div == 1);
	UI_SRC(u.s).slope = UI_SLOPE_WINDOW;
	for (i = 0; i < 3; i++)
		ui_trig_cpl_next(&u);
	CHECK(sent.cpl == UI_TCPL_HFREJ && sent.slope == UI_SLOPE_WINDOW);
	ui_trig_cpl_next(&u);
	CHECK(sent.cpl == UI_TCPL_HF && sent.slope == 0 && ui_slopes(&u) == 1);
	ui_slope_next(&u);
	CHECK(sent.slope == 0);
	ui_trig_cpl_next(&u);
	UI_SRC(u.s).slope = UI_SLOPE_WINDOW;
	ui_trig_type_set(&u, UI_TRIG_RUNT);
	CHECK(sent.slope == 0 && ui_slopes(&u) == 2 && !ui_window(&u));

	wave_sim_init(&w);
	wave_sim_vert(&w, 1, &u.s.ch[1]);
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_SINE, 1e4, 0, -1, 1, 0 };	/* 500 mV/div */
	wave_sim_timebase(&w, 100, 500);
	for (k = 0; k < (int)(sizeof(way) / sizeof(way[0])); k++) {
		wave_sim_window(&w, way[k].size);
		wave_sim_trigger(&w, 1, UI_SLOPE_WINDOW, UI_TCPL_DC, way[k].level);
		for (i = up = down = bad = 0; i < 40; i++) {
			wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
			if (!(h->status & WAVE_ST_TRIGGERED))
				continue;
			const int p = (int)h->trig_pos;
			const bool rises = d[p + 20] > d[p - 20];	/* a quarter of a count a point */
			const float at = (d[p] + (h->trig_pos - p) * (d[p + 1] - d[p])) / h->ch[1].counts_per_div;

			up += rises;
			down += !rises;
			bad += h->trig_slope != WAVE_SLOPE_WINDOW || fabsf(at - way[k].level - (rises ? way[k].size : -way[k].size)) > 0.1f;
		}
		CHECK((up > 5) == way[k].up && (down > 5) == way[k].down && bad == 0 && up + down == (way[k].up || way[k].down ? 40 : 0));
	}
	wave_sim_window(&w, 1);
	wave_sim_trigger(&w, 1, UI_SLOPE_WINDOW, UI_TCPL_DC, 0);
	wave_sim_sequence(&w, 50, 1);
	req.flags = WAVE_REQ_SEQ;
	for (i = 0; i < 100 && w.seq_done < 50; i++)
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(w.seq_done == 50);
	for (i = 1, bad = 0; i < 50; i++)
		bad += w.seq_t[i] <= w.seq_t[i - 1];
	CHECK(bad == 0);
}

void test_ui_hold(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct hold_sent sent = { -1, -1, 0 };
	struct ui_host host = { .ctx = &sent, .holdoff = hold_host, NULL };
	struct wave_req req = { .points = 500, .ch_mask = 2, .trig_pct = 50, .timeout_ms = 1, .flags = WAVE_REQ_SEQ };
	double period, t;
	int i, k, bad = 0;

	ui_init(&u, &host);
	ui_apply_all(&u);
	CHECK(sent.n == 0 && ui_hold(&u) == UI_HOLD_OFF);	/* not without hold_ok */
	u.hold_ok = u.smart_ok = true;
	ui_apply_all(&u);
	CHECK(sent.n > 0 && sent.s == 0 && sent.events == 0);
	k = sent.n;
	ui_hold_turn(&u, 5);
	CHECK(sent.n == k);				/* Off has no value */
	ui_hold_next(&u);
	CHECK(ui_hold(&u) == UI_HOLD_TIME && sent.s == 1e-6 && sent.events == 0);
	ui_hold_turn(&u, -1);
	CHECK(fabs(sent.s - 999e-9) < 1e-15);
	ui_hold_turn(&u, 1);
	ui_hold_turn(&u, 1);
	CHECK(fabs(sent.s - 1.01e-6) < 1e-15);
	for (i = 0; i < 3000; i++)
		ui_hold_turn(&u, -1);
	CHECK(fabs(sent.s - 2e-9) < 1e-15);
	for (i = 0; i < 2000; i++)
		ui_hold_turn(&u, 4);
	CHECK(sent.s == 20);
	ui_hold_next(&u);
	CHECK(ui_hold(&u) == UI_HOLD_EVENTS && sent.s == 0 && sent.events == 1);
	ui_hold_turn(&u, -3);
	CHECK(sent.events == 1);
	for (i = 1; i < 1100; i++) {			/* every number up to 1000, then the third digit */
		k = sent.events;
		ui_hold_turn(&u, 1);
		bad += sent.events != k + (k < 1000 ? 1 : 10);
	}
	CHECK(bad == 0 && sent.events == 2000);
	for (i = 0; i < 2000; i++)
		ui_hold_turn(&u, 4);
	CHECK(sent.events == UI_HOLD_EVENTS_MAX);
	/* a SMART trigger has none, and the edge its own again */
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	CHECK(ui_hold(&u) == UI_HOLD_OFF && sent.s == 0 && sent.events == 0);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	CHECK(sent.events == UI_HOLD_EVENTS_MAX);
	ui_hold_next(&u);
	CHECK(ui_hold(&u) == UI_HOLD_OFF && sent.events == 0 && u.s.hold_n == UI_HOLD_EVENTS_MAX);

	/* level and slope */
	u.s.trig_src = 0;
	ui_knob(&u, "LEVEL", 5);
	UI_SRC(u.s).slope = 1;
	t = UI_SRC(u.s).level_div;
	u.s.trig_src = 2;
	CHECK(UI_SRC(u.s).level_div == 0.5f && UI_SRC(u.s).slope == 0 && t > 0.6);
	ui_knob(&u, "LEVEL", -5);
	CHECK(u.s.trig_in[0].level_div == (float)t && u.s.trig_in[0].slope == 1 && u.s.trig_in[2].level_div < 0.4f);

	/* the triggers of a sequence: n + 1 periods apart or a multiple; or no closer than the time */
	for (k = 0; k < 2; k++) {
		wave_sim_init(&w);
		wave_sim_vert(&w, 1, &u.s.ch[1]);
		w.own[1] = (struct wave_sim_own){ WAVE_SIM_SINE, 1e4, 0, -1, 1, 0 };
		wave_sim_trigger(&w, 1, 0, UI_TCPL_DC, 0);
		wave_sim_holdoff(&w, k == 0 ? 0 : 3.35e-3, k == 0 ? 36 : 0);
		wave_sim_timebase(&w, 100, 500);
		wave_sim_sequence(&w, 50, 1);
		for (i = 0; i < 50 && w.seq_done < 50; i++)
			wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
		CHECK(w.seq_done == 50);
		for (i = 1, bad = 0; i < 50; i++) {
			period = (w.seq_t[i] - w.seq_t[i - 1]) * 1e4;
			bad += fabs(period - round(period)) > 1e-3 || (k == 0 ? (int)round(period) % 37 != 0 : period < 33.5) || period < 0.5;
		}
		CHECK(bad == 0);
	}
}

void test_ui_auto_rest(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, wave_sim_smart, wave_sim_holdoff, NULL };
	struct ui_settings was;
	struct wave_req req, old;
	uint32_t fresh;
	size_t n;
	int i, k, turns;

	/* the 93xx: no records to choose, 25 counts a division, 5 V/div, no extremes from the adapter to be sure of */
	wave_sim_init(&w);
	ui_init(&u, &host);
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_PULSE, 1e3, 0.5, 0, 1, 1e-3 };
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = i == 1;
	ui_apply_all(&u);
	CHECK(auto_run(&u, &w) > 0 && auto_wrong(&u, &w, 1, true) == NULL);

	/* all four: the lowest one with a signal is the source; one with DC shows its level, one with nothing stays */
	wave_sim_init(&w);
	ui_init(&u, &host);
	u.tdiv_min = 0;
	u.sample_min_ns = 0.5;
	u.range_max = UI_RANGES - 1;
	u.rec_max = 2000000;
	u.comb_ok = u.ris_ok = u.seq_ok = u.smart_ok = u.var_ok = true;
	w.cpd = 32;
	w.own[0] = (struct wave_sim_own){ WAVE_SIM_PULSE, 1, 1, 5, 5, 1e-3 };		/* 5 V */
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_PULSE, 1, 1, 0, 0, 0.17e-3 };	/* nothing */
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_SINE, 2e4, 0, -0.3, 0.3, 1e-3 };
	w.own[3] = (struct wave_sim_own){ WAVE_SIM_PULSE, 3e6, 0.4, 0, 3.3, 1e-2 };
	u.s.ch[1].range = 3;
	u.s.ch[1].offset_div = 1.2f;
	u.s.ch[1].var_vdiv = 0.03f;
	u.s.ris = true;
	u.s.trig_in[1].cpl = UI_TCPL_LFREJ;
	u.s.trig_in[2].cpl = UI_TCPL_HFREJ;
	u.s.chan_use = UI_USE_1;				/* channel 2 alone: the others would have no trace */
	ui_apply_all(&u);
	CHECK(auto_run(&u, &w) > 0);
	CHECK(auto_wrong(&u, &w, 2, true) == NULL && auto_wrong(&u, &w, 3, false) == NULL);
	CHECK(u.s.trig_in[2].cpl == UI_TCPL_DC && w.trig_cpl == UI_TCPL_DC && u.s.trig_in[1].cpl == UI_TCPL_LFREJ);
	CHECK(ui_vdiv_bnc(&u.s.ch[0]) == 2.0 && u.s.ch[0].offset_div == 0);
	CHECK(u.s.ch[1].range == 3 && u.s.ch[1].offset_div == 1.2f && u.s.ch[1].var_vdiv == 0.03f && w.ch[1].var_vdiv == 0.03f);
	CHECK(u.s.ris && u.s.chan_use == UI_USE_AUTO && strstr(u.message, "channel 3, about 20 kHz") != NULL);

	/* none is on: all of them */
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = false;
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[0].on && u.s.ch[1].on && u.s.ch[2].on && u.s.ch[3].on && u.s.trig_src == 2);

	/* from the external input and the mains: the channel found is the source, and without a signal all is as it was */
	for (i = UI_SRC_EXT; i < UI_SOURCES; i++) {
		u.ext_ok = true;
		u.s.trig_src = i;
		ui_changed(&u, UI_CHG_TRIGGER, 0);
		CHECK(w.trig_src == i && auto_run(&u, &w) > 0 && u.s.trig_src == 2 && w.trig_src == 2 && auto_wrong(&u, &w, 2, true) == NULL);
		u.s.trig_src = i;
		ui_changed(&u, UI_CHG_TRIGGER, 0);
		for (k = 0; k < 4; k++)
			u.s.ch[k].on = k == 1;
		CHECK(auto_run(&u, &w) > 0 && u.s.trig_src == i && w.trig_src == i && strstr(u.message, "no signal found") != NULL);
		for (k = 0; k < 4; k++)
			u.s.ch[k].on = true;
	}
	u.s.trig_src = 2;
	ui_changed(&u, UI_CHG_TRIGGER, 0);

	/* only those that are on: a DC level is shown, the rest is as it was */
	u.s.ch[2].on = u.s.ch[3].on = false;
	u.s.tdiv = 14;
	u.s.trig_pct = 30;
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).slope = 1;
	u.s.ch[0].range = 0;
	was = u.s;
	CHECK(auto_run(&u, &w) > 0 && strstr(u.message, "DC") != NULL && ui_vdiv_bnc(&u.s.ch[0]) == 2.0);
	was.ch[0] = u.s.ch[0];
	CHECK(memcmp(&u.s, &was, sizeof(was)) == 0);

	/* nothing at all: everything as it was, also a stopped trace */
	u.s.ch[0].on = false;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	for (k = 0; k < 2; k++) {
		u.s.trig_mode = k ? UI_TRIG_STOP : UI_TRIG_SINGLE;
		u.single_done = k == 0;
		was = u.s;
		fresh = u.fresh;
		CHECK(!ui_next_request(&u, &req) && auto_run(&u, &w) > 0);
		CHECK(strstr(u.message, "no signal found") != NULL && memcmp(&u.s, &was, sizeof(was)) == 0);
		CHECK(!ui_next_request(&u, &req) && u.fresh == fresh);
	}

	/* a key or a knob stops it at any moment, with the settings from before; the frame on its way is not shown */
	u.s.ch[2].on = true;
	u.s.trig_mode = UI_TRIG_STOP;
	was = u.s;
	for (turns = 0; turns < 40; turns++) {
		ui_key(&u, "AUTO SETUP");
		for (i = 0; i < turns && ui_auto_running(&u); i++)
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
		if (!ui_auto_running(&u))
			break;
		CHECK(ui_next_request(&u, &req));
		fresh = u.fresh;
		if (turns & 1)
			ui_knob(&u, "MENU KNOB 1", 1);
		else
			ui_key(&u, "RETURN");
		CHECK(!ui_auto_running(&u) && memcmp(&u.s, &was, sizeof(was)) == 0);
		CHECK(w.ch[2].range == was.ch[2].range && w.ch[2].offset_div == was.ch[2].offset_div);
		n = wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
		CHECK(n > sizeof(struct wave_hdr));
		ui_frame(&u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
		CHECK(u.fresh == fresh && !ui_next_request(&u, &req));
	}
	CHECK(turns >= 8 && turns < 30);

	/* a frame from before it counts for nothing, and it waits for settings on their way; its own key does not stop it */
	u.s = was;
	u.s.trig_mode = UI_TRIG_AUTO;
	ui_apply_all(&u);
	CHECK(ui_next_request(&u, &old));
	n = wave_sim_frame(&w, &old, 0, frame, sizeof(frame));
	fresh = u.fresh;
	ui_key(&u, "AUTO SETUP");
	ui_frame(&u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
	CHECK(u.as.step == 0 && u.fresh == fresh);
	u.busy = true;
	CHECK(!ui_next_request(&u, &req));
	u.busy = false;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && u.as.step == 1);
	ui_key(&u, "AUTO SETUP");
	CHECK(ui_auto_running(&u) && u.as.step == 1);
	/* the adapter without a record, for good: it gives up */
	((struct wave_hdr *)frame)->status = WAVE_ST_ERROR;
	for (i = 0; ui_auto_running(&u) && i < 100; i++) {
		CHECK(ui_next_request(&u, &req));
		ui_frame(&u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
	}
	CHECK(i < 100 && strstr(u.message, "stopped") != NULL && u.s.tdiv == was.tdiv);

	/* the signal goes away before its period is known: V/div as found, the time base from before */
	ui_key(&u, "AUTO SETUP");
	while (u.as.phase == UI_AUTO_LEVELS)
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	w.own[2] = w.own[1];
	w.tc_stale = true;
	for (i = 0; ui_auto_running(&u) && i < 10; i++)
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	CHECK(!ui_auto_running(&u) && strstr(u.message, "no trigger") != NULL && u.s.tdiv == was.tdiv && u.s.trig_src == 2);

	/* pulses too short for the samples of a record with two of them: shown, without a wrong frequency; and a slow signal */
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_PULSE, 500, 25e-9 * 500, 0, 5, 1e-3 };
	u.s.trig_src = 2;
	UI_SRC(u.s).level_div = 0.5f;
	u.s.trig_mode = UI_TRIG_AUTO;
	CHECK(auto_run(&u, &w) > 0 && strstr(u.message, "channel 3, single pulses") != NULL && fabs(ui_tdiv_s(&u) - 10e-9) < 1e-12);
	CHECK(ui_vdiv_bnc(&u.s.ch[2]) == 1.0 && UI_SRC(u.s).slope == 0);
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_SINE, 1.5, 0, -2, 2, 1e-3 };
	i = auto_run(&u, &w);
	CHECK(i > 0 && strstr(u.message, "channel 3, slow signal") != NULL && ui_tdiv_s(&u) == 50e-3);

	/* 50 ohm stays and has 1 V/div at most, a grounded input opens, a FET probe has its own ranges */
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_SINE, 2e4, 0, -3.9, 3.9, 1e-3 };
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[2].coupling == WAVE_CPL_DC50 && u.s.ch[2].range == UI_RANGE_50);
	w.own[2].lo = -0.2;
	w.own[2].hi = 0.2;
	ui_coupling_set(&u, 2, WAVE_CPL_GND);
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[2].coupling == WAVE_CPL_DC1M && auto_wrong(&u, &w, 2, true) == NULL);
	ui_fet_set(&u, 2, &(struct ui_fet){ true, true, 10, 0.5f, 2.0f });
	w.own[2].lo += 1.7;				/* at the BNC: within the probe's 2 V of offset */
	w.own[2].hi += 1.7;
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[2].range == 5 && fabsf(u.s.ch[2].offset_div + 17) < 0.03f && u.s.ch[2].probe == 10);
}

void test_ui_coupling(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
	struct wave_hdr *h = (struct wave_hdr *)frame;
	const int8_t *d;
	struct wave_req req;
	struct ui_channel *c, was;
	unsigned bad;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.range_max = UI_RANGES - 1;
	u.var_ok = true;
	ui_apply_all(&u);
	u.active_ch = 2;
	c = &u.s.ch[2];
	/* 50 ohm: 1 V at the BNC at most, by the range, VAR and the knob */
	ui_knob(&u, "VOLTS/DIV", -100);
	CHECK(c->range == 11);
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(c->range == UI_RANGE_50 && ui_vdiv_bnc(c) == 1.0 && w.ch[2].coupling == WAVE_CPL_DC50 && w.ch[2].range == UI_RANGE_50);
	ui_knob(&u, "VOLTS/DIV", -3);
	CHECK(c->range == UI_RANGE_50);
	ui_key(&u, "VAR");
	ui_knob(&u, "VOLTS/DIV", -100);
	CHECK(c->var_vdiv == 1.0f);
	ui_knob(&u, "VOLTS/DIV", 10);
	was = *c;
	ui_coupling_set(&u, 2, WAVE_CPL_GND);
	CHECK(c->var_vdiv == was.var_vdiv && c->range == was.range);
	ui_knob(&u, "VOLTS/DIV", -200);
	CHECK(c->var_vdiv == 10.0f);
	ui_key(&u, "VAR");
	CHECK(c->range == 11);
	/* Grounded: a line at the offset */
	c->offset_div = 1.5f;
	ui_coupling_set(&u, 2, WAVE_CPL_GND);
	wave_req_init(&req);
	req.flags = WAVE_REQ_FORCE;
	req.points = 100;
	req.ch_mask = 4;
	CHECK(wave_sim_frame(&w, &req, 0, frame, sizeof(frame)) > 0 && h->ch_mask == 4 && h->ch[2].coupling == WAVE_CPL_GND);
	d = (const int8_t *)(frame + sizeof(*h));
	for (bad = 0, i = 0; i < 100; i++)
		bad += fabs(d[i] - 1.5 * (double)h->ch[2].counts_per_div) > 3;
	CHECK(bad == 0);

	/* the attenuation: at the tip only; the BNC and the adapter stay as they are */
	c->range = 4;
	c->var_vdiv = 0;
	CHECK(ui_atten(c) == 1);
	ui_atten_step(&u, 2, -1);
	CHECK(ui_atten(c) == 1);
	ui_atten_step(&u, 2, 3);
	CHECK(ui_atten(c) == 10 && ui_vdiv(c) == 10 * ui_vdiv_bnc(c) && fabs(ui_vdiv_bnc(c) - 0.05) < 1e-6);
	ui_atten_step(&u, 2, 100);
	CHECK(ui_atten(c) == 10000);
	ui_atten_step(&u, 2, -9);
	CHECK(ui_atten(c) == 10);
	ui_changed(&u, UI_CHG_VERT, 2);
	CHECK(ui_vdiv_bnc(&w.ch[2]) == ui_vdiv_bnc(c));
	wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(h->ch[2].volts_per_div == 0.05f);
	/* a ring goes before what is chosen, and gives it back */
	for (i = 0; i < 4; i++)
		h->ch[i].counts_per_div = 32;
	h->ch[2].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_X100 << 4;
	h->ch[1].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_X10 << 4;
	h->ch[0].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_NONE << 4;
	h->ch[3].flags = WAVE_CH_SET | WAVE_CH_PROBE | (unsigned)WAVE_PR_SHORT << 4;
	CHECK(ui_front_end(&u, h, true) == 0);
	CHECK(ui_atten(c) == 100 && ui_atten(&u.s.ch[1]) == 10 && u.s.ch[0].probe == 0 && u.s.ch[3].probe == 0);
	ui_atten_step(&u, 2, 1);
	CHECK(c->atten == 10 && ui_atten(c) == 100);
	h->ch[2].counts_per_div = 0;		/* an answer without the channels: nothing new */
	h->ch[2].flags = 0;
	h->ch[1].flags = WAVE_CH_SET;
	CHECK(ui_front_end(&u, h, true) == 0 && ui_atten(c) == 100 && u.s.ch[1].probe == 0);
	h->ch[2].counts_per_div = 32;
	CHECK(ui_front_end(&u, h, true) == 0 && c->probe == 0 && ui_atten(c) == 10);

	/* a FET probe: its ring, then what it is; its V/div limit, its couplings; and its end */
	{
		static const struct ui_fet ap = { true, true, 10, 0.1f, 2 }, dc = { true, false, 10, 0, 0 };

		h->ch[2].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_BUS << 4;
		CHECK(ui_front_end(&u, h, true) == 0 && c->probe == 0 && ui_atten(c) == 10);
		c->range = 9;
		c->atten = 0;
		ui_coupling_set(&u, 2, WAVE_CPL_DC50);
		ui_fet_set(&u, 2, &ap);
		CHECK(ui_atten(c) == 10 && c->coupling == WAVE_CPL_DC1M && c->range == 5 && fabs(ui_vdiv(c) - 1) < 1e-6);
		CHECK(w.ch[2].coupling == WAVE_CPL_DC1M && w.ch[2].range == 5);
		ui_knob(&u, "VOLTS/DIV", -3);
		CHECK(c->range == 5);
		/* its offset: -5 V at 1 V/div, kept in volts down to 20 mV/div, by VAR too, and its limit of 20 V */
		c->offset_div = -5;
		ui_knob(&u, "VOLTS/DIV", 100);
		CHECK(c->range == 0 && fabsf(c->offset_div + 250) < 1e-3f && w.ch[2].offset_div == c->offset_div);
		ui_knob(&u, "OFFSET", 25);
		CHECK(fabsf(c->offset_div + 249) < 1e-3f);
		ui_key(&u, "VAR");
		ui_knob(&u, "VOLTS/DIV", -40);
		CHECK(c->var_vdiv > 0.003f && fabs(c->offset_div * ui_vdiv(c) + 4.98) < 1e-4);
		ui_key(&u, "VAR");
		CHECK(c->var_vdiv == 0 && fabs(c->offset_div * ui_vdiv(c) + 4.98) < 1e-4);
		ui_knob(&u, "OFFSET", -1000000);
		CHECK(fabs(c->offset_div * ui_vdiv(c) + 20) < 1e-3);
		ui_knob(&u, "VOLTS/DIV", -100);
		CHECK(c->range == 5 && fabsf(c->offset_div + 20) < 1e-3f);
		/* a trigger level is the source's voltage, unless the coupling takes the offset away */
		i = u.s.trig_src;
		u.s.trig_src = 2;
		c->offset_div = -5;
		CHECK(fabs(ui_level_volts(&u, 0.5f) - 5.5) < 1e-6);
		CHECK(ui_level_pos(&u, 0.5f) == 0.5f);
		u.s.trig_in[2].cpl = UI_TCPL_AC;
		CHECK(fabs(ui_level_volts(&u, 0.5f) - 0.5) < 1e-6 && ui_level_pos(&u, 0.5f) == -4.5f);
		u.s.trig_in[2].cpl = UI_TCPL_DC;
		u.s.trig_src = i;
		c->offset_div = -20;
		ui_coupling_set(&u, 2, WAVE_CPL_AC1M);
		CHECK(c->coupling == WAVE_CPL_AC1M);
		CHECK(ui_front_end(&u, h, true) == 0 && ui_atten(c) == 10 && u.fet[2].on);
		h->ch[2].flags |= WAVE_CH_OVERLOAD;
		CHECK(ui_front_end(&u, h, false) == 0 && ui_front_end(&u, h, true) == 4 && c->coupling == WAVE_CPL_GND);
		CHECK(ui_front_end(&u, h, true) == 0);
		h->ch[2].flags &= (uint8_t)~WAVE_CH_OVERLOAD;
		ui_fet_set(&u, 2, &dc);
		ui_coupling_set(&u, 2, WAVE_CPL_AC1M);
		CHECK(c->coupling == WAVE_CPL_DC1M);
		ui_knob(&u, "VOLTS/DIV", -100);
		CHECK(c->range == UI_RANGE_50);
		h->ch[2].flags = WAVE_CH_SET | WAVE_CH_PROBE;
		c->offset_div = -15;		/* more than the input alone can: its limit, and the adapter hears of it */
		CHECK(ui_front_end(&u, h, true) == 0 && !u.fet[2].on && c->probe == 0 && ui_atten(c) == 1);
		CHECK(c->offset_div == -10 && w.ch[2].offset_div == -10);
		c->offset_div = 2;		/* without a probe the divisions stay */
		ui_knob(&u, "VOLTS/DIV", 1);
		CHECK(c->offset_div == 2);
		ui_knob(&u, "VOLTS/DIV", -100);
		CHECK(c->range == 11);
		u.overload = 0;
		c->atten = 10;
	}

	/* ECL, TTL, and back; through the x10 probe */
	c->range = 5;
	c->var_vdiv = 0;
	c->offset_div = -0.5f;
	c->coupling = WAVE_CPL_AC1M;
	was = *c;
	CHECK(ui_preset(&u, 2) == UI_PRESET_NORMAL);
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_ECL && fabs(ui_vdiv(c) - 0.2) < 1e-6 && c->var_vdiv == 0 && c->range == 3 &&
	    fabsf(c->offset_div - 6.25f) < 1e-4f && c->coupling == WAVE_CPL_DC1M && w.ch[2].range == 3);
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_TTL && fabs(ui_vdiv(c) - 1) < 1e-6 && c->range == 5 && fabsf(c->offset_div + 3) < 1e-4f);
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_NORMAL && memcmp(c, &was, sizeof(was)) == 0);
	ui_preset_next(&u, 2);
	ui_knob(&u, "OFFSET", 5);		/* by hand: NORMAL again, and the next press is ECL */
	CHECK(ui_preset(&u, 2) == UI_PRESET_NORMAL);
	was = *c;
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_ECL && fabsf(c->offset_div - 6.25f) < 1e-4f);
	ui_preset_next(&u, 2);
	ui_preset_next(&u, 2);
	CHECK(memcmp(c, &was, sizeof(was)) == 0);
	c->atten = 5;				/* 40 mV at the BNC: VAR */
	ui_preset_next(&u, 2);
	CHECK(fabs(ui_vdiv(c) - 0.2) < 1e-6 && fabsf(c->var_vdiv - 0.04f) < 1e-7f && c->range == 3);
	c->atten = 1000;			/* 0.2 mV: the most sensitive range */
	ui_preset_next(&u, 2);
	ui_preset_next(&u, 2);
	ui_preset_next(&u, 2);
	CHECK(c->range == 0 && c->var_vdiv == 0 && fabsf(c->offset_div - 1.25f / 2) < 1e-4f);

	/* an overload: only of 50 ohm, and only from a frame of the settings of now */
	c->atten = 0;
	h->ch[2].flags = WAVE_CH_SET | WAVE_CH_OVERLOAD;
	ui_coupling_set(&u, 2, WAVE_CPL_DC1M);
	CHECK(ui_front_end(&u, h, true) == 0 && c->coupling == WAVE_CPL_DC1M && u.overload == 0);
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(ui_front_end(&u, h, false) == 0 && c->coupling == WAVE_CPL_DC50);
	CHECK(ui_front_end(&u, h, true) == 4 && c->coupling == WAVE_CPL_GND && u.overload == 4);
	CHECK(ui_front_end(&u, h, true) == 0 && u.overload == 4);
	ui_coupling_set(&u, 1, WAVE_CPL_AC1M);
	CHECK(u.overload == 4);
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(u.overload == 0);
}

/* VAR: the key, the fine steps, the way back to 1-2-5, the 10 V range of the LC584 */
void test_ui_var(void)
{
	static struct ui u;
	static struct wave_sim w;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
	struct ui_channel *c;
	float v;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	c = &u.s.ch[u.active_ch];
	/* the grid: 2 % steps from 1, 2.5 % from 2, 2 % from 5 */
	CHECK(fabsf(ui_var_step(0.5f, 1) - 0.51f) < 1e-6f && fabsf(ui_var_step(0.5f, -1) - 0.495f) < 1e-6f);
	CHECK(fabsf(ui_var_step(1.0f, 1) - 1.02f) < 1e-6f && fabsf(ui_var_step(1.0f, -1) - 0.99f) < 1e-6f);
	CHECK(fabsf(ui_var_step(2.0f, 1) - 2.05f) < 1e-6f && fabsf(ui_var_step(0.002f, 0) - 0.002f) < 1e-9f);
	for (v = 0.002f, i = 0; v < 10 && i < 1000; i++)
		v = ui_var_step(v, 1);
	CHECK(i == 110 + 3 * 160 && fabsf(v - 10) < 1e-5f);	/* 2 mV to 10 mV, then three decades */
	/* not on a model without it; the 93xx end at 5 V */
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0 && strstr(u.message, "VAR") != NULL);
	ui_knob(&u, "VOLTS/DIV", -10);
	CHECK(c->range == 10 && ui_vdiv(c) == 5.0f);
	/* the LC584: 10 V, and VAR from the range */
	u.range_max = UI_RANGES - 1;
	u.var_ok = true;
	ui_knob(&u, "VOLTS/DIV", -1);
	CHECK(c->range == 11 && ui_vdiv(c) == 10.0f && w.ch[u.active_ch].range == 11);
	ui_knob(&u, "VOLTS/DIV", 4);
	CHECK(c->range == 7 && ui_vdiv(c) == 0.5f);
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0.5f && ui_vdiv(c) == 0.5f);
	ui_knob(&u, "VOLTS/DIV", -3);					/* counter-clockwise: less sensitive */
	CHECK(fabsf(c->var_vdiv - 0.53f) < 1e-6f && c->range == 7 && fabs(ui_vdiv(&w.ch[u.active_ch]) - 0.53) < 1e-6);
	ui_knob(&u, "VOLTS/DIV", -47);
	CHECK(fabsf(c->var_vdiv - 1.0f) < 1e-6f && c->range == 8);
	ui_knob(&u, "VOLTS/DIV", -1000);
	CHECK(c->var_vdiv == 10.0f);
	ui_knob(&u, "VOLTS/DIV", 2000);
	CHECK(c->var_vdiv == 0.002f && c->range == 0);
	/* back to the nearest step: 0.7 is nearer 0.5 than 1 (on a log scale: below sqrt(0.5)) */
	c->var_vdiv = 0.7f;
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0 && c->range == 7);
	c->var_vdiv = 0.72f;
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0 && c->range == 8);
}

void test_ui(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];
	static ui_color px[1024 * 768];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_canvas c;
	struct wave_req req;
	double s;
	uint32_t n;
	size_t len;
	int i, k, hits;
	bool ok;

	wave_sim_init(&w);
	ui_init(&u, &host);
	ui_apply_all(&u);
	/* 500 ns/div: 5 ns per sample, 1000 points on the screen plus the margin of 64 */
	ui_timebase(&u, &s, &n);
	CHECK(s == 5.0 && n == 1072 && w.rec == 1072 && w.sample_ns == 5.0);
	CHECK(ui_next_request(&u, &req) && req.magic == WAVE_REQ_MAGIC && req.points == 1072 && req.ch_mask == 0xf &&
	    req.trig_pct == 50 && (req.flags & WAVE_REQ_AUTO));
	/* faster than 4 ns per sample is not there: 20 ns/div keeps 4 ns */
	for (i = 0; i < 10; i++)
		ui_knob(&u, "TIME/DIV", 1);
	ui_timebase(&u, &s, &n);
	CHECK(ui_tdiv_s(&u) == 20e-9 && s == 4.0 && n == 128 && w.rec == 128);
	/* the LC584's screen goes to 1 ns/div: 20 samples of 2 GS/s and the margin */
	u.tdiv_min = 0;
	u.sample_min_ns = 0.5;
	ui_knob(&u, "TIME/DIV", 10);
	ui_timebase(&u, &s, &n);
	CHECK(ui_tdiv_s(&u) == 1e-9 && s == 0.5 && n == 96 && w.rec == 96);
	u.tdiv_min = 4;
	u.sample_min_ns = 4.0;
	ui_knob(&u, "TIME/DIV", 1);
	CHECK(ui_tdiv_s(&u) == 20e-9);
	ui_knob(&u, "TIME/DIV", -4);
	/* a simulated frame triggers on ch2 at 0.5 div, and the samples cross the level at trig_pos */
	CHECK(ui_next_request(&u, &req));
	len = wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(len == sizeof(struct wave_hdr) + 4u * req.points && (h->status & WAVE_ST_TRIGGERED) && h->ch_mask == 0xf);
	{
		const int8_t *d = (const int8_t *)(frame + sizeof(struct wave_hdr)) + h->points;	/* ch2 */
		int t = (int)floor(h->trig_pos);

		CHECK(t > 0 && t + 1 < h->points && d[t] <= 13 && d[t + 1] >= 12);
	}
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.have_frame && u.frames == 1);
	ui_canvas_init(&c, px, 1024, 768, 1024);
	ui_key(&u, "CHANNEL 2");
	ui_render(&u, &c);
	/* ch2 pixels on the screen */
	for (hits = 0, i = 0; i < 1024 * 768; i++)
		hits += px[i] == UI_RGB(255, 110, 200);
	CHECK(hits > 500);
	write_ppm("build/ui_test.ppm", &c);
	/* single: stops after one triggered frame */
	ui_key(&u, "SNGL");
	CHECK(ui_next_request(&u, &req));
	len = wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(!ui_next_request(&u, &req));
	/* a level above the square: normal mode times out, auto gives a free run */
	ui_key(&u, "NORM");
	for (k = 0; k < 100; k++)
		ui_knob(&u, "LEVEL", 1);
	CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_AUTO));
	wave_sim_frame(&w, &req, 2, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_TIMEOUT);
	ui_key(&u, "AUTO");
	CHECK(ui_next_request(&u, &req));
	wave_sim_frame(&w, &req, 3, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_AUTO);
	/* volts/div clockwise: more sensitive; offset; unknown keys give a notice */
	ui_knob(&u, "VOLTS/DIV", 1);
	CHECK(u.s.ch[1].range == 6 && w.ch[1].range == 6);
	ui_knob(&u, "OFFSET", 25);
	CHECK(fabsf(w.ch[1].offset_div - 1.0f) < 1e-4f);
	ui_key(&u, "MATH SETUP");
	ok = strstr(u.message, "MATH SETUP") != NULL;
	CHECK(ok);
	ui_key(&u, "STOP");
	CHECK(!ui_next_request(&u, &req));
	/* text and clipping stay inside the canvas */
	ui_canvas_init(&c, px, 64, 32, 1024);
	ui_text(&c, &ui_font_8x16, 60, 28, "clipped", UI_RGB(255, 255, 255));
	ui_line(&c, -100, -100, 200, 200, UI_RGB(255, 255, 255));
}

/* "record up to" and the delay (the LC584's screen) */
void test_ui_record(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct lc584_regs r = { 0 };
	struct wave_req req;
	uint32_t rec;
	double s, div;
	int t, k, i;

	memset(&r, 0, sizeof(r));
	r.s2edge = true;
	wave_sim_init(&w);
	ui_init(&u, &host);
	ui_record_step(&u, 3);
	CHECK(u.s.rec == 4);				/* not without rec_max */
	ui_knob(&u, "DELAY", -60);
	CHECK(u.s.trig_pct == 0 && u.s.delay_div == 0);	/* nor a post-trigger delay without delay_ok */
	u.rec_max = 2000000;
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.roll_from_s = 0.1;
	u.delay_ok = true;
	for (t = 0; t < 2 * 31; t++) {
		u.s.tdiv = t / 2;
		u.fine = t & 1;				/* parameters are measured: more points */
		for (k = 0; k < UI_RECORDS; k++) {
			const uint32_t own = ui_records[k] < u.rec_max ? ui_records[k] : u.rec_max;
			const uint32_t max = own < UI_ROLL_REC || !ui_rolling(&u) ? own : UI_ROLL_REC;
			const uint64_t ps = (u.s.rec = k, ui_timebase(&u, &s, &rec), (uint64_t)(s * 1000 + 0.5));
			const int p = ui_points(&u);

			/* a period the instrument has, no more samples than chosen, and no needlessly slow rate */
			CHECK(lc584_rate_best(&r, ps, ps) * 250ull == ps);
			CHECK(ui_samples(&u) <= max * 1.000001 && (s == 0.5 || ui_samples(&u) > max * 0.39));
			CHECK(p >= 16 && p <= WAVE_POINTS_MAX && rec % (uint32_t)p == 0 && rec <= LC584_ACQ_MAX - 1024);
			/* the frame covers the screen with its margin, at 50 to 200 points a division or every sample */
			CHECK(rec >= ui_samples(&u) * 1.019 && (rec == (uint32_t)p || p >= (u.fine ? 2000 : 1000)));
		}
	}
	u.fine = false;
	/* 10 us/div: 10 k = 100 MS/s as before, 100 k = 1 GS/s, 1 M = 2 GS/s; 5 ms/div 1 M = 20 MS/s */
	for (u.s.tdiv = 0; ui_tdiv_s(&u) < 9.9e-6; u.s.tdiv++)
		;
	u.s.rec = 4;
	ui_timebase(&u, &s, &rec);
	CHECK(s == 10 && fabs(ui_samples(&u) - 10000) < 1e-6 && rec == 10240 && ui_points(&u) == 1024);
	ui_record_step(&u, 3);
	CHECK(w.sample_ns == 1 && w.rec == 102400);
	ui_record_step(&u, 9);
	CHECK(ui_records[u.s.rec] == 2000000 && w.sample_ns == 0.5);	/* not the 4 and 8 M of fewer inputs */
	u.rec_max = 100000;				/* a plain A: no further than its memory */
	ui_record_step(&u, 1);
	CHECK(ui_records[u.s.rec] == 100000 && w.sample_ns == 1);
	/* Channel Use: 2 = channels 2 and 3, 1 = channel 2, Automatic by what is shown or needed; twice, four times as much */
	{
		static const struct { uint8_t on, need, in; } a[] = {
			{ 0xf, 0, 0xf }, { 0x7, 0, 0xf }, { 0x3, 0, 0x3 }, { 0x1, 0, 0x1 }, { 0x1, 0x8, 0x9 }, { 0x3, 0x4, 0xf },
			{ 0, 0, 0xf }, { 0, 0x4, 0x4 }, { 0x8, 0x8, 0x8 },
		};
		const int td = u.s.tdiv, rc = u.s.rec;
		unsigned j;

		u.rec_max = 2000000;
		u.s.chan_use = UI_USE_1;
		CHECK(ui_inputs(&u) == 0xf);			/* not without comb_ok */
		u.comb_ok = true;
		CHECK(ui_inputs(&u) == 0x2 && ui_record_max(&u) == 8000000);
		u.s.chan_use = UI_USE_2;
		CHECK(ui_inputs(&u) == 0x6 && ui_record_max(&u) == 4000000);
		u.s.chan_use = UI_USE_4;
		CHECK(ui_inputs(&u) == 0xf);
		u.s.chan_use = UI_USE_AUTO;
		for (j = 0; j < sizeof(a) / sizeof(a[0]); j++) {
			for (i = 0; i < 4; i++)
				u.s.ch[i].on = a[j].on >> i & 1;
			u.need_mask = a[j].need;
			u.s.tdiv = 0;				/* roll has all four */
			CHECK(ui_inputs(&u) == a[j].in);
			r.inputs = a[j].in;
			r.comb = a[j].in == 0xf ? 1 : (a[j].in & (a[j].in - 1)) ? 2 : 4;
			for (t = 0; t < 31; t++) {
				u.s.tdiv = t;
				for (k = 0; k < UI_RECORDS; k++) {
					const unsigned c = ui_rolling(&u) ? 1 : r.comb;
					uint32_t max = ui_records[k] < 2000000 * c ? ui_records[k] : 2000000 * c;

					max = ui_rolling(&u) && max > UI_ROLL_REC ? UI_ROLL_REC : max;
					u.s.rec = k;
					ui_timebase(&u, &s, &rec);
					r.div_n = 0;
					r.comb = (uint8_t)c;
					CHECK(lc584_period_set(&r, (uint64_t)(s * 1000 + 0.5)) == 0);
					CHECK(ui_samples(&u) <= max * 1.000001 && (s == 0.5 / c || ui_samples(&u) > max * 0.39));
					CHECK(rec % (uint32_t)ui_points(&u) == 0 && rec >= ui_samples(&u) * 1.019);
					r.mam_st = MAM_ST_256K;
					CHECK(rec <= lc584_acq_max(&r) - 1024 - 4);
					CHECK(ui_points(&u) >= 16 && ui_points(&u) <= WAVE_POINTS_MAX);
				}
				r.comb = a[j].in == 0xf ? 1 : (a[j].in & (a[j].in - 1)) ? 2 : 4;
			}
		}
		/* a channel switched on goes to the host with the next request, once */
		u.s.tdiv = 0;
		u.need_mask = 0;
		CHECK(ui_next_request(&u, &req) && w.sample_ns == 0.125);
		u.s.ch[0].on = true;
		CHECK(ui_next_request(&u, &req) && w.sample_ns == 0.25 && u.inputs_set == 0x9);
		for (i = 0; i < 4; i++)
			u.s.ch[i].on = true;
		u.comb_ok = false;
		u.s.chan_use = UI_USE_4;
		u.s.tdiv = td;
		u.s.rec = rc;
		ui_apply_all(&u);
	}
	/* DELAY: 1 % steps to the left edge, then post-trigger, slowly first; back the same way; the ends */
	u.s.trig_pct = 2;
	ui_knob(&u, "DELAY", -5);
	CHECK(u.s.trig_pct == 0 && fabs(u.s.delay_div - 0.3) < 1e-9 && fabs(ui_trig_div(&u) + 0.3) < 1e-9);
	ui_knob(&u, "DELAY", -97);
	CHECK(fabs(u.s.delay_div - 10) < 1e-9);
	ui_knob(&u, "DELAY", -5);
	CHECK(fabs(u.s.delay_div - 15) < 1e-9);
	ui_knob(&u, "DELAY", 5 + 100 + 7);
	CHECK(u.s.delay_div == 0 && u.s.trig_pct == 7);
	ui_knob(&u, "DELAY", -1000);
	CHECK(u.s.delay_div == UI_DELAY_MAX && u.s.trig_pct == 0);
	ui_key(&u, "ZERO DELAY");
	CHECK(u.s.delay_div == 0 && ui_trig_div(&u) == 0);
	/* a delayed frame: the trigger lies delay_div before the left edge, and the trace fills the screen */
	ui_apply_all(&u);
	ui_knob(&u, "DELAY", -25);
	w.delay_s = u.s.delay_div * ui_tdiv_s(&u);
	CHECK(ui_next_request(&u, &req));
	wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(h->status & WAVE_ST_TRIGGERED);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	div = ui_tdiv_s(&u) * 1e9 / (h->sample_ns * h->decim);	/* points a division */
	CHECK(fabs(ui_trace_tp(&u) + 2.5 * div) <= 1.01);
	i = h->points;
	CHECK((i - 1 - ui_trace_tp(&u)) / div + ui_trig_div(&u) >= 10);
}
