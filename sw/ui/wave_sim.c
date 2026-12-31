/* Simulated scope (wave_sim.h) */
#include <math.h>
#include <string.h>

#include "wave_sim.h"
#include "wmeas.h"

#define PI		3.14159265358979323846

static double urand(struct wave_sim *w)
{
	w->rng = w->rng * 1664525u + 1013904223u;
	return (w->rng >> 8) / 16777216.0;
}

static double grand(struct wave_sim *w)
{
	double a = urand(w) + 1e-12, b = urand(w);

	return sqrt(-2 * log(a)) * cos(2 * PI * b);
}

#define MOD_SPAN	WAVE_SIM_MOD_SPAN
#define MOD_TAB		WAVE_SIM_MOD_TAB

static double rrc(double t, double b)
{
	const double x = 4 * b * t;

	if (fabs(t) < 1e-9)
		return 1 - b + 4 * b / PI;
	if (fabs(fabs(x) - 1) < 1e-9)
		return b / sqrt(2) * ((1 + 2 / PI) * sin(PI / (4 * b)) + (1 - 2 / PI) * cos(PI / (4 * b)));
	return (sin(PI * t * (1 - b)) + x * cos(PI * t * (1 + b))) / (PI * t * (1 - x * x));
}

void wave_sim_mod(struct wave_sim *w, int mod, double fc_hz, double rs_hz, double alpha, double v)
{
	int j;
	unsigned m;

	w->mod_on = v > 0 && rs_hz > 0 && mod >= 0 && mod <= 3;
	w->mod = mod;
	w->mod_fc = fc_hz;
	w->mod_rs = rs_hz;
	w->mod_v = v;
	for (j = 0; j <= 2 * MOD_SPAN * MOD_TAB + 1; j++)
		w->mod_pulse[j] = (float)rrc((double)j / MOD_TAB - MOD_SPAN, alpha);
	/* the points by the hash's top 4 bits (BPSK, QPSK and 8PSK take its low ones), as sw/math/demod.c's */
	for (m = 0; m < 16; m++)
		switch (mod) {
		case 0:
			w->mod_pt[m][0] = m & 1 ? -1 : 1;
			w->mod_pt[m][1] = 0;
			break;
		case 1:
			w->mod_pt[m][0] = (float)((m & 1 ? -1 : 1) / sqrt(2));
			w->mod_pt[m][1] = (float)((m & 2 ? -1 : 1) / sqrt(2));
			break;
		case 2:
			w->mod_pt[m][0] = (float)cos((m & 7) * PI / 4);
			w->mod_pt[m][1] = (float)sin((m & 7) * PI / 4);
			break;
		default:
			w->mod_pt[m][0] = (float)((2.0 * (m & 3) - 3) / sqrt(10));
			w->mod_pt[m][1] = (float)((2.0 * (m >> 2) - 3) / sqrt(10));
			break;
		}
}

/* symbol k: a hash of k (splitmix64), its top 4 bits */
static unsigned mod_symbol(long k)
{
	uint64_t z = (uint64_t)k * 0x9e3779b97f4a7c15ull;

	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
	return (unsigned)((z ^ (z >> 31)) >> 60);
}

static double mod_sig(const struct wave_sim *w, double t)
{
	const double u = t * w->mod_rs;
	const long k0 = (long)floor(u);
	double bi = 0, bq = 0, x;
	const float *pt;
	long k;
	int j;

	for (k = k0 - MOD_SPAN + 1; k <= k0 + MOD_SPAN; k++) {
		x = (u - (double)k + MOD_SPAN) * MOD_TAB;
		j = (int)x;
		x = w->mod_pulse[j] + (x - j) * (w->mod_pulse[j + 1] - w->mod_pulse[j]);
		pt = w->mod_pt[mod_symbol(k)];
		bi += x * pt[0];
		bq += x * pt[1];
	}
	x = 2 * PI * fmod(w->mod_fc * t, 1.0);
	return w->mod_v * (bi * cos(x) - bq * sin(x));
}

static double own_sig(struct wave_sim *w, const struct wave_sim_own *o, double t, bool noise)
{
	const double at = t * o->hz + 0.7, p = at - floor(at);	/* no edge at 0, where cross() begins */
	const double v = o->kind == WAVE_SIM_SINE ? (o->lo + o->hi) / 2 + (o->hi - o->lo) / 2 * sin(2 * PI * p) : p < o->duty ? o->hi : o->lo;

	return v + (noise && o->noise > 0 ? o->noise * grand(w) : 0);
}

