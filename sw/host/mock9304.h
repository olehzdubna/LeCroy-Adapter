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
#define MOCK_LBUF_WORDS		0x10000u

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
	bool lc584;			/* an LC584 9614-3 board instead: register window on PP1 = 1 (docs/06 §3.1) */
	uint8_t mtc[16];		/* its MTC428 0x2349_0000..0F: +6 revision, +7 signature, +8 R/W */
	uint16_t *lbuf[4];		/* its buffer memory, MOCK_LBUF_WORDS per channel (wraps) */
	uint16_t latch;			/* MTC428 read latch: a read returns the previous access's word */
	/*
	 * LC584 acquisition (docs/04 §6), as seen on the instrument on 2026-12-13. Every chip is a byte port on
	 * BD15..8. While the MCG426 runs with the MTB411 armed, every MAM chip with SR bit 0 records one block per
	 * 64 samples into the ring SA..SA + MD - 1. A scan count written to the MTC428 moves that many samples of
	 * each selected channel from the MAM read position on; they are stored from the buffer address of the
	 * last buffer write when the mode is 0x30 and the MNX427 gate is open, and dropped when the mode is 0x10
	 * and the gate is closed. Sample t of channel ch is mock_lc584_code(ch, t).
	 */
	bool lc_s2edge;			/* MCG426 ST bit 4: base period 250 ps, not 500 ps */
	bool lc_mtb_a;			/* MTB411A: CD bit 7 stays set */
	uint8_t lc_sdrov_hi, lc_sdrov_lo;	/* SDROV; on the instrument the low byte follows the frame before it */
	uint32_t lc_mam_absent;		/* MAMs that do not answer: bit ch * 8 + path * 2 + chip */
	struct mock_mam {
		uint8_t reg[16];	/* as written */
		uint16_t cnt, left;	/* block counter (EA) and blocks to go before it reloads from SA, MD */
	} mam[4][4][2];
	uint8_t mnx[4][8];		/* MNX427 Mode +0, Compute +2, Format +4, MnMx +6 */
	bool mnx_any[4];		/* a sample passed since MnMx was written */
	int8_t mnx_min[4], mnx_max[4];
	uint8_t mcg[4];			/* MCG426 SS, CS, FD, MC as written */
	bool mcg_fd_first;		/* the last FD write was 0xEE */
	uint8_t lmtb[0x40];		/* MTB411 as written */
	uint32_t hsy;			/* serial registers */
	uint8_t insel;
	/*
	 * Front ends, trims and calibrator: registers only, as latched by the strobe after a frame of the right
	 * length. _RESET clears the front-end frames and the calibrator latch. The AD9850 works only with calibrator
	 * bit 4 set: without it, it is in parallel mode with no word and takes nothing. It goes to serial mode on a
	 * strobe after a clock; from then on each clock shifts a bit into its 40-bit register, tuning word bit 0
	 * first, and each strobe loads the register.
	 */
	uint32_t lc_fe[4];		/* 24-bit front-end frames; every frame is also in frames[] */
	uint8_t lc_di[4][10];		/* 80-bit digitizer trim frames, first bit = top bit of [0] */
	uint8_t lc_delay[2][8];		/* delay trims by sub-address */
	uint16_t lc_dac[3][9];		/* MP7610 A/B, C/D, E by address 1..8 */
	uint8_t calosc;			/* 0x2346_0000 */
	bool nco_serial;
	unsigned nco_clocks;		/* since the last strobe */
	uint64_t nco_sr;
	uint32_t nco_word;		/* as loaded */
	uint8_t nco_ctrl;
	bool lc_run;
	/*
	 * Hardware trigger: an event lc_trig_ps after the start and every lc_trig_per_ps from there (0 = one only,
	 * and lc_trig_ps 0 = none) counts from PE + 1 blocks on when the MST429's trigger unit uses a source. The
	 * acquisition then ends PO + 2 blocks after the block it fell in.
	 */
	uint64_t lc_trig_ps, lc_trig_per_ps;
	double lc_trig_at;		/* the event taken, in samples from the start */
	bool lc_done;
	uint16_t lc_it;			/* the trigger time it left */
	uint32_t lc_rt;
	uint8_t lc_mrt;
	uint8_t lmst[0x20];		/* MST429 as written */
	uint8_t lc_trctl[10], lc_trtv;	/* comparator chain and TV/EXT register */
	uint64_t lc_t0;			/* t_ns at the start */
	uint64_t lc_period_ps;		/* from the FD code (and the MTB411's FD) at the start */
	uint32_t lc_ring;		/* samples in the ring at the start */
	uint64_t lc_samples;		/* samples taken when it stopped */
	uint8_t lc_sub[4];		/* readout: sample within the block, per channel */
	uint32_t lc_dram;		/* MTC428 buffer address, in words */
	unsigned mtc_busy;		/* reads of the scan counter that still show busy */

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
		uint32_t val;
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
	uint8_t ser_sub;		/* latched BA11..10 */
	uint8_t ser_buf[16];		/* the frame so far, first bit = top bit of [0] */
	uint16_t ser_shift;		/* output shift register of the selected device, bit 15 on SDRA */
	uint32_t ser_in;		/* bits shifted in */
	unsigned ser_clocks;
	unsigned ser_frame;		/* clocks since the device was selected */

	/* checks */
	unsigned violations;		/* protocol errors seen by the board */
	unsigned page_writes, ctrl_writes;
	uint64_t t_ns;
};

void mock9304_init(struct mock9304 *m);
double chan_level_for_test(const struct mock9304 *m, int ch);	/* ADC counts the channel shows now */
int8_t mock_lc584_code(int ch, uint64_t t);			/* LC584: ADC code of sample t */
void mock9304_free(struct mock9304 *m);
extern const struct bus_port mock9304_port_template;
void mock9304_port(struct mock9304 *m, struct bus_port *port);

#endif
