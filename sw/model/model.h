/*
 * Instrument identification over the bus (docs/15 §5, docs/16 §3, docs/14 §7). Portable.
 * Each step is reported through a log callback so the bring-up program shows what answered.
 */
#ifndef MODEL_MODEL_H
#define MODEL_MODEL_H

#include <stdbool.h>
#include <stdint.h>

#include "bus.h"

enum model_family {
	FAMILY_UNKNOWN,
	FAMILY_93XX,		/* 9304/9310/9314 (class 0), 9320, 9360, 9350/9370/9380 */
	FAMILY_LC584,
};

struct model_info {
	enum model_family family;
	char name[8];		/* "9304", "9314", "LC584", ... */
	int cls;		/* 93xx main-board class (6.7.0 0x0040_BC42), -1 = unknown */
	bool ccpu_pp1;		/* CTRL.PP1 level that makes the main board answer (LC584: 1, the register window) */
	uint8_t status;		/* 93xx serial device 11 (status) */
	uint32_t mem_points[4];	/* buffer memory per channel, 0 = not sized */
};

typedef void (*model_log_fn)(void *arg, const char *fmt, ...);

/* 93xx main-board map (docs/15 §3) */
#define M93_BUF(ch)		(0x02000000u + 0x00400000u * (ch))	/* +0x10 = data start */
#define M93_ACQCTL(ch)		(0x03100000u + 0x00040000u * (ch))
/*
 * Time-base mode register (A439 74HCT273, clocked by _SWREG from RESINE), write-only, byte on DD8..15:
 * bit 0 RMIE, 2 buzzer, 7..5 CAL-output mux. 6.7.0 FUN_000454c8 keeps 0x60 (CAL = GND) and toggles bit 2.
 */
#define M93_SWREG		0x03200006u
#define   SWREG_NORMAL		0x60u
#define   SWREG_BUZZER		0x04u
#define   SWREG_RMIE		0x01u	/* releases A431: _ITMB at the end of an acquisition */
/* MCL404 + DAC703 (A22/A24), 16-bit, write-only: reads are never acknowledged */
#define M93_DAC			0x03000000u
#define M93_DAC_GAIN(ch)	(M93_DAC + 4u * (ch))
#define M93_DAC_OFFSET(ch)	(M93_DAC + 4u * (ch) + 2u)
#define   DAC_MID		0x7fffu
#define M93_DAC_CAL		(M93_DAC + 0x14u)	/* CAL DAC: VCAL, the amplifier input at ground coupling */
/* MST412, 6 bytes on DD8..15, write-only */
/*
 * ADC-BUF on the 9350/9370/9380 (6.7.0 name; 9374 A44 74HCT273 on _SVCON), write-only, byte on DD8..15, cleared by
 * _RESET (docs/19 §2.4): bit 0 MDINC, 1 MDCPL, 4..2 TYP (1 = channels not combined), 5 EN_AC, 6 EN_BD, 7 EN_PP.
 * Until it holds TYP 1 and both enables, the channel windows read a scrambled static view.
 */
#define M93_SVCON		0x03200007u
#define   SVCON_NORMAL		0x64u
/* M93_ACQCTL(ch) on the 937x is the MDX416 register block; 8.2.2 writes this byte to it before sizing */
#define   MDX_SIZING		0x04u
/* PCD8584 I2C controller (docs/chips/93xx/pcd8584.md): S0 at +0, S1 at +2 of M93_IIC + 0x100 x bus */
#define M93_IIC			0x03080000u
#define M93_IIC_EEPROM_BUS	6	/* SSDA_I: the calibration EEPROM (9374 A11 24LC16) */
#define M93_IIC_EEPROM		0x50	/* 7-bit address of block 0 */
#define M93_MST412		0x03200000u
#define M93_MST412_LEN		6
/*
 * MTB411 time base (A425), 8-bit port on DD8..15. The 68k stores multi-byte registers big-endian, one byte
 * cycle each (dynamic bus sizing): use m93xx_write_be().
 */
#define M93_MTB			0x03300000u
#define   MTB_MODE		0x00
#define   MTB_RUN		0x01	/* write 1 = arm, 0 = stop; read = status */
#define   MTB_FD		0x28	/* fine divider, 32-bit: sample period 10 ns x (FD + 1) (docs/18 part 7) */
#define   MTB_FD_IDLE		(200 / 10 - 1)	/* a90f6: 200 ns */
#define   MTB_FORCE		0x0c	/* 16-bit write 1: forced trigger (6.7.0 2be4a) */
#define   MTB_PE		0x02	/* 16-bit: a trigger is accepted once PE + 1 blocks are written */
#define   MTB_EA		0x0a	/* read, 16-bit: EA, the 16-word block where writing ended (6.7.0 2b028) */
#define   MTB_IT		0x0c	/* read, 16-bit: interpolator (fine time), set by a real trigger */
#define   MTB_ITTEP		0x0c	/* write, 16-bit: 937x 0 before every arm (8.2.2) */
#define   MTB_PO		0x10	/* 32-bit: blocks recorded after the trigger */
#define   MTB_RT		0x14	/* read, 32-bit: 10 ns ticks from the trigger to the end of the acquisition */
/* ST, read at MTB_RUN: idle 0a, armed 8a -> ee, ready fe, after the force ec/fc, triggered and done 92 */
#define   MTB_ST_WAIT		0x02	/* clears at the trigger or the force */
#define   MTB_ST_READY		0x10	/* pre-trigger full: a trigger is accepted */
#define   MTB_ST_BUSY		0x20	/* clears when a triggered acquisition ends */
#define   MTB_LEN		0x40	/* 6 address bits */
/*
 * Record length: MTB +0x04 = points / 16 + 1, and the buffer is a ring of (+0x04 + 1) blocks of 16 words from the
 * channel base, two blocks longer than the record (docs/18 part 7). The idle set-up (a90f6) uses 128 points.
 */
#define M93_REC_POINTS		128
#define M93_REC_MAX		4096	/* our limit; the buffer holds 64 K points */
/* 937x: LEN is 16 bits of 16-word blocks, so at most 65535 blocks: 1,048,544 points and a ring of 1 M words */
#define M937_REC_MAX		(65535u * 16u - 16u)
#define M93X_REC_MAX(r)		((r)->trib != 0 ? M937_REC_MAX : M93_REC_MAX)
/* MTB411 reads are sampled this long into the GPMC cycle: its data comes after PERSIL's _DSACK (docs/16 §3.3a) */
#define M93_MTB_READ_NS		400
/* mode word at M93_ACQCTL(0), 6.7.0's "MMC413" (on the 9304 the A224 MNX401 min/max, docs/chips/93xx/mnx401.md):
 * 6.7.0's forced-trigger value; reads back 0x41e while acquiring (bit 4 = acquiring), 0x40e after the stop */
#define   MMC_MODE_FORCED	0x043eu
#define M93_PROBE_9360		0x03700000u
#define M93_PROBE_CLASS		0x02d00000u
#define M93_SER_STATUS		0x01404000u	/* serial device 11 */
#define M93_SER_ID27		0x01401000u	/* serial device 27 */
#define M93_SER_ID25		0x01403000u	/* serial device 25 */
#define M93_SER_OVERLOAD	0x01405000u	/* serial device 12, 1 bit: an input is overloaded */
/* status device 11 on a 4-channel board (6.7.0 ROM 0xF0106) */
#define   STATUS_OVL_CH(ch)	(1u << (ch))
#define   STATUS_OVL_EXT	0x20u
#define M93_OVL_EXT		4	/* index of the external trigger input in struct m93xx_overload */

/*
 * LC584 (docs/06 §3.1, docs/14 §7): the MTC428 transfer controller, 8-bit on BD15..8, in the register window that
 * PP1 = 1 selects (BBB 2026-12-12; PP2 alone leaves it silent).
 */
#define LC584_MTC428		0x23490000u
#define   MTC428_MODE		0x00	/* readout command in the high nibble: 0x10 before the skip, 0x30 to store */
#define   MTC428_HMM		0x01	/* channels that take part in a transfer, A..D = bits 7..4 */
#define   MTC428_RST		0x03
#define   MTC428_SCAN		0x04	/* W: samples to move, 2 bytes; R: bit 7 of the first byte = busy */
#define   MTC428_SCAN_MAX	0x3fffu
#define   MTC428_SCAN_ON	0x40u	/* R, first byte: the count has not run out, a full list may have stopped it */
#define   MTC428_REV		0x06	/* major.minor; high nibble 1 = the later programming, without signature */
#define   MTC428_SIG		0x07	/* 0x96 on the earlier programming */
#define   MTC428_DRAM_INC	0x08	/* R/W: the later programming's write test (0x0A), DRAM add inc */
#define   MTC428_BUF_ADD	0x0c	/* R: buffer address in bytes, 4 bytes */
/*
 * Everything in the register window is a byte port on BD15..8, and a 16- or 32-bit register is that many byte
 * registers, most significant first (BBB 2026-12-13): the original CPU card splits its word accesses, this adapter
 * does not, so words go out with m93xx_write_be().
 *
 * MAM424 acquisition memories (docs/chips/lc584/mam424_hmm436.md): 4 channels x 4 interleaved paths x chips a, b.
 * A block is 16 samples of a path = 64 samples of the channel. Address bits 15..12 pick the channel (A = bit 15),
 * 11..8 the path (a = bit 11), 6..5 the chip. LC584_MAM_ALL(chip) writes that chip on every channel and path.
 */
#define LC584_MAM(ch, path, chip)	(0x23000000u | (0x8000u >> (ch)) | (0x0800u >> (path)) | ((uint32_t)(chip) << 5))
#define LC584_MAM_ALL(chip)	(0x2301f300u + 0x20u * (chip))
#define   MAM_SA		0x00	/* 2 bytes, 15 bits: start block (reload value of the block counter) */
#define   MAM_MD		0x02	/* 2 bytes, 15 bits: blocks until the counter reloads */
#define   MAM_CS		0x04	/* W: command */
#define   MAM_EA		0x04	/* R, 2 bytes: block counter */
#define   MAM_SR		0x08	/* bit 0: the chip that starts, bit 2: always set */
#define   MAM_OA		0x09
#define   MAM_TC		0x0f
#define LC584_MAM_BLOCK		64u	/* samples of a channel per MAM block */
/*
 * Roll (9.3.0, docs/12 §11.21): SR bit 4 on every chip puts the MAMs in roll mode, SR bit 5 on the reference chip
 * of a letter (channel D, path d) flags each new block in its ST bit 7 (and on the time-base interrupt). The
 * samples of the block come out of the data ports, one read a sample, path a, b, c, d in turn. CS 0x01 acknowledges.
 */
#define LC584_MAM_DATA(ch, path)	(0x23030000u | (0x8000u >> (ch)) | (0x0800u >> (path)))
#define   MAM_SR_ROLL		0x10
#define   MAM_SR_ROLL_FLAG	0x20
#define   MAM_ST_BLOCK		0x80	/* roll: a block waits */
#define   MAM_ST_256K		0x08	/* the 256K part, else 32K */
#define   MAM_ST_ACTIVE		0x40	/* the letter recording now */
/* MNX427 min/max and format chips, one per channel (A = bit 15); several address bits = write to several */
#define LC584_MNX(ch)		(0x23480000u | (0x8000u >> (ch)))
#define LC584_MNX_ALL		0x2348f000u
#define   MNX_MODE		0x00
#define   MNX_COMPUTE		0x02	/* bit 5: gate, samples pass to the buffer memory */
#define   MNX_FORMAT		0x04
#define   MNX_MNMX		0x06
/*
 * R: the lowest and the highest code, signed, since MNX_MNMX was written or MNX_MIN was read: after a read of MNX_MIN the
 * next sample starts both searches again, and MNX_MAX keeps its value until then (mnx427.md §5.2)
 */
#define   MNX_MIN		0x08
#define   MNX_MAX		0x0a
#define   MNX_TRANS		0x14	/* W: 0x03 before a search for level crossings (mnx427.md §4.5) */
/* W: the counter MNX_MEM reads, by its code; MNX_FORMAT 0x0B first. Level crossings, format 0x03: R entries, W 0 */
#define   MNX_MEM_ADR		0x16
#define   MNX_MEM		0x1c	/* R: a counter, 32 bits as two words; the second one goes on to the next */
#define   MNX_LIST		255u	/* the level crossings a list holds; full, it stops the MTC428 */
#define   MNX_CLEAR_NS		20000u	/* MNX_MODE 0x03 clears 256 counters: 16 us at our 16 MHz */
/* MCG426 clock generator (docs/chips/lc584/mcg426.md) */
#define LC584_MCG		0x23440000u
#define   MCG_SS		0x00	/* W: 1 = run */
#define   MCG_ST		0x00	/* R */
#define     MCG_ST_RAMPSP	0x04u	/* the interpolator's ramp is not over yet */
#define     MCG_ST_S2EDGE	0x10u	/* base period 250 ps instead of 500 ps */
#define   MCG_CS		0x01
#define     MCG_CS_ENMTB	0x08u	/* the MTB411's divider in the clock path, with MCG_FD_MTB */
#define     MCG_CS_ENPHDET	0x04u
#define     MCG_CS_ENPP(c)	((uint8_t)((c) << 4))	/* interleave: 0 none, 1 two phases, 2 four */
#define     MCG_CS_ENPP_MASK	0x30u
#define   MCG_FD		0x02	/* divider code; 0xEE goes first whenever it is written */
#define     MCG_FD_FIRST	0xeeu
#define     MCG_FD_1		0x01u	/* undivided: never with ENPP 0, a digitizer takes 2 GS/s at most */
#define     MCG_FD_20		0x30u	/* base period x 20 */
#define     MCG_FD_40		0x72u	/* base period x 40 */
#define     MCG_FD_MTB		0x7du	/* base period x 100 x (the MTB411's FD + 1) */
#define   MCG_MC		0x03	/* W: 0 = clear */
#define   MCG_RT		0x03	/* R: bits 7..5 = trigger time in 2 ns steps, to take off LMTB_RT */
/* MTB411(A) time base, same part as on the 93xx at another address and with normal read timing */
#define LC584_MTB		0x23430000u
#define   LMTB_CD		0x00	/* bit 7 stays set on an MTB411A */
#define   LMTB_SS		0x01	/* W: 1 = armed; R: status */
#define     LMTB_ST_END	0x04u	/* the acquisition has ended; clear from the arm on (docs/12 §11.23) */
#define     LMTB_ST_WAIT	0x08u	/* no trigger yet; set again at the end */
#define     LMTB_ST_BUSY	0x20u	/* recording; not set yet for some blocks after the arm */
#define   LMTB_PE		0x02	/* 2 bytes: blocks before a trigger is accepted, - 1 */
#define   LMTB_MD		0x04
#define   LMTB_MA		0x06
#define   LMTB_IT		0x0c	/* R, 2 bytes: the interpolator, LC584_IT_PS a step */
#define   LMTB_CLR		0x0e
#define   LMTB_PO		0x10	/* 4 bytes: blocks after the trigger, - 2 */
#define   LMTB_RT		0x14	/* R, 4 bytes: trigger time in 16 ns steps */
#define   LMTB_CTS		0x18
#define   LMTB_TSH		0x1a	/* R, 2 and 4 bytes: the block clock's count at the trigger, from LMTB_CTS on (docs/12 §11.25) */
#define   LMTB_TSL		0x1c
#define   LMTB_T1		0x20
#define   LMTB_T2		0x24
#define   LMTB_FD		0x28
#define   LMTB_DV		0x2c
#define   LMTB_T3		0x30	/* MTB411A only */
#define   LMTB_T4		0x34
/*
 * MST429A trigger logic (docs/chips/lc584/mst429.md), byte registers, write only: four units of five registers and
 * four common ones, at the addresses of the boards that are not revision B.
 */