/* the signals, volts at time t (seconds) */
static double sig(struct wave_sim *w, int ch, double t, bool noise)
{
	double p, v = 0;

	if (w->own[ch].kind != WAVE_SIM_BUILTIN)
		return own_sig(w, &w->own[ch], t, noise);
	switch (ch) {
	case 0:
		v = 0.4 * sin(2 * PI * 1e6 * t) + (noise ? 0.004 * grand(w) : 0);
		break;
	case 1:
		p = fmod(t * 1e6, 1.0);
		if (p < 0)
			p += 1;
		/* 0..0.5 V, edges of 3 ns at 0 and 0.5 us */
		v = p < 0.5 ? fmin(p / 0.003, 1.0) : fmax(1.0 - (p - 0.5) / 0.003, 0.0);
		v = 0.5 * v + (noise ? 0.002 * grand(w) : 0);
		break;
	case 2:
		if (w->mod_on)
			v = mod_sig(w, t) + (noise ? 0.002 * grand(w) : 0);
		else
			v = noise ? 0.02 * grand(w) : 0;
		break;
	default:
		p = fmod(t * 1e5, 1.0);
		if (p < 0)
			p += 1;
		v = p < 0.5 ? -1 + 4 * p : 3 - 4 * p;
		break;
	}
	return v;
}

/* the signal of a trigger source that is no channel */
static const struct wave_sim_own *src_own(const struct wave_sim *w)
{
	static const struct wave_sim_own mains = { WAVE_SIM_SINE, 59.98, 0, -1, 1, 0 };

	return w->trig_src == UI_SRC_LINE ? &mains : &w->ext;
}

static double period_s(const struct wave_sim *w, int ch)
{
	if (ch >= UI_CHANNELS)
		return src_own(w)->kind != WAVE_SIM_BUILTIN ? 1 / src_own(w)->hz : 1e-6;
	if (w->own[ch].kind != WAVE_SIM_BUILTIN)
		return 1 / w->own[ch].hz;
	return ch == 3 ? 1e-5 : 1e-6;
}

static double mean_v(const struct wave_sim *w, int ch)
{
	const struct wave_sim_own *o = &w->own[ch];

	if (o->kind != WAVE_SIM_BUILTIN)
		return o->lo + (o->hi - o->lo) * (o->kind == WAVE_SIM_SINE ? 0.5 : o->duty);
	return ch == 1 ? 0.25 : 0;
}

/* the trace position in divisions of a voltage on channel ch */
static double to_div(const struct wave_sim *w, int ch, double v)
{
	const struct ui_channel *c = &w->ch[ch];

	if (c->coupling == WAVE_CPL_AC1M)
		v -= mean_v(w, ch);
	else if (c->coupling == WAVE_CPL_GND)
		v = 0;
	return v / ui_vdiv_bnc(c) + c->offset_div;
}

/* the trigger source at time t, divisions of its level */
static double src_div(struct wave_sim *w, double t)
{
	const int s = w->trig_src;

	return s < UI_CHANNELS ? to_div(w, s, sig(w, s, t, false)) : own_sig(w, src_own(w), t, false) /
	    (s == UI_SRC_EXT ? UI_EXT_VDIV : s == UI_SRC_EXT5 ? UI_EXT5_VDIV : 1);
}

static double src_mean(struct wave_sim *w)
{
	const struct wave_sim_own *o = src_own(w);

	return w->trig_src < UI_CHANNELS ? to_div(w, w->trig_src, mean_v(w, w->trig_src)) :
	    (o->lo + (o->hi - o->lo) * (o->kind == WAVE_SIM_SINE ? 0.5 : o->duty)) / (w->trig_src == UI_SRC_EXT ? UI_EXT_VDIV : UI_EXT5_VDIV);
}

void wave_sim_init(struct wave_sim *w)
{
	int i;

	memset(w, 0, sizeof(*w));
	for (i = 0; i < UI_CHANNELS; i++) {
		w->ch[i].on = true;
		w->ch[i].range = 7;
	}
	w->cpd = UI_COUNTS_PER_DIV;
	w->sample_ns = 4;
	w->rec = 1024;
	w->trig_src = 1;
	w->trig_level_div = 0.5f;
	w->rng = 12345;
	w->tc_stale = true;
}

