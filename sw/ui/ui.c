/* The scope screen and controls (ui.h, docs/20 §3) */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ui.h"

const float ui_ranges[UI_RANGES] = {
	0.002f, 0.005f, 0.01f, 0.02f, 0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f,
};
const char *const ui_range_names[UI_RANGES] = {
	"2m", "5m", "10m", "20m", "50m", "100m", "200m", "500m", "1", "2", "5", "10",
};

/* time/div, 1-2-5 */
static const double tdiv_tab[] = {
	100e-12, 200e-12, 500e-12,	/* RIS, or a channel with more than one digitizer (ui_tdiv_low) */
	1e-9, 2e-9, 5e-9, 10e-9,	/* from u->tdiv_min on */
	20e-9, 50e-9, 100e-9, 200e-9, 500e-9, 1e-6, 2e-6, 5e-6, 10e-6, 20e-6, 50e-6, 100e-6, 200e-6, 500e-6,
	1e-3, 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3, 200e-3, 500e-3, 1.0, 2.0, 5.0, 10.0,
};
const uint32_t ui_records[UI_RECORDS] = {
	500, 1000, 2500, 5000, 10000, 25000, 50000, 100000, 250000, 500000, 1000000, 2000000,
	4000000, 8000000,
};
#define TDIV_FIRST	(-UI_TDIV_RIS)		/* the index of 1 ns, struct ui_settings' 0 */
#define TDIVS		((int)(sizeof(tdiv_tab) / sizeof(tdiv_tab[0])) - TDIV_FIRST)
#define TDIV_20NS	4
#define PTS_PER_DIV	100	/* points per division at the slower rates */
#define FINE_POINTS	((WAVE_POINTS_MAX - 34) / 1.02)	/* on the 10 divisions, with u->fine */
#define SAMPLE_MIN_NS	4.0	/* 937x: one channel per ADC (docs/19 §2.24); the default of sample_min_ns */
#define REC_MARGIN	64	/* both sides: the trigger lands on a 16-sample block, 9 samples + 20 ns late */
#define LEVEL_STEP	0.04f	/* one ADC count at 25 per division */
#define EXT_STEP	0.02f	/* 5 mV, 25 mV: the external input's */
#define LEVEL_MAX	4.8f
#define OFFSET_MAX	10.0f
#define MESSAGE_TICKS	60	/* renders */

static const ui_color ch_col[UI_CHANNELS] = {
	UI_RGB(255, 235, 60), UI_RGB(255, 110, 200), UI_RGB(80, 220, 255), UI_RGB(90, 255, 110),
};
#define COL_BG		UI_RGB(0, 0, 0)
#define COL_GRID	UI_RGB(70, 70, 80)
#define COL_AXIS	UI_RGB(120, 120, 130)
#define COL_TEXT	UI_RGB(220, 220, 220)
#define COL_DIM		UI_RGB(130, 130, 140)
#define COL_MENU	UI_RGB(30, 40, 70)
#define COL_MENU_HI	UI_RGB(60, 80, 140)
#define COL_WARN	UI_RGB(255, 170, 60)

static const char *const cpl_names[] = { "DC 1M", "AC 1M", "GND", "DC 50" };
static const char *const bwl_names[] = { "full", "200 MHz", "25 MHz" };
static const char *const tcpl_names[] = { "DC", "AC", "LF REJ", "HF REJ", "HF" };
static const char *const mode_names[] = { "AUTO", "NORM", "SINGLE", "STOP" };

void ui_notice(struct ui *u, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(u->message, sizeof(u->message), fmt, ap);
	va_end(ap);
	u->message_ticks = MESSAGE_TICKS;
}

static bool stopped(const struct ui *u)
{
	return u->s.trig_mode == UI_TRIG_STOP || (u->s.trig_mode == UI_TRIG_SINGLE && u->single_done);
}

