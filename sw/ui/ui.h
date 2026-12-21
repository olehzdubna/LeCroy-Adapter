/*
 * The scope screen and its controls (docs/20 §3), shared by the desktop mock-up (sw/scopepanel) and, later, the
 * adapter's HDMI output. Portable C: the host feeds key and knob events by their panel names (panel/fp_map.c),
 * hands in wave frames (wave_proto.h), and applies the settings through struct ui_host. The UI asks for the next
 * frame with ui_next_request().
 */
#ifndef UI_UI_H
#define UI_UI_H

#include <stdbool.h>
#include <stdint.h>

#include "ui_draw.h"
#include "wave_proto.h"

#define UI_CHANNELS	4
#define UI_GRID_X	10	/* divisions */
#define UI_GRID_Y	8
#define UI_COUNTS_PER_DIV	25.0f	/* ADC counts per division on the 93xx (M93_COUNTS_PER_DIV) */

/* the 1-2-5 V/div steps, 2 mV .. 10 V (m93xx range M93_RANGE_MIN + index; the 93xx end at 5 V, u->range_max) */
#define UI_RANGES	12
extern const float ui_ranges[UI_RANGES];
extern const char *const ui_range_names[UI_RANGES];	/* "2m" .. "10": the shell's vert names */

enum ui_trig_mode { UI_TRIG_AUTO, UI_TRIG_NORM, UI_TRIG_SINGLE, UI_TRIG_STOP };
enum ui_trig_cpl { UI_TCPL_DC, UI_TCPL_AC, UI_TCPL_LFREJ, UI_TCPL_HFREJ, UI_TCPL_HF };

struct ui_channel {
	bool on;
	int range;			/* index into ui_ranges */
	float var_vdiv;			/* VAR: V/div in fine steps (u->var_ok), 0 = the range */
	int coupling;			/* WAVE_CPL_DC1M or WAVE_CPL_AC1M */
	int bwl;			/* WAVE_BWL_* */
	float offset_div;		/* + moves the trace up */
};

struct ui_settings {
	struct ui_channel ch[UI_CHANNELS];
	int tdiv;			/* index into the time/div table */
	int trig_src;			/* 0..3 */
	int trig_slope;			/* 0 rising, 1 falling */
	int trig_cpl;			/* UI_TCPL_* */
	float trig_level_div;		/* on the source trace */
	int trig_pct;			/* trigger position on the screen, 0..100 % from the left */
	int trig_mode;			/* UI_TRIG_* */
};

/* The host applies settings (the desktop app sends shell commands, the firmware calls the model) */
struct ui_host {
	void *ctx;
	void (*vert)(void *ctx, int ch, const struct ui_channel *c);
	void (*timebase)(void *ctx, double sample_ns, uint32_t rec_points);
	void (*trigger)(void *ctx, int src, int slope, int cpl, float level_div);
};

enum ui_menu { UI_MENU_NONE, UI_MENU_CHANNEL, UI_MENU_TRIGGER, UI_MENU_TIMEBASE, UI_MENU_DISPLAY };

struct ui {
	struct ui_settings s;
	struct ui_host host;
	int active_ch;			/* VOLTS/DIV and OFFSET act on it */
	enum ui_menu menu;
	char message[64];		/* bottom line notice, cleared by the next key */
	unsigned message_ticks;
	/* the last frame */
	struct wave_hdr hdr;
	int8_t data[UI_CHANNELS][WAVE_POINTS_MAX];
	bool have_frame;
	bool single_done;
	uint32_t frames;		/* frames received */
	float fps;			/* set by the host, shown in the status line (0: hidden) */
	double sample_min_ns;		/* the fastest sample period: 4 on the 937x (ui_init), 10 on the 9304 */
	uint8_t need_mask;		/* channels the host needs in the frames besides the shown ones (its math) */
	int range_max;			/* the least sensitive range index: 10 (5 V, ui_init), 11 on the LC584 */
	bool var_ok;			/* the host sets any V/div (VAR key; the LC584) */
	double roll_from_s;		/* roll from this time/div on (the LC584: 0.1 s), 0 = never */
	uint32_t roll_next;		/* roll: the point the next request asks for (wave_req.roll_pos) */
	int roll_valid;			/* roll: points at the right end of data[] that hold samples */
	/* the soft-key boxes beside the MENU 1..7 keys: box 1's centre and the pitch, in screen pixels; pitch 0
	   (ui_init) spreads them evenly over the grid's height */
	float menu_y0, menu_pitch;
};

void ui_init(struct ui *u, const struct ui_host *host);
/* push every setting to the host (after a connection) */
void ui_apply_all(struct ui *u);
/* push the time base again (after the host set one of its own: the demodulator's records) */
void ui_apply_timebase(struct ui *u);

/* Panel events by fp_map name ("CHANNEL 1", "TIME/DIV", ...). Unknown names give a notice. */
void ui_key(struct ui *u, const char *name);
void ui_knob(struct ui *u, const char *name, int delta);	/* + = clockwise */
/*
 * After a host changed u->s itself (its own menus, sw/scopegui): send the changed settings to the ui_host.
 * what: UI_CHG_* bits; ch: the channel for UI_CHG_VERT.
 */
#define UI_CHG_VERT	1u
#define UI_CHG_TIMEBASE	2u
#define UI_CHG_TRIGGER	4u
void ui_changed(struct ui *u, unsigned what, int ch);

/* A bottom-line notice, as for an unknown key (the host's errors) */
void ui_notice(struct ui *u, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* The record the screen wants: sample period, points (a multiple of 16) */
void ui_timebase(const struct ui *u, double *sample_ns, uint32_t *rec_points);
/* roll (WAVE_REQ_ROLL): at this time/div; the newest point at the right edge, the trace growing from there */
bool ui_rolling(const struct ui *u);
/* where a trace lies: the point (fractional) at trig_pct of the screen, and the first point with a sample */
double ui_trace_tp(const struct ui *u);
int ui_trace_first(const struct ui *u);
/* a channel's V/div: VAR's, else its range's */
double ui_vdiv(const struct ui_channel *c);
/* VAR's grid, about 2 %: 1.00, 1.02 .. 1.98, 2.00, 2.05 .. 4.95, 5.0, 5.1 .. 9.9 per decade; n steps from v */
float ui_var_step(float v, int n);
double ui_tdiv_s(const struct ui *u);

/* The next request for the wave port, or false while stopped */
bool ui_next_request(struct ui *u, struct wave_req *req);
/* A frame from the wave port (header, then the channels in hdr->ch_mask order). */
void ui_frame(struct ui *u, const struct wave_hdr *hdr, const int8_t *data);

/* Draw the whole screen. */
void ui_render(struct ui *u, struct ui_canvas *c);

#endif