void wave_sim_vert(void *sim, int ch, const struct ui_channel *c)
{
	struct wave_sim *w = sim;

	if (ch >= 0 && ch < UI_CHANNELS)
		w->ch[ch] = *c;
	w->tc_stale = true;
}

void wave_sim_timebase(void *sim, double sample_ns, uint32_t rec_points)
{
	struct wave_sim *w = sim;

	w->sample_ns = sample_ns;
	w->rec = rec_points;
	w->seq_done = 0;
	w->seq_run = false;
}

void wave_sim_trigger(void *sim, int src, int slope, int cpl, float level_div)
{
	struct wave_sim *w = sim;

	w->trig_cpl = cpl;
	w->trig_src = src;
	w->trig_slope = slope;
	w->trig_level_div = level_div;
	w->tc_stale = true;
}

void wave_sim_smart(void *sim, int type, double lt_s, double gt_s)
{
	struct wave_sim *w = sim;

	w->smart = lt_s > 0 || gt_s > 0 || type >= UI_TRIG_RUNT ? type : UI_TRIG_EDGE;
	w->smart_lt = lt_s;
	w->smart_gt = gt_s;
	w->tc_stale = true;
}

void wave_sim_upper(void *sim, float upper_div)
{
	struct wave_sim *w = sim;

	w->trig_upper_div = upper_div;
	w->tc_stale = true;
}

void wave_sim_window(void *sim, float window_div)
{
	struct wave_sim *w = sim;

	w->trig_window_div = window_div;
	w->tc_stale = true;
}

void wave_sim_holdoff(void *sim, double s, int events)
{
	struct wave_sim *w = sim;

	w->hold_s = s;
	w->hold_n = events;
}

/* a time in [0, period) where the source crosses the level, falling or rising; false if it never does */
static bool cross(struct wave_sim *w, float level, bool falling, double *tc)
{
	const bool own = w->trig_src >= UI_CHANNELS || w->own[w->trig_src].kind != WAVE_SIM_BUILTIN;
	int i, k, n = own ? 20000 : 4000;
	double per = period_s(w, w->trig_src), a, b, ta, lo, m;

	if (w->trig_cpl != UI_TCPL_DC && w->trig_cpl != UI_TCPL_HFREJ)
		level += (float)src_mean(w);
	a = src_div(w, 0);
	for (i = 1; i <= n + 1; i++) {		/* and a step more, for one at 0 */
		ta = per * i / n;
		b = src_div(w, ta);
		if (falling ? (a > level && b <= level) : (a < level && b >= level)) {
			*tc = ta - per / n * (b - level) / (b - a);
			/* a pulse's edge has no width: where it is, to a fraction of any sample */
			for (k = 0, lo = ta - per / n; own && k < 40; k++) {
				m = (lo + ta) / 2;
				if (falling == (src_div(w, m) <= level))
					ta = m;
				else
					lo = m;
				*tc = ta;
			}
			*tc -= *tc >= per ? per : 0;
			return true;
		}
		a = b;
	}
	return false;
}

/* the trigger in the source's period: an edge, the end of a pulse, period or runt that passes the limits, a dropout, or
 * the end of an edge between two levels, or both ways out of a window */
