/*
 * Simulated 9304 main board behind the adapter's CS0/CS5 interface, for host tests.
 * Follows the expectations of docs/16 §3 and the adapter semantics of docs/12 §3-4.
 */
#ifndef HOST_MOCK9304_H
#define HOST_MOCK9304_H

#include <stdbool.h>
#include <stdint.h>

#include "bus.h"

/* GPMC fixed read time from which the MTB411's data is there (BBB 2026-11-15: stable from 320 ns) */
#define MOCK_MTB_DATA_NS	320

struct mock9304 {
	/* configuration */
	bool ccpu_pp1;			/* PP1 level at which the main board answers */
	uint32_t mem_halfwords;		/* buffer memory per channel (wraps) */
	uint8_t status_reg;		/* serial device 11 */
	uint8_t opt_odd;		/* 8-bit register at 0x0308_0003 (odd address, BD15..8) */
	bool no_dac;			/* 0x0300_0000 not answering at all */
	bool overload;			/* serial device 12 */
	uint8_t ea;			/* MTB411 EA read back */
	bool trig_fires;		/* a real trigger ends each acquisition at once */
	uint32_t rt;			/* MTB411 RT after a real trigger */

	/*
	 * Path A comparator: the source channel (FE bit 4) at level[ch] + (offset DAC - 0x7FFF) * per_code ADC
	 * counts; it switches up at threshold code c0 + slope * level + hyst / 2 and down at c0 + slope * level -
	 * hyst / 2, and an armed MTB triggers on the switch the path A byte's slope asks for. On an inverting
	 * range (FE bit 6) the comparator sees inv_zero - level instead. At the stop the buffer gets each
	 * channel's level.
	 */
	bool cmp;
	double cmp_c0, cmp_slope, cmp_hyst, level[4], per_code, inv_zero;
	bool cmp_out;

	/*
	 * Vertical path (vert): the level of a channel is zero[ch] + 25 * gerr[ch] * (gain DAC / 0x7FFF) * vin / V/div
	 * (V/div from the FE word; 5 V reads as 2 V, the same word), vin = VCAL at ground coupling (CAL DAC, 0x7FFF =
	 * 0 V, 13.107 codes/mV, /10 with CAL40), else 0; plus the offset term.
	 */
	bool vert;
	double zero[4], gerr[4];

	/* 74HC594 registers: FE ch1..4 (devices 4..7), trigger (8), TV/EXT (10) */
	uint16_t reg594[6];
	struct {
		uint8_t dev;		/* BA16..12 */
		uint16_t val;
	} frames[32];			/* latched frames in order */
	unsigned nframes;

	/* adapter state */
	uint16_t page, ctrl;
	bool busen, berr;
	uint8_t *mem[4];		/* upper bytes of the buffer memory */
	uint16_t dac[16];		/* 0x0300_0000..1E */
	uint16_t mmc[8];		/* 0x0310_0000..0E */
	bool forced, triggered;		/* since the last arm */
	uint8_t mst[8];			/* MST412 0x0320_0000..05, _SWREG +6, ADC-BUF +7 */
	uint8_t mtb[0x40];		/* MTB411 registers as written, read back as written */
	unsigned read_ns;		/* adapter fixed-time reads (0 = after _DSACK) */

	/* serial engine */
	uint8_t ser_dev;		/* latched BA16..12 */
	uint8_t ser_shift;		/* output shift register of the selected device */
	uint32_t ser_in;		/* bits shifted in */
	unsigned ser_clocks;

	/* checks */
	unsigned violations;		/* protocol errors seen by the board */
	unsigned page_writes, ctrl_writes;
	uint64_t t_ns;
};

void mock9304_init(struct mock9304 *m);
double chan_level_for_test(const struct mock9304 *m, int ch);	/* ADC counts the channel shows now */
void mock9304_free(struct mock9304 *m);
extern const struct bus_port mock9304_port_template;
void mock9304_port(struct mock9304 *m, struct bus_port *port);

#endif
