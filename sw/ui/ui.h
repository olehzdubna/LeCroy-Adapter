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
#define UI_RANGE_50	8	/* 1 V: the least sensitive one at 50 ohm */

/* the probes' attenuations to choose from */
#define UI_ATTENS	13
extern const float ui_attens[UI_ATTENS];
enum ui_preset { UI_PRESET_NORMAL, UI_PRESET_ECL, UI_PRESET_TTL, UI_PRESETS };

enum ui_trig_mode { UI_TRIG_AUTO, UI_TRIG_NORM, UI_TRIG_SINGLE, UI_TRIG_STOP };
/* the LC584's Channel Use: all four inputs, channels 2 and 3, channel 2 alone, or by what is shown */
enum ui_chan_use { UI_USE_4, UI_USE_2, UI_USE_1, UI_USE_AUTO };
enum ui_trig_type { UI_TRIG_EDGE, UI_TRIG_WIDTH, UI_TRIG_INTERVAL, UI_TRIG_DROPOUT, UI_TRIG_RUNT, UI_TRIG_SLEW, UI_TRIG_TYPES };
struct ui_limits {
	bool lt_on, gt_on;		/* "not longer than", "not shorter than"; both: inside if lt > gt, else outside */
	double lt_s, gt_s;
};
#define UI_LIMIT_MIN_S	2e-9
#define UI_WIDTH_MIN_S	600e-12
#define UI_RUNT_GAP	0.28f	/* divisions; the comparators have a hysteresis of 0.17 to 0.24 */
#define UI_LIMIT_MAX_S	20.0
enum ui_trig_cpl { UI_TCPL_DC, UI_TCPL_AC, UI_TCPL_LFREJ, UI_TCPL_HFREJ, UI_TCPL_HF };

struct ui_channel {
	bool on;
	int range;			/* index into ui_ranges */
	float var_vdiv;			/* VAR: V/div in fine steps (u->var_ok), 0 = the range */
	int coupling;			/* WAVE_CPL_*; ui_coupling_set() */
	int bwl;			/* WAVE_BWL_* */
	float offset_div;		/* + moves the trace up */
	float atten;			/* the probe's attenuation as chosen; 0 = 1 */
	float probe;			/* and as its ring says (ui_front_end), 0 = no such ring; it goes first */
};

/* a FET probe that has the coupling and the offset itself (ui_fet_set) */
struct ui_fet {
	bool on, ac;			/* ac: it can couple AC too */
	float atten;
	float vdiv_max;			/* the highest V/div at the BNC, 0 = as 50 ohm */
	float offset_max;		/* volts at the BNC, both ways; 0 = as an input without it */
};

struct ui_settings {
	struct ui_channel ch[UI_CHANNELS];
	int tdiv;			/* index into the time/div table: 0 = 1 ns; -1, -2, -3 = 500, 200, 100 ps (ui_tdiv_low) */
	int trig_src;			/* 0..3 */
	int trig_slope;			/* 0 rising, 1 falling */
	int trig_cpl;			/* UI_TCPL_* */
	int trig_type;			/* UI_TRIG_EDGE .. (u->smart_ok); with a limit on, the slope means the pulse's sign */
	struct ui_limits lim[5];	/* UI_TRIG_WIDTH's ..; UI_TRIG_DROPOUT's time is gt_s, always on; those of UI_TRIG_RUNT, _SLEW may be off */
	float trig_level_div;		/* on the source trace; ui_two_levels(): the lower one */
	float trig_upper_div;		/* ui_two_levels(): the upper level, UI_RUNT_GAP or more above it */
	int trig_pct;			/* trigger position on the screen, 0..100 % from the left */
	double delay_div;		/* post-trigger delay: the left edge this many divisions after the trigger */
	int rec;			/* "record up to": index into ui_records (u->rec_max != 0) */
	int chan_use;			/* UI_USE_*: the inputs that share the digitizers (u->comb_ok) */
	int trig_mode;			/* UI_TRIG_* */
	bool seq;			/* Sequence (u->seq_ok): seq_count segments, each with a trigger of its own */
	int seq_count;
	bool ris;			/* Sampling: RIS (u->ris_ok), up to UI_RIS_MAX_S a division; not with seq */
	double seq_auto_s;		/* AUTO: a sequence ends when no trigger comes for this long */
};