static bool find_crossing(struct wave_sim *w, double tc[2])
{
	const int smart = w->trig_src == UI_SRC_LINE ? UI_TRIG_EDGE : w->smart;
	const bool runt = smart == UI_TRIG_RUNT, width = smart == UI_TRIG_WIDTH || runt;
	const bool falling = (w->trig_slope != 0) != width;
	const double per = period_s(w, w->trig_src), lt = w->smart_lt, gt = w->smart_gt;
	/* a negative runt or slew goes down through the upper level first */
	const bool upper = (runt || smart == UI_TRIG_SLEW) && w->trig_slope != 0;
	const float level = upper ? w->trig_upper_div : w->trig_level_div, second = upper ? w->trig_level_div : w->trig_upper_div;
	double t, start, other;

	if ((w->trig_src == 2 && w->own[2].kind == WAVE_SIM_BUILTIN) ||
	    ((w->trig_src == UI_SRC_EXT || w->trig_src == UI_SRC_EXT5) && w->ext.kind == WAVE_SIM_BUILTIN))
		return false;
	if (w->trig_slope == UI_SLOPE_WINDOW && smart == UI_TRIG_EDGE) {
		const bool up = cross(w, level + w->trig_window_div, false, &tc[0]);
		const bool down = cross(w, level - w->trig_window_div, true, &tc[1]);

		if (up != down)
			tc[up] = tc[down];
		return up || down;
	}
	if (!cross(w, level, falling, &t))
		return false;
	tc[0] = tc[1] = t;
	if (smart == UI_TRIG_EDGE)
		return true;
	if (smart == UI_TRIG_DROPOUT) {		/* gt after the edge, if the next one is not there yet */
		tc[0] = tc[1] = t + gt - (t + gt >= per ? per : 0);
		return per > gt;
	}
	start = t - per;
	if (smart == UI_TRIG_SLEW) {
		start = t;
		if (!cross(w, second, falling, &t))
			return false;
		tc[0] = tc[1] = t;
		start -= start > t ? per : 0;
	}
	if (width) {
		if (!cross(w, level, !falling, &start))
			return false;
		/* periodic: a runt's pulses never get to the other level */
		if (runt && cross(w, second, falling, &other))
			return false;
		start -= start > t ? per : 0;
	}
	t -= start;
	if (lt <= 0 && gt <= 0)
		return true;
	return lt <= 0 ? t >= gt : gt <= 0 ? t <= lt : lt > gt ? t >= gt && t <= lt : t <= lt || t >= gt;
}

static void sim_channels(const struct wave_sim *w, struct wave_hdr *h)
{
	int ch;

	for (ch = 0; ch < UI_CHANNELS; ch++) {
		h->ch[ch].volts_per_div = (float)ui_vdiv_bnc(&w->ch[ch]);
		h->ch[ch].offset_div = w->ch[ch].offset_div;
		h->ch[ch].counts_per_div = w->cpd;
		h->ch[ch].coupling = (uint8_t)w->ch[ch].coupling;
		h->ch[ch].bwl = (uint8_t)w->ch[ch].bwl;
		h->ch[ch].range = (uint8_t)(10 + w->ch[ch].range);
		h->ch[ch].flags = WAVE_CH_SET;
	}
}

static int8_t sim_count(struct wave_sim *w, int ch, double t)
{
	const double d = to_div(w, ch, sig(w, ch, t, true)) * w->cpd;

	return (int8_t)(d > 127 ? 127 : d < -128 ? -128 : lround(d));
}

/* roll as the adapter does it (wave_proto.h): the points after roll_pos, here 20 ms of signal a request */
static size_t sim_roll(struct wave_sim *w, const struct wave_req *req, uint8_t *out, unsigned points)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const double s = w->sample_ns * 1e-9;
	unsigned decim = w->rec / points, k, n, i, m = 0;
	uint32_t from;
	bool start = !w->roll_on || w->roll_decim != decim || w->roll_ns != w->sample_ns;
	int ch;

	if (start) {
		w->roll_on = true;
		w->roll_decim = decim;
		w->roll_ns = w->sample_ns;
		w->roll_acc = 0;
	}
	from = start ? w->roll_wr : wave_roll_from(w->roll_wr, req->roll_pos);
	w->roll_acc += 20e6 / (w->sample_ns * decim);
	k = (unsigned)w->roll_acc;
	w->roll_acc -= k;
	w->roll_wr += k;
	n = w->roll_wr - from < points ? w->roll_wr - from : points;
	from = w->roll_wr - n;
	for (ch = 0; ch < UI_CHANNELS; ch++) {
		if (!(req->ch_mask & (1u << ch)))
			continue;
		for (i = 0; i < n; i++)
			data[m * n + i] = sim_count(w, ch, (double)(from + i) * decim * s);
		h->ch_mask |= (uint8_t)(1u << ch);
		m++;
	}
	h->status = WAVE_ST_ROLL | (start ? WAVE_ST_ROLL_START : 0);
	h->points = (uint16_t)n;
	h->roll_first = from;
	h->decim = decim;
	h->rec_points = w->rec;
	h->sample_ns = w->sample_ns;
	sim_channels(w, h);
	w->t_us += 20000;
	h->time_us = (uint64_t)w->t_us;
	return sizeof(*h) + (size_t)m * n;
}

void wave_sim_sequence(void *sim, int count, double auto_s)
{
	struct wave_sim *w = sim;

	(void)auto_s;
	w->seq_count = count;
	w->seq_done = 0;
	w->seq_run = false;
}