#define LC584_MST		0x23420000u
#define   LMST_UNIT(u)		(0x08u * (u))	/* 0..2 = qualifiers 1..3, 3 = the trigger unit */
#define   LMST_PAT_H		0x00	/* 2 bits an input: 1 = used, 2 = inverted; inputs 7..4 */
#define   LMST_PAT_L		0x01	/* inputs 3..0 = channel 4..1 with four channels */
#define   LMST_LAT		0x02
#define   LMST_TIME		0x03
#define   LMST_COND		0x04
#define   LMST_VALCASC		0x07
#define   LMST_TRIGCASC		0x0f
#define   LMST_SYNC		0x17
#define   LMST_MCLR		0x1f	/* 0xff after a new program */
#define LC584_IIC(b)		(0x23410000u + 0x100u * (unsigned)(b))	/* PCD8584, bus b: 0..3 the ProBus of input b + 1 */
#define LC584_IIC_EEPROM	LC584_IIC(6)	/* the board's 24LC16, devices 0x50..0x57 */
/* bit-serial devices (docs/chips/lc584/strap_status_165.md, hsy425_inputsel.md) */
#define LC584_SER_SDROV		0x34404000u	/* R, 16 bits: overloads in the high byte; the low byte is no status */
#define LC584_SER_HSY		0x34416000u	/* W, 32 bits: HSY switchyard paths */
#define   HSY_4CH		0xedeef5f6u	/* every input to its own ADCs */
#define LC584_SER_INSEL		0x34418000u	/* W, 8 bits: digitizerInSel */
#define   INSEL_4CH		0x66u
/*
 * Front ends, digitizer trims and the calibration source, all write only (docs/chips/lc584/front_end.md,
 * precision_dac.md, ham435_digitizer.md, ad9850.md; BBB 2026-12-13). A digitizer and its trims are numbered as the
 * record channel they fill. Front-end frame k is the BNC of channel k + 1. With HSY_4CH it feeds, with its two DAC
 * outputs, record channel LC584_FE_REC(k); other path words give other records (hsy425_inputsel.md 2.5): lc584_use().
 */
#define LC584_FE_REC(k)		((k) == 1 ? 2 : (k) == 2 ? 1 : (k))
/* digitizer gain and offset trims: eight 10-bit codes, gain then offset of ADC a, d, b, c */
#define LC584_SER_TRAD(ch)	(0x34408000u + 0x1000u * (ch))
#define   DI_TRIM_BITS		80
#define   DI_TRIM_MID		0x200u		/* gain 1 (0.9 at 0x100, 1.1 at 0x300), offset 0 (0.061 counts/step) */
/* digitizer delay trims of two digitizers: sub-address ((ch & 1) * 4 + ADC), value */
#define LC584_SER_DELAY(ch)	(0x34419000u + 0x1000u * ((ch) / 2))
#define   DI_DELAY_NOM		90u		/* 9.3.0's value for no correction */
/* front-end frame: out3..0, ctrl19..0 (the 9614-3's 24 bits) */
#define LC584_SER_TRFE(k)	(0x34410000u + 0x1000u * (k))
#define   LFE_OUT(k)		((k) & 1 ? 0x400000u : 0x100000u)	/* the output HSY_4CH takes from frame k */
#define   LFE_OUTS		0x500000u	/* both of them */
#define   LFE_TRIG		0x200000u	/* out1, the trigger pick-off: lc584_fe_set() adds it to the source */
#define   LFE_GAIN_X2		0x040000u	/* ctrl19:18: x1 = 00, x2 = 01, x5 = 10 */
#define   LFE_GAIN_X5		0x080000u
#define   LFE_BWL_200M		0x010000u	/* ctrl17:16: full = 00 */
#define   LFE_BWL_25M		0x020000u
#define   LFE_ATT50_NONE	0x006000u	/* ctrl14:13 = 11: not in 50 ohm mode */
#define   LFE_ATT50_1		0x004000u	/* 50 ohm: /1 = 10, /10 = 01 */
#define   LFE_ATT50_10		0x002000u
#define   LFE_ATT1M		0x001800u	/* ctrl12:11: /1 = 10, /10 = 11, /100 = 01 */
#define   LFE_ATT1M_1		0x001000u
#define   LFE_ATT1M_10		0x001800u
#define   LFE_ATT1M_100		0x000800u
#define   LFE_DC		0x000400u	/* 0 = AC */
#define   LFE_HZ		0x000200u	/* the 1 Mohm amplifier's path */
#define   LFE_LZ		0x000100u	/* 50 ohm: only with lc584_regs.allow_50ohm, while the overload is watched */
#define   LFE_TRANSIENT		0x000004u	/* set for a moment while the clamp changes */
#define   LFE_CLAMP		0x000002u	/* 1 Mohm amplifier clamped */
/* the bits that move relays; the input is off its place for up to 1 ms then (docs/12 §11.53) */
#define   LFE_RELAYS		(LFE_ATT50_NONE | LFE_ATT1M | LFE_DC | LFE_HZ | LFE_LZ | LFE_CLAMP)
#define   LFE_RELAY_MS		6u
#define   LFE_NORMAL(k)		(LFE_OUT(k) | LFE_ATT50_NONE | LFE_ATT1M_1 | LFE_DC | LFE_HZ)	/* 1 Mohm DC, /1, x1 */
/* the position 9.3.0 calibrates in */
#define   LFE_CAL(k)		(LFE_OUT(k) | LFE_ATT50_NONE | LFE_ATT1M_1 | LFE_DC | LFE_CLAMP)
/*
 * MP7610 precision DACs: address 1..8 in bits 17..14 of a 24-bit frame, 14-bit code below it. A/B serves front-end
 * frames 0 and 1, C/D frames 2 and 3. The offset DAC moves a record by -0.0228 counts a step in the normal position
 * and by +0.0227 in the calibration position (gain 0x1000).
 */
#define LC584_SER_DAC(k)	(0x3441b000u + 0x400u * ((k) / 2))
#define LC584_SER_DAC_E		0x3441b800u
#define   LDAC_GAIN(k)		(1u + 4u * ((k) & 1))
#define   LDAC_OFFSET(k)	(2u + 4u * ((k) & 1))
#define   LDAC_TRIG(k)		(3u + 4u * ((k) & 1))	/* trigger threshold; on DAC E the external input's */
#define   LDAC_VALI(k)		(4u + 4u * ((k) & 1))	/* validate threshold */
#define   LDAC_E_MST(u)		(5u + (u))	/* the delay line of MST429 unit u (LMST_UNIT) */
#define   LDAC_E_CALBNC		1u		/* CAL BNC amplitude: lc584_calbnc() */
#define   LCB_CODE_ZERO		8191.8		/* its 0 V, from the line through 50 mV .. 1 V (docs/12 §11.14) */
#define   LDAC_CODE_MAX		0x3fffu
#define   LDAC_GAIN_NOM		0x1000u		/* 10 div/V nominal */
#define   LDAC_OFFSET_NOM	0x1fffu		/* 0 V nominal */
/*
 * The five trigger comparators HTR420, channels 1..4 and the external input: 80 bits, 16 each, channel 1 first
 * (docs/chips/lc584/htr420_trigger.md). And the TV / external input register, 8 bits.
 */
#define LC584_SER_TRCTL		0x34414000u
#define   LTC_O1ON		0x0100u		/* trigger output */
#define   LTC_O2ON		0x0200u		/* validate output */
#define   LTC_O2NEG		0x0020u
#define   LTC_O1NEG		0x0010u		/* falling edge */
#define LC584_SER_TRTV		0x34415000u
#define   LTV_IDLE		0x80u		/* no TV source: the mains (LINE) on the MST429's TV inputs */
#define   LTV_DIVDIS		0x20u		/* the external input without its divider by 5 */
#define   LTV_T50		0x10u		/* and on 50 ohm; the board opens it itself while SDROV has its overload */
/*
 * AD9850 DDS, the source of the calibration square wave: 125 MHz clock, 32-bit tuning word. It works only with
 * CALOSC_OSC set: it keeps its word for 0.2 s with the bit clear, not for 0.5 s, and takes no word after that. Not
 * programmed after _RESET either. Without a word the calibration signal is only a DC level.
 */
#define LC584_SER_NCO		0x3441bc00u
#define   NCO_CLK_HZ		125000000u
#define   NCO_HZ_MAX		31250000u	/* 9.3.0's own frequency: 4 clock periods */
/*
 * Calibrator latch, a byte in the register window; 0 after _RESET. With CALOSC_OSC the square wave reaches all four
 * channels, in every relay position: AC coupled (0.9 us) on a DC level, so the tops are flat from about 5 MHz.
 */
#define LC584_CALOSC		0x23460000u
#define   CALOSC_POWERSD	0x01u		/* switches the supply off: only lc584_power_off() sets it */
#define   CALOSC_BUZZER		0x04u
#define   CALOSC_OSC		0x10u
#define   CALOSC_BNC(n)		((uint8_t)((n) << 5))	/* CAL BNC: 0 square wave, 1 pulse, 2 trigger out, 3 ground */
#define   CALOSC_BNC_MASK	0xe0u			/* 4 DC level, 5 test trigger, 6 trigger enable (ready) */
/*
 * The CAL BNC as the operator sets it (UTILITIES, CAL BNC Setup; docs/chips/lc584/calosc_beep.md §4.1): the signal
 * selector above, its high level from DAC E output 1 (0 V at code 8191.8, 1.000 V at 0x3fff into 1 Mohm, half of it
 * into 50 ohm) and its repetition from the MTB411's DV register. Pass/Fail has no output of its own here yet: it is
 * the ground of Off.
 */
enum lc584_calbnc_mode {
	LCB_CAL, LCB_OFF, LCB_PASSFAIL, LCB_TRIG_OUT, LCB_TRIG_RDY, LCB_DC, LCB_MODES
};
#define LCB_MV_MIN		50u
#define LCB_MV_MAX		1000u
#define LCB_FREQS		12		/* 500 Hz .. 2 MHz, 1-2-5 */
#define LCB_HZ_DEFAULT		1000u
#define LCB_MV_DEFAULT		1000u
/*
 * Buffer memory (docs/04 §5): 16-bit words, ADC code in the high byte, 4 MB used per channel. PP1 = 1 and PP2 = 1
 * select it (BBB 2026-12-12). Each read returns the word of the previous access (the MTC428's read latch).
 */
#define LC584_BUF(ch)		(0x28000000u + 0x00800000u * (ch))
#define LC584_BUF_WORDS		0x200000u

/* Try both _CCPU levels; a 93xx main board answers the DAC (16-bit) at the right one. */
int m93xx_find_ccpu(struct bus *bus, struct model_info *mi, model_log_fn log, void *arg);

/* 6.7.0 FUN_331c probe sequence plus the 930x status test; needs m93xx_find_ccpu first. */
int m93xx_identify(struct bus *bus, struct model_info *mi, model_log_fn log, void *arg);

/*
 * 6.7.0 FUN_3a584: buffer memory size of one channel in points, stepping 256 halfwords and
 * stopping at the first mismatch or address wrap. Data is on D15..8. Destroys buffer contents.
 */
int m93xx_mem_size(struct bus *bus, int ch, uint32_t max_points, uint32_t *points,
    model_log_fn log, void *arg);

/*
 * 8.2.2 FUN_10035f6c for the 9350/9370/9380 (docs/19 §2.5): the window is the ADC memory behind the MDX416, which
 * stores each 16-byte row one row late, so every test writes 10 words starting 8 words early. ADC-BUF is 0 and
 * the channel's MDX416 byte MDX_SIZING during the test; both are put back (SVCON_NORMAL, 0). Up to max_points
 * (2 M on the 9374L), stepping 256 points. Destroys the memory contents.
 */
int m93xx_mem_size_9370(struct bus *bus, int ch, uint32_t max_points, uint32_t *points,
    model_log_fn log, void *arg);

/*
 * ADC0858 on the main board (probe sense, CALMON, NTC): Auto A/D scan of the 8 inputs, codes 0..255 of VREF.
 * IN0..3 PRG_A..D, IN4 PRG_T, IN5 PRG_P, IN6 CALMON, IN7 NTC 47 k (25 C) over 22 k. 0 or -errno. window: the serial
 * devices' addresses, M93_SER_WINDOW or LC584_SER_WINDOW.
 */
#define M93_SER_WINDOW		0x01400000u
#define LC584_SER_WINDOW	0x34400000u
int m93xx_wdadc_scan(struct bus *bus, uint32_t window, uint8_t val[8]);

