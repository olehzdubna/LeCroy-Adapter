/*
 * AUTO SETUP (ui.h, docs/20 §7): V/div, offset, trigger and time/div for the signals on the channels that are on. It asks for
 * frames of its own, one after the other, and ui_frame() gives them here; the traces on the screen stay as they were.
 *
 * UI_AUTO_LEVELS: from 2 V/div on, each channel's lowest and highest sample at three time bases, until its V/div fits. With
 * 100 k samples each and their extremes (peak detect), any signal from 10 Hz on with a duty cycle of 0.1 % or more shows in
 * one of them: 100 ms with a sample a us, 1 ms with one each 10 ns, 10 us with one each 0.5 ns.
 * UI_AUTO_TIMES: triggered on the lowest channel with a signal, from 20 ns/div to 20 ms/div until two of its periods' starts
 * are in a record. From fast to slow: what would show as a slower signal at too low a rate is found before.
 */
#include <math.h>
#include <string.h>

#include "ui.h"

#define TDIV_50MS	23
#define RANGE_2V	9
#define REC_100K	7
#define FIT_DIV		6.0	/* a signal takes no more than these divisions, but for the noise */
#define NOISE_COUNTS	2	/* each extreme of 100 k samples is so far outside the signal, or more: less at a lower V/div */
#define SIGNAL_V	5e-3	/* peak to peak at the BNC, the original's limit; less is noise */
#define SIGNAL_DIV	0.5
#define DC_V		10e-3	/* a level worth showing */
#define DC_DIV		3.0
#define OFFSET_MIN	0.3	/* divisions; less is left at 0 */
#define OFFSET_STEP	0.04
#define BAND		0.2	/* of the height, each side of the middle: beyond it an edge counts */
#define PERIODS		2.5	/* on the screen, at least */
#define LONE		100	/* periods this many times the pulse: the pulse is shown, not the periods */
#define PRE_PCT		20
#define TRIG_MS		250
#define FRAMES_MAX	60

static const int8_t level_tdivs[] = { 9, 15, 21 };		/* 1 us, 100 us, 10 ms */
static const int8_t time_tdivs[] = { 4, 7, 10, 13, 16, 19, 22 };	/* 20 ns .. 20 ms */
#define LEVEL_TDIVS	((int)sizeof(level_tdivs))
#define TIME_TDIVS	((int)sizeof(time_tdivs))

bool ui_auto_running(const struct ui *u)
{
	return u->as.phase != UI_AUTO_OFF;
}

static void window(struct ui *u, int tdiv)
{
	u->s.tdiv = tdiv;
	ui_changed(u, UI_CHG_TIMEBASE, 0);
}

/* channel ch as it was, but for what the adapter has said of its input since */
static void channel_back(struct ui *u, int ch)
{
	struct ui_channel *c = &u->s.ch[ch];
	const float probe = c->probe;
	const int last = ui_range_max(u, ch);

	*c = u->as.was.ch[ch];
	c->probe = probe;
	if (u->overload & (1u << ch))
		c->coupling = WAVE_CPL_GND;
	if (c->range > last) {
		c->range = last;
		c->var_vdiv = 0;
	}
}

/* everything as it was but the vertical settings of the channels in keep */
static void settings_back(struct ui *u, unsigned keep)
{
	struct ui_settings s = u->as.was;
	int ch;

	for (ch = 0; ch < UI_CHANNELS; ch++) {
		if (!(keep & (1u << ch)))
			channel_back(u, ch);
		s.ch[ch] = u->s.ch[ch];
	}
	u->s = s;
	u->single_done = u->as.single_done;
	u->as.phase = UI_AUTO_OFF;
	ui_apply_all(u);
}

void ui_auto_stop(struct ui *u)
{
	if (!ui_auto_running(u))
		return;
	settings_back(u, 0);
	ui_notice(u, "AUTO SETUP stopped");
}