/* where it triggers this time: a window at either of its two places */
static double sim_tc(struct wave_sim *w)
{
	return w->tc[w->tc[0] != w->tc[1] && urand(w) < 0.5];
}

/* sequence as the adapter does it (wave_proto.h) */
static size_t sim_seq(struct wave_sim *w, const struct wave_req *req, uint8_t *out, unsigned points)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const double s = w->sample_ns * 1e-9;
	const unsigned decim = w->rec / points, pct = req->trig_pct != 0 ? req->trig_pct : 50;
	unsigned per = 0, group = 1, step = 1, slots, i, g, m = 0, part_n = points, from = 0;
	int8_t part[WAVE_POINTS_MAX];
	double pre = w->delay_s > 0 ? -w->delay_s : w->rec * s * pct / 100.0;
	int ch, k, n;

	h->points = 0;
	h->status = WAVE_ST_RETRY | WAVE_ST_SEQ;
	if (w->seq_count == 0)
		return sizeof(*h);
	if (req->roll_pos == 0) {
		if (req->flags & WAVE_REQ_FORCE) {
			w->seq_run = false;
		} else if (!w->seq_run && (w->seq_done == 0 || w->seq_sent)) {
			w->seq_run = true;
			w->seq_sent = false;
			w->seq_done = 0;
		}
		if (w->tc_stale) {
			w->tc_valid = find_crossing(w, w->tc);
			w->tc_stale = false;
		}
		for (n = w->seq_count / 5 + 1; w->seq_run && w->tc_valid && n > 0; n--) {
			const double per_s = period_s(w, w->trig_src);
			/* the trigger comes in every so many periods, whether anybody waits for it or not */
			const double every = per_s * (w->hold_n > 0 ? w->hold_n + 1 : floor(w->hold_s / per_s) + 1);
			double t, tc;

			w->t_us += 1000 + urand(w) * 500;
			tc = sim_tc(w);
			t = floor(w->t_us * 1e-6 / every) * every;
			if (w->seq_done > 0 && tc + t < w->seq_t[w->seq_done - 1] + every / 2) {
				t += every;
				w->t_us = t * 1e6;
			}
			w->seq_t[w->seq_done] = tc + t;
			if (++w->seq_done == w->seq_count)
				w->seq_run = false;
		}
		h->seg_done = (uint16_t)w->seq_done;
		if (w->seq_run) {
			h->status = WAVE_ST_TIMEOUT | WAVE_ST_SEQ;
			return sizeof(*h);
		}
	}
	if (w->seq_run || w->seq_done == 0 || (req->roll_pos > w->seq_done && req->roll_pos != WAVE_SEQ_ALL))
		return sizeof(*h);
	h->status = WAVE_ST_TRIGGERED | WAVE_ST_SEQ;
	h->seg_done = (uint16_t)w->seq_done;
	h->decim = decim;
	h->rec_points = w->rec;
	h->sample_ns = w->sample_ns;
	sim_channels(w, h);
	if (req->roll_pos != 0 && req->roll_pos != WAVE_SEQ_ALL) {
		k = req->roll_pos - 1;
		h->points = (uint16_t)points;
		h->seg = req->roll_pos;
		h->seg_time = (float)(w->seq_t[k] - w->seq_t[0]);
		h->trig_pos = (float)(pre / s / decim);
	} else {
		k = -1;
		w->seq_sent = true;
		part_n = wave_seq_part(req, points, w->delay_s > 0 ? 0 : (double)(float)(pre / s / decim) - points * pct / 100, &from);
		per = wave_seq_share((unsigned)w->seq_count, part_n, &group, &step);
		slots = ((unsigned)w->seq_done + group - 1) / group;
		h->points = (uint16_t)(slots * per);
		h->roll_first = ((unsigned)w->seq_count + group - 1) / group * per;
	}
	for (ch = 0; ch < UI_CHANNELS; ch++) {
		int8_t *d = data + m * h->points;

		if (!(req->ch_mask & (1u << ch)) || (w->inputs != 0 && !(w->inputs & (1u << ch))))
			continue;
		for (i = 0; i < h->points; i++) {
			if (k >= 0) {
				d[i] = sim_count(w, ch, w->seq_t[k] - pre + (double)i * decim * s);
			} else if (per > 2) {
				if (i % per != 0)
					continue;	/* a segment at a time */
				for (g = 0; g < part_n / step; g++)
					part[g] = sim_count(w, ch, w->seq_t[i / per] - pre + (double)(from + g * step) * decim * s);
				wave_extremes(d + i, per, part, part_n / step);
			} else {
				/* the minimum, then the maximum, of 32 samples */
				int v = i % 2 == 0 ? 127 : -128;

				for (g = 0; g < 32; g++) {
					const int c = sim_count(w, ch, w->seq_t[i / 2 * group] - pre +
					    (from + (double)part_n * g / 32) * decim * s);

					v = i % 2 == 0 ? (c < v ? c : v) : c > v ? c : v;
				}
				d[i] = (int8_t)v;
			}
		}
		h->ch_mask |= (uint8_t)(1u << ch);
		m++;
	}
	h->time_us = (uint64_t)w->t_us;
	return sizeof(*h) + (size_t)m * h->points;
}