/* The same for the PCD8584 whose S0 is at s0, the bus in address bits 8..10 (the LC584's: LC584_IIC_EEPROM) */
int pcd8584_init(struct bus *bus, uint32_t s0);
int pcd8584_read(struct bus *bus, uint32_t s0, uint8_t dev, uint8_t off, uint8_t *buf, unsigned n);
int pcd8584_read_stop(struct bus *bus, uint32_t s0, uint8_t dev, uint8_t off, uint8_t *buf, unsigned n,
    void (*delay_us)(unsigned), uint8_t *step, uint8_t *s1);
/* one byte to a device without registers (PCF8574); -EPERM for an EEPROM's address */
int pcd8584_write(struct bus *bus, uint32_t s0, uint8_t dev, uint8_t v, void (*delay_us)(unsigned));
/* PCD8584: 6.7.0/8.2.2 init (own address 0x55, 8 MHz, 90 kHz SCL); -ENODEV if S0 does not read back */
int m93xx_iic_init(struct bus *bus);

/* Random read: dev (7-bit) word address off, then n bytes, the last one not acknowledged; 0 or -errno */
int m93xx_iic_read(struct bus *bus, int ibus, uint8_t dev, uint8_t off, uint8_t *buf, unsigned n);

/*
 * 9304 front-end and trigger serial registers (docs/18 part 5): 74HC594 chains, 16 bits, MSB first, cleared by
 * _RESET (then every input is disconnected, attenuator in, AC, no 50 ohm).
 */
#define M93_SER_FE(ch)		(0x01410000u + 0x1000u * (ch))	/* devices 4..7, `_TRFE_A.._D` */
#define M93_SER_TRIG		0x01414000u			/* device 8, `_TRFE_T` */
#define M93_SER_TVEXT		0x01415000u			/* device 10, `_TRTV_T` */
#define   FE_50OHM		0x0001u		/* RE50, RL1001: 50 ohm termination */
#define   FE_DC			0x0002u		/* REAC, RL1003: 1 = DC, 0 = AC */
#define   FE_OFS_DIV		0x0004u		/* offset through the /10 divider (2 and 5 mV ranges) */
#define   FE_INVERT		0x0040u		/* _ADINV: the channel's sign is inverted (6.7.0 3c348) */
#define   FE_TRIG1		0x0008u		/* pick-off to trigger comparator 1 (6.7.0 path B) */
#define   FE_TRIG2		0x0010u		/* pick-off to trigger comparator 2 (6.7.0 path A) */
#define   FE_BWL		0x0020u		/* bandwidth limit */
#define   FE_ATT_OUT		0x4000u		/* REDIV10, RL1002: attenuator out (x1) */
#define   FE_INPUT		0x8000u		/* RECAL, RL1000: BNC connected; 0 = amplifier on VCAL */
#define   FE_COUPLING_MASK	0x8003u
#define   TRIG_EXT50		0x0080u		/* TRAC50: external trigger 50 ohm (RL5001) */
/* path A byte (bits 15..8, comparator 2), as 6.7.0 3c7c4 builds it */
#define   TRIG_CAL40		0x80u		/* calibrator tap 1/40; 6.7.0 default on */
#define   TRIG_CHANNEL		0x04u		/* SET_IMTR: a channel source */
#define   TRIG_RISE		0x02u		/* measured: the record ends after a rising edge */
#define   TRIG_FALL		0x01u		/* both = HF coupling */
#define   TVEXT_EDGE		0x00fbu		/* 3cb10: ROM 0xF0070[edge] | 0x10, no EXT relays */
#define M93_THR_A		(M93_DAC + 0x12u)	/* threshold of path A */
#define M93_THR_B		(M93_DAC + 0x10u)
#define   TVEXT_RELAYS		0x7000u		/* TEXT_ON_MTR2, TEXT_ON_MTR1, EXT10 (1 = x1) */

/* 6.7.0 VERT_COUPLING enum and FIXED_VERT_GAIN range index */
enum m93xx_coupling { CPL_DC50 = 0, CPL_GND = 1, CPL_DC1M = 2, CPL_AC1M = 4 };
/* 6.7.0 TRIG_COUPLING enum (strings at 0x0D7290) */
enum m93xx_trig_coupling { TCPL_DC, TCPL_AC, TCPL_LFREJ, TCPL_HFREJ, TCPL_HF };
#define M93_RANGE_MIN		10	/* 2 mV/div */
#define M93_RANGE_MAX		20	/* 5 V/div */

/* Shadows of the 93xx write-only registers (6.7.0 keeps them in RAM) */
struct m93xx_regs {
	uint8_t swreg;
	uint8_t mst[M93_MST412_LEN];
	uint16_t fe[4];		/* devices 4..7 */
	uint16_t trig;		/* device 8 */
	uint16_t tvext;		/* device 10 */
	uint32_t fd;		/* MTB411 fine divider */
	uint16_t thr[2];	/* threshold DACs, paths A and B */
	uint16_t gain[4];	/* gain DACs */
	uint16_t offset[4];	/* offset DACs */
	uint8_t range[4];	/* M93_RANGE_MIN..MAX as last set by m93xx_vert_set(), 0 = unknown */
	uint8_t cpl[4];		/* enum m93xx_coupling, as last set by m93xx_vert_set() */
	uint32_t rec;		/* record points, a multiple of 16 */
	uint16_t fd_clk_ns;	/* MTB411 FD clock period; 0 = 10 ns (9304: 100 MHz) */
	uint16_t trib;		/* 937x _TRIB */
	uint32_t fe24[4];	/* 937x 24-bit front-end words (FE937_*) */
	uint8_t tsrc937;	/* 937x trigger source + 1 (its front end gets ENB), 0 = none */
	uint8_t tcpl937[5];	/* 937x trigger coupling bytes A, B, C, D, EXT (M93_SER_TRIG) */
	uint32_t tribt937;	/* 937x _TRIB_T */
	uint16_t thr937[5];	/* 937x threshold DACs ch1..4, EXT */
	struct m937x_eeprom {	/* m937x_eeprom_load(): the channel blocks of the calibration EEPROM (docs/19 §2.12) */
		float att[3];		/* 1 Mohm /1, /10, /100 ratios */
		float voff_v;		/* VOFF1 high table: volts per offset-DAC code (negative) */
		uint16_t voff_zero;	/* its code for 0 V */
		uint16_t voff3_null;	/* VOFF3 high bias code (+0x20): the code that injects nothing (docs/19 §2.18) */
		bool valid;
	} ee937[4];
	uint8_t vcal_g937[4][M93_RANGE_MAX - M93_RANGE_MIN + 1];	/* 937x G1G0 per range, m937x_vcal_run() */
	bool allow_50ohm;	/* only with the overload watch and its action running */
	struct m93xx_tcal {	/* path A threshold, m93xx_tcal_run(): code = rise|fall + slope * ADC counts */
		float rise;	/* code at 0 counts for a rising edge */
		float fall;	/* for a falling edge (the hysteresis between them) */
		float slope;	/* codes per count: negative (a higher code is a lower level), positive when inverting */
		bool valid;
	} tcal[4][2];		/* [ch][range with FE_INVERT] */
	struct m93xx_tcal tcal937[4][3];	/* 937x threshold lines per channel and G1G0 code, m937x_tcal_run() */
	struct m93xx_vcal {	/* m93xx_vcal_run() */
		uint16_t gain;		/* gain DAC for M93_COUNTS_PER_DIV */
		uint16_t zero;		/* offset DAC for 0 counts at 0 V */
		float per_div;		/* offset DAC codes per division (sign included) */
		bool valid;
	} vcal[4][M93_RANGE_MAX - M93_RANGE_MIN + 1];
};

typedef void (*m93xx_delay_fn)(void *arg, unsigned ms);

/* len bytes of val to an 8-bit port, most significant first, as the 68k does. 0 or -EIO. */
int m93xx_write_be(struct bus *bus, uint32_t addr, uint32_t val, unsigned len);

/*
 * n MTB411 registers from off, with the fixed-time read (M93_MTB_READ_NS): a normal read gives ff on the 9304,
 * because PERSIL acknowledges from _BWT1 before the MTB411's data is out. 0 or -EINVAL.
 */
int m93xx_mtb_read(struct bus *bus, unsigned off, uint8_t *buf, unsigned n);

/*
 * 6.7.0 power-on init up to the front ends (docs/18 parts 1-4, no relays, no arming): identification,
 * buffer sizing, DACs to mid-scale, MST412 defaults, MTB411 idle, _SWREG. Steps go on after a BERR;
 * 0, the identification error, or -EIO if any step failed.
 */
int m93xx_init(struct bus *bus, struct model_info *mi, struct m93xx_regs *regs, model_log_fn log, void *arg);

/* 50 ohm overload watch (6.7.0 LAB_3d53a, every 30 ms) */
struct m93xx_overload {
	uint32_t polls;
	uint32_t hits[5];	/* polls that found ch1..4 / the external trigger overloaded */
	uint8_t latched;	/* bit i: input i overloaded since the last clear (bit 4 = external trigger) */
	uint8_t status;		/* device 11 at the last overload */
};

/*
 * One poll: the 1-bit device 12 and, only when it is set, status device 11. Returns the mask of inputs that are
 * overloaded and were not latched yet (6.7.0 acts once per input: it switches the channel to 1 Mohm and
 * re-applies the front ends; that needs part 5 and is the caller's business).
 */
unsigned m93xx_overload_poll(struct bus *bus, struct m93xx_overload *ov);

/* FE word for a range index (M93_RANGE_MIN..MAX) and coupling (6.7.0 3d380), or -EINVAL. */
int m93xx_fe_word(int range, int coupling);

/*
 * One channel's FE word with 6.7.0's relay sequencing (3b9b6): the input relay and DC never move together, and
 * the settling wait follows the change. Returns 6.7.0's grade (0, 3 = relay, 5 = input/DC relay), -EPERM for
 * 50 ohm when not allowed, -EINVAL. delay may be NULL (no waits).
 */
int m93xx_fe_write(struct bus *bus, struct m93xx_regs *r, int ch, uint16_t word, m93xx_delay_fn delay, void *arg);

/* Trigger (device 8, -EPERM for TRAC50 when 50 ohm is not allowed) and TV/EXT (device 10) words. */
int m93xx_trig_write(struct bus *bus, struct m93xx_regs *r, uint16_t word);
int m93xx_tvext_write(struct bus *bus, struct m93xx_regs *r, uint16_t word, m93xx_delay_fn delay, void *arg);

/*
 * Edge trigger on channel ch through path A (comparator 2), as 6.7.0's apply builds it (3c7c4, 3cb10): the
 * pick-off on ch only (FE bit 4), the path A byte, device 10 for edge mode, and the threshold DAC. level is the
 * DAC code: a higher code is a lower level (about 68 codes per ADC count; m93xx_tcal_code() converts). The
 * slope follows the channel's sign (FE_INVERT), so set the range first. 0 or -errno.
 */
int m93xx_trig_edge(struct bus *bus, struct m93xx_regs *r, int ch, bool falling, int coupling, uint16_t level,
    m93xx_delay_fn delay, void *arg);

/*
 * Path A threshold calibration of channel ch (6.7.0 a8444 with a7222's search), for the normal ranges or (inverting)
 * for those with FE_INVERT, whose comparator sees the signal negated and whose zero differs (BBB 2026-11-16: 8
 * counts at 200 mV/div against the mirrored normal line). The channel goes to ground coupling at M93_TCAL_RANGE
 * (or _INV) through m93xx_vert_set(), so with that range's vertical calibration if there is one, and its offset DAC
 * moves the level around the zero through M93_TCAL_POINTS steps of about 30 ADC counts. At each: the
 * ADC mean of a forced acquisition, then the threshold codes at which a rising and a falling edge trigger fire,
 * each by a binary search. 6.7.0 reads the comparator as serial device 13; on this 9304 that bit stays 0 (BBB
 * 2026-11-16), so the trigger itself is the detector: threshold far on the quiet side, arm, threshold to the code
 * under test, and _ITMB within settle_ms means it crossed (the DACs need about 20 ms; the offset gets the same).
 * A least-squares line with one slope gives r->tcal[ch][inverting]. The FE words, offset, threshold, trigger,
 * TV/EXT, gain and time base are restored. pts (may be NULL) gets the measurements. Takes seconds, so it refuses while
 * any input is at 50 ohm (the caller's overload watch would wait). 0, -EINVAL, -EBUSY (50 ohm), -EIO, -ETIMEDOUT
 * (no ready), -ERANGE (no switch point or an implausible line; the old line stays).
 */
#define M93_TCAL_POINTS		5
#define M93_TCAL_RANGE		18	/* 1 V/div */
#define M93_TCAL_RANGE_INV	16	/* 200 mV/div, FE_INVERT */
struct m93xx_tcal_point {
	uint16_t offset;	/* offset DAC */
	float mean;		/* ADC counts */
	uint16_t rise, fall;	/* threshold codes at which a rising / falling edge trigger fires */
};
int m93xx_tcal_run(struct bus *bus, struct m93xx_regs *r, int ch, bool inverting, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, struct m93xx_tcal_point *pts);
/*
 * Least squares with one slope for both edges over n points; inv = an inverting range (positive slope). Refuses
 * (-ERANGE) a slope outside -140..-30 codes per count, hysteresis (counts) not above hyst_min or above 30, or a
 * point more than 200 codes off the line; *c is then unchanged. A negative hysteresis is noise wider than the
 * comparator's: the edges then fire on the noise peaks (937x at 2 mV/div).
 */
int m93xx_tcal_fit(const struct m93xx_tcal_point *pts, unsigned n, bool inv, double hyst_min, struct m93xx_tcal *c);

/*
 * Threshold code for an edge at a level in ADC counts on channel ch, for its current range (normal or inverting
 * line; the counts are otherwise the same at every range), from r->tcal or the nominal line when that is not
 * valid. Clamped to 0..0xFFFF. m93xx_tcal_counts() is the inverse for the current threshold A and path A slope,
 * with ch the source.
 */