void ui_auto_start(struct ui *u)
{
	struct ui_auto *a = &u->as;
	int ch;

	if (ui_auto_running(u))
		return;
	memset(a, 0, sizeof(*a));
	a->was = u->s;
	a->single_done = u->single_done;
	for (ch = 0; ch < UI_CHANNELS; ch++)
		a->todo |= (uint8_t)(u->s.ch[ch].on ? 1u << ch : 0);
	if (a->todo == 0)
		a->todo = 0xf;
	u->s.seq = u->s.ris = false;
	u->s.chan_use = UI_USE_4;
	u->s.rec = REC_100K;
	u->s.delay_div = 0;
	u->s.trig_pct = 50;
	u->s.trig_type = UI_TRIG_EDGE;
	u->s.hold = UI_HOLD_OFF;
	u->s.trig_mode = UI_TRIG_AUTO;
	u->single_done = false;
	for (ch = 0; ch < UI_CHANNELS; ch++) {
		struct ui_channel *c = &u->s.ch[ch];

		if (!(a->todo & (1u << ch)))
			continue;
		c->on = true;
		if (c->coupling == WAVE_CPL_GND)
			c->coupling = WAVE_CPL_DC1M;
		c->range = ui_range_max(u, ch) < RANGE_2V ? ui_range_max(u, ch) : RANGE_2V;
		c->var_vdiv = 0;
		c->offset_div = 0;
		a->lo[ch] = INT8_MAX;
		a->hi[ch] = INT8_MIN;
		ui_changed(u, UI_CHG_VERT, ch);
	}
	a->phase = UI_AUTO_LEVELS;
	ui_changed(u, UI_CHG_TRIGGER, 0);
	window(u, level_tdivs[0]);
	ui_notice(u, "AUTO SETUP ...");
}

bool ui_auto_request(struct ui *u, struct wave_req *req)
{
	struct ui_auto *a = &u->as;
	double s;
	uint32_t n;

	if (u->busy)
		return false;
	ui_timebase(u, &s, &n);
	wave_req_init(req);
	req->points = (uint16_t)ui_points(u);
	req->trig_pct = (uint8_t)u->s.trig_pct;
	req->flags = WAVE_REQ_PEAK;
	if (a->phase == UI_AUTO_LEVELS) {	/* a whole record, triggered or not; FORCE has no extremes */
		req->flags |= WAVE_REQ_AUTO;
		req->ch_mask = a->todo;
		req->timeout_ms = (uint16_t)ceil(1.2 * s * n * 1e-6 + 5);
	} else {
		req->ch_mask = (uint8_t)(1u << u->s.trig_src);
		req->timeout_ms = (uint16_t)ceil(s * n * 1e-6 + TRIG_MS);
	}
	a->asked = true;
	return true;
}

/* channel ch's points in a frame, and its pairs of extremes or NULL */
static const int8_t *frame_channel(const struct wave_hdr *h, const int8_t *data, int ch, const int8_t **pairs)
{
	const unsigned k = wave_ch_count(h->ch_mask & ((1u << ch) - 1));

	*pairs = h->status & WAVE_ST_PEAK ? data + (size_t)wave_ch_count(h->ch_mask) * h->points + (size_t)k * 2 * h->seg : NULL;
	return data + (size_t)k * h->points;
}

static double counts_per_div(const struct wave_ch *w)
{
	return w->counts_per_div > 0 ? w->counts_per_div : UI_COUNTS_PER_DIV;
}

static double clamp_offset(const struct ui *u, int ch, double div)
{
	const double max = ui_offset_max(u, ch);

	return fmin(fmax(div, -max), max);
}

/* the offset, in the knob's steps, that puts v volts into the middle */
static float offset_for(const struct ui *u, int ch, double v)
{
	const double d = -v / ui_vdiv_bnc(&u->s.ch[ch]);

	return fabs(d) < OFFSET_MIN ? 0 : (float)clamp_offset(u, ch, floor(d / OFFSET_STEP + 0.5) * OFFSET_STEP);
}

/* the most sensitive range from r on that has room for need volts around mid */
static int range_for(struct ui *u, int ch, int r, double need, double mid)
{
	struct ui_channel *c = &u->s.ch[ch];
	const int now = c->range, last = ui_range_max(u, ch);

	for (; r < last; r++) {
		c->range = r;
		if (need <= FIT_DIV * ui_ranges[r] && fabs(mid) <= (double)ui_offset_max(u, ch) * ui_ranges[r])
			break;
	}
	c->range = now;
	return r;
}

