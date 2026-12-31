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
#define MOCK_LBUF_WORDS		0x200000u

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
	uint8_t lc_adc[8];		/* ADC0858: its inputs; */
	bool lc_adc_auto, lc_adc_dead, lc_adc_early;	/* converting by turns; no EOC; selected before it */
	uint64_t lc_adc_end;		/* EOC is low until then */
	uint8_t lc_adc_ch;
	uint32_t lc_adc_out;
	unsigned lc_adc_scans;
	uint8_t lc_sdrov_hi, lc_sdrov_lo;	/* SDROV; on the instrument the low byte follows the frame before it */
	uint32_t lc_mam_absent;		/* MAMs that do not answer: bit ch * 8 + path * 2 + chip */
	struct mock_mam {
		uint8_t reg[16];	/* as written */
		uint16_t cnt, left;	/* block counter (EA) and blocks to go before it reloads from SA, MD */
	} mam[4][4][2];
	uint8_t mam_act[4][4];		/* the chip of a path that records or reads: SR bit 0 at its CS 0x10 */
	bool lc_mam_256k;		/* the part: LC584_MAM_CHIP blocks a chip, else 0x800 */
	uint8_t mnx[4][8];		/* MNX427 Mode +0, Compute +2, Format +4, MnMx +6 */
	bool mnx_any[4];		/* a sample passed since MnMx was written */
	bool mnx_new[4];		/* the minimum was read: the next sample starts both searches again */
	int8_t mnx_min[4], mnx_max[4];
	uint32_t mnx_hist[4][256];	/* the counters by code + 128, */
	uint8_t mnx_adr[4];		/* and the code read next */
	/* level crossings: the levels' upper edge, level and lower edge, the list and where the search is */
	int8_t mnx_lv[4][3][3];
	uint8_t mnx_trans[4];
	uint32_t mnx_list[4][256];
	uint8_t mnx_zone[4], mnx_old[4];	/* of the last sample, and left last */
	uint32_t mnx_num[4], mnx_at[4];		/* samples seen, the number of the last change of zone */
	uint32_t mtc_left;			/* of the count a full list has stopped */
	unsigned lc_fail;			/* BERR for the read of the buffers or MNX427s after so many */
	unsigned lc_flip;			/* a wrong bit in the read of the buffers after so many */
	unsigned mtc_lag;			/* reads of the count until it goes on after command 2, not busy meanwhile */
	bool lc_mnx_null;			/* lists begin with an empty entry, as it can happen */
	uint64_t mnx_clear_ns[4];	/* when they were cleared, 0: long ago */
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
	/*
	 * With lc_curve (counts per volt behind the attenuator, by gain code and step 1, 2, 5) the digitizers show the front ends' levels: an
	 * offset code is lc_kappa of a volt there, and the other way round off the 1 Mohm path; lc_zero is the code of 0 V by front end
	 * on the 1 Mohm path and on the other one, lc_volts what is on the BNC, which a clamp keeps out. lc_wander: each record's level is
	 * off by a random number of codes, this in the rms.
	 */
	double (*lc_curve)(double code, int step);
	double lc_kappa, lc_zero[4][2], lc_volts[4], lc_wander;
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
	double lc_trig_at;		/* the event taken, in samples of the input from the start */
	bool lc_done;
	uint16_t lc_it;			/* the trigger time it left */
	uint32_t lc_rt;
	uint8_t lc_mrt;
	uint64_t lc_ts;			/* its time stamp, in 64 periods of the divided clock before ENPP, */
	uint32_t lc_tick_ps;		/* this long (measured, docs/12 §11.25) */
	/*
	 * What the MAMs hold: each acquisition's ring and which one wrote a block last (index + 1). With lc_step set, the
	 * samples of acquisition i are those of the first one lc_step x i later on, so that they differ, the block
	 * clock runs on from one to the next, and an arm shows the last one's status for its first block, and the status
	 * the end a block before it (lc_done, _ITMB low).
	 */
	struct mock_lcrec { uint32_t base, ring; uint64_t samples, off; } *lc_rec;
	uint16_t *lc_blk;		/* by block, 0x8000 */
	unsigned lc_nrec;
	uint64_t lc_step;
	uint8_t lmst[0x20];		/* MST429 as written */
	uint8_t lc_ee[2048];		/* the board's EEPROM behind the PCD8584 at 0x23410600 */
	uint8_t iic_ctl, iic_own, iic_clk, iic_out;
	unsigned iic_state, iic_off;	/* 0 idle, 1 address sent, 2 offset sent, 3 reading (4 = first, dummy read) */
	uint8_t pb_rom[4][256];		/* the ProBus probes' EEPROMs, buses 0..3; a first byte 0: no probe, no acknowledge */
	uint8_t pb_port[4][2];		/* and their PCF8574 at 0x46 (data) and 0x42 (control), 8-bit addresses; as after power-up 0xff */
	uint8_t pb_high[4];		/* the latch of the DAC's high byte, open while control bit 0 is set */
	unsigned pb_writes;		/* bytes to the ports */
	int iic_bus;			/* < 0: the board's */
	bool iic_nack;
	bool iic_quirk;		/* the word address ignored, the slave address read first, as on the scope */
	uint8_t lc_trctl[10], lc_trtv;	/* comparator chain and TV/EXT register */
	uint64_t lc_t0;			/* t_ns at the start */
	/*
	 * The digitizers' channel and place in turn by the path word and ENPP, taken at the start: sample i of record ch is
	 * mock_lc584_code(lc_sig[ch], i * lc_comb + lc_turn[ch]), taken at that number x lc_in_ps.
	 */
	unsigned lc_comb;
	uint8_t lc_sig[4], lc_turn[4];
	uint64_t lc_in_ps;
	uint64_t lc_period_ps;		/* a digitizer's: from the FD code (and the MTB411's FD) at the start */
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
	unsigned multi;			/* words read by rd16_words */
	unsigned dma;			/* bytes read by rd_high */
	unsigned dma_fail;		/* rd_high fails at this byte, and is gone then */
	bool no_dma;
	unsigned page_writes, ctrl_writes;
	unsigned status_reads;
	uint64_t t_ns;
};

void mock9304_init(struct mock9304 *m);
double chan_level_for_test(const struct mock9304 *m, int ch);	/* ADC counts the channel shows now */
int8_t mock_lc584_code(int ch, uint64_t t);			/* LC584: ADC code of sample t */
void mock9304_free(struct mock9304 *m);
extern const struct bus_port mock9304_port_template;
void mock9304_port(struct mock9304 *m, struct bus_port *port);

#endif