uint16_t m93xx_tcal_code(const struct m93xx_regs *r, int ch, bool falling, double counts);
double m93xx_tcal_counts(const struct m93xx_regs *r, int ch);

/*
 * Vertical calibration of channel ch at one range (6.7.0 a9e54: a7f0a gain curve, a7b5c/a7ff6 offsets), as
 * measured on the 9304 (BBB 2026-11-16, docs/18 part 8). Ground coupling: the amplifier input is VCAL, the CAL DAC
 * (0x0300_0014) through the 1/4 tap, or the 1/40 tap with CAL40 (trigger word bit 15). 6.7.0's default table (ROM
 * 0xFF14C, class 0): 0x7FFF = 0 V, 13.107 codes per mV at the 1/4 tap; 6.7.0 takes the 1/40 tap below 225 mV.
 *   1. gain: VCAL at +-1.5 div (at most +-2.4 V), the gain DAC searched (secant, M93_GAIN_MIN..MAX; 6.7.0's
 *      table at 0xFCF3C spans 0x2198..0xFFDC) for M93_COUNTS_PER_DIV;
 *   2. zero: VCAL 0, the offset DAC searched for an ADC mean of 0, and its codes per division.
 * Each DAC write waits settle_ms. The FE word, trigger word, gain, offset and CAL DACs and the time base are
 * restored. Refuses while any input is at 50 ohm. 0, -EINVAL, -EBUSY, -EIO, -ETIMEDOUT, -ERANGE (target not
 * reached; the old values stay). rep (may be NULL) gets the result.
 */
#define M93_COUNTS_PER_DIV	25.0	/* 6.7.0 ab7cc: 0.04 div per count */
#define M93_GAIN_MIN		0x2000u	/* 6.7.0's table ends at 0x2198; the gain falls evenly to 0x2000 (BBB, 50 mV) */
#define M93_GAIN_MAX		0xffdcu
#define M93_VCAL_ZERO		0x7fffu
#define M93_VCAL_CODES_PER_MV	13.10725	/* (0xE666 - 0x1999) / 4000 mV */
struct m93xx_vcal_report {
	float cpd_mid;		/* counts per division at gain DAC 0x7FFF */
	float cpd;		/* at the gain found */
	float zero_mid;		/* ADC mean at 0 V with the offset DAC at 0x7FFF */
	float zero;		/* at the zero found */
	unsigned steps;		/* gain and offset iterations */
};
int m93xx_vcal_run(struct bus *bus, struct m93xx_regs *r, int ch, int range, unsigned settle_ms, m93xx_delay_fn delay,
    void *arg, struct m93xx_vcal_report *rep);

/*
 * The calibrations (r->tcal, r->vcal) as a file image: "C93\0", version, payload size, the two arrays as in memory
 * (one firmware build to the next, same layout; the version changes with it), then a 32-bit sum of the bytes
 * before it. m93xx_cal_pack() returns the length or -ENOSPC; m93xx_cal_unpack() 0, or -EINVAL for a wrong or
 * damaged image (r untouched).
 */
#define M93_CAL_VERSION		1
#define M93_CAL_IMAGE_MAX	8192
int m93xx_cal_pack(const struct m93xx_regs *r, uint8_t *buf, unsigned len);
int m93xx_cal_unpack(struct m93xx_regs *r, const uint8_t *buf, unsigned len);

/* Volts per division of a range index (M93_RANGE_MIN..MAX), or 0. */
double m93xx_range_vdiv(int range);

/*
 * Channel ch to a range and coupling: the FE word (keeping the trigger pick-offs and the bandwidth limit), then the
 * gain DAC and the offset DAC from r->vcal (offset_div divisions above the calibrated zero), or both at mid-scale
 * when that range is not calibrated. Returns m93xx_fe_write()'s grade or -errno.
 */
int m93xx_vert_set(struct bus *bus, struct m93xx_regs *r, int ch, int range, int coupling, double offset_div,
    m93xx_delay_fn delay, void *arg);

/* Shadows after _RESET: all zero. */
void m93xx_fe_reset(struct m93xx_regs *r);

/*
 * 6.7.0 3d3a8's action for the inputs in mask (as from m93xx_overload_poll): channels go to DC 1 Mohm, the
 * external trigger loses TRAC50. Returns the inputs changed.
 */
unsigned m93xx_overload_action(struct bus *bus, struct m93xx_regs *r, unsigned mask, m93xx_delay_fn delay,
    void *arg);

/* Record of points (16..M93X_REC_MAX(r), a multiple of 16): MTB +0x04. 0, -EINVAL or -EIO. */
/*
 * 9350/9370/9380 (classes 8..10, docs/19). Front end: 24 bits per channel at M93_SER_FE(ch) (HFE419 byte, relay
 * byte, VOFF byte; manual 4-9 and 8.2.2 FUN_1001fb38).
 */
#define FE937_ENC		0x400000u	/* HFE419 output C, S/H 2 */
#define FE937_ENB		0x200000u	/* output B, trigger comparator */
#define FE937_ENA		0x100000u	/* output A, S/H 1 */
#define FE937_G1		0x080000u	/* G1G0: 00 gain 2.5, 01 5, 1x 12.5 */
#define FE937_G0		0x040000u
#define FE937_BWL25		0x020000u	/* BWL1BWL0: 00 full, 01 200 MHz, 1x 25 MHz */
#define FE937_BWL200		0x010000u
#define FE937_RSH		0x008000u	/* one channel on two ADCs */
#define FE937_1LZ		0x004000u	/* :1LZ and :10LZ both set: 1 Mohm */
#define FE937_10LZ		0x002000u
#define FE937_100HZ		0x001000u	/* (:100HZ, :10HZ): 10 = /1, 11 = /10, 01 = /100 */
#define FE937_10HZ		0x000800u
#define FE937_DC		0x000400u
#define FE937_HZ		0x000200u
#define FE937_LZ		0x000100u	/* 50 ohm: never set without the overload watch */
#define FE937_VOFF3		0x000002u	/* input coupling (0: DC calibration, BNC open) */
#define FE937_1VOFF		0x000001u	/* offset attenuation off */
/*
 * _TRIB (docs/09 §3.5, docs/19 §2.24): bit 7 DISFD, bits 6..4 _SF200 SF500 SF400, 3..0 DIV; n = 16 - DIV. With
 * the MTB411 fine divider: FD clock = 4n / f_PLL, sample = FD clock x (FD + 1). With DISFD (or n = 1): sample =
 * 2n / f_PLL, the MTB411 FD ignored [measured]
 */
/* _TRCAL (8 bits, docs/19 §2.13): bit 0 = 0 (reset) injects the calibration square (63 us) into ch2/ch3 */
#define M93_SER_TRCAL		0x01416000u
#define TRCAL_NORMAL		0x01u		/* 8.2.2 FUN_100125xx sets bits 0..1, bit 1 per mode */
#define M93_SER_TRIB		0x01418000u
#define TRIB_PLL500		0x0060u		/* SF500 | _SF200 */
#define TRIB_PLL400		0x0050u		/* SF400 | _SF200 */
#define TRIB_PLL200		0x0010u		/* SF400: 400 / 2 */
#define TRIB_PLL_MASK		0x0070u
#define TRIB_DISFD		0x0080u
#define TRIB_DIV(n)		((16u - (n)) & 15u)

/* ADC trims: _TRAD frames [DAC8800 address][value][pair byte] (docs/19 §2.8) */
#define M93_SER_TRAD_AB		0x01419000u
#define M93_SER_TRAD_CD		0x0141a000u
#define TRAD_PAIR_INIT		0x51u	/* the third byte of every _TRAD frame (8.2.2 FUN_10010740 for A/B) */
/* calibration EEPROM image (8.2.2 CL_PROM): per-channel blocks, each ending with the 3 clock-rate trim entries */
#define CAL937_RATES		0x034u
#define CAL937_CH_STRIDE	0x120u
#define CAL937_ATT		0x014u		/* within a channel block: 3 floats, 1 Mohm /1, /10, /100 */
#define CAL937_VOFF1_HIGH	0x0d0u		/* 5 x (u32 offset-DAC code, float volts), direct 1 Mohm high */
#define CAL937_VOFF3_BIAS	0x020u		/* (u32 code, float volts): direct 50 ohm high bias, the VOFF3 null */
/* type 0/1 trims of every channel from the EEPROM entry for rate_ps (2000/2500/5000) */
int m937x_trims_load(struct bus *bus, unsigned rate_ps, model_log_fn log, void *arg);

/*
 * Word for 1 Mohm, att 1/10/100, gain code g (G1G0: 0 x2.5, 1 x5, 2 x12.5), DC or AC; nch = channels fitted.
 * VOFF3 off and :1VOFF on: the offset DAC on the VOFF1 high table (docs/19 §2.15).
 */
uint32_t m937x_fe_word(int ch, int nch, int att, int g, bool dc);
/*
 * relay byte for 1 Mohm with the BNC cut off ("HiZ, cal 50 ohm", manual 4-9): the zero reference. The offset DAC
 * reaches the amplifier there only with VOFF3 (measured)
 */
#define FE937_RELAY_MASK	0x00ff00u
#define FE937_RELAY_CUT		0x000a00u
/* attenuator ratios and the VOFF1 high table of every channel into r->ee937 */
int m937x_eeprom_load(struct bus *bus, struct m93xx_regs *r, model_log_fn log, void *arg);
/*
 * Vertical calibration of one range at 1 Mohm DC (docs/19 §2.15): attenuator from the range, the smallest G whose
 * gain-DAC setting falls inside the ROM curve, then the gain DAC for M93_COUNTS_PER_DIV measured with offset-DAC
 * steps converted to volts by the EEPROM's VOFF1 table, and the zero with the BNC cut off. Fills r->vcal[ch][range]
 * and r->vcal_g937. 0 or -errno; the front end is left on the range.
 */
int m937x_vcal_run(struct bus *bus, struct m93xx_regs *r, int ch, int range, m93xx_delay_fn delay, void *arg,
    model_log_fn log, void *larg);
/*
 * A calibrated range at 1 Mohm (dc or ac): the range's attenuator and G code, its gain DAC, and the offset DAC at
 * zero + offset_div x per_div (offset in divisions, + moves the trace up), then a settle wait (longer after a relay
 * change). -ENODATA if the range is not calibrated.
 */
int m937x_vert_set(struct bus *bus, struct m93xx_regs *r, int ch, int range, bool dc, double offset_div,
    m93xx_delay_fn delay, void *arg);
/*
 * The 937x calibration (vcal, the G codes, and from version 2 the threshold lines) as a file image, "C937" +
 * version, with a byte sum; unpack also takes version 1 (the lines are then left as they are)
 */
#define M937X_CAL_VERSION	2
int m937x_cal_pack(const struct m93xx_regs *r, uint8_t *buf, unsigned len);
int m937x_cal_unpack(struct m93xx_regs *r, const uint8_t *buf, unsigned len);
/* ENB is set on the trigger source (r->tsrc937) and cleared on the others, whatever word says */
int m937x_fe_write(struct bus *bus, struct m93xx_regs *r, int ch, uint32_t word);

/*
 * 937x edge trigger (docs/19 §2.22, 8.2.2 FUN_100123ac / FUN_100128ee / FUN_10012d9a). Coupling register
 * M93_SER_TRIG, 40 bits, a byte per source A, B, C, D, EXT: coupling code << 3 (TBWL row with the channel's
 * bandwidth limit) | slope (TRIG937_RISE / FALL, both = HF). _TRIB_T (32 bits) selects the source.
 */
#define TRIG937_RISE		0x01u	/* SPOS (measured: fires on the CAL square's rising edge) */
#define TRIG937_FALL		0x02u	/* SNEG */
#define TRIG937_TVOFF		0x00f0u	/* _TRTV_T: _STI _STW _SVS _STS high, TV and MST412 off */
#define M937_THR(src)		(M93_DAC + 0x18u + 2u * (src))	/* ch1..4 threshold DACs */
#define M937_THR_EXT		(M93_DAC + 0x10u)
#define M93_SER_TRIBT		0x0141b000u
#define TRIBT937_CH(src)	((uint32_t)((src) & 7) << 11 | 0x60u)	/* single source, 4 channels */
/* the coupling bytes and _TRIB_T for channel src (0..3) into r (no bus access); 0 or -EINVAL */
int m937x_trig_words(struct m93xx_regs *r, int src, bool falling, int coupling);
/*
 * Edge trigger on channel src: ENB moved to src, the coupling bytes, TV/MST412 off, _TRIB_T, and the threshold DAC
 * level (a higher code is a lower level; about 110 codes per ADC count at 200 mV/div). 0 or -errno.
 */
int m937x_trig_edge(struct bus *bus, struct m93xx_regs *r, int src, bool falling, int coupling, uint16_t level);
/* writes the trigger state in r (ENB on r->tsrc937, coupling bytes, TV off, _TRIB_T, the source's threshold) */
int m937x_trig_apply(struct bus *bus, struct m93xx_regs *r);
/*
 * The HFE419 bandwidth limit of a channel (0, FE937_BWL200 or FE937_BWL25); on the trigger source also the
 * coupling code's row (TBWL) and m937x_trig_apply(), as m937x_trig_words() would set it.
 */
int m937x_bwl_set(struct bus *bus, struct m93xx_regs *r, int ch, uint32_t bwl);
/*
 * Threshold calibration of channel ch at a calibrated range (docs/19 §2.23), as m93xx_tcal_run() for the 9304: the
 * BNC cut off with VOFF3, so the offset DAC sets the level whatever is on the input; M93_TCAL_POINTS levels about
 * 30 ADC counts apart around 0; at each the ADC mean, then the threshold codes at which a rising and a falling edge
 * trigger fire (binary searches, the trigger as the detector). The line (code = rise|fall + slope x counts) goes to
 * r->tcal937[ch][G1G0 of the range]: it is the same at every range of one G code (measured, ch2), but its zero
 * moves with G (2.3 counts at x5, 5.6 at x12.5). Front ends, offset, gain, time base and trigger are restored. pts (may be NULL) gets the points.
 * 0, -EINVAL, -ENODATA (range not calibrated or no EEPROM tables), -EIO, -ETIMEDOUT, -ERANGE (no switch point or an
 * implausible line; the old line stays).
 */
