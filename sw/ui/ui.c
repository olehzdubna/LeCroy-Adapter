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
static const double tdivs[] = {
	20e-9, 50e-9, 100e-9, 200e-9, 500e-9, 1e-6, 2e-6, 5e-6, 10e-6, 20e-6, 50e-6, 100e-6, 200e-6, 500e-6,
	1e-3, 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3, 200e-3, 500e-3, 1.0, 2.0, 5.0, 10.0,
};
#define TDIVS		(int)(sizeof(tdivs) / sizeof(tdivs[0]))
#define PTS_PER_DIV	100	/* points per division at the slower rates */
#define SAMPLE_MIN_NS	4.0	/* 937x: one channel per ADC (docs/19 §2.24); the default of sample_min_ns */
#define REC_MARGIN	64	/* both sides: the trigger lands on a 16-sample block, 9 samples + 20 ns late */
#define LEVEL_STEP	0.04f	/* one ADC count at 25 per division */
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
	if (u->host.vert != NULL)
		u->host.vert(u->host.ctx, ch, &u->s.ch[ch]);
}

static void push_timebase(struct ui *u)
{
	double s;
	uint32_t n;

	ui_timebase(u, &s, &n);
	if (u->host.timebase != NULL)
		u->host.timebase(u->host.ctx, s, n);
}

static void push_trigger(struct ui *u)
{
	if (u->host.trigger != NULL)
		u->host.trigger(u->host.ctx, u->s.trig_src, u->s.trig_slope, u->s.trig_cpl, u->s.trig_level_div);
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
	u->s.tdiv = 4;				/* 500 ns/div */
	u->s.trig_src = 1;			/* ch2: the CAL output on the bench */
	u->s.trig_level_div = 0.5f;
	u->s.trig_pct = 50;
	u->s.trig_mode = UI_TRIG_AUTO;
	u->active_ch = 1;
	u->sample_min_ns = SAMPLE_MIN_NS;
	u->range_max = 10;
}