/* The host applies settings (the desktop app sends shell commands, the firmware calls the model) */
struct ui_host {
	void *ctx;
	void (*vert)(void *ctx, int ch, const struct ui_channel *c);
	void (*timebase)(void *ctx, double sample_ns, uint32_t rec_points);
	void (*trigger)(void *ctx, int src, int slope, int cpl, float level_div);
	/* the segments, 0 = Sequence off; sent before the time base. May be NULL. */
	void (*sequence)(void *ctx, int count, double auto_s);
	/* the SMART trigger: UI_TRIG_* and its limits in s, 0 = off; sent before trigger(). May be NULL. */
	void (*smart)(void *ctx, int type, double lt_s, double gt_s);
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
	uint8_t overload;		/* inputs the adapter took off 50 ohm (ui_front_end), until they are set again */
	struct ui_fet fet[UI_CHANNELS];
	uint8_t preset[UI_CHANNELS];	/* the last one set (ui_preset()), and the channel's settings before */
	struct ui_channel manual[UI_CHANNELS], set[UI_CHANNELS];
	uint32_t frames;		/* frames received */
	uint32_t fresh;			/* and those of them that changed the traces */
	float fps;			/* set by the host, shown in the status line (0: hidden) */
	int tdiv_min;			/* the fastest time/div: 20 ns (ui_init), 0 = 1 ns, for a screen that interpolates */
	double sample_min_ns;		/* the fastest sample period: 4 on the 937x (ui_init), 10 on the 9304 */
	uint8_t need_mask;		/* channels the host needs in the frames besides the shown ones (its math) */
	int range_max;			/* the least sensitive range index: 10 (5 V, ui_init), 11 on the LC584 */
	bool var_ok;			/* the host sets any V/div (VAR key; the LC584) */
	uint32_t rec_max;		/* the longest record that can be chosen, with four inputs; 0 (ui_init): the record follows the screen */
	bool fine;			/* with rec_max: as many points as a frame can have (2000 to 4000 on the screen), to measure on */
	bool peak;			/* Peak Detect: frames with the extremes between their points, where the adapter has them */
	int8_t peaks[UI_CHANNELS][2 * WAVE_PEAKS_MAX];	/* the last frame's: hdr.seg pairs with WAVE_ST_PEAK (ui_peaks) */
	bool hist;			/* frames with the histogram of all samples between two places, where the adapter has it: */
	double hist_div[2];		/* divisions from the left edge */
	uint32_t hist_n[UI_CHANNELS][WAVE_HIST_CODES];	/* the last frame's (ui_hist) */
	uint16_t hist_gate[2];
	uint8_t cross;			/* with hist: and the level crossings of these channels, for the times */
	struct wave_cross cross_d[UI_CHANNELS];	/* the last frame's (ui_cross) */
	uint8_t edges;			/* and the times of the edges of these */
	struct wave_edges edges_d[UI_CHANNELS];	/* the last frame's (ui_edges) */
	unsigned burst, burst_ms;	/* up to so many sweeps more in a frame, within this time (wave_req_burst()); 0: one alone */
	bool comb_ok;			/* Channel Use: two inputs at twice the rate and record, one at four times (the LC584) */
	uint8_t inputs_set;		/* the inputs the host's time base was last set for */
	bool delay_ok;			/* DELAY goes on past 0 % into a post-trigger delay (the LC584) */
	double roll_from_s;		/* roll from this time/div on (the LC584: 0.1 s), 0 = never */
	uint32_t roll_next;		/* roll: the point the next request asks for (wave_req.roll_pos) */
	bool smart_ok;			/* triggers on pulse width and interval (the LC584) */
	bool ris_ok;			/* RIS, down to 200 ps/div (the LC584) */
	int ris_have, ris_need;		/* the sets of points of the one on its way */
	bool seq_ok;			/* Sequence (WAVE_REQ_SEQ, the LC584) */
	int seq_view;			/* the segment on the screen, 0 = all of them */
	bool seq_running;		/* the adapter is in the middle of one */
	bool seq_have;			/* and has a finished one */
	bool seq_want;			/* seq_view is to be asked for */
	int seq_done;			/* segments complete in the present one */
	int roll_points;		/* roll: the points the screen takes (hdr.points: those held, newest last) */
	/* the soft-key boxes beside the MENU 1..7 keys: box 1's centre and the pitch, in screen pixels; pitch 0
	   (ui_init) spreads them evenly over the grid's height */
	float menu_y0, menu_pitch;
};

