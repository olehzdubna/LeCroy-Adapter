/*
 * Simulated scope (docs/20 §4): wave frames like the adapter's (wave_proto.h) from four built-in signals, for the
 * desktop app without a scope and for tests. The setting calls match struct ui_host, so a host can route the UI's
 * settings here instead of to the adapter.
 *   ch1  1 MHz sine, 0.8 Vpp, a little noise
 *   ch2  1 MHz square 0 .. 0.5 V, 3 ns edges (the CAL output on the bench)
 *   ch3  noise, 20 mV rms; or a modulated carrier (wave_sim_mod: root-raised-cosine BPSK, QPSK, 8PSK, 16-QAM)
 *   ch4  100 kHz triangle, 2 Vpp
 * Frames of one channel go up to WAVE_POINTS_LONG points, as on the LC584. The trigger couplings AC, LF REJ and HF take the
 * source's mean and offset away; what LF REJ and HF REJ do to its shape is not simulated.
 */
#ifndef UI_WAVE_SIM_H
#define UI_WAVE_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "ui.h"
#include "wave_proto.h"

/* a test's own signal in place of a channel's: from lo to hi volts, a pulse high for duty of the period, or a sine */
enum { WAVE_SIM_BUILTIN, WAVE_SIM_PULSE, WAVE_SIM_SINE };
struct wave_sim_own {
	int kind;
	double hz, duty, lo, hi, noise;	/* noise: volts rms */
};

struct wave_sim {
	struct ui_channel ch[UI_CHANNELS];
	struct wave_sim_own own[UI_CHANNELS];
	struct wave_sim_own ext;	/* what is at the external input, volts there; built in: nothing */
	float cpd;			/* ADC counts per division: UI_COUNTS_PER_DIV; 32 on the LC584 */
	double sample_ns;
	uint8_t inputs;			/* the inputs acquired (Channel Use), 0 = all: the others are left out */
	double delay_s;			/* post-trigger delay: the record starts this long after the trigger */
	uint32_t rec;
	int trig_src, trig_slope, trig_cpl;	/* UI_SRC_*: the mains is a sine of 60 Hz; UI_TCPL_* */
	float trig_level_div, trig_upper_div;	/* the upper one for UI_TRIG_RUNT, UI_TRIG_SLEW */
	float trig_window_div;		/* for UI_SLOPE_WINDOW */
	int smart;			/* UI_TRIG_*: the periodic signals' pulses and periods either pass the limits or not */
	double smart_lt, smart_gt;
	double hold_s;			/* the hold-off: only a sequence shows it, by its times */
	int hold_n;
	uint32_t rng;
	double t_us;			/* simulated uptime */
	double tc[2];			/* the source's level crossing in its period (find_crossing), cached; a window's other one, or the same */
	bool tc_valid, tc_stale;
	/* roll (WAVE_REQ_ROLL): 20 ms of signal a request, the points numbered as on the adapter */
	bool roll_on;
	uint32_t roll_wr, roll_decim;
	double roll_ns, roll_acc;
	/* sequence (WAVE_REQ_SEQ): a segment a millisecond or so, a fifth of them a request; 0 = off */
	int seq_count, seq_done;
	bool seq_run, seq_sent;
	double seq_t[UI_SEQ_MAX];	/* the segments' triggers, s */
	/* ch3 as a modulated carrier (wave_sim_mod) */
	bool mod_on;
	int mod;			/* 0 BPSK, 1 QPSK, 2 8PSK, 3 16-QAM (enum dm_mod) */
	double mod_fc, mod_rs, mod_v;
	float mod_pt[16][2];		/* the points (i, q), rms 1 */
#define WAVE_SIM_MOD_SPAN	16	/* the pulse: symbols each side */
#define WAVE_SIM_MOD_TAB	256	/* points a symbol */
	float mod_pulse[2 * WAVE_SIM_MOD_SPAN * WAVE_SIM_MOD_TAB + 2];
};

void wave_sim_init(struct wave_sim *w);
void wave_sim_vert(void *sim, int ch, const struct ui_channel *c);
void wave_sim_timebase(void *sim, double sample_ns, uint32_t rec_points);
void wave_sim_sequence(void *sim, int count, double auto_s);
void wave_sim_trigger(void *sim, int src, int slope, int cpl, float level_div);
void wave_sim_smart(void *sim, int type, double lt_s, double gt_s);
void wave_sim_upper(void *sim, float upper_div);
void wave_sim_window(void *sim, float window_div);
void wave_sim_holdoff(void *sim, double s, int events);
/* ch3 a carrier at fc_hz modulated at rs_hz symbols a second (root raised cosine, roll-off alpha), v volts a unit
 * symbol, random symbols; v = 0: noise again */
void wave_sim_mod(struct wave_sim *w, int mod, double fc_hz, double rs_hz, double alpha, double v);
/* the same contract as the adapter's frame function (net_wave_fn) */
size_t wave_sim_frame(struct wave_sim *w, const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max);

#endif