int m937x_tcal_run(struct bus *bus, struct m93xx_regs *r, int ch, int range, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, struct m93xx_tcal_point *pts);
/*
 * threshold code for a level in ADC counts on channel ch at its current range (r->range, the line of its G code);
 * -ENODATA without a calibration
 */
int m937x_tcal_code(const struct m93xx_regs *r, int ch, bool falling, double counts, uint16_t *code);
/* also sets r->fd_clk_ns (the sample period itself with DISFD) */
int m937x_trib_write(struct bus *bus, struct m93xx_regs *r, uint16_t trib);
/*
 * _TRIB and MTB411 FD for a sample period in ns (docs/19 §2.24), on the 500 or 400 MHz PLL (not 200: no
 * acquisition with its trims): DISFD when 2n / f_PLL is the period (4 .. 80 ns), else the fine divider on the largest FD clock 4n / f_PLL (n >= 2, not 500 MHz n = 3) that divides it,
 * 500 MHz first. A PLL change reloads the ADC trims for that clock from the EEPROM; the vertical calibration is
 * for 500 MHz. Waits TRIB_SETTLE_MS after a _TRIB change (the PLL). Sets *trib_out / *fd_out when not NULL. 0, -EINVAL (no
 * setting gives the period), -EIO.
 */
int m937x_timebase(struct bus *bus, struct m93xx_regs *r, uint32_t ns, m93xx_delay_fn delay, void *arg);
/* the setting m937x_timebase() would use, without bus access; 0 or -EINVAL */
int m937x_timebase_pick(uint32_t ns, uint16_t *trib, uint32_t *fd);
/* stop, _SWREG, MDX416 bytes, _TRIB (25 MHz FD clock), offsets mid-scale, front ends 1 Mohm DC /100 */
int m937x_init(struct bus *bus, struct model_info *mi, struct m93xx_regs *regs, m93xx_delay_fn delay, void *darg,
    model_log_fn log, void *arg);

int m93xx_record(struct bus *bus, struct m93xx_regs *r, uint32_t points);
static inline uint32_t m93xx_ring_words(const struct m93xx_regs *r) { return r->rec + 32; }

/* Sample period 10 ns x (fd + 1): MTB411 fine divider. 0 or -EIO. */
int m93xx_timebase(struct bus *bus, struct m93xx_regs *r, uint32_t fd);
uint64_t m93xx_sample_ns(const struct m93xx_regs *r);

/*
 * One acquisition (docs/18 part 7):
 *   m93xx_acq_arm(post): MMC mode, MTB cleared, PE = the whole ring, PO = post blocks after the trigger, armed;
 *     RMIE off, so _ITMB is the MTB411's own end-of-acquisition (with RMIE on, the roll-mode flip-flop A431
 *     pulls it low as soon as the MTB is armed);
 *   m93xx_acq_ready(): pre-trigger full (ST bit 4), at most m93xx_acq_fill_ns() after the arm;
 *   then either a trigger ends it by itself (m93xx_acq_done(), _ITMB low), or m93xx_acq_force(), which does not
 *     end it: the ring is written until the stop;
 *   m93xx_acq_stop(), then wait m93xx_acq_settle_ns() before reading the buffer (right after the stop it reads
 *     in 4-word repeats for about 4 sample periods, BBB 2026-11-15).
 * 0 or -EIO.
 */
int m93xx_acq_arm(struct bus *bus, struct m93xx_regs *r, uint32_t post);
bool m93xx_acq_ready(struct bus *bus);
int m93xx_acq_force(struct bus *bus);
bool m93xx_acq_done(struct bus *bus);
int m93xx_acq_stop(struct bus *bus, struct m93xx_regs *r);
uint64_t m93xx_acq_fill_ns(const struct m93xx_regs *r);
uint64_t m93xx_acq_settle_ns(const struct m93xx_regs *r);

/* The MTB411 after an acquisition (6.7.0 TBData, 2b028) */
struct m93xx_acq_info {
	uint8_t st;
	unsigned ea;		/* MTB_EA */
	uint16_t it;		/* MTB_IT */
	uint32_t rt;		/* MTB_RT */
	uint8_t drt;		/* 937x: TDC fine count DRT0..3 (0x0320_0006 & 0x0f), read before the stop; 0 on the 9304 */
};
int m93xx_acq_info(struct bus *bus, struct m93xx_acq_info *ai);
/* 937x: m93xx_acq_info() and DRT, as 8.2.2 FUN_1000c7fc */
int m937x_acq_info(struct bus *bus, struct m93xx_acq_info *ai);

/*
 * Trigger position in samples from the start of the n words m93xx_acq_read() returns, after a triggered
 * acquisition armed with post: n - 5.25 - 16 * post - RT / (FD + 1) (BBB 2026-11-15: within half a sample at
 * 10-100 us/sample, PO 0-6). May be negative (before the record).
 */
double m93xx_acq_trig_pos(const struct m93xx_regs *r, const struct m93xx_acq_info *ai, unsigned n, uint32_t post);
/*
 * 937x (docs/19 §2.26): the MTB411 time-to-digital converter. From the trigger to the end of its 16-sample block
 * are 16 x RT + DRT - 1 base periods (2 ns at 500 MHz, 2.5 at 400) plus (IT - 300) / 200 of one, as 8.2.2 reads
 * them; the record adds 8.97 samples and a delay per bandwidth limit (19.5 ns full). Within 0.1 samples at
 * 4 ns per sample. m937x_trig_window() is the half-width in samples to look for the level crossing as a check.
 */
double m937x_acq_trig_pos(const struct m93xx_regs *r, const struct m93xx_acq_info *ai, unsigned n, uint32_t post);
double m937x_trig_window(const struct m93xx_regs *r);
/* the trigger level in ADC counts and slope from the threshold line of the source's range; -ENODATA without one */
int m937x_trig_level(const struct m93xx_regs *r, double *counts, bool *falling);
/*
 * The level crossing (linear between samples, the high byte of buf signed) with the slope nearest pos within
 * window samples: the trigger time to a fraction of a sample. 0, or -ENOENT (no crossing there).
 */
int m937x_trig_refine(const uint16_t *buf, unsigned n, double pos, double level, bool falling, double window,
    double *out);

/*
 * After the stop: EA, the block where writing ended. The newest sample is at word EA * 16 + 0, 8 or 16 (8-word
 * steps; a forced trigger gives no finer position), and at slow rates up to about 8 words more. So the
 * n <= r->rec words (the ring less 6.7.0's two spare blocks) ending at EA * 16 never cross the seam (BBB
 * 2026-11-15: ring 160, 128 and 136 always clean at 20, 50 and 100 us/sample, 144 not). 0, -EIO, or -ERANGE
 * for an EA outside the ring.
 */
int m93xx_acq_end_block(struct bus *bus, const struct m93xx_regs *r, unsigned *ea);

/* Channel ch's newest n words before EA * 16, oldest first (two block reads across the wrap). 0, -EIO, -EINVAL. */
int m93xx_acq_read(struct bus *bus, const struct m93xx_regs *r, int ch, unsigned ea, uint16_t *buf, unsigned n);
/*
 * Channel ch's last n x decim words before EA * 16, every decim-th from the oldest: n int8 samples (the high
 * bytes), for a display frame (docs/20). 0, -EIO, -EINVAL.
 */
int m93xx_acq_read_decim(struct bus *bus, const struct m93xx_regs *r, int ch, unsigned ea, int8_t *out, unsigned n,
    unsigned decim);

/* poll ok() up to ms milliseconds (at least once) */
bool m93xx_poll_ms(bool (*ok)(struct bus *), struct bus *bus, unsigned ms, m93xx_delay_fn delay, void *arg);

/* ADC mean of ch over the newest M93_MEAN_N samples of a forced acquisition, in counts. 0 or -errno. */
#define M93_MEAN_N		128
#define M93_READY_MS		100	/* arm to ready, at most, beyond twice the ring fill */
int m93xx_acq_mean(struct bus *bus, struct m93xx_regs *r, int ch, m93xx_delay_fn delay, void *arg, float *mean);

/*
 * LC584: the firmware's board detect (0x8b198, docs/02) on the MTC428, with PP1 = 1, PP2 = 0 left set when it
 * answers. Writes 0x0A to +8 (and restores it) only if PP1 gates the answer and +6 reads a later revision.
 */
bool lc584_present(struct bus *bus, model_log_fn log, void *arg);

/* LC584 window selects (CTRL PP1/PP2, docs/12 §11.2): registers 0x23xx, buffer memory 0x28xx, or neither */
enum lc584_window { LC584_WIN_NONE, LC584_WIN_REGS, LC584_WIN_BUF };
void lc584_window(struct bus *bus, enum lc584_window w);

/*
 * n words of channel ch's buffer from word index first, in order: one extra read first for the read latch.
 * Leaves the register window selected. 0, -EINVAL or -EIO.
 */
int lc584_buf_read(struct bus *bus, int ch, uint32_t first, uint16_t *buf, size_t n);

/*
 * The registers and the buffer memory written and read back, to see whether the bus works at a clock (docs/12 §11.38):
 * Format of the MNX427s, the MTC428's test register, the block registers of the MAMs that answer, and LC584_BT_BLOCKS
 * blocks of LC584_BT_WORDS words all over each channel, all written before the first one is read. seed makes the next run
 * write something else. Adds to *t. Not while an acquisition or a transfer runs; the buffers' contents are lost.
 */
#define LC584_BT_BLOCKS		16u
#define LC584_BT_WORDS		256u
struct lc584_bustest {
	uint32_t regs, words;		/* compared */
	uint32_t regs_bad, words_bad;
	uint32_t berr;			/* accesses, or blocks, that ended with BERR */
	uint32_t bad_at;		/* the address of the first wrong one, 0 = none */
	uint16_t bad_want, bad_got;
	uint64_t read_ns;		/* all the words' reads took */
};
void lc584_bus_test(struct bus *bus, uint32_t seed, struct lc584_bustest *t);

/*
 * LC584 acquisition (docs/04 §6): the 9.3.0 sequence for 4 channels with a forced stop, as first run on the
 * instrument on 2026-12-13. There is no hardware trigger yet; lc584_edge() finds one in the record.
 */
#define LC584_SAMPLE_PS		10000u		/* the sample period after lc584_init: 100 MS/s */
#define LC584_ACQ_MIN		64u
#define LC584_MAM_CHIP		0x4000u		/* blocks of 64 samples of a channel on one chip letter, 256K parts */
#define LC584_ACQ_MAX		2096832u	/* chips a and b, less the ring's margin of 5 blocks; the buffer has 2 M words */
#define LC584_ACQ_MAX_32K	130752u		/* 32K parts, or the type not known: chip a alone (lc584_acq_max()) */
#define LC584_POST_MAX		9000000000ll	/* samples from the trigger to the record: 10000 div of a full record */
#define LC584_ACQ_WAIT_MS	30u		/* arm to forced stop, as 9.3.0's AUTO time-out; + the record time */
#define LC584_COUNTS_PER_DIV	32		/* the gain calibration's scale: 8 divisions, 256 codes */
#define LC584_RANGES		(M93_RANGE_MAX - M93_RANGE_MIN + 1)

/* one V/div setting of a front end, from the CAL-signal calibration (docs/12 §11.14, tools/lc584_proto/gaincal) */
struct lc584_vcal {
	uint16_t gain;		/* gain DAC for LC584_COUNTS_PER_DIV */
	uint16_t zero;		/* offset DAC for 0 counts at 0 V */
	float per_div;		/* offset DAC codes per division (sign included) */
	bool valid;
};

/*
 * VAR, any V/div from LC584_VDIV_MIN to LC584_VDIV_MAX (docs/12 §11.20): for each front end and gain step (x1, x2,
 * x5) the hybrid's sensitivity against the gain code, as knots in rising code and sensitivity: the tuned codes of
 * the V/div table and the calibration's sweeps between them (tools/lc584_proto/gaincal/vcal584.py, vvar584).
 */
#define LC584_VDIV_MIN		0.002
#define LC584_VDIV_MAX		10.0
#define LC584_VAR_KNOTS		24
struct lc584_var {
	float att[2];		/* the /10 and /100 factors: hybrid input volts per BNC volt, inverted */
	uint8_t n[3];		/* knots of the x1, x2, x5 steps */
	struct lc584_var_knot {
		uint16_t code;
		float ln_s;	/* ln of the sensitivity, counts per volt at the hybrid's input */
		float zero;	/* offset DAC for 0 counts at 0 V */
		float kappa;	/* counts per offset DAC step, over the sensitivity (negative) */
	} k[3][LC584_VAR_KNOTS];
};

/*
 * The 50 ohm path, by front end: what differs from the 1 Mohm path at /1, on which the knots of VAR were measured. It goes
 * round the 1 Mohm amplifier, so the offset DAC acts the other way round there (docs/12 §11.41). att[0] = 0: not measured.
 */
#define LC584_VDIV_MAX_50	1.0
struct lc584_lz {
	float att[2];		/* the factors of /1 (near 1) and /10 */
	float kappa;		/* the effect of an offset DAC step, over the 1 Mohm path's; negative */
	float zero[3], slope[3];	/* the offset DAC for 0 V at /1, by gain step: zero + slope x the 1 Mohm path's at that gain code */
	float shift[2];		/* codes to add to it at /10, and when grounded */
};

/* couplings of a trigger comparator, as its control word takes them: bits 3..0, and for 9.3.0's HF, which is AC, the mode in
 * bits 7..6 as well */
enum lc584_tcpl { LTC_LFREJ = 0, LTC_AC = 1, LTC_DC = 2, LTC_HFREJ = 8, LTC_HF = 0x41 };
/* with one of the first four: the comparator's window mode, a trigger when the signal leaves the range between two levels */
#define LTC_WINDOW	0x80