/* peak detect: the extremes of n samples from t on, by the g points among them and up to 32 at any places between, or all */
static void sim_extremes(struct wave_sim *w, int ch, double t, unsigned n, const int8_t *pt, unsigned g, int8_t *out)
{
	const unsigned most = w->own[ch].kind != WAVE_SIM_BUILTIN ? 1000 : 32, m = n < most ? n : most;
	int lo = 127, hi = -128, c;
	unsigned i;

	for (i = 0; i < g + m; i++) {
		c = i < g ? pt[i] : sim_count(w, ch, t + (n <= most ? i - g : floor(urand(w) * n)) * w->sample_ns * 1e-9);
		lo = c < lo ? c : lo;
		hi = c > hi ? c : hi;
	}
	out[0] = (int8_t)lo;
	out[1] = (int8_t)hi;
}

/* the histogram of n samples from t on; of many only 10000 at any places, each for its share of them */
static void sim_hist(struct wave_sim *w, int ch, double t, unsigned n, void *out)
{
	const unsigned m = n < 10000 ? n : 10000;
	uint32_t count[WAVE_HIST_CODES] = { 0 };
	unsigned i;

	for (i = 0; i < m; i++)
		count[sim_count(w, ch, t + (m == n ? i : floor(urand(w) * n)) * w->sample_ns * 1e-9) + 128] +=
		    (uint32_t)((uint64_t)n * (i + 1) / m - (uint64_t)n * i / m);
	memcpy(out, count, sizeof(count));
}

struct sim_rec {
	struct wave_sim *w;
	int ch;
	double t;			/* of the record's first sample */
};

static int sim_read(void *ctx, uint32_t first, unsigned step, unsigned n, int8_t *out)
{
	const struct sim_rec *r = ctx;
	unsigned i;

	for (i = 0; i < n; i++)
		out[i] = sim_count(r->w, r->ch, r->t + ((double)first + (double)i * step) * r->w->sample_ns * 1e-9);
	return 0;
}

/*
 * where n samples from time t on, the record's sample before, cross the middle of their two levels: by every step-th of them
 * in a long record, then by all between two; and with ed how long the edges there take
 */
static void sim_cross(struct wave_sim *w, int ch, double t, unsigned n, const void *hist, uint32_t before, void *out,
    struct wave_edges *ed)
{
	const unsigned step = n / 200000 + 1;
	struct sim_rec rec = { w, ch, t - before * w->sample_ns * 1e-9 };
	struct wave_cross x = { WAVE_CROSS_NONE, 0, 0, { 0 } };
	struct wp_edges e;
	uint32_t count[WAVE_HIST_CODES];
	double base, top, y, y1 = 0, at = 0;
	unsigned i, j;
	int s, side = 0;