/* channel ch has its V/div: a signal is centred, a DC level shown with 0 V in the middle, nothing leaves it as it was */
static void channel_done(struct ui *u, int ch, bool signal)
{
	struct ui_auto *a = &u->as;
	struct ui_channel *c = &u->s.ch[ch];
	const double mid = a->mid[ch];

	a->todo &= (uint8_t)~(1u << ch);
	if (signal) {
		a->found |= (uint8_t)(1u << ch);
		c->offset_div = offset_for(u, ch, mid);
	} else if (fabs(mid) >= DC_V) {
		a->levels |= (uint8_t)(1u << ch);
		c->offset_div = 0;
		c->range = range_for(u, ch, 0, fabs(mid) * FIT_DIV / DC_DIV, 0);
	} else {
		channel_back(u, ch);
		c->on = true;
	}
	ui_changed(u, UI_CHG_VERT, ch);
}

/* the next V/div and offset for channel ch by its extremes at these */
static void channel_scale(struct ui *u, int ch, const struct wave_ch *w)
{
	struct ui_auto *a = &u->as;
	struct ui_channel *c = &u->s.ch[ch];
	const double v = ui_ranges[c->range], cpd = counts_per_div(w), lo = (a->lo[ch] / cpd - c->offset_div) * v;
	const double hi = (a->hi[ch] / cpd - c->offset_div) * v;
	const bool below = a->lo[ch] <= -INT8_MAX, above = a->hi[ch] >= INT8_MAX;
	const int last = ui_range_max(u, ch);
	const uint16_t here = (uint16_t)(1u << c->range);
	const bool again = a->clipped[ch] & here;
	int r = c->range;

	a->lo[ch] = INT8_MAX;
	a->hi[ch] = INT8_MIN;
	a->mid[ch] = (lo + hi) / 2;
	a->height[ch] = hi - lo;
	if (below || above) {
		a->clipped[ch] |= here;
		if (r < last) {
			/* the first time it may be the offset alone: this range is still good for another one */
			if (again)
				a->floor[ch] = (uint8_t)(r + 1);
			r = r + 3 < last ? r + 3 : last;
			c->offset_div = 0;
		} else if (again || below == above) {
			channel_done(u, ch, true);		/* too high for any */
			return;
		} else {					/* the end that is there to the edge of the screen, for the other one */
			c->offset_div = (float)clamp_offset(u, ch, below ? DC_DIV - hi / v : -DC_DIV - lo / v);
		}
	} else {
		r = range_for(u, ch, a->floor[ch], hi - lo - 2 * NOISE_COUNTS * v / cpd, a->mid[ch]);
		if (r == c->range) {
			channel_done(u, ch, hi - lo >= SIGNAL_V && hi - lo >= SIGNAL_DIV * v);
			return;
		}
		if (r > c->range)
			a->floor[ch] = (uint8_t)r;
		c->range = r;
		c->offset_div = offset_for(u, ch, a->mid[ch]);
	}
	c->range = r;
	ui_changed(u, UI_CHG_VERT, ch);
}

/* the V/div are there: the source and its level, or the end */
static void levels_done(struct ui *u)
{
	struct ui_auto *a = &u->as;
	int src;

	if (a->found == 0) {
		settings_back(u, a->levels);
		ui_notice(u, a->levels != 0 ? "AUTO SETUP: DC, no signal to trigger on" : "AUTO SETUP: no signal found");
		return;
	}
	src = __builtin_ctz(a->found);
	u->s.trig_src = src;
	u->s.trig_in[src].cpl = UI_TCPL_DC;
	u->s.trig_in[src].slope = 0;
	UI_SRC(u->s).level_div = (float)(floor((a->mid[src] / ui_vdiv_bnc(&u->s.ch[src]) + u->s.ch[src].offset_div) / OFFSET_STEP + 0.5) *
	    OFFSET_STEP);
	u->s.trig_pct = PRE_PCT;
	a->phase = UI_AUTO_TIMES;
	a->step = 0;
	ui_changed(u, UI_CHG_TRIGGER, 0);
	window(u, time_tdivs[0]);
}