static int clampi(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static void push_vert(struct ui *u, int ch)
{
	u->overload &= (uint8_t)~(1u << ch);
	if (u->host.vert != NULL)
		u->host.vert(u->host.ctx, ch, &u->s.ch[ch]);
}

static bool seq_on(const struct ui *u)
{
	return u->seq_ok && u->s.seq;
}

static void push_trigger(struct ui *u);

void ui_trig_type_set(struct ui *u, int type)
{
	if (!u->smart_ok || type < UI_TRIG_EDGE || type >= UI_TRIG_TYPES || type == u->s.trig_type)
		return;
	u->s.trig_type = type;
	push_trigger(u);
}

const char *const ui_src_names[UI_SOURCES] = { "1", "2", "3", "4", "Ext", "Ext5", "Line" };

int ui_trig_srcs(const struct ui *u)
{
	return !u->ext_ok ? UI_CHANNELS : u->smart_ok && u->s.trig_type != UI_TRIG_EDGE ? UI_SRC_LINE : UI_SOURCES;
}

void ui_trig_src_next(struct ui *u)
{
	u->s.trig_src = (u->s.trig_src + 1) % ui_trig_srcs(u);
	push_trigger(u);
}

bool ui_src_shown(const struct ui *u)
{
	return u->s.trig_src < UI_CHANNELS;
}

double ui_src_vdiv(const struct ui *u)
{
	return ui_src_shown(u) ? ui_vdiv(&u->s.ch[u->s.trig_src]) : u->s.trig_src == UI_SRC_EXT ? UI_EXT_VDIV :
	    u->s.trig_src == UI_SRC_EXT5 ? UI_EXT5_VDIV : 0;
}

static float level_step(const struct ui *u)
{
	return ui_src_shown(u) ? LEVEL_STEP : EXT_STEP;
}

static void push_ext50(struct ui *u)
{
	if (u->host.ext50 != NULL && u->ext_ok)
		u->host.ext50(u->host.ctx, u->s.ext50);
}

void ui_ext50_set(struct ui *u, bool on)
{
	u->s.ext50 = on;
	push_ext50(u);
}

int ui_trig_cpl(const struct ui *u)
{
	return UI_SRC(u->s).cpl;
}

int ui_trig_cpls(const struct ui *u)
{
	return u->s.trig_src == UI_SRC_LINE ? 1 : u->smart_ok && u->s.trig_type != UI_TRIG_EDGE ? UI_TCPL_HF : UI_TCPL_HF + 1;
}

void ui_trig_cpl_next(struct ui *u)
{
	UI_SRC(u->s).cpl = (ui_trig_cpl(u) + 1) % ui_trig_cpls(u);
	push_trigger(u);
}

int ui_slopes(const struct ui *u)
{
	const bool edge = !u->smart_ok || u->s.trig_type == UI_TRIG_EDGE;

	return ui_trig_cpl(u) == UI_TCPL_HF && edge ? 1 : u->window_ok && edge && u->s.trig_src != UI_SRC_LINE ? 3 : 2;
}

void ui_slope_next(struct ui *u)
{
	UI_SRC(u->s).slope = (UI_SRC(u->s).slope + 1) % ui_slopes(u);
	push_trigger(u);
}

bool ui_window(const struct ui *u)
{
	return ui_slopes(u) == 3 && UI_SRC(u->s).slope == UI_SLOPE_WINDOW;
}

void ui_window_turn(struct ui *u, int delta)
{
	UI_SRC(u->s).window_div = clampf(UI_SRC(u->s).window_div + level_step(u) * (float)delta, UI_WINDOW_MIN,
	    LEVEL_MAX - fabsf(UI_SRC(u->s).level_div));
	push_trigger(u);
}

/* the comparator has the source's DC, and so its offset on the screen */
static bool level_dc(const struct ui *u)
{
	return ui_trig_cpl(u) == UI_TCPL_DC || ui_trig_cpl(u) == UI_TCPL_HFREJ;
}

/* a value turned in its third digit, in steps of least at least; coarser when turned fast */
static double turned(double v, int delta, double least)
{
	double dec = fmax(pow(10, floor(log10(v) + 1e-9) - 2), least);
	double n = floor(v / dec + 0.5) + (delta >= -1 && delta <= 1 ? delta : 10 * delta);

	if (n < 100 && dec > 1.01 * least) {		/* below the decade its steps are smaller */
		dec /= 10;
		n = delta >= -1 ? 999 : 990;
	}
	return n * dec;
}

int ui_hold(const struct ui *u)
{
	return u->hold_ok && (!u->smart_ok || u->s.trig_type == UI_TRIG_EDGE) ? u->s.hold : UI_HOLD_OFF;
}

void ui_hold_next(struct ui *u)
{
	u->s.hold = (u->s.hold + 1) % 3;
	push_trigger(u);
}

void ui_hold_turn(struct ui *u, int delta)
{
	if (delta == 0 || ui_hold(u) == UI_HOLD_OFF)
		return;
	if (u->s.hold == UI_HOLD_TIME)
		u->s.hold_s = fmin(fmax(turned(u->s.hold_s, delta, 1e-11), UI_LIMIT_MIN_S), UI_LIMIT_MAX_S);
	else
		u->s.hold_n = (int)fmin(fmax(floor(turned(u->s.hold_n, delta, 1) + 0.5), 1), UI_HOLD_EVENTS_MAX);
	push_trigger(u);
}

void ui_limit_turn(struct ui *u, bool gt, int delta)
{
	struct ui_limits *q = ui_limits(u);
	double *v, min;

	if (q == NULL || delta == 0)
		return;
	v = gt ? &q->gt_s : &q->lt_s;
	min = u->s.trig_type == UI_TRIG_INTERVAL || u->s.trig_type == UI_TRIG_DROPOUT ? UI_LIMIT_MIN_S : UI_WIDTH_MIN_S;
	*v = fmin(fmax(turned(*v, delta, 1e-11), min), UI_LIMIT_MAX_S);	/* 10 ps at least */
	if (gt ? q->gt_on : q->lt_on)
		push_trigger(u);
}

bool ui_two_levels(const struct ui *u)
{
	return u->smart_ok && (u->s.trig_type == UI_TRIG_RUNT || u->s.trig_type == UI_TRIG_SLEW);
}

void ui_upper_turn(struct ui *u, int delta)
{
	UI_SRC(u->s).upper_div = clampf(UI_SRC(u->s).upper_div + level_step(u) * (float)delta, UI_SRC(u->s).level_div + UI_RUNT_GAP, LEVEL_MAX);
	push_trigger(u);
}

void ui_limit_press(struct ui *u, bool gt)
{
	struct ui_limits *q = ui_limits(u);

	if (q == NULL || u->s.trig_type == UI_TRIG_DROPOUT)
		return;
	if (gt)
		q->gt_on = !q->gt_on;
	else
		q->lt_on = !q->lt_on;
	push_trigger(u);
}

/* RIS chosen, and a time/div for it */
static bool ris_on(const struct ui *u)
{
	return u->ris_ok && u->s.ris && !u->s.seq && ui_tdiv_s(u) <= UI_RIS_MAX_S * 1.001;
}

static void push_timebase(struct ui *u)
{
	double s;
	uint32_t n;

	if (u->s.tdiv < ui_tdiv_low(u))		/* more inputs now, or no RIS */
		u->s.tdiv = ui_tdiv_low(u);
	u->inputs_set = (uint8_t)ui_inputs(u);
	u->seq_running = u->seq_have = u->seq_want = false;
	u->ris_have = u->ris_need = 0;
	if (u->host.sequence != NULL)
		u->host.sequence(u->host.ctx, seq_on(u) ? u->s.seq_count : 0, u->s.seq_auto_s);
	ui_timebase(u, &s, &n);
	if (u->host.timebase != NULL)
		u->host.timebase(u->host.ctx, s, n);
}

struct ui_limits *ui_limits(struct ui *u)
{
	return u->smart_ok && u->s.trig_type != UI_TRIG_EDGE ? &u->s.lim[u->s.trig_type - UI_TRIG_WIDTH] : NULL;
}

static void push_trigger(struct ui *u)
{
	const struct ui_limits *q = ui_limits(u);

	if (u->s.trig_src >= ui_trig_srcs(u))
		u->s.trig_src = u->active_ch;
	if (ui_trig_cpl(u) == UI_TCPL_HF) {	/* the manual's: one slope, and AC with a SMART trigger */
		if (q != NULL)
			UI_SRC(u->s).cpl = UI_TCPL_AC;
	}
	if (UI_SRC(u->s).slope >= ui_slopes(u))
		UI_SRC(u->s).slope = 0;
	if (ui_window(u)) {			/* it stays as large as it is and stops at the end */
		const float end = LEVEL_MAX - UI_SRC(u->s).window_div;

		UI_SRC(u->s).level_div = clampf(UI_SRC(u->s).level_div, -end, end);
	}
	if (ui_two_levels(u)) {	/* the lower level pushes the upper one */
		UI_SRC(u->s).level_div = fminf(UI_SRC(u->s).level_div, LEVEL_MAX - UI_RUNT_GAP);
		UI_SRC(u->s).upper_div = fmaxf(UI_SRC(u->s).upper_div, UI_SRC(u->s).level_div + UI_RUNT_GAP);
	}
	if (u->host.smart != NULL)
		u->host.smart(u->host.ctx, q != NULL ? u->s.trig_type : UI_TRIG_EDGE, q != NULL && q->lt_on ? q->lt_s : 0,
		    q != NULL && q->gt_on ? q->gt_s : 0);
	if (u->host.holdoff != NULL && u->hold_ok)
		u->host.holdoff(u->host.ctx, ui_hold(u) == UI_HOLD_TIME ? u->s.hold_s : 0,
		    ui_hold(u) == UI_HOLD_EVENTS ? u->s.hold_n : 0);
	if (u->host.trigger != NULL)
		u->host.trigger(u->host.ctx, u->s.trig_src, UI_SRC(u->s).slope, ui_trig_cpl(u), UI_SRC(u->s).level_div);
}

void ui_init(struct ui *u, const struct ui_host *host)
{
	int i;

	memset(u, 0, sizeof(*u));
	if (host != NULL)
		u->host = *host;
	for (i = 0; i < UI_CHANNELS; i++) {
		u->s.ch[i].on = true;
		u->s.ch[i].range = 7;		/* 500 mV/div */
		u->s.ch[i].coupling = WAVE_CPL_DC1M;
		u->s.ch[i].bwl = WAVE_BWL_FULL;
	}
	for (i = 0; i < UI_SOURCES; i++) {
		u->s.trig_in[i].level_div = i < UI_CHANNELS ? 0.5f : 0;
		u->s.trig_in[i].upper_div = 1.5f;
		u->s.trig_in[i].window_div = 1;
	}
	u->tdiv_min = TDIV_20NS;
	for (i = 0; i < 2; i++)
		u->s.lim[i] = (struct ui_limits){ .lt_on = true, .lt_s = 1e-6, .gt_s = 1e-6 };
	u->s.lim[UI_TRIG_DROPOUT - UI_TRIG_WIDTH] = (struct ui_limits){ .gt_on = true, .lt_s = 1e-6, .gt_s = 1e-6 };
	u->s.tdiv = 8;				/* 500 ns/div */
	u->s.trig_src = 1;			/* ch2: the CAL output on the bench */
	u->s.lim[UI_TRIG_RUNT - UI_TRIG_WIDTH] = (struct ui_limits){ .lt_s = 1e-6, .gt_s = 1e-6 };
	u->s.lim[UI_TRIG_SLEW - UI_TRIG_WIDTH] = (struct ui_limits){ .lt_s = 100e-9, .gt_s = 100e-9 };
	u->s.hold_s = 1e-6;
	u->s.hold_n = 1;
	u->s.trig_pct = 50;
	u->s.rec = 4;				/* 10 k */
	u->s.trig_mode = UI_TRIG_AUTO;
	u->active_ch = 1;
	u->sample_min_ns = SAMPLE_MIN_NS;
	u->range_max = 10;
	u->s.seq_count = 10;
	u->s.seq_auto_s = 1;
}

const float ui_attens[UI_ATTENS] = { 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000 };

double ui_vdiv_bnc(const struct ui_channel *c)
{
	return c->var_vdiv > 0 ? c->var_vdiv : ui_ranges[c->range];
}

double ui_atten(const struct ui_channel *c)
{
	return c->probe > 0 ? c->probe : c->atten > 0 ? c->atten : 1;
}

double ui_vdiv(const struct ui_channel *c)
{
	return ui_vdiv_bnc(c) * ui_atten(c);
}

double ui_level_volts(const struct ui *u, float level_div)
{
	const float zero = ui_src_shown(u) && level_dc(u) ? u->s.ch[u->s.trig_src].offset_div : 0;

	return (double)(level_div - zero) * ui_src_vdiv(u);
}

float ui_level_pos(const struct ui *u, float level_div)
{
	return level_div + (level_dc(u) || !ui_src_shown(u) ? 0 : u->s.ch[u->s.trig_src].offset_div);
}

float ui_offset_max(const struct ui *u, int ch)
{
	const struct ui_fet *f = &u->fet[ch];

	return f->on && f->offset_max > 0 ? f->offset_max / (float)ui_vdiv_bnc(&u->s.ch[ch]) : OFFSET_MAX;
}

static void offset_limit(struct ui *u, int ch)
{
	const float max = ui_offset_max(u, ch);

	u->s.ch[ch].offset_div = clampf(u->s.ch[ch].offset_div, -max, max);
}

/* V/div was was */
static void vdiv_changed(struct ui *u, int ch, double was)
{
	struct ui_channel *c = &u->s.ch[ch];

	if (u->fet[ch].on)
		c->offset_div = (float)(c->offset_div * was / ui_vdiv_bnc(c));
	offset_limit(u, ch);
}

int ui_range_max(const struct ui *u, int ch)
{
	const struct ui_channel *c = &u->s.ch[ch];
	const struct ui_fet *f = &u->fet[ch];
	int last = (f->on || c->coupling == WAVE_CPL_DC50) && u->range_max > UI_RANGE_50 ? UI_RANGE_50 : u->range_max;

	while (f->on && f->vdiv_max > 0 && last > 0 && ui_ranges[last] > f->vdiv_max * 1.001f)
		last--;
	return last;
}

static int range_max(const struct ui *u, const struct ui_channel *c)
{
	return ui_range_max(u, (int)(c - u->s.ch));
}

static void vert_changed(struct ui *u, int ch)
{
	push_vert(u, ch);
	if (ch == u->s.trig_src)
		push_trigger(u);
}

void ui_coupling_set(struct ui *u, int ch, int coupling)
{
	struct ui_channel *c = &u->s.ch[ch];
	const struct ui_fet *f = &u->fet[ch];
	const double was = ui_vdiv_bnc(c);

	if (f->on && (coupling == WAVE_CPL_DC50 || (coupling == WAVE_CPL_AC1M && !f->ac)))
		coupling = WAVE_CPL_DC1M;
	c->coupling = coupling;
	if (ui_vdiv_bnc(c) > (double)ui_ranges[range_max(u, c)] * 1.0001) {
		c->range = range_max(u, c);
		c->var_vdiv = 0;
		vdiv_changed(u, ch, was);
	}
	vert_changed(u, ch);
}

void ui_fet_set(struct ui *u, int ch, const struct ui_fet *f)
{
	u->fet[ch] = *f;
	u->s.ch[ch].probe = f->on ? f->atten : 0;
	if (f->on)
		ui_coupling_set(u, ch, u->s.ch[ch].coupling);
}

void ui_atten_step(struct ui *u, int ch, int n)
{
	struct ui_channel *c = &u->s.ch[ch];
	const double now = c->atten > 0 ? c->atten : 1;
	int i;

	if (c->probe > 0)
		return;
	for (i = 0; i < UI_ATTENS - 1 && ui_attens[i] < now * 0.999; i++)
		;
	c->atten = ui_attens[clampi(i + n, 0, UI_ATTENS - 1)];
}

/* V/div v at the BNC: its range, or VAR for one that is none */
static void vdiv_set(const struct ui *u, struct ui_channel *c, float v)
{
	const int last = range_max(u, c);
	int i;

	v = clampf(v, ui_ranges[0], ui_ranges[last]);
	for (i = 0; i < last && ui_ranges[i + 1] <= v * 1.001f; i++)
		;
	c->range = i;
	c->var_vdiv = u->var_ok && fabsf(v / ui_ranges[i] - 1) > 0.002f ? v : 0;
}

static bool same_vert(const struct ui_channel *a, const struct ui_channel *b)
{
	return a->range == b->range && a->var_vdiv == b->var_vdiv && a->coupling == b->coupling && a->offset_div == b->offset_div;
}

int ui_preset(const struct ui *u, int ch)
{
	return u->preset[ch] != UI_PRESET_NORMAL && same_vert(&u->s.ch[ch], &u->set[ch]) ? u->preset[ch] : UI_PRESET_NORMAL;
}

void ui_preset_next(struct ui *u, int ch)
{
	static const struct { float vdiv, offset; } sets[UI_PRESETS] = { { 0, 0 }, { 0.2f, 1.25f }, { 1.0f, -3.0f } };
	struct ui_channel *c = &u->s.ch[ch];
	const int now = ui_preset(u, ch), next = (now + 1) % UI_PRESETS;

	if (now == UI_PRESET_NORMAL)
		u->manual[ch] = *c;
	if (next == UI_PRESET_NORMAL) {
		c->range = u->manual[ch].range;
		c->var_vdiv = u->manual[ch].var_vdiv;
		c->coupling = u->manual[ch].coupling;
		c->offset_div = u->manual[ch].offset_div;
	} else {
		c->coupling = WAVE_CPL_DC1M;
		vdiv_set(u, c, sets[next].vdiv / (float)ui_atten(c));
		c->offset_div = sets[next].offset / (float)ui_vdiv(c);
		offset_limit(u, ch);
	}
	u->preset[ch] = (uint8_t)next;
	u->set[ch] = *c;
	vert_changed(u, ch);
}

unsigned ui_front_end(struct ui *u, const struct wave_hdr *h, bool current)
{
	/* by WAVE_PR_*; the ProBus ones say it over their bus (ui_fet_set) */
	static const float attens[WAVE_PR_CODES] = { 0, 1, 10, 100, 1, 2, 5, 20, 50, 200, 500, 1000, 10, 0, 0, 0 };
	unsigned grounded = 0;
	int ch;

	for (ch = 0; ch < UI_CHANNELS; ch++) {
		struct ui_channel *c = &u->s.ch[ch];
		const struct wave_ch *w = &h->ch[ch];

		if (!(w->counts_per_div > 0))		/* an answer without the channels' part */
			continue;
		if (u->fet[ch].on && (!(w->flags & WAVE_CH_PROBE) || WAVE_CH_PROBE_CODE(w->flags) != WAVE_PR_BUS)) {
			const float was = c->offset_div;

			u->fet[ch].on = false;
			offset_limit(u, ch);
			if (c->offset_div != was)	/* the adapter has the input at the end of its own range */
				vert_changed(u, ch);
		}
		c->probe = u->fet[ch].on ? u->fet[ch].atten :
		    w->flags & WAVE_CH_PROBE ? attens[WAVE_CH_PROBE_CODE(w->flags)] : 0;
		if (current && (w->flags & WAVE_CH_OVERLOAD) && (c->coupling == WAVE_CPL_DC50 || (u->fet[ch].on && c->coupling != WAVE_CPL_GND))) {
			c->coupling = WAVE_CPL_GND;
			grounded |= 1u << ch;
		}
	}
	u->overload |= (uint8_t)grounded;
	if (current && (h->ch[0].flags & WAVE_CH_EXT_OVERLOAD) && h->ch[0].counts_per_div > 0 && u->s.ext50) {
		u->s.ext50 = false;
		grounded |= 1u << UI_SRC_EXT;
	}
	return grounded;
}

#define VAR_DECADES	5	/* 1 mV .. 99 V */
#define VAR_PER_DECADE	160

float ui_var_step(float v, int n)
{
	static float grid[VAR_DECADES * VAR_PER_DECADE];
	int i, j, lo, hi;

	if (grid[0] == 0) {
		for (j = i = 0; j < VAR_DECADES; j++) {
			const double d = pow(10, j - 3) / 100;
			int m;

			for (m = 100; m < 200; m += 2)
				grid[i++] = (float)(m * d);
			for (m = 200; m < 500; m += 5)
				grid[i++] = (float)(m * d);
			for (m = 500; m < 1000; m += 10)
				grid[i++] = (float)(m * d);
		}
	}
	/* the grid value nearest v (v is on it, or the next one along) */
	for (lo = 0, hi = VAR_DECADES * VAR_PER_DECADE - 1; hi - lo > 1;) {
		i = (lo + hi) / 2;
		if (grid[i] <= v)
			lo = i;
		else
			hi = i;
	}
	i = fabsf(grid[hi] / v - 1) < fabsf(grid[lo] / v - 1) ? hi : lo;
	i = clampi(i + n, 0, VAR_DECADES * VAR_PER_DECADE - 1);
	return grid[i];
}

void ui_apply_all(struct ui *u)
{
	int i;

	for (i = 0; i < UI_CHANNELS; i++)
		push_vert(u, i);
	push_timebase(u);
	push_ext50(u);
	push_trigger(u);
}

void ui_changed(struct ui *u, unsigned what, int ch)
{
	if ((what & UI_CHG_VERT) && ch >= 0 && ch < UI_CHANNELS)
		push_vert(u, ch);
	if (what & UI_CHG_TIMEBASE)
		push_timebase(u);
	if (what & UI_CHG_TRIGGER)
		push_trigger(u);
}

double ui_tdiv_s(const struct ui *u)
{
	return tdiv_tab[u->s.tdiv + TDIV_FIRST];
}

unsigned ui_inputs(const struct ui *u)
{
	unsigned m = 0, i, n = 0;

	if (!u->comb_ok || ui_rolling(u) || ris_on(u) || u->s.chan_use == UI_USE_4)
		return 0xf;
	if (u->s.chan_use != UI_USE_AUTO)
		return u->s.chan_use == UI_USE_2 ? 0x6 : 0x2;
	for (i = 0; i < UI_CHANNELS; i++)
		if (u->s.ch[i].on || (u->need_mask & (1u << i))) {
			m |= 1u << i;
			n++;
		}
	return n == 1 || n == 2 ? m : 0xf;
}

/* digitizers an input */
static unsigned comb(const struct ui *u)
{
	const unsigned m = ui_inputs(u);

	return m == 0xf ? 1 : (m & (m - 1)) != 0 ? 2 : 4;
}

int ui_tdiv_low(const struct ui *u)
{
	if (ris_on(u))
		return UI_TDIV_RIS;
	/* 20 samples on the screen, or 16 with 8 GS/s */
	return u->tdiv_min > 0 ? u->tdiv_min : comb(u) == 4 ? -2 : comb(u) == 2 ? -1 : 0;
}

/* the longest segment the memory has room for (lc584_seq_max, 256K MAM424s, or chip a alone below 2 M) */
static uint32_t seq_room(const struct ui *u, int count)
{
	const unsigned c = comb(u), two = u->rec_max >= 1000000;
	const int blocks = (two ? 16384 : 2048) / (two ? (count + 1) / 2 : count) - 5;

	return blocks <= 0 ? 0 : (uint32_t)blocks * 64 * c - (c > 1 ? c : 0);
}

/* the samples rec_plan() takes for a record of n, at most: the margins on both sides */
static double rec_room(uint32_t n)
{
	return n * 1.027 + 34;
}

uint32_t ui_record_max(const struct ui *u)
{
	static const uint32_t small[] = { 250, 100 };
	uint32_t room;
	int i;

	if (!seq_on(u))
		return u->rec_max * comb(u);
	room = seq_room(u, u->s.seq_count);
	for (i = UI_RECORDS - 1; i >= 0; i--)
		if (ui_records[i] <= u->rec_max * comb(u) && rec_room(ui_records[i]) <= room)
			return ui_records[i];
	return rec_room(small[0]) <= room ? small[0] : small[1];
}

int ui_seq_max(const struct ui *u)
{
	int n = UI_SEQ_MAX;

	while (n > 2 && seq_room(u, n) < rec_room(100))
		n--;
	return n;
}

void ui_seq_set(struct ui *u, bool on, int count)
{
	if (!u->seq_ok)
		return;
	if (on)				/* Sequence is Single Shot */
		ui_ris_set(u, false);
	u->s.seq = on;
	u->s.seq_count = clampi(count, 2, ui_seq_max(u));
	u->seq_view = 0;
	u->single_done = false;
	push_timebase(u);
}

void ui_seq_step(struct ui *u, int n)
{
	int c = u->s.seq_count, d;

	for (; n != 0; n += n > 0 ? -1 : 1) {
		/* steps of 5 to 10 % of the number: 1 to 20, 2 to 50, 5 to 100, 10 to 200 .. */
		const int v = n > 0 ? c : c - 1;

		d = v < 20 ? 1 : v < 50 ? 2 : v < 100 ? 5 : v < 200 ? 10 : v < 500 ? 20 : v < 1000 ? 50 : v < 2000 ? 100 :
		    v < 5000 ? 200 : 500;
		c = n > 0 ? c / d * d + d : (c - 1) / d * d;
		c = clampi(c, 2, ui_seq_max(u));
	}
	if (c != u->s.seq_count)
		ui_seq_set(u, u->s.seq, c);
}

void ui_seq_show(struct ui *u, int view)
{
	const int n = u->seq_have ? u->seq_done : u->s.seq_count;

	view = clampi(view, 0, n);
	if (seq_on(u) && view != u->seq_view) {
		u->seq_view = view;
		u->seq_want = u->seq_have;
	}
}

uint32_t ui_record(const struct ui *u)
{
	const uint32_t max = ui_record_max(u);

	return ui_records[u->s.rec] < max ? ui_records[u->s.rec] : max;
}

void ui_ris_set(struct ui *u, bool on)
{
	if (!u->ris_ok || u->s.seq || on == u->s.ris)
		return;
	u->s.ris = on;
	u->single_done = false;
	push_timebase(u);
}

unsigned ui_ris_bins(const struct ui *u)
{
	static const uint8_t bins[] = { 25, 10, 5, 2 };		/* 20, 50, 100, 250 ps */
	const double span = UI_GRID_X * ui_tdiv_s(u) * 1e9;
	unsigned i;

	if (ris_on(u))
		for (i = 0; i < sizeof(bins); i++)
			if (span * bins[i] / 0.5 <= ui_record(u) * (1 + 1e-9))
				return bins[i];
	return 0;
}

/* rec_max: the period, the samples between two points of a frame, and the points */
static double rec_plan(const struct ui *u, uint32_t *decim, uint32_t *points)
{
	static const double m[] = { 1, 2, 4, 5 };
	const double span = UI_GRID_X * tdiv_tab[u->s.tdiv + TDIV_FIRST] * 1e9;
	double n = ui_record(u), want, dec, p, on;
	const double pmin = u->sample_min_ns / comb(u);
	const unsigned bins = ui_ris_bins(u);
	int i = 0;

	if (ui_rolling(u) && n > UI_ROLL_REC)
		n = UI_ROLL_REC;
	want = fmax(span / n, pmin) * (1 - 1e-9);
	for (p = bins != 0 ? 0.5 / bins : pmin < 0.5 ? pmin : 0.5, dec = 1; bins == 0 && p < want; ) {
		if (p > 0 && p < 0.5) {
			p *= 2;
			continue;
		}
		p = dec * m[i];
		if (++i == 4) {
			i = 0;
			dec *= 10;
		}
		if (p == 4)
			p = 0;
	}
	/* at least 100 points a division, where there are samples for them; or what the frame's margins (below) leave */
	if (u->fine)
		*decim = (uint32_t)fmax(1, ceil(span / FINE_POINTS / p * (1 - 1e-9)));
	else
		*decim = (uint32_t)fmax(1, floor(span / (UI_GRID_X * PTS_PER_DIV) / p * (1 + 1e-9)));
	on = ceil(span / (p * *decim) * (1 - 1e-9));
	/* both sides: 1 % for a trigger at the edge, and what the interpolation takes when every sample is a point */
	*points = (uint32_t)(on + ceil(on / 50) + (*decim == 1 ? 32 : 4));
	return p;
}

void ui_timebase(const struct ui *u, double *sample_ns, uint32_t *rec_points)
{
	double t = tdiv_tab[u->s.tdiv + TDIV_FIRST] * 1e9, s = t / PTS_PER_DIV;
	uint32_t n, decim;

	if (u->rec_max != 0) {
		*sample_ns = rec_plan(u, &decim, &n);
		*rec_points = n * decim;
		return;
	}
	if (s < u->sample_min_ns)
		s = u->sample_min_ns;
	n = (uint32_t)ceil(UI_GRID_X * t / s) + REC_MARGIN;
	*sample_ns = s;
	*rec_points = (n + 15) / 16 * 16;
}

double ui_samples(const struct ui *u)
{
	double s;
	uint32_t n;

	ui_timebase(u, &s, &n);
	return UI_GRID_X * tdiv_tab[u->s.tdiv + TDIV_FIRST] * 1e9 / s;
}

void ui_record_step(struct ui *u, int n)
{
	int top = UI_RECORDS - 1, v;

	while (top > 0 && ui_records[top] > ui_record_max(u))
		top--;
	v = clampi(u->s.rec + n, 0, top);
	if (u->rec_max != 0 && v != u->s.rec) {
		u->s.rec = v;
		push_timebase(u);
	}
}

double ui_trig_div(const struct ui *u)
{
	return u->s.trig_pct / 100.0 * UI_GRID_X - u->s.delay_div;
}

bool ui_rolling(const struct ui *u)
{
	return !seq_on(u) && u->roll_from_s > 0 && tdiv_tab[u->s.tdiv + TDIV_FIRST] >= u->roll_from_s * 0.999;
}

/* the frame on the screen is all segments of a sequence */
static bool seq_all(const struct wave_hdr *h)
{
	return (h->status & WAVE_ST_SEQ) && h->seg == 0 && h->roll_first != 0;
}

double ui_point_ns(const struct ui *u)
{
	const struct wave_hdr *h = &u->hdr;

	if (seq_all(h))
		return UI_GRID_X * tdiv_tab[u->s.tdiv + TDIV_FIRST] * 1e9 / h->roll_first;
	return h->sample_ns * (h->decim != 0 ? h->decim : 1);
}

double ui_trace_tp(const struct ui *u)
{
	const struct wave_hdr *h = &u->hdr;
	const double per_div = tdiv_tab[u->s.tdiv + TDIV_FIRST] * 1e9 / ui_point_ns(u);

	if (seq_all(h))				/* the first point at the left edge */
		return ui_trig_div(u) * per_div;

	if (h->status & WAVE_ST_ROLL)	/* the last point at the right edge */
		return h->points - 1 - (UI_GRID_X - ui_trig_div(u)) * per_div;
	return (h->status & WAVE_ST_TRIGGERED) ? h->trig_pos :
	    h->points * u->s.trig_pct / 100.0 - u->s.delay_div * per_div;
}

/* the points a request asks for at this time base */
int ui_points(const struct ui *u)
{
	double s;
	uint32_t n, decim;

	if (u->rec_max != 0) {
		rec_plan(u, &decim, &n);
		return (int)n;
	}
	ui_timebase(u, &s, &n);
	return (int)(n <= WAVE_POINTS_MAX ? n : WAVE_POINTS_DEFAULT);
}

/* a roll reply: its points after the ones held, the oldest dropped beyond the screen's; a new start clears them */
static void roll_frame(struct ui *u, const struct wave_hdr *hdr, const int8_t *data)
{
	const int p = ui_points(u), k = hdr->points, m = k < p ? k : p;
	int i, j = 0, v = u->hdr.points, drop;

	if ((hdr->status & WAVE_ST_ROLL_START) || !(u->hdr.status & WAVE_ST_ROLL) || u->roll_points != p ||
	    u->hdr.decim != hdr->decim || u->hdr.sample_ns != hdr->sample_ns)
		v = 0;
	drop = v + m > p ? v + m - p : 0;
	for (i = 0; i < UI_CHANNELS; i++) {
		memmove(u->data[i], u->data[i] + drop, (size_t)(v - drop));
		if (hdr->ch_mask & (1u << i))	/* the newest m of the channel's k */
			memcpy(u->data[i] + v - drop, data + (size_t)j++ * k + (k - m), (size_t)m);
		else
			memset(u->data[i] + v - drop, 0, (size_t)m);
	}
	u->roll_next = hdr->roll_first + (uint32_t)k;
	u->roll_points = p;
	u->hdr = *hdr;
	u->hdr.points = (uint16_t)(v - drop + m);
	u->have_frame = true;
}

/* the point at the left edge of the grid in the frame that req asks for, its trigger at the point asked for */
static double grid_point(const struct ui *u, const struct wave_req *req, double *per_div, uint32_t *decim)
{
	double s;
	uint32_t n;

	ui_timebase(u, &s, &n);
	*decim = n / req->points;
	*per_div = ui_tdiv_s(u) * 1e9 / (s * *decim);
	return (u->s.delay_div > 0 ? -u->s.delay_div * *per_div : req->points * req->trig_pct / 100) - ui_trig_div(u) * *per_div;
}

/* a sequence with all its segments: the points of each that are on the grid; the others are only the frame's margins */
static bool seq_points(const struct ui *u, struct wave_req *req)
{
	uint32_t decim;
	double per_div;
	const double x0 = grid_point(u, req, &per_div, &decim);
	const long from = lround(fmax(x0, 0)), to = lround(fmax(x0, 0) + UI_GRID_X * per_div);

	if (to > req->points || to < from + 2)
		return false;
	req->version = 2;
	req->hist_from = (uint16_t)from;
	req->hist_to = (uint16_t)to;
	return true;
}

/*
 * The points between u->hist_div in the frame that req asks for. The trigger comes up to a turn of an input's digitizers
 * after its point: half of one here, so that neither end is more than a point off once its place is known.
 */
static bool hist_points(const struct ui *u, const struct wave_req *req, unsigned *from, unsigned *to)
{
	const double a = fmin(u->hist_div[0], u->hist_div[1]), b = fmax(u->hist_div[0], u->hist_div[1]);
	uint32_t decim;
	double per_div, x0 = grid_point(u, req, &per_div, &decim);

	if (decim < 2)
		return false;			/* every sample is a point */
	x0 += 0.5 * comb(u) / decim;
	*from = (unsigned)fmin(fmax(ceil(x0 + a * per_div - 1e-6), 0), req->points);
	*to = (unsigned)fmin(fmax(floor(x0 + b * per_div + 1e-6) + 1, 0), req->points);
	return *to >= *from + 2;
}

bool ui_next_request(struct ui *u, struct wave_req *req)
{
	unsigned from, to;
	double s;
	uint32_t n;
	double rec_ms;
	bool stop = false, show = false;

	if (ui_auto_running(u))
		return ui_auto_request(u, req);
	if (seq_on(u) && u->seq_running && u->s.trig_mode == UI_TRIG_STOP)
		stop = true;			/* STOP: the segments so far */
	else if (seq_on(u) && u->seq_have && u->seq_want)
		show = true;
	else if (stopped(u))
		return false;
	/* a channel shown or hidden, or a math source: Automatic gives the digitizers to other inputs */
	if (ui_inputs(u) != u->inputs_set) {
		push_timebase(u);
		if (stop || show)		/* and the sequence is gone */
			return false;
	}
	ui_timebase(u, &s, &n);
	rec_ms = s * n * 1e-6;
	wave_req_init(req);
	req->flags = u->s.trig_mode == UI_TRIG_AUTO ? WAVE_REQ_AUTO : 0;
	/* auto: a free run after twice the record time, at least 100 ms; else poll every half second */
	req->timeout_ms = (uint16_t)(u->s.trig_mode == UI_TRIG_AUTO ? fmin(fmax(2 * rec_ms, 100), 60000) : 500);
	req->points = (uint16_t)ui_points(u);
	req->ch_mask = 0;
	for (int i = 0; i < UI_CHANNELS; i++)
		if (u->s.ch[i].on || i == u->s.trig_src || (u->need_mask & (1u << i)))
			req->ch_mask |= (uint8_t)(1u << i);
	req->trig_pct = (uint8_t)clampi(u->s.trig_pct, 1, 99);
	if (ui_rolling(u)) {
		/* the points since the last reply; the adapter waits for some */
		req->flags = WAVE_REQ_ROLL;
		req->timeout_ms = 200;
		req->roll_pos = (uint16_t)u->roll_next;
	}
	if (ui_ris_bins(u) != 0 && u->s.trig_mode == UI_TRIG_AUTO)
		req->timeout_ms = 1000;		/* AUTO shows what is there each second, as the LC584 */
	if (u->peak && req->flags != WAVE_REQ_ROLL && ui_ris_bins(u) == 0)
		req->flags |= WAVE_REQ_PEAK;
	if (u->hist && req->flags != WAVE_REQ_ROLL && ui_ris_bins(u) == 0 && !seq_on(u) && u->have_frame && u->hdr.version >= 2 &&
	    hist_points(u, req, &from, &to)) {
		wave_req_hist(req, from, to);
		if ((u->cross | u->edges) & req->ch_mask)
			wave_req_cross(req, u->cross & req->ch_mask, u->edges & req->ch_mask);
	}
	if (u->burst != 0 && req->flags != WAVE_REQ_ROLL && ui_ris_bins(u) == 0 && !seq_on(u) && u->s.trig_mode != UI_TRIG_SINGLE)
		wave_req_burst(req, u->burst, u->burst_ms);
	if (seq_on(u)) {
		/* start or go on, short waits so that STOP and the count come through; or the finished one's segments */
		req->flags = WAVE_REQ_SEQ | (stop ? WAVE_REQ_FORCE : u->s.trig_mode == UI_TRIG_AUTO ? WAVE_REQ_AUTO : 0);
		req->timeout_ms = 200;
		req->roll_pos = !show ? 0 : u->seq_view != 0 ? (uint16_t)u->seq_view : WAVE_SEQ_ALL;
		if (u->have_frame && u->hdr.version >= 2)
			seq_points(u, req);
	}
	return true;
}

const uint32_t *ui_hist(const struct ui *u, int ch, int *from, int *to)
{
	*from = u->hist_gate[0];
	*to = u->hist_gate[1];
	return u->have_frame && (u->hdr.status & WAVE_ST_HIST) && (u->hdr.ch_mask & (1u << ch)) ? u->hist_n[ch] : NULL;
}

const struct wave_cross *ui_cross(const struct ui *u, int ch)
{
	return u->have_frame && (u->hdr.status & WAVE_ST_CROSS) && (u->hdr.ch_mask & (1u << ch)) &&
	    u->cross_d[ch].n <= WAVE_CROSS_MAX ? &u->cross_d[ch] : NULL;
}

const struct wave_edges *ui_edges(const struct ui *u, int ch)
{
	return u->have_frame && (u->hdr.status & WAVE_ST_EDGES) && (u->hdr.ch_mask & (1u << ch)) &&
	    u->edges_d[ch].n[0] != WAVE_EDGES_NONE ? &u->edges_d[ch] : NULL;
}

int ui_peaks(const struct ui *u, int *group)
{
	*group = u->hdr.seg_done;
	return u->have_frame && (u->hdr.status & WAVE_ST_PEAK) ? u->hdr.seg : 0;
}

void ui_frame(struct ui *u, const struct wave_hdr *hdr, const int8_t *data)
{
	/* what the held traces have with them */
	const uint16_t more = WAVE_ST_PEAK | WAVE_ST_HIST | WAVE_ST_CROSS | WAVE_ST_EDGES;
	const int8_t *hist = data + (wave_hist_at(hdr) - sizeof(*hdr)), *cross = data + (wave_cross_at(hdr) - sizeof(*hdr));
	const int8_t *edges = data + (wave_edges_at(hdr) - sizeof(*hdr));
	int i, k = 0;

	u->frames++;
	if (ui_auto_running(u) || u->as.asked) {
		ui_auto_frame(u, hdr, data);
		return;
	}
	if (u->s.trig_mode == UI_TRIG_STOP || !(hdr->status & WAVE_ST_SEQ))
		u->seq_running = false;		/* asked once */
	if (hdr->status & WAVE_ST_SEQ) {
		if (!seq_on(u))
			return;			/* asked for before it was switched off */
		if (hdr->status & WAVE_ST_RETRY) {
			u->seq_running = u->seq_have = u->seq_want = false;
			return;
		}
		u->seq_done = hdr->seg_done;
		u->seq_running = (hdr->status & WAVE_ST_TIMEOUT) != 0;
		if (hdr->status & WAVE_ST_TRIGGERED) {
			const bool all = hdr->seg == 0;

			if (all && !u->seq_want) {	/* a new one is complete */
				u->seq_view = u->seq_view < u->seq_done ? u->seq_view : u->seq_done;
				u->seq_have = true;
				if (u->s.trig_mode == UI_TRIG_SINGLE)
					u->single_done = true;
			}
			u->seq_want = hdr->seg != u->seq_view;
			if (u->seq_want)
				return;			/* the one to show is asked for next */
		} else
			u->seq_have = u->seq_want = false;
	}
	if (hdr->status & WAVE_ST_RIS) {
		u->ris_have = hdr->seg_done;
		u->ris_need = hdr->seg;
		if (hdr->status & WAVE_ST_TIMEOUT)
			return;			/* on its way: the old one stays */
	}
	if ((hdr->status & WAVE_ST_ROLL) && hdr->points <= WAVE_POINTS_MAX) {
		roll_frame(u, hdr, data);
		if (hdr->points != 0)
			u->fresh++;
		return;
	}
	if (!(hdr->status & (WAVE_ST_TRIGGERED | WAVE_ST_AUTO)) || hdr->points > WAVE_POINTS_MAX ||
	    ((hdr->status & WAVE_ST_PEAK) && (hdr->seg > WAVE_PEAKS_MAX || hdr->seg_done == 0))) {
		/* keep the old traces and show the state; RETRY (a setting changed during the frame) is no state */
		if (!(hdr->status & WAVE_ST_RETRY))
			u->hdr.status = (uint16_t)((hdr->status & ~more) | (u->hdr.status & more));
		return;
	}
	u->hdr = *hdr;
	u->fresh++;
	for (i = 0; i < UI_CHANNELS; i++)
		if (hdr->ch_mask & (1u << i))
			memcpy(u->data[i], data + (size_t)k++ * hdr->points, hdr->points);
	if (hdr->status & WAVE_ST_PEAK) {
		data += (size_t)k * hdr->points;
		for (i = k = 0; i < UI_CHANNELS; i++)
			if (hdr->ch_mask & (1u << i))
				memcpy(u->peaks[i], data + (size_t)k++ * 2 * hdr->seg, 2u * hdr->seg);
	}
	if (hdr->status & WAVE_ST_HIST) {
		memcpy(u->hist_gate, hist, sizeof(u->hist_gate));
		hist += sizeof(u->hist_gate);
		for (i = 0; i < UI_CHANNELS; i++)
			if (hdr->ch_mask & (1u << i)) {
				memcpy(u->hist_n[i], hist, sizeof(u->hist_n[i]));
				hist += sizeof(u->hist_n[i]);
			}
	}
	for (i = 0; (hdr->status & WAVE_ST_CROSS) && i < UI_CHANNELS; i++)
		if (hdr->ch_mask & (1u << i)) {
			memcpy(&u->cross_d[i], cross, sizeof(u->cross_d[i]));
			cross += sizeof(u->cross_d[i]);
		}
	for (i = 0; (hdr->status & WAVE_ST_EDGES) && i < UI_CHANNELS; i++)
		if (hdr->ch_mask & (1u << i)) {
			memcpy(&u->edges_d[i], edges, sizeof(u->edges_d[i]));
			edges += sizeof(u->edges_d[i]);
		}
	u->have_frame = true;
	if (u->s.trig_mode == UI_TRIG_SINGLE && (hdr->status & WAVE_ST_TRIGGERED) && !(hdr->status & WAVE_ST_SEQ))
		u->single_done = true;
}

/* --- controls --- */

/* 1 % a click down to 0 %, then the post-trigger delay: 0.1 div a click up to 10 div, 1 to 100, 10 to 1000, 100 on */
static void delay_knob(struct ui *u, int delta)
{
	double d = u->s.delay_div, step;

	for (; delta < 0; delta++) {
		if (u->s.trig_pct > 0) {
			u->s.trig_pct--;
		} else if (u->delay_ok) {
			step = d < 9.95 ? 0.1 : d < 99.5 ? 1 : d < 995 ? 10 : 100;
			d = fmin((floor(d / step + 0.5) + 1) * step, UI_DELAY_MAX);
		}
	}
	for (; delta > 0; delta--) {
		if (d > 0.05) {
			step = d < 10.05 ? 0.1 : d < 100.5 ? 1 : d < 1005 ? 10 : 100;
			d = fmax((floor(d / step + 0.5) - 1) * step, 0);
			if (d < 0.05)
				d = 0;
		} else if (u->s.trig_pct < 100) {
			u->s.trig_pct++;
		}
	}
	if (d != u->s.delay_div) {
		u->s.delay_div = d;
		push_timebase(u);
	}
}

static void set_mode(struct ui *u, int mode)
{
	u->s.trig_mode = mode;
	u->single_done = false;
}

/* the soft keys MENU 1..7 of the open menu */
static void menu_key(struct ui *u, int k)
{
	struct ui_channel *c = &u->s.ch[u->active_ch];

	switch (u->menu) {
	case UI_MENU_CHANNEL:
		if (k == 1) {
			c->on = !c->on;
		} else if (k == 2) {
			ui_coupling_set(u, u->active_ch, c->coupling == WAVE_CPL_DC1M ? WAVE_CPL_AC1M : WAVE_CPL_DC1M);
		} else if (k == 3) {
			c->bwl = (c->bwl + 1) % 3;
			push_vert(u, u->active_ch);
			if (u->active_ch == u->s.trig_src)
				push_trigger(u);
		} else if (k == 4) {
			c->offset_div = 0;
			push_vert(u, u->active_ch);
		}
		break;
	case UI_MENU_TRIGGER:
		if (k == 1)
			ui_trig_src_next(u);
		else if (k == 2)
			ui_slope_next(u);
		else if (k == 3)
			ui_trig_cpl_next(u);
		else if (k == 4)
			set_mode(u, (u->s.trig_mode + 1) % 4);
		else if (k == 5)
			UI_SRC(u->s).level_div = 0;
		if (k == 5)
			push_trigger(u);
		break;
	case UI_MENU_TIMEBASE:
		if (k == 3)
			u->s.trig_pct = 50;
		break;
	default:
		break;
	}
}

static int channel_of(const char *name, const char *prefix)
{
	size_t n = strlen(prefix);

	if (strncmp(name, prefix, n) == 0 && name[n] >= '1' && name[n] <= '4' && name[n + 1] == '\0')
		return name[n] - '1';
	return -1;
}

void ui_key(struct ui *u, const char *name)
{
	int ch;
	float mean = 0;

	u->message[0] = '\0';
	if (strcmp(name, "AUTO SETUP") == 0) {
		ui_auto_start(u);
		return;
	}
	ui_auto_stop(u);
	if ((ch = channel_of(name, "CHANNEL ")) >= 0) {
		u->active_ch = ch;
		u->s.ch[ch].on = true;
		u->menu = UI_MENU_CHANNEL;
	} else if ((ch = channel_of(name, "TRACE ")) >= 0) {
		u->s.ch[ch].on = !u->s.ch[ch].on;
	} else if (strncmp(name, "MENU ", 5) == 0 && name[5] >= '1' && name[5] <= '7' && name[6] == '\0') {
		menu_key(u, name[5] - '0');
	} else if (strcmp(name, "COUPLING") == 0) {
		u->menu = UI_MENU_CHANNEL;
		menu_key(u, 2);
	} else if (strcmp(name, "ZERO DELAY") == 0) {	/* the trigger at the left edge */
		u->s.trig_pct = 0;
		if (u->s.delay_div != 0) {
			u->s.delay_div = 0;
			push_timebase(u);
		}
	} else if (strcmp(name, "ZERO") == 0) {
		u->s.ch[u->active_ch].offset_div = 0;
		push_vert(u, u->active_ch);
	} else if (strcmp(name, "VAR") == 0) {
		/* VOLTS/DIV in fine steps from the range, or back to the nearest 1-2-5 step */
		struct ui_channel *c = &u->s.ch[u->active_ch];
		const double was = ui_vdiv_bnc(c);

		if (!u->var_ok) {
			ui_notice(u, "VAR: not on this model");
		} else if (c->var_vdiv > 0) {
			for (ch = 0; ch < range_max(u, c); ch++)
				if (c->var_vdiv < sqrtf(ui_ranges[ch] * ui_ranges[ch + 1]))
					break;
			c->range = ch;
			c->var_vdiv = 0;
			vdiv_changed(u, u->active_ch, was);
			push_vert(u, u->active_ch);
		} else {
			c->var_vdiv = ui_ranges[c->range];
			push_vert(u, u->active_ch);
		}
		if (u->var_ok && u->active_ch == u->s.trig_src)
			push_trigger(u);
	} else if (strcmp(name, "FIND") == 0) {
		/* centre the active trace: its mean to the middle of the screen */
		if (u->have_frame && (u->hdr.ch_mask & (1u << u->active_ch)) && u->hdr.points > 0) {
			for (int i = 0; i < u->hdr.points; i++)
				mean += u->data[u->active_ch][i];
			mean /= (float)u->hdr.points * u->hdr.ch[u->active_ch].counts_per_div;
			u->s.ch[u->active_ch].offset_div -= mean;
			offset_limit(u, u->active_ch);
			push_vert(u, u->active_ch);
		}
	} else if (strcmp(name, "TRIGGER SETUP") == 0) {
		u->menu = UI_MENU_TRIGGER;
	} else if (strcmp(name, "TIMEBASE SETUP") == 0) {
		u->menu = UI_MENU_TIMEBASE;
	} else if (strcmp(name, "DISPLAY") == 0) {
		u->menu = UI_MENU_DISPLAY;
	} else if (strcmp(name, "RETURN") == 0) {
		u->menu = UI_MENU_NONE;
	} else if (strcmp(name, "AUTO") == 0) {
		set_mode(u, UI_TRIG_AUTO);
	} else if (strcmp(name, "NORM") == 0) {
		set_mode(u, UI_TRIG_NORM);
	} else if (strcmp(name, "SNGL") == 0) {
		set_mode(u, UI_TRIG_SINGLE);
	} else if (strcmp(name, "STOP") == 0) {
		set_mode(u, UI_TRIG_STOP);
	} else {
		ui_notice(u, "%s: not implemented yet", name);
	}
}

void ui_knob(struct ui *u, const char *name, int delta)
{
	struct ui_channel *c = &u->s.ch[u->active_ch];
	double was;
	int v;

	ui_auto_stop(u);
	was = ui_vdiv_bnc(c);
	if (strcmp(name, "VOLTS/DIV") == 0 && c->var_vdiv > 0) {
		/* VAR: about 2 % a click, 2 mV to the least sensitive range; the range follows (the setting at or below) */
		const float lo = ui_ranges[0], hi = ui_ranges[range_max(u, c)];
		float w = ui_var_step(c->var_vdiv, -delta);

		w = w < lo ? lo : w > hi ? hi : w;
		if (w != c->var_vdiv) {
			c->var_vdiv = w;
			for (c->range = 0; c->range < u->range_max && ui_ranges[c->range + 1] <= w * 1.0001f; c->range++)
				;
			vdiv_changed(u, u->active_ch, was);
			push_vert(u, u->active_ch);
			if (u->active_ch == u->s.trig_src)
				push_trigger(u);
		}
	} else if (strcmp(name, "VOLTS/DIV") == 0) {
		v = clampi(c->range - delta, 0, range_max(u, c));	/* clockwise: more sensitive */
		if (v != c->range) {
			c->range = v;
			vdiv_changed(u, u->active_ch, was);
			push_vert(u, u->active_ch);
			if (u->active_ch == u->s.trig_src)
				push_trigger(u);
		}
	} else if (strcmp(name, "OFFSET") == 0) {
		c->offset_div += 0.04f * (float)delta;
		offset_limit(u, u->active_ch);
		push_vert(u, u->active_ch);
	} else if (strcmp(name, "TIME/DIV") == 0) {
		v = clampi(u->s.tdiv - delta, ui_tdiv_low(u), TDIVS - 1);	/* clockwise: faster */
		if (v != u->s.tdiv) {
			u->s.tdiv = v;
			push_timebase(u);
		}
	} else if (strcmp(name, "DELAY") == 0) {
		delay_knob(u, delta);
	} else if (strcmp(name, "LEVEL") == 0 && u->s.trig_src == UI_SRC_LINE) {
		ui_notice(u, "LEVEL: the line has none");
	} else if (strcmp(name, "LEVEL") == 0) {
		UI_SRC(u->s).level_div = clampf(UI_SRC(u->s).level_div + level_step(u) * (float)delta, -LEVEL_MAX, LEVEL_MAX);
		push_trigger(u);
	} else {
		ui_notice(u, "%s: not implemented yet", name);
	}
}

/* --- drawing --- */

void ui_fmt_eng(char *b, size_t n, double v, const char *unit)
{
	static const char *const pre[] = { "p", "n", "u", "m", "", "k", "M", "G" };
	int e = 4;
	double a = fabs(v);

	if (a == 0) {
		snprintf(b, n, "0 %s", unit);
		return;
	}
	while (a < 1 && e > 0) {
		a *= 1000;
		e--;
	}
	while (a >= 1000 && e < 7) {
		a /= 1000;
		e++;
	}
	snprintf(b, n, "%s%.3g %s%s", v < 0 ? "-" : "", a, pre[e], unit);
}

struct layout {
	int gx, gy, div, gw, gh;	/* grid */
	int mx, mw;			/* menu column */
	int top, bottom;		/* status bar bottom y, info area top y */
};

static void layout(const struct ui_canvas *c, struct layout *l)
{
	int lh = ui_font_8x16.h, aw, ah;

	l->mw = c->w / 6;
	l->mx = c->w - l->mw;
	l->top = lh + 6;
	l->bottom = c->h - 3 * lh - 8;
	aw = l->mx - 16;
	ah = l->bottom - l->top - 8;
	l->div = aw / UI_GRID_X < ah / UI_GRID_Y ? aw / UI_GRID_X : ah / UI_GRID_Y;
	l->gw = l->div * UI_GRID_X;
	l->gh = l->div * UI_GRID_Y;
	l->gx = 8 + (aw - l->gw) / 2;
	l->gy = l->top + 4 + (ah - l->gh) / 2;
}

static void draw_grid(struct ui_canvas *c, const struct layout *l)
{
	int i, k, x, y, cx = l->gx + l->gw / 2, cy = l->gy + l->gh / 2;

	/* dotted division lines, five ticks per division on the axes */
	for (i = 1; i < UI_GRID_X; i++)
		for (y = l->gy; y < l->gy + l->gh; y += 4)
			ui_pixel(c, l->gx + i * l->div, y, COL_GRID);
	for (i = 1; i < UI_GRID_Y; i++)
		for (x = l->gx; x < l->gx + l->gw; x += 4)
			ui_pixel(c, x, l->gy + i * l->div, COL_GRID);
	for (i = 0; i < UI_GRID_X * 5; i++) {
		k = l->gx + i * l->div / 5;
		ui_vline(c, k, cy - 2, cy + 2, COL_AXIS);
	}
	for (i = 0; i < UI_GRID_Y * 5; i++) {
		k = l->gy + i * l->div / 5;
		ui_hline(c, cx - 2, cx + 2, k, COL_AXIS);
	}
	ui_rect(c, l->gx, l->gy, l->gw + 1, l->gh + 1, COL_AXIS);
}

static void draw_traces(struct ui *u, struct ui_canvas *c, const struct layout *l)
{
	const struct wave_hdr *h = &u->hdr;
	double tdiv_ns = tdiv_tab[u->s.tdiv + TDIV_FIRST] * 1e9, step, x0, tp;
	int ch, i, v, x, y, px = 0, py = 0, cy = l->gy + l->gh / 2;
	int16_t ypx[256];	/* screen y by sample value */
	float cpd;

	if (!u->have_frame || h->points == 0)
		return;
	/* the trigger at trig_pct of the screen; untriggered frames at trig_pct of the record */
	tp = ui_trace_tp(u);
	step = ui_point_ns(u) / tdiv_ns * l->div;	/* pixels per point */
	x0 = l->gx + ui_trig_div(u) / UI_GRID_X * l->gw - tp * step;
	ui_clip(c, l->gx + 1, l->gy + 1, l->gx + l->gw, l->gy + l->gh);
	for (ch = UI_CHANNELS - 1; ch >= 0; ch--) {
		if (!u->s.ch[ch].on || !(h->ch_mask & (1u << ch)))
			continue;
		cpd = h->ch[ch].counts_per_div > 0 ? h->ch[ch].counts_per_div : UI_COUNTS_PER_DIV;
		for (v = -128; v < 128; v++)
			ypx[v + 128] = (int16_t)lround(cy - v / cpd * l->div);
		for (i = 0; i < h->points; i++) {
			x = (int)(x0 + i * step + 0.5);
			y = ypx[u->data[ch][i] + 128];
			if (i > 0)
				ui_line(c, px, py, x, y, ch_col[ch]);
			px = x;
			py = y;
		}
	}
	ui_noclip(c);
}

/* a filled triangle of size 6 pointing right (dx 1), left (dx -1) or down (dx 0) with its tip at (x, y) */
static void tri(struct ui_canvas *c, int x, int y, int dx, ui_color col)
{
	int i;

	for (i = 0; i < 6; i++) {
		if (dx == 0)
			ui_hline(c, x - i, x + i, y - i, col);
		else
			ui_vline(c, x - dx * i, y - i, y + i, col);
	}
}

static void draw_markers(struct ui *u, struct ui_canvas *c, const struct layout *l)
{
	int ch, y, cy = l->gy + l->gh / 2;
	char s[2] = { 0, 0 };

	/* ground levels on the left, the trigger level on the right, the trigger time on top */
	for (ch = 0; ch < UI_CHANNELS; ch++) {
		if (!u->s.ch[ch].on)
			continue;
		y = (int)lround(cy - u->s.ch[ch].offset_div * l->div);
		if (y < l->gy || y > l->gy + l->gh)
			continue;
		tri(c, l->gx - 3, y, 1, ch_col[ch]);
		s[0] = (char)('1' + ch);
		ui_text(c, &ui_font_6x12, l->gx - 15, y - 6, s, ch_col[ch]);
	}
	y = (int)lround(cy - ui_level_pos(u, UI_SRC(u->s).level_div) * l->div);
	if (ui_src_shown(u) && y >= l->gy && y <= l->gy + l->gh) {
		tri(c, l->gx + l->gw + 2, y, -1, ch_col[u->s.trig_src]);
		ui_text(c, &ui_font_6x12, l->gx + l->gw + 9, y - 6, "T", ch_col[u->s.trig_src]);
	}
	tri(c, l->gx + u->s.trig_pct * l->gw / 100, l->gy - 3, 0, COL_TEXT);
}

static void draw_menu(struct ui *u, struct ui_canvas *c, const struct layout *l)
{
	const struct ui_channel *ch = &u->s.ch[u->active_ch];
	const char *title = NULL, *label[7] = { 0 }, *val[7] = { 0 };
	char num[3][24], t[24];
	int i, bh, y, y0;
	double s;
	uint32_t n;

	switch (u->menu) {
	case UI_MENU_CHANNEL:
		snprintf(t, sizeof(t), "CHANNEL %d", u->active_ch + 1);
		title = t;
		snprintf(num[0], sizeof(num[0]), "%+.2f div", ch->offset_div);
		label[0] = "TRACE", val[0] = ch->on ? "on" : "off";
		label[1] = "COUPLING", val[1] = cpl_names[ch->coupling];
		label[2] = "BW LIMIT", val[2] = bwl_names[ch->bwl];
		label[3] = "OFFSET", val[3] = num[0];
		break;
	case UI_MENU_TRIGGER:
		title = "TRIGGER";
		snprintf(num[0], sizeof(num[0]), "%s%s", ui_src_shown(u) ? "CH" : "", ui_src_names[u->s.trig_src]);
		if (ui_src_shown(u))
			snprintf(num[1], sizeof(num[1]), "%+.2f div", UI_SRC(u->s).level_div);
		else
			ui_fmt_eng(num[1], sizeof(num[1]), ui_level_volts(u, UI_SRC(u->s).level_div), "V");
		label[0] = "SOURCE", val[0] = num[0];
		label[1] = "SLOPE", val[1] = ui_window(u) ? "window" : UI_SRC(u->s).slope ? "falling" : "rising";
		label[2] = "COUPLING", val[2] = tcpl_names[ui_trig_cpl(u)];
		label[3] = "MODE", val[3] = mode_names[u->s.trig_mode];
		label[4] = "LEVEL", val[4] = num[1];
		break;
	case UI_MENU_TIMEBASE:
		title = "TIMEBASE";
		ui_timebase(u, &s, &n);
		ui_fmt_eng(num[0], sizeof(num[0]), s * 1e-9, "s");
		snprintf(num[1], sizeof(num[1]), "%lu pts", (unsigned long)n);
		snprintf(num[2], sizeof(num[2]), "%d %%", u->s.trig_pct);
		label[0] = "SAMPLE", val[0] = num[0];
		label[1] = "RECORD", val[1] = num[1];
		label[2] = "TRIG POS", val[2] = num[2];
		break;
	case UI_MENU_DISPLAY:
		title = "DISPLAY";
		snprintf(num[0], sizeof(num[0]), "%lu", (unsigned long)u->frames);
		label[0] = "FRAMES", val[0] = num[0];
		break;
	default:
		return;
	}
	bh = (l->gy + l->gh - (l->top + 24)) / 7;
	y0 = l->top + 24;
	if (u->menu_pitch > 0) {
		bh = (int)u->menu_pitch;
		y0 = (int)lroundf(u->menu_y0 - u->menu_pitch / 2);
	}
	ui_text(c, &ui_font_8x16, l->mx + 6, y0 - 22, title, COL_TEXT);
	for (i = 0; i < 7; i++) {
		y = u->menu_pitch > 0 ? (int)lroundf(y0 + i * u->menu_pitch) : y0 + i * bh;
		if (label[i] == NULL)
			continue;
		ui_fill(c, l->mx + 4, y + 2, l->mw - 8, bh - 4, COL_MENU);
		ui_rect(c, l->mx + 4, y + 2, l->mw - 8, bh - 4, COL_MENU_HI);
		ui_text(c, &ui_font_8x16, l->mx + 10, y + 6, label[i], COL_TEXT);
		ui_text(c, &ui_font_8x16, l->mx + 10, y + 6 + ui_font_8x16.h, val[i], UI_RGB(255, 255, 140));
	}
}

static void draw_status(struct ui *u, struct ui_canvas *c, const struct layout *l)
{
	char b[96], t[24], r[24];
	const char *st;
	ui_color col = COL_TEXT;
	double s;
	uint32_t n;
	int ch, y;

	if (stopped(u)) {
		st = "STOPPED";
	} else if (!u->have_frame && u->frames == 0) {
		st = "NO DATA";
		col = COL_WARN;
	} else if (u->hdr.status & WAVE_ST_ERROR) {
		st = "ERROR";
		col = COL_WARN;
	} else if (u->hdr.status & WAVE_ST_TIMEOUT) {
		st = "WAITING";
	} else if (u->hdr.status & WAVE_ST_ROLL) {
		st = "ROLL";
	} else if (u->hdr.status & WAVE_ST_TRIGGERED) {
		st = "TRIG'D";
	} else {
		st = "AUTO";
	}
	ui_text(c, &ui_font_8x16, 8, 3, st, col);
	ui_timebase(u, &s, &n);
	ui_fmt_eng(t, sizeof(t), tdiv_tab[u->s.tdiv + TDIV_FIRST], "s/div");
	ui_fmt_eng(r, sizeof(r), u->have_frame && u->hdr.sample_ns > 0 ? 1e9 / u->hdr.sample_ns : 1e9 / s, "S/s");
	snprintf(b, sizeof(b), "%s   %s   %lu pts", t, r, (unsigned long)n);
	ui_text(c, &ui_font_8x16, 110, 3, b, COL_TEXT);
	if (u->fps > 0) {
		snprintf(b, sizeof(b), "%.0f frames/s", u->fps);
		ui_text(c, &ui_font_8x16, l->mx - ui_text_width(&ui_font_8x16, b) - 8, 3, b, COL_DIM);
	}
	/* channels, two per row, then trigger and notices */
	for (ch = 0; ch < UI_CHANNELS; ch++) {
		const struct ui_channel *k = &u->s.ch[ch];

		ui_fmt_eng(t, sizeof(t), ui_vdiv(k), "V/div");
		snprintf(b, sizeof(b), "%d%s %s %s%s %+.2f div", ch + 1, ch == u->active_ch ? "*" : " ", t,
		    cpl_names[k->coupling], k->bwl ? (k->bwl == 1 ? " BW200" : " BW25") : "", k->offset_div);
		y = l->bottom + 4 + (ch / 2) * ui_font_8x16.h;
		ui_text(c, &ui_font_8x16, 8 + (ch % 2) * (l->mx / 2), y, b, k->on ? ch_col[ch] : COL_DIM);
	}
	snprintf(b, sizeof(b), "Trigger %s%s %s %s %+.2f div  %s  pos %d %%", ui_src_shown(u) ? "CH" : "", ui_src_names[u->s.trig_src],
	    ui_window(u) ? "win" : UI_SRC(u->s).slope ? "neg" : "pos", tcpl_names[ui_trig_cpl(u)], UI_SRC(u->s).level_div,
	    mode_names[u->s.trig_mode], u->s.trig_pct);
	ui_text(c, &ui_font_8x16, 8, l->bottom + 4 + 2 * ui_font_8x16.h, b, ui_src_shown(u) ? ch_col[u->s.trig_src] : COL_TEXT);
	if (u->message_ticks > 0) {
		u->message_ticks--;
		ui_text(c, &ui_font_8x16, l->mx + 6, l->bottom + 4 + 2 * ui_font_8x16.h, u->message, COL_WARN);
	}
}

void ui_render(struct ui *u, struct ui_canvas *c)
{
	struct layout l;

	layout(c, &l);
	ui_noclip(c);
	ui_fill(c, 0, 0, c->w, c->h, COL_BG);
	ui_hline(c, 0, c->w - 1, l.top - 2, COL_GRID);
	draw_grid(c, &l);
	draw_traces(u, c, &l);
	draw_markers(u, c, &l);
	draw_menu(u, c, &l);
	draw_status(u, c, &l);
}