void ui_init(struct ui *u, const struct ui_host *host);
/* push every setting to the host (after a connection) */
void ui_apply_all(struct ui *u);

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

/*
 * The record the screen wants: the sample period and the samples, with a margin over the 10 divisions. Without rec_max
 * the points of the screen (a multiple of 16). With it the LeCroy's rule: the shortest period of 0.125, 0.25, 0.5
 * ns (by the channel use) and 1, 2, 4, 5 x 10^n ns (4 ns is not there) whose 10 divisions fit "record up to"; the samples are then ui_points() times a
 * whole number, what the adapter leaves out between the points of a frame. In roll the record is at most UI_ROLL_REC.
 */
void ui_timebase(const struct ui *u, double *sample_ns, uint32_t *rec_points);
#define UI_ROLL_REC	10000u
#define UI_RECORDS	14
extern const uint32_t ui_records[UI_RECORDS];	/* 500 .. 1 M, 1-2.5-5, and 2, 4, 8 M */
uint32_t ui_record_max(const struct ui *u);	/* the longest record with the present channel use */
uint32_t ui_record(const struct ui *u);		/* "record up to", within that */
/*
 * The inputs acquired, bit 0 = channel 1: all four without comb_ok and in roll. Automatic counts the channels shown or
 * needed by the host's math: one gets everything, two half each, more go with all four.
 */
unsigned ui_inputs(const struct ui *u);
void ui_record_step(struct ui *u, int n);	/* n steps of "record up to" */
/* the points of a frame request, and the samples on the 10 divisions */
int ui_points(const struct ui *u);
double ui_samples(const struct ui *u);
/* the trigger's place on the screen, divisions from the left edge; negative with a post-trigger delay */
double ui_trig_div(const struct ui *u);
#define UI_DELAY_MAX	10000.0
/*
 * RIS: the steps ui_timebase()'s period is of 500 ps, 25, 10, 5 or 2: the finest that "record up to" allows. 0: not
 * RIS (off, a slower time/div, or a record too short to gain anything), a single shot.
 */
#define UI_RIS_MAX_S	1e-6
#define UI_TDIV_RIS	(-3)		/* its first time/div */
unsigned ui_ris_bins(const struct ui *u);
void ui_ris_set(struct ui *u, bool on);
/* the trigger type; its limits, NULL with Edge; turning one: three digits, coarser when turned fast; on or off */
void ui_trig_type_set(struct ui *u, int type);
struct ui_limits *ui_limits(struct ui *u);
void ui_limit_turn(struct ui *u, bool gt, int delta);
void ui_limit_press(struct ui *u, bool gt);
bool ui_two_levels(const struct ui *u);	/* a runt or slew rate trigger */
void ui_upper_turn(struct ui *u, int delta);
/*
 * Sequence. "Max segment" takes "record up to"'s place: ui_record_max() is what the memory leaves for each of seq_count
 * segments, down to 100 samples, and ui_seq_max() the segments that leave this much.
 */