static void levels_frame(struct ui *u, const struct wave_hdr *h, const int8_t *data)
{
	struct ui_auto *a = &u->as;
	const uint8_t todo = a->todo;
	const int8_t *d, *e;
	unsigned i;
	int ch;

	for (ch = 0; ch < UI_CHANNELS; ch++) {
		if (!(h->ch_mask & todo & (1u << ch)))
			continue;
		d = frame_channel(h, data, ch, &e);
		for (i = 0; i < h->points; i++) {
			a->lo[ch] = d[i] < a->lo[ch] ? d[i] : a->lo[ch];
			a->hi[ch] = d[i] > a->hi[ch] ? d[i] : a->hi[ch];
		}
		for (i = 0; e != NULL && i < h->seg; i++) {
			a->lo[ch] = e[2 * i] < a->lo[ch] ? e[2 * i] : a->lo[ch];
			a->hi[ch] = e[2 * i + 1] > a->hi[ch] ? e[2 * i + 1] : a->hi[ch];
		}
	}
	if (++a->step < LEVEL_TDIVS) {
		window(u, level_tdivs[a->step]);
		return;
	}
	a->step = 0;
	for (ch = 0; ch < UI_CHANNELS; ch++)
		if (todo & (1u << ch))
			channel_scale(u, ch, &h->ch[ch]);
	if (a->todo == 0)
		levels_done(u);
	else
		window(u, level_tdivs[0]);
}

struct edges {
	int ups;
	double first, last;		/* the first and the last way up, points */
	double down;			/* the last way down */
	bool any_down;
	double high, low;		/* the first whole pulse of each kind, 0 = none */
};

static void edge(struct edges *q, double at, bool up)
{
	if (up) {
		if (q->any_down && q->low == 0)
			q->low = at - q->down;
		if (q->ups++ == 0)
			q->first = at;
		q->last = at;
	} else {
		if (q->ups != 0 && q->high == 0)
			q->high = at - q->last;
		q->down = at;
		q->any_down = true;
	}
}

/*
 * The edges of n points d through the band of +-band counts around mid. e: the extremes, a pair over each group of points and
 * the samples up to the next: with the other side in it but no point there, the group has a pulse shorter than a point.
 */
static void edges_find(const int8_t *d, unsigned n, const int8_t *e, unsigned group, double mid, double band, struct edges *q)
{
	double at = 0, seen = -1;
	int side = 0, s;
	bool moved = false;
	unsigned i;

	memset(q, 0, sizeof(*q));
	for (i = 0; i < n; i++) {
		if (i > 0 && (d[i] >= mid) != (d[i - 1] >= mid))
			at = i - 1 + (mid - d[i - 1]) / (d[i] - d[i - 1]);
		s = d[i] >= mid + band ? 1 : d[i] <= mid - band ? -1 : 0;
		if (s != 0 && s == side && seen >= 0) {		/* there and back between the points */
			edge(q, seen - 0.25, s < 0);
			edge(q, seen + 0.25, s > 0);
		}
		if (s != 0) {
			if (side != 0 && s != side) {
				edge(q, at, s > 0);
				moved = true;
			}
			side = s;
			seen = -1;
		}
		if (e != NULL && (i + 1) % group == 0) {
			const int8_t *p = e + 2 * (i / group);

			if (!moved && ((side < 0 && p[1] >= mid + band) || (side > 0 && p[0] <= mid - band)))
				seen = i + 1 - group / 2.0;
			moved = false;
		}
	}
}

/* the fastest time/div that is t s or more */
static int tdiv_for(struct ui *u, double t)
{
	for (u->s.tdiv = ui_tdiv_low(u); u->s.tdiv < TDIV_50MS && ui_tdiv_s(u) < t * 0.999; u->s.tdiv++)
		;
	return u->s.tdiv;
}

/* the source's shorter kind of pulse, s; 0 = none was seen */
static double shorter(const struct ui_auto *a)
{
	return a->high > 0 && (a->low <= 0 || a->high <= a->low) ? a->high : a->low;
}

