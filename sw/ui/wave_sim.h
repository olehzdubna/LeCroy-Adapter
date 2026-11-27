/*
 * Simulated scope (docs/20 §4): wave frames like the adapter's (wave_proto.h) from four built-in signals, for the
 * desktop app without a scope and for tests. The setting calls match struct ui_host, so a host can route the UI's
 * settings here instead of to the adapter.
 *   ch1  1 MHz sine, 0.8 Vpp, a little noise
 *   ch2  1 MHz square 0 .. 0.5 V, 3 ns edges (the CAL output on the bench)
 *   ch3  noise, 20 mV rms
 *   ch4  100 kHz triangle, 2 Vpp
 */
#ifndef UI_WAVE_SIM_H
#define UI_WAVE_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "ui.h"
#include "wave_proto.h"

struct wave_sim {
	struct ui_channel ch[UI_CHANNELS];
	double sample_ns;
	uint32_t rec;
	int trig_src, trig_slope;
	float trig_level_div;
	uint32_t rng;
	double t_us;			/* simulated uptime */
	double tc;			/* the source's level crossing in its period (find_crossing), cached */
	bool tc_valid, tc_stale;
};

void wave_sim_init(struct wave_sim *w);
void wave_sim_vert(void *sim, int ch, const struct ui_channel *c);
void wave_sim_timebase(void *sim, double sample_ns, uint32_t rec_points);
void wave_sim_trigger(void *sim, int src, int slope, int cpl, float level_div);
/* the same contract as the adapter's frame function (net_wave_fn) */
size_t wave_sim_frame(struct wave_sim *w, const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max);

#endif