#define UI_SEQ_MAX	5460
int ui_seq_max(const struct ui *u);
void ui_seq_set(struct ui *u, bool on, int count);
void ui_seq_step(struct ui *u, int n);		/* the count: 2 .. 20, then 1-2-5 with steps between */
void ui_seq_show(struct ui *u, int view);	/* segment, 0 = all; also while stopped */
/* ns between two points of the frame on the screen: an overview of all segments fills the 10 divisions */
double ui_point_ns(const struct ui *u);
/* channel ch's counts by code + 128 in the frame on the screen, over the points *from to *to - 1; NULL: none */
const uint32_t *ui_hist(const struct ui *u, int ch, int *from, int *to);
/* and where all samples there cross the middle between base and top; NULL: not in the frame */
const struct wave_cross *ui_cross(const struct ui *u, int ch);
/* and how long its edges take there; NULL: not in the frame */
const struct wave_edges *ui_edges(const struct ui *u, int ch);
/* the pairs of extremes in the frame on the screen, 0 = none; *group: the points each is over */
int ui_peaks(const struct ui *u, int *group);
/* roll (WAVE_REQ_ROLL): at this time/div; the newest point at the right edge, the trace growing from there */
bool ui_rolling(const struct ui *u);
/* where a trace lies: the point (fractional, maybe outside) at ui_trig_div() */
double ui_trace_tp(const struct ui *u);
/* a channel's V/div: VAR's, else its range's; at the BNC, and at the tip of the probe with its attenuation */
double ui_vdiv_bnc(const struct ui_channel *c);
double ui_atten(const struct ui_channel *c);
double ui_vdiv(const struct ui_channel *c);
/*
 * A trigger level in volts of the source: level_div is counted from the screen's middle, where the offset has put another
 * voltage than 0; not with the trigger coupled AC or LF REJ, which takes the offset away as well.
 */
double ui_level_volts(const struct ui *u, float level_div);
/* the offset's limit, divisions: 10, or a FET probe's own, which can be many screens. With one the offset keeps its volts
 * when V/div changes, else its divisions */
float ui_offset_max(const struct ui *u, int ch);
/* 50 ohm takes the V/div down to 1 V at the BNC; a FET probe has no 50 ohm, and AC only if it can */
void ui_coupling_set(struct ui *u, int ch, int coupling);
/* what the adapter says of the FET probe on a channel (probe584), after a frame with its ring; ui_front_end() ends it */
void ui_fet_set(struct ui *u, int ch, const struct ui_fet *f);
/* the next attenuation of ui_attens (n = 1) or the one before (-1), without a probe that says its own */
void ui_atten_step(struct ui *u, int ch, int n);
/*
 * V/div, offset and coupling for logic signals, as the original has them: ECL 200 mV/div at +1.25 V, TTL 1 V/div at -3 V,
 * DC 1 Mohm. The next one of NORMAL, ECL, TTL; NORMAL brings back what was set before. ui_preset(): the present one, NORMAL
 * as soon as something of it was changed by hand.
 */
int ui_preset(const struct ui *u, int ch);
void ui_preset_next(struct ui *u, int ch);
/*
 * What the adapter says of the inputs in a frame's header: the probes' attenuations into the settings, and an input it took
 * off 50 ohm (or a FET probe) to Grounded, if the frame was asked for with the settings of now. The inputs so grounded, bit 0 = channel 1.
 */
unsigned ui_front_end(struct ui *u, const struct wave_hdr *h, bool current);
/* VAR's grid, about 2 %: 1.00, 1.02 .. 1.98, 2.00, 2.05 .. 4.95, 5.0, 5.1 .. 9.9 per decade; n steps from v */
float ui_var_step(float v, int n);
double ui_tdiv_s(const struct ui *u);
/* the fastest time/div now: tdiv_min; where that is 1 ns, 500 ps with two inputs at 4 GS/s, 200 ps with one at 8 GS/s, 100 ps in RIS */
int ui_tdiv_low(const struct ui *u);

/* The next request for the wave port, or false while stopped */
bool ui_next_request(struct ui *u, struct wave_req *req);
/* A frame from the wave port (header, then the channels in hdr->ch_mask order). */
void ui_frame(struct ui *u, const struct wave_hdr *hdr, const int8_t *data);

/* Draw the whole screen. */
void ui_render(struct ui *u, struct ui_canvas *c);

#endif