/* interleave sets: digitizers at up to 1 GS/s with one input each have the trims alone */
enum lc584_ilv_set {
	LC584_ILV_4F,		/* four inputs, 2 GS/s */
	LC584_ILV_2,		/* two inputs, up to 2 GS/s */
	LC584_ILV_2F,		/* two inputs, 4 GS/s */
	LC584_ILV_1,		/* one input, up to 2 GS/s */
	LC584_ILV_1F,		/* one input, 4 GS/s */
	LC584_ILV_1FF,		/* one input, 8 GS/s */
	LC584_ILVS
};
extern const char *const lc584_ilv_names[LC584_ILVS + 1];	/* "4f", "2", "2f", "1", "1f", "1ff", "4" (none) */

struct lc584_regs {
	bool mtb_a;		/* MTB411A */
	bool s2edge;		/* MCG426 base period 250 ps */
	uint16_t sdrov;		/* as read by lc584_init, before the input select is written */
	uint8_t mam_st;		/* MAM D/d chip a +8 as found (bit 3: 256K part) */
	uint32_t fe[4];		/* front-end frames as written */
	uint8_t calosc;		/* calibrator latch as written */
	struct lc584_calbnc {	/* the CAL BNC as lc584_calbnc() set it */
		uint8_t mode;	/* enum lc584_calbnc_mode */
		bool pulse;	/* LCB_CAL: the 25 ns pulse, else the square wave */
		uint32_t hz;
		uint16_t mv;
	} calbnc;
	/*
	 * Channel use (lc584_use): the inputs acquired, bit 0 = BNC 1; all four, two, or one. comb = 1, 2 or 4 digitizers
	 * an input, which take its samples in turn.
	 */
	uint8_t inputs, comb;
	bool over8;		/* 8 GS/s: divider 1 with ENPP 1, digitizers 3 and 4 half a clock late */
	bool trims_known;	/* the digitizers have the trims of trims_set and trims_ref */
	uint8_t trims_set, trims_in;
	/* the armed acquisition, in MAM blocks except n and delay: those in samples of a digitizer */
	unsigned gen;		/* counts what makes a waiting acquisition useless: arms, rate, front end, trigger */
	uint32_t n;		/* samples per channel */
	int64_t delay;		/* samples from the start of the record to the trigger point; < 0: it comes before */
	uint16_t seglen;	/* ring the MAMs record into, */
	uint16_t base;		/* its first block: 0, or the sequence's segment (lc584_seq_select) */
	uint16_t pre;
	uint32_t post;
	/* time base: the divider n of the sample period T0 x n (lc584_rate_set); 0 = LC584_SAMPLE_PS */
	uint32_t div_n;
	/* by front-end frame (= BNC - 1), as lc584_vert_set() left them; range 0 = not set */
	uint8_t range[4];
	uint8_t cpl[4];		/* enum m93xx_coupling */
	float offset_div[4];
	uint16_t gain[4], offset[4];
	struct lc584_vcal vcal[4][LC584_RANGES];
	/* the trims of each digitizer's four ADCs that the calibration was made with, by record (lc584_trims_apply) */
	struct lc584_trim {
		uint16_t gain[4], offset[4];	/* ADC a..d */
		bool valid;
	} trim[4];
	struct lc584_var var[4];
	/*
	 * What the trims need besides in each interleave set (lc584_trims_apply), by digitizer and ADC a..d: gain and
	 * offset steps to add, which bring every ADC to digitizer 1's level, and the delay codes. ref_*: the level of a
	 * digitizer with its own trims against digitizer 1's, in steps: an input that is on several digitizers keeps the
	 * level of the one its V/div table was made with.
	 */
	struct lc584_ilv {
		int16_t gain[4][4], offset[4][4];
		uint8_t delay[4][4];
	} ilv[LC584_ILVS];
	int16_t ref_gain[4], ref_offset[4];
	/*
	 * by front end: the trigger level that acts is scale x the level set + centre, divisions, and hyst more on a rising
	 * edge, hyst less on a falling one (half the comparator's hysteresis); scale 0 = not measured
	 */
	struct lc584_level { float scale, centre, hyst; } level[4];
	/* the external trigger input; what it holds in volts is behind the divider */
	struct lc584_ext {
		bool div5, ohm50;		/* lc584_ext_set() */
		bool valid;			/* lc584_std_parse() found its factory record: */
		struct lc584_level th[2];	/* trigger and validate comparator, as level[] but in volts: scale x 1000 codes */
		float atten;			/* the divider */
		int32_t path_ps;		/* its path, as 9.3.0 has LC584_PATH_PS for the four inputs */
	} ext;
	uint8_t trtv;			/* what the serial frame of the external input last had, */
	bool ext_moved;			/* and that a relay moved since lc584_trig_set() last waited for it */
	struct lc584_lz lz[4];
	/*
	 * by the trigger's front end and the interleave set in use, the last one without a set (four inputs below 2 GS/s): ps
	 * from the place trig_skew_ps gives the trigger to where the record crosses its level (lc584_late_set)
	 */
	int16_t late[4][LC584_ILVS + 1];
	/*
	 * by front end, on the 1 Mohm path and on the other: codes of the offset DAC from the 0 V of the tables above to the one
	 * lc584_zero_run() found; not kept in the calibration file
	 */
	float zshift[4][2];
	bool zset[4][2];
	bool allow_50ohm;		/* somebody calls lc584_overload_poll() */
	/* the inputs lc584_overload_ground() grounded, until their next lc584_vert_var(); LC584_OVL_EXT until lc584_ext_set() */
	uint8_t overload;
	/* by front-end frame: the V/div set (lc584_vert_set, lc584_vert_var), 0 = not set */
	float vdiv[4];
	struct lc584_trig {		/* the hardware trigger as lc584_trig_set() left it */
		bool on;
		uint8_t src;		/* front end 0..3 (BNC - 1), LC584_SRC_EXT, LC584_SRC_LINE */
		bool falling;
		uint8_t cpl;		/* enum lc584_tcpl, LTC_WINDOW */
		uint16_t code;		/* threshold DAC */
	} trig;
	struct lc584_smart {		/* lc584_smart_set(): what the MST429 asks of the pulse or period */
		uint8_t type;		/* LSM_* */
		uint8_t test;		/* enum lc584_limit */
		uint64_t ps[2];		/* the limit, or the lower and the upper one */
	} smart;
	struct lc584_hold {		/* lc584_hold_set(): the edge trigger's hold-off, one of the two or none */
		uint64_t ps;
		uint32_t events;
	} hold;
	uint16_t second;		/* LSM_RUNT, LSM_SLEW, LTC_WINDOW: the validate threshold's DAC code */
	bool std_valid;
	/* lc584_std_parse(): the delay lines of units trig, qual3; for widths, intervals; up to 10, 100 ns: code and s */
	struct { uint16_t code; float s; } std[2][2][2][6];
	int32_t trig_skew_ps;		/* sample path less a channel's comparator path: added to the trigger position */
};

struct lc584_acq_info {
	uint8_t mtb_st;		/* MTB411 status just before the stop; 0 from lc584_seq_next(), which does not read it */
	uint16_t stop;		/* block the MAMs stopped in */
	uint16_t rs;		/* block the readout starts in */
	uint16_t skip;		/* samples dropped in front of the record */
	int8_t min[4], max[4];	/* MNX427 results over the record */
	/* lc584_acq_take() only */
	bool trig;		/* stopped by the hardware trigger */
	uint16_t it;		/* LMTB_IT */
	uint32_t rt;		/* LMTB_RT */
	uint8_t mrt;		/* MCG_RT */
	uint64_t ts;		/* LMTB_TSH, LMTB_TSL */
	double pos;		/* lc584_acq_transfer(): the trigger, in samples from the start of the record */
};

/*
 * Power-on set-up: MTC428, buffer-memory test, MNX427, MAM424 presence and the write-all address, MCG426, MTB411,
 * HSY and digitizerInSel for 4 channels, then the digitizer trims at mid-scale, the front-end DACs at their nominal
 * codes, the calibrator off, the CAL BNC at its default (a 1 kHz square wave of 1 V), every front end at
 * LFE_NORMAL and the time base at LC584_SAMPLE_PS. Nothing is
 * armed. The front-end frames are written as after _RESET, without the clamp sequence: a front end left in the
 * calibration position goes back with lc584_fe_set() first. delay is used for the MNX427 reset. 0, -ENODEV (no
 * LC584 board) or -EIO (a step failed; the log says which).
 */
int lc584_init(struct bus *bus, struct model_info *mi, struct lc584_regs *r, m93xx_delay_fn delay, void *darg,
    model_log_fn log, void *arg);

/*
 * Front-end frame k. A change of LFE_CLAMP goes in three frames with waits between them, as 9.3.0 does it; so the
 * way to the calibration position and back is lc584_fe_set(LFE_CAL(k)) and lc584_fe_set(LFE_NORMAL(k)).
 * -EINVAL for a frame number out of range, or a word with LFE_LZ that leaves the 1 Mohm amplifier on; -EPERM for
 * LFE_LZ without r->allow_50ohm.
 */
int lc584_fe_set(struct bus *bus, struct lc584_regs *r, int k, uint32_t word, m93xx_delay_fn delay, void *darg);
/* one output of a precision DAC: dev = LC584_SER_DAC(k) or LC584_SER_DAC_E, addr 1..8. -EINVAL out of range. */
int lc584_dac(struct bus *bus, uint32_t dev, unsigned addr, uint16_t code);
/* gain and offset trims of digitizer ch, ADC a..d; 10-bit codes */
int lc584_di_trim(struct bus *bus, int ch, const uint16_t gain[4], const uint16_t offset[4]);
/* delay trim of ADC adc (0..3 = a..d) of digitizer ch */
int lc584_di_delay(struct bus *bus, int ch, int adc, uint8_t val);
/* the calibrator latch. -EINVAL with CALOSC_POWERSD, -EIO. */
int lc584_calosc(struct bus *bus, struct lc584_regs *r, uint8_t val);
/*
 * Switches the instrument's supply off (PS9611, "shut down permanent"): every rail goes, the adapter's +5 V too, some
 * 15 to 40 ms after the write, and stays off until the mains switch is turned off and on. 0 or -EIO.
 */
int lc584_power_off(struct bus *bus, const struct lc584_regs *r);
/*
 * The CAL BNC: mode (enum lc584_calbnc_mode), the pulse or the square wave for LCB_CAL, hz one of
 * lc584_calbnc_hz[] and mv LCB_MV_MIN..LCB_MV_MAX (the high level in every mode, the level of LCB_DC). The other
 * latch bits stay. 0, -EINVAL or -EIO.
 */
int lc584_calbnc(struct bus *bus, struct lc584_regs *r, int mode, bool pulse, uint32_t hz, unsigned mv);
extern const uint32_t lc584_calbnc_hz[LCB_FREQS];
extern const char *const lc584_calbnc_names[LCB_MODES];	/* "cal", "off", "passfail", "trigout", "trigrdy", "dc" */
/*
 * Tuning word of the DDS for hz, as 9.3.0 rounds it, and the load: two short frames that put the AD9850 in serial
 * mode with a clear control byte, then the word, bit 0 first. Lost unless CALOSC_OSC is set: lc584_cal().
 */
uint32_t lc584_nco_word(uint32_t hz);
void lc584_nco_load(struct bus *bus, uint32_t word);
/*
 * Calibration square wave of hz (up to NCO_HZ_MAX) into all four channels, or off with hz = 0: CALOSC_OSC, a wait
 * if it was clear, then the DDS word. The front ends stay as they are. 0, -EINVAL or -EIO.
 */
int lc584_cal(struct bus *bus, struct lc584_regs *r, uint32_t hz, m93xx_delay_fn delay, void *darg);

/*
 * Sample period T0 x n (T0 = 250 ps, or 500 ps without S2EDGE) for the next lc584_acq_arm(): the MCG426 dividers
 * measured on the instrument with ENPP 0 (docs/chips/lc584/mcg426.md §3.4) 2, 4, 5, 8, 10, 20, 40; 80 and 160 of
 * 9.3.0's table; and every multiple of 100 from 200 on, through the MTB411 divider (MCG code 0x7D, MTB411 FD =
 * n / 100 - 1, docs/04 §3.1). -EINVAL else.
 * lc584_rate_best() is the divider of the longest of those periods, up to max_ps, that divides ps; 0 if there is
 * none. lc584_period_ps() is the period that will be used.
 */
int lc584_rate_set(struct lc584_regs *r, uint32_t n);
/*
 * The sample period of an input, exactly: the ones above; with two or four digitizers an input also 250 ps, with four
 * 125 ps (S2EDGE only). -EINVAL if there is none.
 */
int lc584_period_set(struct lc584_regs *r, uint64_t ps);
/*
 * Channel use (docs/12 §11.9, §11.10, §11.12): the inputs to acquire, bit 0 = BNC 1: 0xf, any two or any one. With two
 * inputs each has two digitizers and their memories, with one it has all four. The path word, digitizerInSel and the
 * front-end outputs; the interleave clock follows at the next arm. The V/div settings and the trigger pick-off stay, so
 * an input left out still triggers. A rate that is too fast for the digitizers now becomes 2 GS/s. 0, -EINVAL, -EIO.
 */
int lc584_use(struct bus *bus, struct lc584_regs *r, unsigned inputs, m93xx_delay_fn delay, void *darg);
/* the record channels of input k in the order they sample, rec[0] first; how many, 0 when it is not acquired */
unsigned lc584_in_recs(const struct lc584_regs *r, int k, uint8_t rec[4]);
uint32_t lc584_rate_best(const struct lc584_regs *r, uint64_t ps, uint64_t max_ps);
uint64_t lc584_period_ps(const struct lc584_regs *r);

/*
 * Front end k (BNC k + 1) to a calibrated range (M93_RANGE_MIN..MAX), 1 Mohm DC or AC (the others: lc584_vert_var), the ground level
 * offset_div divisions from the centre, bwl = 0, LFE_BWL_200M or LFE_BWL_25M. The attenuator and the step of the
 * gain stage follow the range as in the calibration: /1 below 100 mV, /10 below 1 V, else /100; x5 at 2 mV, x2 at
 * 5 mV. The offset code is clamped to the DAC. 0, -EINVAL, -ENODATA (range not calibrated) or -EIO.
 */