double ui_vdiv(const struct ui_channel *c)
{
	return c->var_vdiv > 0 ? c->var_vdiv : ui_ranges[c->range];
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

void ui_apply_timebase(struct ui *u)
{
	push_timebase(u);
}

void ui_apply_all(struct ui *u)
{
	int i;

	for (i = 0; i < UI_CHANNELS; i++)
		push_vert(u, i);
	push_timebase(u);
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
	return tdivs[u->s.tdiv];
}

void ui_timebase(const struct ui *u, double *sample_ns, uint32_t *rec_points)
{
	double t = tdivs[u->s.tdiv] * 1e9, s = t / PTS_PER_DIV;
	uint32_t n;

	if (s < u->sample_min_ns)
		s = u->sample_min_ns;
	n = (uint32_t)ceil(UI_GRID_X * t / s) + REC_MARGIN;
	*sample_ns = s;
	*rec_points = (n + 15) / 16 * 16;
}

bool ui_rolling(const struct ui *u)
{
	return u->roll_from_s > 0 && tdivs[u->s.tdiv] >= u->roll_from_s * 0.999;
}

double ui_trace_tp(const struct ui *u)
{
	const struct wave_hdr *h = &u->hdr;

	if (h->status & WAVE_ST_ROLL)	/* the last point at the right edge */
		return h->points - 1 - (100 - u->s.trig_pct) / 100.0 * UI_GRID_X * tdivs[u->s.tdiv] * 1e9 /
		    (h->sample_ns * (h->decim != 0 ? h->decim : 1));
	return (h->status & WAVE_ST_TRIGGERED) ? h->trig_pos : h->points * u->s.trig_pct / 100.0;
}

int ui_trace_first(const struct ui *u)
{
	return (u->hdr.status & WAVE_ST_ROLL) ? u->hdr.points - u->roll_valid : 0;
}

/* a roll reply: its points in at the right of data[], the rest moved left; a new start clears the traces */
static void roll_frame(struct ui *u, const struct wave_hdr *hdr, const int8_t *data)
{
	double s;
	uint32_t n;
	int p, k = hdr->points, i, j = 0;

	ui_timebase(u, &s, &n);
	p = (int)(n <= WAVE_POINTS_MAX ? n : WAVE_POINTS_DEFAULT);	/* as ui_next_request asked */
	if ((hdr->status & WAVE_ST_ROLL_START) || !(u->hdr.status & WAVE_ST_ROLL) || u->hdr.points != p ||
	    u->hdr.decim != hdr->decim || u->hdr.sample_ns != hdr->sample_ns) {
		memset(u->data, 0, sizeof(u->data));
		u->roll_valid = 0;
	}
	if (k > p) {
		data += k - p;	/* only the newest p of each channel */
		j = 0;
	}
	for (i = 0; i < UI_CHANNELS; i++) {
		const int m = k < p ? k : p;

		memmove(u->data[i], u->data[i] + m, (size_t)(p - m));
		if (hdr->ch_mask & (1u << i))
			memcpy(u->data[i] + p - m, data + (size_t)j++ * k, (size_t)m);
		else
			memset(u->data[i] + p - m, 0, (size_t)m);
	}
	u->roll_valid = u->roll_valid + k < p ? u->roll_valid + k : p;
	u->roll_next = hdr->roll_first + (uint32_t)k;
	u->hdr = *hdr;
	u->hdr.points = (uint16_t)p;
	u->have_frame = true;
}

bool ui_next_request(struct ui *u, struct wave_req *req)
{
	double s;
	uint32_t n;
	double rec_ms;

	if (stopped(u))
		return false;
	ui_timebase(u, &s, &n);
	rec_ms = s * n * 1e-6;
	memset(req, 0, sizeof(*req));
	req->magic = WAVE_REQ_MAGIC;
	req->version = WAVE_VERSION;
	req->flags = u->s.trig_mode == UI_TRIG_AUTO ? WAVE_REQ_AUTO : 0;
	/* auto: a free run after twice the record time, at least 100 ms; else poll every half second */
	req->timeout_ms = (uint16_t)(u->s.trig_mode == UI_TRIG_AUTO ? fmin(fmax(2 * rec_ms, 100), 60000) : 500);
	req->points = (uint16_t)(n <= WAVE_POINTS_MAX ? n : WAVE_POINTS_DEFAULT);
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
	return true;
}

void ui_frame(struct ui *u, const struct wave_hdr *hdr, const int8_t *data)
{
	int i, k = 0;

	u->frames++;
	if ((hdr->status & WAVE_ST_ROLL) && hdr->points <= WAVE_POINTS_MAX) {
		roll_frame(u, hdr, data);
		return;
	}
	if (!(hdr->status & (WAVE_ST_TRIGGERED | WAVE_ST_AUTO)) || hdr->points > WAVE_POINTS_MAX) {
		/* keep the old traces and show the state; RETRY (a setting changed during the frame) is no state */
		if (!(hdr->status & WAVE_ST_RETRY))
			u->hdr.status = hdr->status;
		return;
	}
	u->hdr = *hdr;
	for (i = 0; i < UI_CHANNELS; i++)
		if (hdr->ch_mask & (1u << i))
			memcpy(u->data[i], data + (size_t)k++ * hdr->points, hdr->points);
	u->have_frame = true;
	if (u->s.trig_mode == UI_TRIG_SINGLE && (hdr->status & WAVE_ST_TRIGGERED))
		u->single_done = true;
}

/* --- controls --- */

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
			c->coupling = c->coupling == WAVE_CPL_DC1M ? WAVE_CPL_AC1M : WAVE_CPL_DC1M;
			push_vert(u, u->active_ch);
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
			u->s.trig_src = (u->s.trig_src + 1) % UI_CHANNELS;
		else if (k == 2)
			u->s.trig_slope ^= 1;
		else if (k == 3)
			u->s.trig_cpl = (u->s.trig_cpl + 1) % 5;
		else if (k == 4)
			set_mode(u, (u->s.trig_mode + 1) % 4);
		else if (k == 5)
			u->s.trig_level_div = 0;
		if ((k >= 1 && k <= 3) || k == 5)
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
	} else if (strcmp(name, "ZERO") == 0) {
		u->s.ch[u->active_ch].offset_div = 0;
		push_vert(u, u->active_ch);
	} else if (strcmp(name, "VAR") == 0) {
		/* VOLTS/DIV in fine steps from the range, or back to the nearest 1-2-5 step */
		struct ui_channel *c = &u->s.ch[u->active_ch];

		if (!u->var_ok) {
			ui_notice(u, "VAR: not on this model");
		} else if (c->var_vdiv > 0) {
			for (ch = 0; ch < u->range_max; ch++)
				if (c->var_vdiv < sqrtf(ui_ranges[ch] * ui_ranges[ch + 1]))
					break;
			c->range = ch;
			c->var_vdiv = 0;
			push_vert(u, u->active_ch);
		} else {
			c->var_vdiv = ui_ranges[c->range];
			push_vert(u, u->active_ch);
		}
		if (u->var_ok && u->active_ch == u->s.trig_src)
			push_trigger(u);
	} else if (strcmp(name, "FIND") == 0) {
		/* centre the active trace: its mean to the middle of the screen */
		const int f = ui_trace_first(u);

		if (u->have_frame && (u->hdr.ch_mask & (1u << u->active_ch)) && u->hdr.points > f) {
			for (int i = f; i < u->hdr.points; i++)
				mean += u->data[u->active_ch][i];
			mean /= (float)(u->hdr.points - f) * u->hdr.ch[u->active_ch].counts_per_div;
			u->s.ch[u->active_ch].offset_div -= mean;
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
	int v;

	if (strcmp(name, "VOLTS/DIV") == 0 && c->var_vdiv > 0) {
		/* VAR: about 2 % a click, 2 mV to the least sensitive range; the range follows (the setting at or below) */
		const float lo = ui_ranges[0], hi = ui_ranges[u->range_max];
		float w = ui_var_step(c->var_vdiv, -delta);

		w = w < lo ? lo : w > hi ? hi : w;
		if (w != c->var_vdiv) {
			c->var_vdiv = w;
			for (c->range = 0; c->range < u->range_max && ui_ranges[c->range + 1] <= w * 1.0001f; c->range++)
				;
			push_vert(u, u->active_ch);
			if (u->active_ch == u->s.trig_src)
				push_trigger(u);
		}
	} else if (strcmp(name, "VOLTS/DIV") == 0) {
		v = clampi(c->range - delta, 0, u->range_max);	/* clockwise: more sensitive */
		if (v != c->range) {
			c->range = v;
			push_vert(u, u->active_ch);
			if (u->active_ch == u->s.trig_src)
				push_trigger(u);
		}
	} else if (strcmp(name, "OFFSET") == 0) {
		c->offset_div = clampf(c->offset_div + 0.04f * (float)delta, -OFFSET_MAX, OFFSET_MAX);
		push_vert(u, u->active_ch);
	} else if (strcmp(name, "TIME/DIV") == 0) {
		v = clampi(u->s.tdiv - delta, 0, TDIVS - 1);	/* clockwise: faster */
		if (v != u->s.tdiv) {
			u->s.tdiv = v;
			push_timebase(u);
		}
	} else if (strcmp(name, "DELAY") == 0) {
		u->s.trig_pct = clampi(u->s.trig_pct + delta, 0, 100);
	} else if (strcmp(name, "LEVEL") == 0) {
		u->s.trig_level_div = clampf(u->s.trig_level_div + LEVEL_STEP * (float)delta, -LEVEL_MAX, LEVEL_MAX);
		push_trigger(u);
	} else {
		ui_notice(u, "%s: not implemented yet", name);
	}
}

/* --- drawing --- */

static void fmt_eng(char *b, size_t n, double v, const char *unit)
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
	double tdiv_ns = tdivs[u->s.tdiv] * 1e9, step, x0, tp;
	int ch, i, v, x, y, px = 0, py = 0, cy = l->gy + l->gh / 2;
	int16_t ypx[256];	/* screen y by sample value */
	float cpd;

	if (!u->have_frame || h->points == 0)
		return;
	/* the trigger at trig_pct of the screen; untriggered frames at trig_pct of the record */
	tp = ui_trace_tp(u);
	step = h->sample_ns * h->decim / tdiv_ns * l->div;	/* pixels per point */
	x0 = l->gx + u->s.trig_pct / 100.0 * l->gw - tp * step;
	ui_clip(c, l->gx + 1, l->gy + 1, l->gx + l->gw, l->gy + l->gh);
	for (ch = UI_CHANNELS - 1; ch >= 0; ch--) {
		if (!u->s.ch[ch].on || !(h->ch_mask & (1u << ch)))
			continue;
		cpd = h->ch[ch].counts_per_div > 0 ? h->ch[ch].counts_per_div : UI_COUNTS_PER_DIV;
		for (v = -128; v < 128; v++)
			ypx[v + 128] = (int16_t)lround(cy - v / cpd * l->div);
		for (i = ui_trace_first(u); i < h->points; i++) {
			x = (int)(x0 + i * step + 0.5);
			y = ypx[u->data[ch][i] + 128];
			if (i > ui_trace_first(u))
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
	y = (int)lround(cy - u->s.trig_level_div * l->div);
	if (y >= l->gy && y <= l->gy + l->gh) {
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
		snprintf(num[0], sizeof(num[0]), "CH%d", u->s.trig_src + 1);
		snprintf(num[1], sizeof(num[1]), "%+.2f div", u->s.trig_level_div);
		label[0] = "SOURCE", val[0] = num[0];
		label[1] = "SLOPE", val[1] = u->s.trig_slope ? "falling" : "rising";
		label[2] = "COUPLING", val[2] = tcpl_names[u->s.trig_cpl];
		label[3] = "MODE", val[3] = mode_names[u->s.trig_mode];
		label[4] = "LEVEL", val[4] = num[1];
		break;
	case UI_MENU_TIMEBASE:
		title = "TIMEBASE";
		ui_timebase(u, &s, &n);
		fmt_eng(num[0], sizeof(num[0]), s * 1e-9, "s");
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
	fmt_eng(t, sizeof(t), tdivs[u->s.tdiv], "s/div");
	fmt_eng(r, sizeof(r), u->have_frame && u->hdr.sample_ns > 0 ? 1e9 / u->hdr.sample_ns : 1e9 / s, "S/s");
	snprintf(b, sizeof(b), "%s   %s   %lu pts", t, r, (unsigned long)n);
	ui_text(c, &ui_font_8x16, 110, 3, b, COL_TEXT);
	if (u->fps > 0) {
		snprintf(b, sizeof(b), "%.0f frames/s", u->fps);
		ui_text(c, &ui_font_8x16, l->mx - ui_text_width(&ui_font_8x16, b) - 8, 3, b, COL_DIM);
	}
	/* channels, two per row, then trigger and notices */
	for (ch = 0; ch < UI_CHANNELS; ch++) {
		const struct ui_channel *k = &u->s.ch[ch];

		fmt_eng(t, sizeof(t), ui_vdiv(k), "V/div");
		snprintf(b, sizeof(b), "%d%s %s %s%s %+.2f div", ch + 1, ch == u->active_ch ? "*" : " ", t,
		    cpl_names[k->coupling], k->bwl ? (k->bwl == 1 ? " BW200" : " BW25") : "", k->offset_div);
		y = l->bottom + 4 + (ch / 2) * ui_font_8x16.h;
		ui_text(c, &ui_font_8x16, 8 + (ch % 2) * (l->mx / 2), y, b, k->on ? ch_col[ch] : COL_DIM);
	}
	snprintf(b, sizeof(b), "Trigger CH%d %s %s %+.2f div  %s  pos %d %%", u->s.trig_src + 1,
	    u->s.trig_slope ? "neg" : "pos", tcpl_names[u->s.trig_cpl], u->s.trig_level_div,
	    mode_names[u->s.trig_mode], u->s.trig_pct);
	ui_text(c, &ui_font_8x16, 8, l->bottom + 4 + 2 * ui_font_8x16.h, b, ch_col[u->s.trig_src]);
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