	memcpy(count, hist, sizeof(count));
	if (wp_levels(count, &base, &top)) {
		x.n = 0;
		x.level = (float)((base + top) / 2);
		x.hyst = (float)(WP_HYST * (top - base));
		for (i = 0; i < n && x.n < WAVE_CROSS_MAX; i += step, y1 = y) {
			y = sim_count(w, ch, t + i * w->sample_ns * 1e-9);
			if (i > 0 && (y >= x.level) != (y1 >= x.level)) {
				double a = y1, b = y1;

				for (j = i - step + 1; j <= i; j++, a = b) {
					b = j == i ? y : sim_count(w, ch, t + j * w->sample_ns * 1e-9);
					if ((b >= x.level) == (y >= x.level))
						break;
				}
				at = (double)before + j - 1 + (x.level - a) / (b - a);
			}
			s = y >= x.level + x.hyst / 2 ? 1 : y < x.level - x.hyst / 2 ? -1 : 0;
			if (s == 0 || s == side)
				continue;
			if (side != 0)
				x.at[x.n++] = (uint32_t)(at * WAVE_CROSS_FRAC + 0.5) | (s > 0 ? WAVE_CROSS_UP : 0);
			side = s;
		}
		if (ed != NULL && wp_edges_find(x.at, x.n, WAVE_CROSS_FRAC, x.n == WAVE_CROSS_MAX, before, before + n, base, top,
		    sim_read, &rec, &e) == 0)
			wave_edges_set(ed, e.mean, e.n, e.less);
	}
	memcpy(out, &x, sizeof(x));
}

/* the points of a sweep from time t on, of all the channels in the mask */
static void sim_points(struct wave_sim *w, uint8_t mask, double t, unsigned points, unsigned decim, int8_t *out)
{
	unsigned i;
	int ch;

	for (ch = 0; ch < UI_CHANNELS; ch++)
		for (i = 0; (mask & (1u << ch)) && i < points; i++)
			*out++ = sim_count(w, ch, t + (double)i * decim * w->sample_ns * 1e-9);
}