int lc584_vert_set(struct bus *bus, struct lc584_regs *r, int k, int range, enum m93xx_coupling cpl, float offset_div,
    uint32_t bwl, m93xx_delay_fn delay, void *darg);
uint32_t lc584_fe_word(int k, int range, enum m93xx_coupling cpl, uint32_t bwl);

/*
 * VAR: input k (BNC k + 1) to any V/div from LC584_VDIV_MIN to LC584_VDIV_MAX, otherwise as lc584_vert_set(). A
 * value of the V/div table (2 mV .. 5 V, 1-2-5) takes its tuned entry; any other the attenuator and gain step of
 * the table's setting at or below it (lc584_fe_word, 10 V: /100) and the gain code from r->var, whose sensitivity
 * is 32 counts per division times the attenuator factor (a monotone cubic of its logarithm between the knots).
 * lc584_var_point() is that set-up alone: the range of the path (M93_RANGE_MIN.., 10 V = M93_RANGE_MAX + 1) and
 * the entry. 0, -EINVAL, -ENODATA (no VAR data, or the value outside the knots), or -EIO.
 * CPL_DC50: up to LC584_VDIV_MAX_50, /1 below 100 mV and /10 from there on, every value from r->var and r->lz; -EPERM
 * without r->allow_50ohm. CPL_GND: the 50 ohm path with neither the termination nor the BNC on it, which keeps 1 Mohm; the
 * offset still moves the trace.
 */
int lc584_var_point(const struct lc584_regs *r, int k, double vdiv, enum m93xx_coupling cpl, int *range,
    struct lc584_vcal *out);
int lc584_vert_var(struct bus *bus, struct lc584_regs *r, int k, double vdiv, enum m93xx_coupling cpl, float offset_div,
    uint32_t bwl, m93xx_delay_fn delay, void *darg);
int lc584_lz_set(struct lc584_regs *r, int k, const struct lc584_lz *lz);	/* -EINVAL: implausible */
/*
 * The inputs' 0 V again, whatever is on their BNCs, for the drift since the tables were made (docs/12 §11.42): the clamp of the 1
 * Mohm amplifier shuts the inputs off, and the offset DAC goes to where their traces are in the middle, at x5. One number for
 * an input and the path it is on, r->zshift: the drift is the same at every gain. Then their settings again, with it. inputs: a mask;
 * those without a V/div, VAR data or digitizer are left out, and *done has the ones measured. Not during a sequence or roll: it acquires,
 * at 100 MS/s or faster. 0, -ENODATA (none to do), -ERANGE (one of them not found within LC584_ZSHIFT_MAX codes: it keeps what
 * it had) or -EIO.
 */
#define LC584_ZSHIFT_MAX	1000
int lc584_zero_run(struct bus *bus, struct lc584_regs *r, unsigned inputs, m93xx_delay_fn delay, void *darg, unsigned *done);
/*
 * When an input's zero on a path is due again, by what the runs before it found (docs/12 §11.46). The time from one to the next is what the
 * last drift takes for LC584_ZERO_LIMIT divisions at the V/div in use, at most twice the time before, from a minute to an hour. So
 * the runs follow a warm-up by themselves, whatever the front ends lag behind the board, and rest at a coarse V/div. A board
 * LC584_ZERO_TEMP degrees from the last run makes one due at once. Times in s, shifts in offset DAC codes; all zero: never run.
 */
#define LC584_ZERO_LIMIT	0.05
#define LC584_ZERO_TEMP		2.0
#define LC584_ZERO_MIN_S	60.0
#define LC584_ZERO_MAX_S	3600.0
struct lc584_zero_plan {
	double try_s, ref_s;		/* the last run; the one the drift counts from */
	float ref, temp;		/* the shift found by that one; the board at the last that found it */
	float rate, gap_s;		/* codes a second between the last two that count, and the time between them */
	bool tried, set, miss;		/* a run; one that found it; the last did not */
};
double lc584_zero_wait(const struct lc584_zero_plan *z, float per_div);		/* from the last run to the next, s; codes per division */
bool lc584_zero_due(const struct lc584_zero_plan *z, double now_s, float temp, float per_div);
void lc584_zero_took(struct lc584_zero_plan *z, double now_s, float temp, bool found, float shift);
void lc584_zero_clear(struct lc584_regs *r);		/* the tables' own zeros again, from the next lc584_vert_var() on */
/*
 * The 50 ohm terminations (0.5 W): a sensor on each switches its relay off when it gets too hot (strap_status_165.md §4).
 * lc584_overload_poll(), every 30 ms as in 9.3.0: the inputs on 50 ohm whose sensor has done so, bit 0 = BNC 1; no bus
 * access while none is on 50 ohm. lc584_overload_ground() grounds those inputs as the manual has it, keeps their V/div and
 * offset, and notes them in r->overload. 0 or the first error; the termination is off either way.
 */
unsigned lc584_overload_poll(struct bus *bus, const struct lc584_regs *r);
int lc584_overload_ground(struct bus *bus, struct lc584_regs *r, unsigned inputs, m93xx_delay_fn delay, void *darg);
/*
 * What a probe's ring tells: a resistor to ground against the scope's pull-up, read by the ADC0858. 9.3.0's 16 codes
 * and their windows (docs/05 §2.11).
 */
enum lc584_probe {
	LPR_NONE, LPR_X1, LPR_X10, LPR_X100, LPR_X1A, LPR_X2, LPR_X5, LPR_X20, LPR_X50, LPR_X200, LPR_X500, LPR_X1000,
	LPR_X10A, LPR_BUS, LPR_BUSINT, LPR_SHORT, LPR_CODES
};
enum lc584_probe lc584_probe_code(uint8_t v);

/*
 * A probe with the ring LPR_BUS (docs/12 §11.43). probus_read(): the EEPROM of the one on input k. probus_parse(): what it says;
 * -EINVAL for records that make no sense, -ENOTSUP for a probe that this cannot set (it has its name then). probus_set():
 * coupling and offset, + moves the trace up, limited to its range; the milliseconds the probe then needs, or -errno. The
 * input has to be at 50 ohm with offset own. All volts are at the BNC.
 */
#define PROBUS_ROM		256
#define PROBUS_SETTLE_MS	20
#define PROBUS_SETTLE_AC_MS	150
struct probus {
	bool on;			/* probus_set() can be used */
	char name[16], serial[9];
	float atten;			/* volts at the tip for one at the BNC */
	float vdiv_max;			/* the highest V/div it is made for; 0: not given */
	float zero, step, lo, hi, own;
	uint8_t port[4];		/* bus addresses of the data and the control port, latch open and closed */
	uint8_t ctl_dc, ctl_ac;
	bool has_ac;
	/* as probus_set() left it */
	bool set, ac;
	uint16_t code;
	uint8_t ctl;
	float volts;
};
int probus_parse(const uint8_t rom[PROBUS_ROM], struct probus *p);
int probus_read(struct bus *bus, int k, uint8_t rom[PROBUS_ROM], void (*delay_us)(unsigned));
int probus_set(struct bus *bus, int k, struct probus *p, bool ac, double volts, void (*delay_us)(unsigned));
/*
 * The VAR data of input k: lc584_var_att() sets the attenuator factors and drops the knots, lc584_var_add() adds a
 * knot to gain step 1, 2 or 5 (code and sensitivity above the last one's). 0, -EINVAL or -ENOSPC.
 */
int lc584_var_att(struct lc584_regs *r, int k, double a10, double a100);
int lc584_var_add(struct lc584_regs *r, int k, int step, unsigned code, double s, double zero, double kappa);

/*
 * r->vcal and r->trim as a file image: "L584", version, size, the arrays, a 32-bit sum (as m93xx_cal_pack()).
 * Unpack also takes version 1 (the table alone, every trim invalid).
 */
/* 1: the table; 2: and the trims; 3: VAR; 4: the interleave sets; 5: the trigger levels; 6: with their hysteresis; 7: 50 ohm;
 * 8: the trigger's place (late) */
#define LC584_CAL_VERSION	8
int lc584_cal_pack(const struct lc584_regs *r, uint8_t *buf, unsigned len);
int lc584_cal_unpack(struct lc584_regs *r, const uint8_t *buf, unsigned len);
/*
 * Trims and delays of the 16 ADCs for the present channel use and rate: r->trim (mid-scale where it is not valid) with
 * the interleave set. The arm does it when the set changed; after a change of r->trim or r->ilv clear r->trims_known.
 * 0 or -EINVAL (a trim out of range; the others are written).
 */
int lc584_trims_apply(struct bus *bus, struct lc584_regs *r);
/* the interleave sets as measured on 2026-12-13 (docs/12 §11.12): the delays; no gain or offset steps */
void lc584_ilv_default(struct lc584_regs *r);

/*
 * The longest record of this instrument's memory, up to LC584_ACQ_MAX (measured to 2040000 samples). A ring of
 * more than LC584_MAM_CHIP blocks runs through chip a, then chip b, as 9.3.0 chains them (mam424_hmm436.md §5.1).
 */
uint32_t lc584_acq_max(const struct lc584_regs *r);	/* per input: twice or four times that with lc584_use() */
/* Time base, MAM ring and start for n samples per channel (LC584_ACQ_MIN..lc584_acq_max()). 0, -EINVAL or -EIO. */
int lc584_acq_arm(struct bus *bus, struct lc584_regs *r, uint32_t n);
/*
 * The hardware edge trigger (docs/12 §11.23). lc584_trig_set(): the source's pick-off, the comparators, both
 * threshold DACs and the MST429's edge program; src is the front end 0..3, LC584_SRC_EXT or LC584_SRC_LINE (which leaves code
 * alone), code the threshold (lc584_trig_code()), cpl one of
 * enum lc584_tcpl, LTC_HF for rising edges only. With LTC_WINDOW (LSM_EDGE only, not falling, not LTC_HF) it triggers when the signal
 * goes below code or above r->second (docs/12 §11.49).
 * lc584_trig_off() disconnects every source. Either way an acquisition still waits for lc584_acq_stop() or its
 * trigger. 0, -EINVAL or -EIO.
 * lc584_acq_arm_trig() arms with the trigger point `delay` samples (up to n) into the record, or -delay samples (up
 * to LC584_POST_MAX) before its start: the post-trigger delay; ai->pos is negative then. Then poll
 * lc584_acq_poll() until lc584_acq_complete(). After that
 * lc584_acq_take() reads the trigger time and lc584_acq_transfer() the record, with ai->pos. An acquisition that
 * did not trigger ends with lc584_acq_stop() instead, once the ring had the time to fill.
 */
#define LC584_IT_PS		10u		/* the interpolator covers about 190 steps of a 2 ns period */
#define LC584_TRIG_SKEW_PS	(-13400)	/* measured on all four channels, within 0.45 ns (docs/12 §11.23) */
#define LC584_SLEW_SKEW_PS	(-2000)		/* LSM_SLEW's path, added to it; 9.3.0 has the same 2 ns (§11.32) */
#define LC584_EVENTS_SKEW_PS	440		/* a hold-off by events, as 9.3.0; measured within 0.04 ns (§11.48) */
#define LC584_TRIG_CODE_ZERO	8192.0f		/* 9.3.0's nominal threshold: the centre of the screen, */
#define LC584_TRIG_CODE_DIV	1000.0f		/* and codes a division */
#define LC584_HYST_DIV	0.3f		/* lc584_level.hyst where it is not measured (0.34 and 0.29 on two inputs, §11.36) */
/*
 * The other sources (docs/12 §11.50). The external input's levels are volts at its BNC, up to LC584_EXT_MAX_V, or
 * with the divider LC584_EXT5_MAX_V: 9.3.0's nominal line for it is 3200 codes a volt, the factory's own in the board's EEPROM.
 * The mains has no level and no coupling but LTC_DC, and triggers on edges whatever r->smart says.
 */
#define LC584_SRC_EXT		4
#define LC584_SRC_LINE		5
#define LC584_EXT_MAX_V		1.2f
#define LC584_EXT5_MAX_V	6.0f
#define LC584_EXT_SCALE		0.3125f
#define LC584_EXT_HYST_V	0.028f		/* what this instrument's record has */
#define LC584_EXT_ATTEN		5.0f
#define LC584_PATH_PS		12400		/* LC584_TRIG_SKEW_PS takes this much off; the mains' path is 0 */
#define LC584_EXT_SKEW_PS	1800		/* what the factory's path for it leaves, measured (§11.52) */
#define LC584_EXT_RELAY_MS	50		/* until its divider or termination is right (§11.52) */
#define LC584_OVL_EXT		0x10u		/* the external input in r->overload and lc584_overload_poll() */
/* the divider and the termination, at once. -EPERM: 50 ohm without r->allow_50ohm */
int lc584_ext_set(struct bus *bus, struct lc584_regs *r, bool div5, bool ohm50);
/*
 * The SMART triggers on a pulse's width or on the time between two like edges, as 9.3.0 programs the MST429 and the
 * MTB411's timers (docs/12 §11.27). lt, gt: "not longer than", "not shorter than", ps; 0 = off. Both: inside the
 * range if gt < lt, outside it (shorter than lt or longer than gt) otherwise. Neither: a plain edge. The trigger is at
 * the end of the pulse or period; `falling` of lc584_trig_set() then picks negative pulses, falling edges.
 * LSM_RUNT triggers at the end of a pulse that crosses the first level and comes back without having crossed the second
 * one, r->second (lc584_second_code()): the lower and the upper level for positive pulses, the upper and the lower one
 * for negative. The limits are for its width and may both be 0.
 * LSM_SLEW triggers when an edge that crossed r->second crosses the trigger level: the time ends at the trigger
 * comparator [measured 2026-12-24], so the levels are the other way round than for a runt. The limits are for the time
 * between the two and may both be 0. lc584_two_levels() puts the levels where they belong.
 * LSM_DROPOUT triggers gt after an edge that no other one has followed; it takes no lt.
 * Takes effect with the next lc584_trig_set(). -EINVAL: a limit out of range; -ENOENT: one below 100 ns, which the
 * delay lines measure, without their curves.
 * lc584_ee_read() reads the board's EEPROM (about 0.2 s), lc584_std_parse() takes the delay lines' factory curves from
 * it; without them the lines are left in the middle, and the limits from 100 ns on are off by some ns.
 */