/* the source's period in s, 0 = none was found; what was changed for the search as it was */
static void times_done(struct ui *u, double period, bool triggered)
{
	struct ui_auto *a = &u->as;
	const double pulse = shorter(a);
	const bool lone = pulse > 0 && (period <= 0 || period >= LONE * pulse);
	char f[16];
	double hz, digit;

	a->phase = UI_AUTO_OFF;
	u->s.trig_pct = 50;
	u->s.rec = a->was.rec;
	u->s.ris = a->was.ris;
	u->s.chan_use = a->was.chan_use;
	if ((a->found & ~ui_inputs(u)) != 0)		/* a chosen Channel Use without one of them */
		u->s.chan_use = UI_USE_AUTO;
	UI_SRC(u->s).slope = lone && pulse != a->high;
	if (triggered)
		tdiv_for(u, lone ? pulse / 3 : period > 0 ? period * PERIODS / UI_GRID_X : 1);
	else
		u->s.tdiv = a->was.tdiv;
	ui_changed(u, UI_CHG_TRIGGER | UI_CHG_TIMEBASE, 0);
	if (period > 0) {
		hz = 1 / period;
		digit = pow(10, floor(log10(hz)) - 1);		/* two digits are what it is good for */
		ui_fmt_eng(f, sizeof(f), floor(hz / digit + 0.5) * digit, "Hz");
		ui_notice(u, "AUTO SETUP: channel %d, about %s", u->s.trig_src + 1, f);
	} else {
		ui_notice(u, "AUTO SETUP: channel %d, %s", u->s.trig_src + 1, !triggered ? "no trigger" : pulse > 0 ? "single pulses" :
		    "slow signal");
	}
}

static void times_frame(struct ui *u, const struct wave_hdr *h, const int8_t *data)
{
	struct ui_auto *a = &u->as;
	const int src = u->s.trig_src;
	const double cpd = counts_per_div(&h->ch[src]), v = ui_vdiv_bnc(&u->s.ch[src]);
	const double dt = h->sample_ns * h->decim * 1e-9;
	const int8_t *d, *e;
	struct edges q;

	if (!(h->status & WAVE_ST_TRIGGERED)) {
		if (++a->missed == 2)
			times_done(u, 0, false);
		return;
	}
	if (!(h->ch_mask & (1u << src)))
		return;
	d = frame_channel(h, data, src, &e);
	edges_find(d, h->points, e, h->seg_done, (a->mid[src] / v + u->s.ch[src].offset_div) * cpd, BAND * a->height[src] / v * cpd, &q);
	if (a->high == 0)
		a->high = q.high * dt;
	if (a->low == 0)
		a->low = q.low * dt;
	/* samples farther apart than the pulse is long miss some: no period from them */
	if (q.ups >= 2)
		times_done(u, shorter(a) < h->sample_ns * 1e-9 ? 0 : (q.last - q.first) / (q.ups - 1) * dt, true);
	else if (++a->step < TIME_TDIVS)
		window(u, time_tdivs[a->step]);
	else
		times_done(u, 0, true);
}

void ui_auto_frame(struct ui *u, const struct wave_hdr *h, const int8_t *data)
{
	struct ui_auto *a = &u->as;

	if (!a->asked)			/* asked for before it began */
		return;
	a->asked = false;
	if (!ui_auto_running(u))	/* stopped since */
		return;
	if (++a->frames > FRAMES_MAX) {
		ui_auto_stop(u);
		return;
	}
	if ((h->status & (WAVE_ST_RETRY | WAVE_ST_ERROR)) || h->points > WAVE_POINTS_MAX ||
	    ((h->status & WAVE_ST_PEAK) && (h->seg > WAVE_PEAKS_MAX || h->seg_done == 0)))
		return;			/* the same again */
	if (a->phase == UI_AUTO_TIMES)
		times_frame(u, h, data);
	else if (h->status & (WAVE_ST_TRIGGERED | WAVE_ST_AUTO))
		levels_frame(u, h, data);
}