size_t wave_sim_frame(struct wave_sim *w, const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT, pct, decim, i, k = 0;
	double t0, tc, ip, base, first, s = w->sample_ns * 1e-9;
	bool trig;
	int ch;

	wave_hdr_init(h, seq, points);
	h->trig_level_div = w->trig_src < UI_CHANNELS ? w->trig_level_div : NAN;
	h->trig_src = (uint8_t)(w->trig_src < UI_CHANNELS ? w->trig_src + 1 : w->trig_src == UI_SRC_LINE ? 6 : 5);
	h->trig_slope = (uint8_t)w->trig_slope;
	if (points < 16 || points > wave_points_max(req->ch_mask) || points > w->rec ||
	    sizeof(*h) + wave_ch_count(req->ch_mask) * points > max) {
		h->status = WAVE_ST_ERROR;
		return sizeof(*h);
	}
	if (req->flags & WAVE_REQ_ROLL)
		return sim_roll(w, req, out, points);
	w->roll_on = false;	/* a frame ends a roll, as on the adapter */
	if (req->flags & WAVE_REQ_SEQ)
		return sim_seq(w, req, out, points);
	decim = w->rec / points;
	pct = req->trig_pct != 0 ? req->trig_pct : 50;
	h->decim = decim;
	h->rec_points = w->rec;
	h->sample_ns = w->sample_ns;
	sim_channels(w, h);
	/* the trigger up to a sample after the point at pct of them, as on the adapter; the source crossing there */
	first = w->rec - points * decim;	/* the samples before the first point */
	base = first + (double)(points * pct / 100) * decim;
	ip = base + urand(w);
	if (w->tc_stale) {
		w->tc_valid = find_crossing(w, w->tc);
		w->tc_stale = false;
	}
	trig = !(req->flags & WAVE_REQ_FORCE) && w->tc_valid;
	tc = sim_tc(w);
	if (trig) {
		if (w->delay_s > 0) {
			base = -w->delay_s / s;
			ip = base + urand(w);
		}
		t0 = tc - ip * s;
		if (w->trig_src >= UI_CHANNELS)		/* one of its periods, whatever the channels do then */
			t0 += floor(urand(w) * 1000) * period_s(w, w->trig_src);
		h->status = WAVE_ST_TRIGGERED;
		h->trig_pos = (float)((ip - first) / decim);
	} else if (req->flags & (WAVE_REQ_AUTO | WAVE_REQ_FORCE)) {
		t0 = w->t_us * 1e-6 + urand(w) * 1e-5;	/* on: a modulated carrier is new each time */
		h->status = WAVE_ST_AUTO;
	} else {
		h->status = WAVE_ST_TIMEOUT;
		w->t_us += req->timeout_ms * 1000.0;
		h->time_us = (uint64_t)w->t_us;
		return sizeof(*h);
	}
	h->ch_mask = req->ch_mask & (w->inputs != 0 ? w->inputs : 0xf);
	k = wave_ch_count(h->ch_mask);
	sim_points(w, h->ch_mask, t0 + first * s, points, decim, data);
	if ((req->flags & WAVE_REQ_PEAK) && decim > 1 && points <= WAVE_POINTS_MAX) {
		h->status |= WAVE_ST_PEAK;
		h->seg_done = (uint16_t)wave_peak_group(points, decim);
		h->seg = (uint16_t)((points + h->seg_done - 1) / h->seg_done);
		if (wave_frame_size(h) > max) {
			h->status = WAVE_ST_ERROR;
			h->ch_mask = 0;
			return sizeof(*h);
		}
		data += (size_t)k * points;
		for (ch = 0, k = 0; ch < UI_CHANNELS; ch++) {
			if (!(h->ch_mask & (1u << ch)))
				continue;
			for (i = 0; i < h->seg; i++)
				sim_extremes(w, ch, t0 + ((double)(w->rec - points * decim) + (double)i * h->seg_done * decim) * s,
				    h->seg_done * decim, (const int8_t *)(out + sizeof(*h)) + k * points + i * h->seg_done,
				    i + 1 < h->seg ? h->seg_done : points - i * h->seg_done, data + (k * h->seg + i) * 2);
			k++;
		}
	}
	if ((req->flags & WAVE_REQ_HIST) && decim > 1 && points <= WAVE_POINTS_MAX && req->hist_to <= points &&
	    req->hist_to >= req->hist_from + 2) {
		const double from = w->rec - points * decim + (double)req->hist_from * decim;

		const unsigned part = (req->hist_to - 1u - req->hist_from) * decim + 1;

		h->status |= WAVE_ST_HIST | (req->flags & WAVE_REQ_CROSS ? WAVE_ST_CROSS |
		    (req->edge_mask != 0 ? WAVE_ST_EDGES : 0) : 0);
		if (wave_frame_size(h) > max) {
			h->status = WAVE_ST_ERROR;
			h->ch_mask = 0;
			return sizeof(*h);
		}
		data = (int8_t *)(out + wave_hist_at(h));
		memcpy(data, &req->hist_from, 2 * sizeof(uint16_t));
		data += 2 * sizeof(uint16_t);
		for (ch = 0, k = 0; ch < UI_CHANNELS; ch++) {
			if (!(h->ch_mask & (1u << ch)))
				continue;
			sim_hist(w, ch, t0 + from * s, part, data);
			if (h->status & WAVE_ST_CROSS) {
				const uint32_t none = WAVE_CROSS_NONE;
				uint8_t *to = out + wave_cross_at(h) + k * sizeof(struct wave_cross);
				struct wave_edges ed;
				const bool edges = req->edge_mask & (1u << ch);

				wave_edges_set(&ed, NULL, NULL, 0);
				memset(to, 0, sizeof(struct wave_cross));
				memcpy(to, &none, sizeof(none));
				if (req->cross_mask & (1u << ch))
					sim_cross(w, ch, t0 + from * s, part, data, (uint32_t)req->hist_from * decim, to,
					    edges ? &ed : NULL);
				if (h->status & WAVE_ST_EDGES)
					memcpy(out + wave_edges_at(h) + k * sizeof(ed), &ed, sizeof(ed));
			}
			data += WAVE_HIST_CODES * sizeof(uint32_t);
			k++;
		}
	}
	if (trig && !(h->status & WAVE_ST_PEAK) && wave_burst_more(req) != 0 && wave_frame_size(h) <= max) {
		/* what the adapter does in the time, about */
		const unsigned fit = wave_burst_ms(req) * 1000 / (150 + wave_ch_count(h->ch_mask) * points);
		const size_t room = (max - wave_frame_size(h)) / wave_sweep_size(h);

		i = wave_burst_more(req);
		i = i < fit ? i : fit;
		i = i < room ? i : (unsigned)room;
		h->roll_first = i;
		h->status |= i != 0 ? WAVE_ST_BURST : 0;
		for (out += wave_burst_at(h); i-- != 0; out += wave_sweep_size(h)) {
			const double at = base + urand(w);
			const float pos = (float)((at - first) / decim);

			memcpy(out, &pos, sizeof(pos));
			sim_points(w, h->ch_mask, tc - at * s + first * s, points, decim, (int8_t *)out + sizeof(pos));
			w->t_us += w->rec * w->sample_ns * 1e-3;
		}
	}
	w->t_us += w->rec * w->sample_ns * 1e-3;
	h->time_us = (uint64_t)w->t_us;
	return wave_frame_size(h);
}