enum { LSM_EDGE, LSM_WIDTH, LSM_INTERVAL, LSM_DROPOUT, LSM_RUNT, LSM_SLEW };
enum lc584_limit { LSL_GT, LSL_LT, LSL_IN, LSL_OUT, LSL_NONE };
#define LC584_SMART_MIN_PS	2000ull			/* 2 ns, widths 600 ps, as the manual has them */
#define LC584_WIDTH_MIN_PS	600ull
#define LC584_LINE_PS	100000ull		/* below it the delay lines measure, from it on the timers */
#define LC584_SMART_MAX_PS	20000000000000ull	/* 20 s */
int lc584_smart_set(struct lc584_regs *r, int type, uint64_t lt, uint64_t gt);
/*
 * Hold-off, for LSM_EDGE only (docs/12 §11.48): the MST429 leaves out what comes before a time (2 ns to 20 s, below 100 ns with the
 * factory curves, else -ENOENT) or a number of edges (1 to 99999999) after the last trigger. The time starts with the first
 * edge after the trigger, which is left out in any case. It counts on its own, whether an acquisition waits for the trigger
 * or not. Both 0: off. Takes effect with the next lc584_trig_set().
 */
#define LC584_HOLD_EVENTS_MAX	99999999u
int lc584_hold_set(struct lc584_regs *r, uint64_t ps, uint32_t events);
uint8_t lc584_hold_events(uint32_t events, uint32_t *timer);	/* as lc584_smart_time() */
#define LC584_EE_SIZE	2048u
int lc584_ee_read(struct bus *bus, uint8_t ee[LC584_EE_SIZE], void (*delay_us)(unsigned), model_log_fn log, void *arg);
int lc584_std_parse(struct lc584_regs *r, const uint8_t ee[LC584_EE_SIZE], model_log_fn log, void *arg);
/* a limit as the MST429's time register and the MTB411's timer hold it; the timer is 0 below 100 ns */
uint8_t lc584_smart_time(uint64_t ps, uint32_t *timer);
/* the threshold for a level of front end src: 9.3.0's nominal line, corrected by r->level (docs/12 §11.30); LC584_SRC_EXT: for
 * volts, by r->ext, as in the next ones */
uint16_t lc584_trig_code(const struct lc584_regs *r, int src, float level_div);
/*
 * The trigger's code for a lower and an upper level by r->smart's type and the slope; sets r->second. For an edge, with
 * the lower one, the comparator's hysteresis is taken off, so that it turns at the level; the other types have the middle, and
 * so has LTC_HF, in which the comparator has none [measured 2026-12-30, docs/12 §11.47]. With LTC_WINDOW both levels are an edge's,
 * the lower one falling, the upper one rising.
 */
uint16_t lc584_two_levels(struct lc584_regs *r, int src, bool falling, int cpl, float lower_div, float upper_div);
/* lc584_trig_code() for the validate comparator: the scale is the input's, its centre is not measured */
uint16_t lc584_second_code(const struct lc584_regs *r, int src, float level_div);
/* r->level[src]; scale 1, centre 0 is the nominal line. -EINVAL: scale not 0.8 .. 1.25, centre over a division, hyst
 * not 0 .. 1 */
int lc584_level_set(struct lc584_regs *r, int src, float scale, float centre, float hyst);
/* half the hysteresis of front end src: measured, or LC584_HYST_DIV */
float lc584_level_hyst(const struct lc584_regs *r, int src);
int lc584_trig_set(struct bus *bus, struct lc584_regs *r, int src, bool falling, int cpl, uint16_t code,
    m93xx_delay_fn delay, void *darg);
int lc584_trig_off(struct bus *bus, struct lc584_regs *r, m93xx_delay_fn delay, void *darg);
int lc584_acq_arm_trig(struct bus *bus, struct lc584_regs *r, uint32_t n, int64_t delay);
/*
 * Sequence (docs/04 §4.5): `count` records, each with a trigger of its own, in rings one after the other in the MAM424s.
 * No ring goes over the end of a chip. lc584_seq_max: the longest record of an input (lc584_acq_arm_trig's n) that
 * leaves room for count of them, 0 = none. lc584_seq_arm starts segment 0. Once it has ended (lc584_acq_poll)
 * lc584_seq_next takes its result and starts segment k + 1, unless k is the last: as few bus cycles as possible, since
 * a trigger in between is lost. Afterwards lc584_seq_select points lc584_acq_transfer at segment k, with the ai of its
 * lc584_seq_next, as often as wanted until the next arm.
 */
#define LC584_SEQ_MAX		5460	/* segments: 6 blocks each on both chips (9.3.0 on the LC584AL: 6000) */
uint32_t lc584_seq_max(const struct lc584_regs *r, unsigned count);
int lc584_seq_arm(struct bus *bus, struct lc584_regs *r, uint32_t n, int64_t delay, unsigned count);
int lc584_seq_next(struct bus *bus, struct lc584_regs *r, unsigned k, unsigned count, struct lc584_acq_info *ai);
void lc584_seq_select(struct lc584_regs *r, unsigned k);
int lc584_acq_poll(struct bus *bus, uint8_t *st);
static inline bool lc584_acq_ended(uint8_t st)
{
	return (st & (LMTB_ST_END | LMTB_ST_BUSY)) == LMTB_ST_END;
}
/*
 * The record is complete, by the status, _ITMB (low = true) and the times since the arm (ns) and since the status first
 * showed the end (*end_ns, the caller's, 0 at the arm; kept in the units of ns). The status alone is wrong at both ends
 * when a block is long (docs/12 §11.25): just after an arm it can still be the last record's, and it shows the end up
 * to a block before the last one is in, when the stop block reads one too low. _ITMB falls at the end itself; without
 * it two more blocks do.
 */
bool lc584_acq_complete(const struct lc584_regs *r, uint8_t st, bool itmb, uint64_t ns, uint64_t *end_ns);
/*
 * RIS (random interleaved sampling, docs/12 §11.26): a repetitive signal at up to LC584_RIS_BINS times the 2 GS/s, from
 * many triggered records. The trigger falls anywhere between two samples, and a record gives the points of the fine grid
 * its samples come next to: its class. The grid is relative to the trigger, bins steps to a sample period: point j lies
 * at q0 + j x decim steps (q0 < 0: before the trigger).
 *   lc584_ris_init    the classes this grid needs
 *   lc584_ris_rec     the record to arm (lc584_seq_arm): its length, and *delay
 *   lc584_ris_class   the class of a record whose trigger lies at pos (lc584_trig_pos), and the distance of its samples
 *                     from the grid, in steps (0 .. 0.5)
 *   lc584_ris_points  the points it gives: point *j, *j + *jstep .. from sample *i, *i + *istep .. of the record;
 *                     returns how many, 0 when the grid does not need the class
 */
#define LC584_RIS_BINS	25u
struct lc584_ris {
	unsigned bins, points, decim;
	int64_t q0;
	unsigned need, have;		/* classes */
	float err[LC584_RIS_BINS];	/* by class: the distance of what is there; 1 = nothing yet, < 0 = not needed */
};
int lc584_ris_init(struct lc584_ris *q, unsigned bins, unsigned points, unsigned decim, int64_t q0);
uint32_t lc584_ris_rec(const struct lc584_ris *q, int64_t *delay);
unsigned lc584_ris_class(const struct lc584_ris *q, double pos, float *err);
unsigned lc584_ris_points(const struct lc584_ris *q, double pos, unsigned *j, unsigned *jstep, uint32_t *i, unsigned *istep);
/* the trigger's place in the record, in samples of an input, before or without lc584_acq_transfer(); < 0 or > n with a
 * record that does not hold it */
double lc584_trig_pos(const struct lc584_regs *r, const struct lc584_acq_info *ai);
/* r->late: the trigger on input src is ps later in the record, with set (LC584_ILV_*, or LC584_ILVS). 0 or -EINVAL */
#define LC584_LATE_MAX_PS	2000
int lc584_late_set(struct lc584_regs *r, int src, unsigned set, int ps);
/* the trigger's time, ps on the scope's clock from the time stamp's clear (lc584_acq_arm_trig, lc584_seq_arm) on */
int64_t lc584_trig_time(const struct lc584_regs *r, const struct lc584_acq_info *ai);
int lc584_acq_take(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai);
/* Stop the clock generator and read the stop block. 0, -EIO, or -ERANGE (stop block outside the ring). */
int lc584_acq_stop(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai);
/*
 * Roll, after lc584_acq_arm (docs/12 §11.21): on for both letters, off again before or after lc584_acq_stop.
 * lc584_roll_st reads a letter's reference chip status; lc584_roll_ack acknowledges a block given that status.
 * lc584_roll_read reads n samples of a channel from its data ports, path a, b, c, d in turn, each as one word
 * access or (bytes) as two byte reads, high byte first.
 */
int lc584_roll_on(struct bus *bus);
int lc584_roll_off(struct bus *bus);
int lc584_roll_st(struct bus *bus, unsigned chip, uint8_t *st);
int lc584_roll_ack(struct bus *bus, unsigned chip, uint8_t st);
int lc584_roll_read(struct bus *bus, int ch, uint16_t *buf, unsigned n, bool bytes);
/*
 * Move the n samples that end just before the stop block into each channel's buffer memory from word 0, oldest
 * first, and read the MNX427 minima and maxima. 0, -EIO or -ETIMEDOUT (MTC428 stays busy).
 */
int lc584_acq_transfer(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai);
/*
 * The same with what the MNX427s find in all samples on their way; either may be NULL.
 * The extremes of every column of the record (peak detect, docs/12 §11.33): count columns of width samples of an input from the start of the record, the last one as long
 * as the record lasts. For each of `inputs` that is acquired, BNC 1 first, out gets count pairs, minimum and maximum. An
 * input with several digitizers has its columns' ends rounded down to a turn of them: a sample can be in the column
 * next to its own, none is left out. 14 to 18 us a column with four digitizers read. -EINVAL: a column without
 * samples (width less than an input's digitizers, or a start after the record).
 * The histogram (docs/12 §11.34): how often each code came up in the n samples of an input from sample `first` on, with
 * several digitizers from the turn of them that has it. For each of `inputs` that is acquired out gets 256 counts, code
 * -128 first. -EINVAL: no samples.
 */
struct lc584_peaks {
	uint8_t inputs;		/* bit 0 = BNC 1 */
	uint32_t width;
	unsigned count;
	int8_t *out;
};
struct lc584_hist {
	uint8_t inputs;
	uint32_t first, n;
	uint32_t *out;
};
int lc584_acq_transfer_find(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai, const struct lc584_peaks *p,
    const struct lc584_hist *h);
/* where sample s of an input lies in the records of its digitizers; at most their n */
uint32_t lc584_dig_at(const struct lc584_regs *r, uint32_t s);
/*
 * All three, with the wait between start and stop: wait_ms, or LC584_ACQ_WAIT_MS with 0, plus the time the ring
 * takes to fill. The record is then read with lc584_buf_read(ch, 0, ...).
 */
int lc584_acq(struct bus *bus, struct lc584_regs *r, uint32_t n, unsigned wait_ms, m93xx_delay_fn delay, void *darg,
    struct lc584_acq_info *ai);
/*
 * Every decim-th sample of record ch (0..3) from sample first, as signed ADC codes, one read per point: that leans on the
 * buffer's read latch giving the word of the previous address, whatever address that was (lc584 rec compares the two ways).
 * Without stride a decim over 1 reads all the words in between, too. 0, -EINVAL or -EIO.
 */
int lc584_rec_read(struct bus *bus, int ch, uint32_t first, int8_t *out, size_t points, unsigned decim, bool stride);
/* the same of input k (BNC k + 1), whose samples lie in one, two or four records. -EINVAL if it is not acquired. */
int lc584_in_read(struct bus *bus, const struct lc584_regs *r, int k, uint32_t first, int8_t *out, size_t points,
    unsigned decim, bool stride);

/*
 * The times at which inputs cross a level (docs/12 §11.35), in the record that lies in the buffer memory: the MNX427s
 * search it once more, all four channels at once, and the CPU reads the samples beside each crossing. A crossing counts
 * when the signal has left the band of hyst around the level on its other side; it is where the level itself was crossed
 * last before that, on a line between two samples. An input with several digitizers is searched in the samples of its
 * first one, and the last crossing between two of those is taken.
 */
#define LC584_CROSS_MAX		250u
#define LC584_CROSS_UP		0x80000000u	/* a crossing upwards */
#define LC584_CROSS_FRAC	128u		/* its place, in parts of a sample from the start of the record */
struct lc584_cross {
	uint8_t inputs;		/* bit 0 = BNC 1; one that is not acquired has no crossings */
	uint32_t first, n;	/* the part of the record, as in struct lc584_hist */
	unsigned max;		/* the first so many of each, at most LC584_CROSS_MAX */
	float level[4], hyst[4];	/* codes */
	/* results, by input */
	unsigned count[4];
	uint32_t at[4][LC584_CROSS_MAX];
	unsigned scans, again;	/* scan counts it took, and searches that started again as a list was full early */
	unsigned ends;		/* lists that were full with the last sample of a count, or the one before */
	unsigned odd;		/* crossings left out as the samples do not show them: none, unless the numbers are off */
};
/* after a transfer, before the next acquisition. 0, -EINVAL or -EIO */
int lc584_crossings(struct bus *bus, const struct lc584_regs *r, struct lc584_cross *x);

/*
 * Software trigger: the first edge through level (counts) at a sample index in [from, to) of s[0..to). A rising
 * edge counts once the trace has been at or below level - hyst since the last one, a falling edge at or above
 * level + hyst; the search for that starts at s[0]. *pos is the crossing by linear interpolation, in samples.
 * true if there is one.
 */
bool lc584_edge(const int8_t *s, uint32_t from, uint32_t to, float level, float hyst, bool falling, double *pos);

/* Whole detection: 93xx first (both _CCPU levels), then LC584 (also when the 93xx identification fails). */
int model_detect(struct bus *bus, struct model_info *mi, model_log_fn log, void *arg);

#endif
