/* Simulated scope (wave_sim.h) */
#include <math.h>
#include <string.h>

#include "wave_sim.h"

#define CPD		UI_COUNTS_PER_DIV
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

/* the signals, volts at time t (seconds) */
static double sig(struct wave_sim *w, int ch, double t, bool noise)
{
	double p, v = 0;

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

static double period_s(int ch)
{
	return ch == 3 ? 1e-5 : 1e-6;
}

static double mean_v(int ch)
{
	return ch == 1 ? 0.25 : 0;
}

/* the trace position in divisions of a voltage on channel ch */
static double to_div(const struct wave_sim *w, int ch, double v)
{
	const struct ui_channel *c = &w->ch[ch];

	if (c->coupling == WAVE_CPL_AC1M)
		v -= mean_v(ch);
	return v / ui_vdiv(c) + c->offset_div;
}

void wave_sim_init(struct wave_sim *w)
{
	int i;

	memset(w, 0, sizeof(*w));
	for (i = 0; i < UI_CHANNELS; i++) {
		w->ch[i].on = true;
		w->ch[i].range = 7;
	}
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
}

void wave_sim_trigger(void *sim, int src, int slope, int cpl, float level_div)
{
	struct wave_sim *w = sim;

	(void)cpl;
	w->trig_src = src;
	w->trig_slope = slope;
	w->trig_level_div = level_div;
	w->tc_stale = true;
}

/* a time in [0, period) where the source crosses the level with the slope; false if it never does */
static bool find_crossing(struct wave_sim *w, double *tc)
{
	int ch = w->trig_src, i, n = 4000;
	double per = period_s(ch), a, b, ta;

	if (ch == 2)
		return false;
	a = to_div(w, ch, sig(w, ch, 0, false));
	for (i = 1; i <= n; i++) {
		ta = per * i / n;
		b = to_div(w, ch, sig(w, ch, ta, false));
		if (w->trig_slope ? (a > w->trig_level_div && b <= w->trig_level_div) :
		    (a < w->trig_level_div && b >= w->trig_level_div)) {
			*tc = ta - per / n * (b - w->trig_level_div) / (b - a);
			return true;
		}
		a = b;
	}
	return false;
}

static void sim_channels(const struct wave_sim *w, struct wave_hdr *h)
{
	int ch;

	for (ch = 0; ch < UI_CHANNELS; ch++) {
		h->ch[ch].volts_per_div = (float)ui_vdiv(&w->ch[ch]);
		h->ch[ch].offset_div = w->ch[ch].offset_div;
		h->ch[ch].counts_per_div = CPD;
		h->ch[ch].coupling = (uint8_t)w->ch[ch].coupling;
		h->ch[ch].bwl = (uint8_t)w->ch[ch].bwl;
		h->ch[ch].range = (uint8_t)(10 + w->ch[ch].range);
		h->ch[ch].flags = WAVE_CH_SET;
	}
}

static int8_t sim_count(struct wave_sim *w, int ch, double t)
{
	const double d = to_div(w, ch, sig(w, ch, t, true)) * CPD;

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

size_t wave_sim_frame(struct wave_sim *w, const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT, pct, decim, i, k = 0;
	double t0, tc, ip, s = w->sample_ns * 1e-9;
	bool trig;
	int ch;

	wave_hdr_init(h, seq, points);
	h->trig_level_div = w->trig_level_div;
	h->trig_src = (uint8_t)(w->trig_src + 1);
	h->trig_slope = (uint8_t)w->trig_slope;
	if (points < 16 || points > wave_points_max(req->ch_mask) || points > w->rec ||
	    sizeof(*h) + wave_ch_count(req->ch_mask) * points > max) {
		h->status = WAVE_ST_ERROR;
		return sizeof(*h);
	}
	if (req->flags & WAVE_REQ_ROLL)
		return sim_roll(w, req, out, points);
	w->roll_on = false;	/* a frame ends a roll, as on the adapter */
	decim = w->rec / points;
	pct = req->trig_pct != 0 ? req->trig_pct : 50;
	h->decim = decim;
	h->rec_points = w->rec;
	h->sample_ns = w->sample_ns;
	sim_channels(w, h);
	/* the trigger sample at pct of the record plus a random fraction, the source crossing there */
	ip = w->rec * pct / 100.0 + urand(w);
	if (w->tc_stale) {
		w->tc_valid = find_crossing(w, &w->tc);
		w->tc_stale = false;
	}
	trig = !(req->flags & WAVE_REQ_FORCE) && w->tc_valid;
	tc = w->tc;
	if (trig) {
		t0 = tc - ip * s;
		h->status = WAVE_ST_TRIGGERED;
		h->trig_pos = (float)((ip - (w->rec - (double)points * decim)) / decim);
	} else if (req->flags & (WAVE_REQ_AUTO | WAVE_REQ_FORCE)) {
		t0 = w->t_us * 1e-6 + urand(w) * 1e-5;	/* on: a modulated carrier is new each time */
		h->status = WAVE_ST_AUTO;
	} else {
		h->status = WAVE_ST_TIMEOUT;
		w->t_us += req->timeout_ms * 1000.0;
		h->time_us = (uint64_t)w->t_us;
		return sizeof(*h);
	}
	for (ch = 0; ch < UI_CHANNELS; ch++) {
		if (!(req->ch_mask & (1u << ch)))
			continue;
		for (i = 0; i < points; i++)
			data[k * points + i] = sim_count(w, ch, t0 + ((double)(w->rec - points * decim) + (double)i * decim) * s);
		h->ch_mask |= (uint8_t)(1u << ch);
		k++;
	}
	w->t_us += w->rec * w->sample_ns * 1e-3;
	h->time_us = (uint64_t)w->t_us;
	return sizeof(*h) + (size_t)k * points;
}
