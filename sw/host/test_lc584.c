/*
 * Host tests: the LC584 (sw/model/lc584.c, probus.c) against the simulated board.
 */
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "model.h"
#include "ui.h"
#include "wave_sim.h"
#include "test.h"

/* BBB 2026-12-12: PP1 = PP2 = 1 is the buffer window, and each read returns the previous access's word */
void test_lc584_buffer(void)
{
	struct mock9304 m;
	struct bus_port port;
	uint16_t w, got[8];
	int ch, i;

	setup(&m, &port);
	m.lc584 = true;
	for (ch = 0; ch < 4; ch++)
		for (i = 0; i < 8; i++)
			m.lbuf[ch][0x100 + i] = (uint16_t)(((ch << 4) | i) << 8);

	lc584_window(&bus, LC584_WIN_REGS);
	CHECK(bus_probe(&bus, LC584_BUF(0), 2) == false);	/* not in the register window */
	lc584_window(&bus, LC584_WIN_BUF);
	CHECK(bus_read16(&bus, LC584_BUF(1) + 0x206, &w) == 0);
	CHECK(bus_read16(&bus, LC584_BUF(1) + 0x206, &w) == 0 && w == 0x1300);	/* the second read is right */

	for (ch = 0; ch < 4; ch++) {
		CHECK(lc584_buf_read(&bus, ch, 0x100, got, 8) == 0);
		for (i = 0; i < 8; i++)
			CHECK(got[i] == (uint16_t)(((ch << 4) | i) << 8));
		CHECK((bus.ctrl & (CTRL_PP1 | CTRL_PP2)) == CTRL_PP1);
	}
	CHECK(lc584_buf_read(&bus, 4, 0, got, 1) == -EINVAL);
	CHECK(lc584_buf_read(&bus, 0, LC584_BUF_WORDS - 1, got, 2) == -EINVAL);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

static void lc584_setup(struct mock9304 *m, struct bus_port *port)
{
	setup(m, port);
	m->lc584 = true;
	m->mtc[MTC428_REV] = 0x1d;
	m->mtc[MTC428_DRAM_INC] = 0x01;
}

/* the mock's clock is the bus clock: a wait has to move it */
static void lc584_delay(void *arg, unsigned ms)
{
	struct mock9304 *m = arg;

	m->t_ns += (uint64_t)ms * 1000000u;
}

/* field i of a digitizer trim frame: ten bits, the first on the wire on top */
static unsigned di_field(const uint8_t *frame, unsigned i)
{
	unsigned v = 0, bit;

	for (bit = 10 * i; bit < 10 * i + 10; bit++)
		v = v << 1 | ((frame[bit / 8] >> (7 - bit % 8)) & 1);
	return v;
}

/* the bus test of the clock command: it finds nothing on a good bus, and one wrong bit or bus error on another */
void test_lc584_bustest(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct lc584_bustest t = { 0 };
	const uint32_t regs = 4 * 16 + 16 + 32 * 4, words = 4 * LC584_BT_BLOCKS * LC584_BT_WORDS;
	uint32_t seed;

	lc584_setup(&m, &port);
	for (seed = 0; seed < 40; seed++)
		lc584_bus_test(&bus, seed, &t);
	CHECK(t.regs == 40 * regs && t.words == 40 * words && t.regs_bad == 0 && t.words_bad == 0 && t.berr == 0 && t.bad_at == 0);
	CHECK((bus.ctrl & (CTRL_PP1 | CTRL_PP2)) == CTRL_PP1);
	CHECK(m.mtc[MTC428_DRAM_INC] == 0x01 && m.mnx[2][0] == 0);

	memset(&t, 0, sizeof(t));
	m.lc_flip = 1000;
	lc584_bus_test(&bus, 1, &t);
	/* each block takes one read more than it has words */
	CHECK(t.words == words && t.words_bad == 1 && t.regs_bad == 0 && t.berr == 0 && (t.bad_want ^ t.bad_got) == 0x1000);
	CHECK(t.bad_at >= LC584_BUF(0) + 2 * 3 * 0x20000u && t.bad_at < LC584_BUF(0) + 2 * 4 * 0x20000u);

	/* the MNX427s' 64 registers come first: a register, then a block of the buffers */
	memset(&t, 0, sizeof(t));
	m.lc_fail = 10;
	lc584_bus_test(&bus, 2, &t);
	CHECK(t.berr == 1 && t.regs == regs - 1 && t.words == words && t.words_bad == 0);
	memset(&t, 0, sizeof(t));
	m.lc_fail = 64 + 5;
	lc584_bus_test(&bus, 3, &t);
	CHECK(t.berr == 1 && t.regs == regs && t.words == words - LC584_BT_WORDS && t.words_bad == 0);
	/* a MAM that does not answer is left out: fewer registers */
	memset(&t, 0, sizeof(t));
	m.lc_mam_absent = 1u << 11;
	lc584_bus_test(&bus, 4, &t);
	CHECK(t.berr == 0 && t.regs == regs - 4 && t.regs_bad == 0);
	m.lc_mam_absent = 0;

	/* a record comes out of the MAMs the same again after the test */
	{
		static int8_t a[2][4][1000];
		struct model_info mi;
		struct lc584_regs r = { 0 };
		struct lc584_acq_info ai, again;
		int ch;

		CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
		CHECK(lc584_acq(&bus, &r, 1000, 1, lc584_delay, &m, &ai) == 0);
		for (ch = 0; ch < 4; ch++)
			CHECK(lc584_rec_read(&bus, ch, 0, a[0][ch], 1000, 1, false) == 0);
		lc584_bus_test(&bus, 5, &t);
		again = ai;
		CHECK(lc584_acq_transfer(&bus, &r, &again) == 0);
		for (ch = 0; ch < 4; ch++)
			CHECK(lc584_rec_read(&bus, ch, 0, a[1][ch], 1000, 1, false) == 0);
		CHECK(memcmp(a[0], a[1], sizeof(a[0])) == 0 && again.rs == ai.rs && again.skip == ai.skip);
	}
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* BBB 2026-12-13: the set-up of docs/04 §6 ran on the instrument; SDROV read 80ff before it */
void test_lc584_init(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	unsigned ch, path, chip, bad, i;

	lc584_setup(&m, &port);
	memset(&m.mam, 0x5a, sizeof(m.mam));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(mi.family == FAMILY_LC584);
	for (ch = 0; ch < 4; ch++)
		CHECK(mi.mem_points[ch] == LC584_BUF_WORDS);
	CHECK(r.mtb_a && r.s2edge && r.sdrov == 0x80ff && r.mam_st == 0x5a && r.n == 0);
	for (bad = 0, ch = 0; ch < 4; ch++)
		for (path = 0; path < 4; path++)
			for (chip = 0; chip < 2; chip++) {
				const uint8_t *reg = m.mam[ch][path][chip].reg;

				if (reg[0] != 0 || reg[1] != 0 || reg[2] != 0 || reg[3] != 0 || reg[8] != 0x04 ||
				    reg[15] != 0x08)
					bad++;
			}
	CHECK(bad == 0);
	CHECK(m.mcg[1] == MCG_CS_ENPHDET && m.lmtb[LMTB_CD] == 0x88 && m.lmtb[LMTB_SS] == 0);
	CHECK(m.hsy == HSY_4CH && m.insel == INSEL_4CH);
	CHECK(m.mtc[MTC428_DRAM_INC] == 0x01 && m.mtc[MTC428_RST] == 0x00);
	CHECK((bus.ctrl & (CTRL_PP1 | CTRL_PP2)) == CTRL_PP1 && (bus.ctrl & CTRL_SER_N) != 0);
	/* trims at mid-scale, delays and front-end DACs nominal, 1 Mohm DC, calibrator off: the words of 2026-12-13 */
	for (bad = 0, ch = 0; ch < 4; ch++) {
		for (i = 0; i < 8; i++)
			bad += di_field(m.lc_di[ch], i) != 0x200;
		for (i = 0; i < 8; i++)
			bad += m.lc_delay[ch / 2][i] != 90;
		bad += m.lc_dac[ch / 2][1 + 4 * (ch & 1)] != 0x1000 || m.lc_dac[ch / 2][2 + 4 * (ch & 1)] != 0x1fff;
		bad += m.lc_fe[ch] != (ch & 1 ? 0x407600u : 0x107600u) || r.fe[ch] != m.lc_fe[ch];
	}
	CHECK(bad == 0);
	/* the CAL BNC at its default: a 1 kHz square wave of 1 V */
	CHECK(m.lc_dac[2][1] == 0x3fff && m.lmtb[LMTB_DV] == 0x3a && m.calosc == 0 && r.calosc == 0 && !m.nco_serial);
	CHECK(r.calbnc.mode == LCB_CAL && !r.calbnc.pulse && r.calbnc.hz == 1000 && r.calbnc.mv == 1000);
	CHECK(!m.lc_run && m.violations == 0);

	/* the plain MTB411 and the 500 ps MCG426; the low byte of SDROV is what the last frame left, nothing more */
	m.lc_mtb_a = false;
	m.lc_s2edge = false;
	m.lc_sdrov_lo = 0x12;
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(!r.mtb_a && !r.s2edge && r.sdrov == 0x8012 && r.mam_st == 0x04);
	CHECK(m.lmtb[LMTB_CD] == 0x00);

	/* one MAM missing */
	m.lc_mam_absent = 1u << (2 * 8 + 1 * 2 + 1);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == -EIO);
	m.lc_mam_absent = 0;
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(m.violations == 0);
	mock9304_free(&m);

	/* a 9304 main board is not one */
	setup(&m, &port);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == -ENODEV);
	mock9304_free(&m);
}

/* the CAL BNC set-up: the selector bits, DAC E on its line, DV by frequency; the oscillator bit stays */
void test_lc584_calbnc(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };

	lc584_setup(&m, &port);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_cal(&bus, &r, 1000000, lc584_delay, &m) == 0 && m.calosc == CALOSC_OSC);
	CHECK(lc584_calbnc(&bus, &r, LCB_CAL, true, 2000000, 50) == 0);
	CHECK(m.calosc == (CALOSC_OSC | CALOSC_BNC(1)) && m.lmtb[LMTB_DV] == 0x08 && m.lc_dac[2][1] == 0x2199);
	CHECK(lc584_calbnc(&bus, &r, LCB_TRIG_RDY, true, 500, 500) == 0);	/* the shape only counts for CAL */
	CHECK(m.calosc == (CALOSC_OSC | CALOSC_BNC(6)) && m.lmtb[LMTB_DV] == 0x3e && m.lc_dac[2][1] == 0x2fff);
	CHECK(r.calbnc.mode == LCB_TRIG_RDY && r.calbnc.pulse && r.calbnc.hz == 500 && r.calbnc.mv == 500);
	CHECK(lc584_calbnc(&bus, &r, LCB_OFF, false, 1000, 1000) == 0 && m.calosc == (CALOSC_OSC | CALOSC_BNC(3)));
	CHECK(lc584_calbnc(&bus, &r, LCB_PASSFAIL, false, 1000, 1000) == 0 && m.calosc == (CALOSC_OSC | CALOSC_BNC(3)));
	CHECK(lc584_calbnc(&bus, &r, LCB_TRIG_OUT, false, 1000, 1000) == 0 && m.calosc == (CALOSC_OSC | CALOSC_BNC(2)));
	CHECK(lc584_calbnc(&bus, &r, LCB_DC, false, 100000, 200) == 0 && m.calosc == (CALOSC_OSC | CALOSC_BNC(4)));
	CHECK(m.lmtb[LMTB_DV] == 0x1a && m.lc_dac[2][1] == 0x2666);
	/* nothing written for a frequency off the list, a level out of range or a mode that is none */
	CHECK(lc584_calbnc(&bus, &r, LCB_CAL, false, 3000, 1000) == -EINVAL);
	CHECK(lc584_calbnc(&bus, &r, LCB_CAL, false, 1000, 49) == -EINVAL);
	CHECK(lc584_calbnc(&bus, &r, LCB_CAL, false, 1000, 1001) == -EINVAL);
	CHECK(lc584_calbnc(&bus, &r, LCB_MODES, false, 1000, 1000) == -EINVAL);
	CHECK(lc584_calbnc(&bus, &r, -1, false, 1000, 1000) == -EINVAL);
	CHECK(m.calosc == (CALOSC_OSC | CALOSC_BNC(4)) && m.lmtb[LMTB_DV] == 0x1a && r.calbnc.mode == LCB_DC);
	CHECK(lc584_calbnc_hz[0] == 500 && lc584_calbnc_hz[LCB_FREQS - 1] == 2000000);
	CHECK(strcmp(lc584_calbnc_names[LCB_TRIG_RDY], "trigrdy") == 0 && m.violations == 0);
	mock9304_free(&m);
}

/*
 * BBB 2026-12-13: these frames put the calibration square wave of 4.7 MHz into all four records, 100 to 120 counts
 * high, and took the front ends to the calibration position and back.
 */
void test_lc584_cal(void)
{
	static const uint16_t gain[4] = { 0x201, 0x202, 0x203, 0x204 };		/* ADC a..d */
	static const uint16_t offset[4] = { 0x101, 0x102, 0x103, 0x3ff };
	static const uint16_t field[8] = { 0x201, 0x101, 0x204, 0x3ff, 0x202, 0x102, 0x203, 0x103 };
	static const uint16_t high[4] = { 0x200, 0x400, 0x200, 0x200 };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	unsigned i, bad;
	uint64_t t0;

	lc584_setup(&m, &port);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);

	/* to the calibration position: relays, 5 ms, the transient bit, 1 ms, the clamp */
	m.nframes = 0;
	t0 = m.t_ns;
	CHECK(lc584_fe_set(&bus, &r, 0, LFE_CAL(0), lc584_delay, &m) == 0);
	CHECK(m.nframes == 3 && m.frames[0].val == 0x107400 && m.frames[1].val == 0x107404 &&
	    m.frames[2].val == 0x107402);
	CHECK(m.frames[0].dev == 0x10 && m.lc_fe[0] == 0x107402 && r.fe[0] == 0x107402);
	CHECK(m.t_ns - t0 >= 6000000u && m.lc_fe[1] == 0x407600);
	/* and back: the clamp opens at /100 */
	CHECK(lc584_fe_set(&bus, &r, 0, LFE_NORMAL(0), lc584_delay, &m) == 0);
	CHECK(m.nframes == 6 && m.frames[3].val == 0x106c04 && m.frames[4].val == 0x106c00 &&
	    m.frames[5].val == 0x107600);
	CHECK(lc584_fe_set(&bus, &r, 3, LFE_CAL(3), lc584_delay, &m) == 0);
	CHECK(m.nframes == 9 && m.frames[6].dev == 0x13 && m.frames[6].val == 0x407400 && m.lc_fe[3] == 0x407402);
	/* no clamp change, one frame */
	CHECK(lc584_fe_set(&bus, &r, 2, LFE_NORMAL(2) | LFE_BWL_25M, lc584_delay, &m) == 0);
	CHECK(m.nframes == 10 && m.frames[9].dev == 0x12 && m.lc_fe[2] == 0x127600 && r.fe[2] == 0x127600);
	/* nothing watches the overload: no 50 ohm */
	CHECK(lc584_fe_set(&bus, &r, 1, LFE_NORMAL(1) | LFE_LZ, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_fe_set(&bus, &r, 1, lc584_fe_word(1, M93_RANGE_MIN + 3, CPL_DC50, 0), lc584_delay, &m) == -EPERM);
	CHECK(lc584_fe_set(&bus, &r, 4, LFE_NORMAL(0), lc584_delay, &m) == -EINVAL);
	CHECK(lc584_fe_set(&bus, &r, -1, LFE_NORMAL(0), lc584_delay, &m) == -EINVAL);
	CHECK(m.nframes == 10 && r.fe[1] == 0x407600);

	/* the DACs of frames 2 and 3 and DAC E are devices of their own, on BA11..10 */
	CHECK(lc584_dac(&bus, LC584_SER_DAC(2), LDAC_OFFSET(2), 0x1347) == 0);
	CHECK(lc584_dac(&bus, LC584_SER_DAC(3), LDAC_GAIN(3), 0x0800) == 0);
	CHECK(lc584_dac(&bus, LC584_SER_DAC(1), LDAC_OFFSET(1), 0x105b) == 0);
	CHECK(lc584_dac(&bus, LC584_SER_DAC_E, LDAC_E_CALBNC, 0x2000) == 0);
	CHECK(m.lc_dac[1][2] == 0x1347 && m.lc_dac[1][5] == 0x0800 && m.lc_dac[0][6] == 0x105b);
	CHECK(m.lc_dac[0][2] == 0x1fff && m.lc_dac[0][5] == 0x1000 && m.lc_dac[1][6] == 0x1fff);
	CHECK(m.lc_dac[2][1] == 0x2000 && m.lc_dac[2][2] == 0);
	CHECK(lc584_dac(&bus, LC584_SER_DAC(0), 0, 0) == -EINVAL && lc584_dac(&bus, LC584_SER_DAC(0), 9, 0) == -EINVAL);
	CHECK(lc584_dac(&bus, LC584_SER_DAC(0), 1, 0x4000) == -EINVAL);
	CHECK(lc584_dac(&bus, LC584_SER_NCO, 1, 0) == -EINVAL);
	CHECK(m.lc_dac[0][1] == 0x1000);

	/* digitizer trims: gain and offset of ADC a, d, b, c on the wire */
	CHECK(lc584_di_trim(&bus, 2, gain, offset) == 0);
	for (bad = 0, i = 0; i < 8; i++)
		bad += di_field(m.lc_di[2], i) != field[i] || di_field(m.lc_di[1], i) != 0x200;
	CHECK(bad == 0);
	CHECK(lc584_di_trim(&bus, 4, gain, offset) == -EINVAL && lc584_di_trim(&bus, 0, high, offset) == -EINVAL);
	CHECK(di_field(m.lc_di[0], 0) == 0x200);
	CHECK(lc584_di_delay(&bus, 3, 2, 100) == 0 && lc584_di_delay(&bus, 0, 3, 80) == 0);
	CHECK(m.lc_delay[1][6] == 100 && m.lc_delay[0][3] == 80 && m.lc_delay[1][2] == 90 && m.lc_delay[0][7] == 90);
	CHECK(lc584_di_delay(&bus, 4, 0, 90) == -EINVAL && lc584_di_delay(&bus, 0, 4, 90) == -EINVAL);

	/* the DDS: 4.7 MHz was loaded as 09a02752, and 9.3.0's 32 ns as 3fffffff */
	CHECK(lc584_nco_word(4700000) == 0x09a02752 && lc584_nco_word(NCO_HZ_MAX) == 0x3fffffff);
	CHECK(lc584_nco_word(1000000) == 0x020c49ba && lc584_nco_word(0) == 0);
	/* a word loaded with the oscillator bit clear is lost: the bit comes first, then a wait, then the word */
	lc584_nco_load(&bus, 0x09a02752);
	CHECK(!m.nco_serial && m.nco_word == 0);
	t0 = m.t_ns;
	CHECK(lc584_cal(&bus, &r, 4700000, lc584_delay, &m) == 0 && m.t_ns - t0 >= 10000000u);
	CHECK(m.nco_serial && m.nco_word == 0x09a02752 && m.nco_ctrl == 0);
	CHECK(m.calosc == CALOSC_OSC && r.calosc == CALOSC_OSC);
	t0 = m.t_ns;
	CHECK(lc584_cal(&bus, &r, 10000000, lc584_delay, &m) == 0 && m.nco_word == 0x147ae147 && m.nco_ctrl == 0);
	CHECK(m.t_ns - t0 < 1000000u);			/* no wait when the oscillator runs already */
	CHECK(lc584_cal(&bus, &r, NCO_HZ_MAX + 1, lc584_delay, &m) == -EINVAL && m.nco_word == 0x147ae147);
	/* the CAL BNC bits stay as they are; the DDS forgets its word with the oscillator off */
	CHECK(lc584_calosc(&bus, &r, CALOSC_OSC | CALOSC_BNC(3)) == 0 && m.calosc == 0x70 && m.nco_word == 0x147ae147);
	CHECK(lc584_cal(&bus, &r, 0, lc584_delay, &m) == 0 && m.calosc == 0x60 && r.calosc == 0x60);
	CHECK(!m.nco_serial && m.nco_word == 0);
	CHECK(lc584_cal(&bus, &r, NCO_HZ_MAX, lc584_delay, &m) == 0 && m.calosc == 0x70 && m.nco_word == 0x3fffffff);
	/* never the power shut-down bit, except from its own call, which leaves the shadow alone */
	CHECK(lc584_calosc(&bus, &r, CALOSC_OSC | CALOSC_POWERSD) == -EINVAL && m.calosc == 0x70 && r.calosc == 0x70);
	CHECK(lc584_calosc(&bus, &r, CALOSC_OSC | CALOSC_BUZZER) == 0);
	CHECK(lc584_power_off(&bus, &r) == 0 && m.calosc == (CALOSC_OSC | CALOSC_POWERSD));
	CHECK(r.calosc == (CALOSC_OSC | CALOSC_BUZZER));
	CHECK(m.violations == 1);	/* the mock's guard saw that one write, and no other */
	m.violations = 0;
	CHECK(lc584_calosc(&bus, &r, 0) == 0 && m.calosc == 0);
	CHECK((bus.ctrl & (CTRL_PP1 | CTRL_PP2)) == CTRL_PP1 && (bus.ctrl & CTRL_SER_N) != 0);
	CHECK(m.violations == 0);

	/* _RESET: the front-end latches and the calibrator clear, and the DDS waits for its first frames again */
	bus_acq_reset(&bus, true);
	bus_acq_reset(&bus, false);
	CHECK(m.lc_fe[3] == 0 && m.calosc == 0 && !m.nco_serial);
	r.calosc = 0;
	CHECK(lc584_cal(&bus, &r, 4700000, lc584_delay, &m) == 0 && m.calosc == CALOSC_OSC);
	CHECK(m.nco_serial && m.nco_word == 0x09a02752 && m.nco_ctrl == 0);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* one acquisition of n samples, and every word of it */
static void lc584_acq_check(struct mock9304 *m, struct lc584_regs *r, uint32_t n)
{
	static uint16_t got[256];
	struct lc584_acq_info ai;
	uint32_t back, k, i, cnt, bad;
	uint64_t t0;
	uint8_t add[4];
	int ch, lo, hi, want;

	for (ch = 0; ch < 4; ch++)
		for (i = 0; i < MOCK_LBUF_WORDS; i++)
			m->lbuf[ch][i] = 0x5a5a;
	CHECK(lc584_acq(&bus, r, n, 0, lc584_delay, m, &ai) == 0);
	CHECK(r->n == n && r->seglen == (n + 63) / 64 + 3);
	CHECK(!m->lc_run && ai.mtb_st == 0xfa);
	CHECK(ai.stop == (m->lc_samples / 64) % r->seglen);
	/* the record ends 43 samples or more before the stop block, as on the instrument */
	back = r->post * 64u + r->delay - 21;
	CHECK(back >= n + 43 && back <= (r->seglen - 1u) * 64);
	CHECK(ai.skip != 0 && ai.skip == 64 - back % 64);
	CHECK(ai.rs == (ai.stop + r->seglen - (back + 63) / 64) % r->seglen);
	t0 = m->lc_samples / 64 * 64 - back;
	for (ch = 0; ch < 4; ch++) {
		lo = 127;
		hi = -128;
		for (bad = 0, k = 0; k < n; k += cnt) {
			cnt = n - k < 256 ? n - k : 256;
			if (lc584_buf_read(&bus, ch, k, got, cnt) != 0)
				bad++;
			for (i = 0; i < cnt; i++) {
				want = mock_lc584_code(ch, t0 + k + i);
				if (got[i] != (uint16_t)((uint8_t)want << 8))
					bad++;
				lo = want < lo ? want : lo;
				hi = want > hi ? want : hi;
			}
		}
		CHECK(bad == 0);
		CHECK(ai.min[ch] == lo && ai.max[ch] == hi);
		CHECK(m->lbuf[ch][n] == 0x5a5a && m->lbuf[ch][MOCK_LBUF_WORDS - 1] == 0x5a5a);	/* n words, no more */
	}
	for (i = 0; i < 4; i++)
		CHECK(bus_read8(&bus, LC584_MTC428 + MTC428_BUF_ADD + i, &add[i]) == 0);
	CHECK(((uint32_t)add[0] << 24 | (uint32_t)add[1] << 16 | (uint32_t)add[2] << 8 | add[3]) == 2 * n);
}

/*
 * BBB 2026-12-13: 10000 samples at 100 MS/s came out with stop block 0x54, read start 0x56 and 13 samples skipped,
 * in exactly 10000 buffer words from word 0.
 */
void test_lc584_acq(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct lc584_acq_info ai;

	lc584_setup(&m, &port);
	memset(&ai, 0, sizeof(ai));
	memset(&r, 0x5a, sizeof(r));				/* lc584_init sets what the acquisition needs, */
	memset(r.trim, 0, sizeof(r.trim));			/* besides the calibration */
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_acq_transfer(&bus, &r, &ai) == -EINVAL);	/* nothing acquired */
	CHECK(lc584_acq_arm(&bus, &r, LC584_ACQ_MIN - 1) == -EINVAL);
	CHECK(lc584_acq_arm(&bus, &r, lc584_acq_max(&r) + 1) == -EINVAL);
	CHECK(!m.lc_run);

	lc584_acq_check(&m, &r, 10000);
	CHECK(r.seglen == 160 && r.pre == 79 && r.post == 80 && r.delay == 5000);
	CHECK(m.mcg[2] == MCG_FD_40 && m.lc_period_ps == 10000);
	lc584_acq_check(&m, &r, 40000);			/* three scan counts */
	lc584_acq_check(&m, &r, LC584_ACQ_MIN);
	lc584_acq_check(&m, &r, 2 * (33 * 64 + 21));	/* the trigger point moves by one to keep the skip off 0 */
	CHECK(r.delay == 33 * 64 + 22);

	/* stopped by hand, late: the ring has gone round many times */
	CHECK(lc584_acq_arm(&bus, &r, 1000) == 0);
	CHECK(m.lc_run);
	lc584_delay(&m, 777);
	CHECK(lc584_acq_stop(&bus, &r, &ai) == 0 && lc584_acq_transfer(&bus, &r, &ai) == 0);
	CHECK((uint8_t)(m.lbuf[2][0] >> 8) ==
	    (uint8_t)mock_lc584_code(2, m.lc_samples / 64 * 64 - (r.post * 64u + r.delay - 21)));

	/* the MCG426 with the 500 ps base period: the other divider code, the same 10 ns */
	m.lc_s2edge = false;
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	lc584_acq_check(&m, &r, 10000);
	CHECK(m.mcg[2] == MCG_FD_20 && m.lc_period_ps == 10000);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/*
 * The hardware trigger: what lc584_trig_set() writes for an edge, and that the record and ai->pos land on the event
 * the mock triggered on, for trigger points over the whole record and other sample rates.
 */
void test_lc584_trig(void)
{
	static const struct { uint32_t n, delay, div; } geo[] = {
		{ 1072, 536, 40 }, { 1072, 0, 40 }, { 1072, 107, 40 }, { 1072, 1072, 40 }, { 10000, 5000, 40 },
		{ 1000, 500, 2 }, { 2000, 400, 5 }, { 10000, 5000, 400 },
	};
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct lc584_acq_info ai;
	unsigned i, j, k, bad;
	uint64_t first;
	uint8_t st = 0;

	lc584_setup(&m, &port);
	memset(&ai, 0, sizeof(ai));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_acq_arm_trig(&bus, &r, 1072, 536) == -EINVAL);		/* no trigger set */
	CHECK(r.trig_skew_ps == LC584_TRIG_SKEW_PS);
	r.trig_skew_ps = 0;							/* the mock has none */
	CHECK(lc584_trig_code(&r, 1, 0) == 8192 && lc584_trig_code(&r, 1, -3) == 5192 &&
	    lc584_trig_code(&r, 1, 9) == LDAC_CODE_MAX - 1 && lc584_trig_code(&r, 1, -9) == 0);
	/* an input's own line: 1.05 x the level set + 0.13 divisions acts */
	CHECK(lc584_level_set(&r, 1, 1.05f, 0.13f, 0.34f) == 0 && lc584_trig_code(&r, 1, 0.13f) == 8192);
	CHECK(lc584_trig_code(&r, 1, 2.23f) == 10192 && lc584_trig_code(&r, 1, -1.97f) == 6192 && lc584_trig_code(&r, 0, 2) == 10192);
	CHECK(lc584_trig_code(&r, 1, 9) == LDAC_CODE_MAX - 1 && lc584_trig_code(&r, 1, -9) == 0 && lc584_trig_code(&r, 3, 1) == 9192);
	CHECK(lc584_level_set(&r, 1, 0, 0, 0) == -EINVAL && lc584_level_set(&r, 1, 1, 1.1f, 0) == -EINVAL &&
	    lc584_level_set(&r, 4, 1, 0, 0) == -EINVAL && lc584_level_set(&r, 1, NAN, 0, 0) == -EINVAL &&
	    lc584_level_set(&r, 1, 1, 0, -0.1f) == -EINVAL && lc584_level_set(&r, 1, 1, 0, NAN) == -EINVAL && r.level[1].scale == 1.05f);
	/* an edge: the comparator turns half its hysteresis beyond the threshold, which is that much before the level */
	CHECK(r.smart.type == LSM_EDGE && lc584_level_hyst(&r, 1) == 0.34f && lc584_level_hyst(&r, 0) == LC584_HYST_DIV);
	CHECK(lc584_two_levels(&r, 1, false, LTC_DC, 1, 3) == lc584_trig_code(&r, 1, 0.66f) &&
	    lc584_two_levels(&r, 1, true, LTC_DC, 1, 3) == lc584_trig_code(&r, 1, 1.34f));
	CHECK(lc584_two_levels(&r, 0, false, LTC_HF, 1, 3) == 9192 && lc584_two_levels(&r, 0, false, LTC_AC, 1, 3) == 8892);
	CHECK(lc584_two_levels(&r, 0, false, LTC_DC, 1, 3) == 8892 && lc584_two_levels(&r, 0, true, LTC_DC, 1, 3) == 9492);
	CHECK(lc584_two_levels(&r, 0, true, LTC_DC, 9, 3) == LDAC_CODE_MAX - 1 && lc584_two_levels(&r, 0, false, LTC_DC, -9, 3) == 0);
	r.level[1].scale = 7;				/* a wrong value in a file: the nominal line */
	CHECK(lc584_trig_code(&r, 1, 1) == 9192 && lc584_level_hyst(&r, 1) == LC584_HYST_DIV);
	CHECK(lc584_trig_set(&bus, &r, 2, true, LTC_HFREJ, 0x1234, lc584_delay, &m) == 0);
	CHECK(m.lc_fe[2] == (LFE_NORMAL(2) | LFE_TRIG) && !(m.lc_fe[0] & LFE_TRIG));
	CHECK(memcmp(m.lc_trctl, "\x03\x02\x03\x02\x03\x38\x03\x02\x03\x02", 10) == 0 && m.lc_trtv == 0xa0);
	CHECK(m.lc_dac[1][3] == 0x1234 && m.lc_dac[1][7] == 0x3fff && m.lc_dac[0][3] == 0x3fff && m.lc_dac[2][3] == 0x3fff);
	CHECK(m.lc_dac[1][1] == LDAC_GAIN_NOM && m.lc_dac[2][1] == 0x3fff);	/* gains and the CAL BNC as they were */
	CHECK(memcmp(&m.lmst[0x18], "\x00\x10\x2f\x20\x1e", 5) == 0 && memcmp(&m.lmst[0x10], "\x00\x00\x29\x20\xa7", 5) == 0);
	CHECK(m.lmst[7] == 0x41 && m.lmst[0xf] == 0x20 && m.lmst[0x17] == 0xc0 && m.lmst[0x1f] == 0xff);
	/* AC, LF reject, and HF: AC in the comparator's fast mode, for rising edges of the edge trigger */
	CHECK(lc584_trig_set(&bus, &r, 1, true, LTC_AC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[2] == 0x03 && m.lc_trctl[3] == 0x31);
	CHECK(lc584_trig_set(&bus, &r, 1, false, LTC_LFREJ, 8192, lc584_delay, &m) == 0 && m.lc_trctl[3] == 0x00);
	CHECK(lc584_trig_set(&bus, &r, 1, false, LTC_HF, 8192, lc584_delay, &m) == 0 && m.lc_trctl[2] == 0x03 &&
	    m.lc_trctl[3] == 0x41 && m.lc_trctl[1] == 0x02 && r.trig.cpl == LTC_HF);
	CHECK(lc584_trig_set(&bus, &r, 1, true, LTC_HF, 8192, lc584_delay, &m) == -EINVAL && r.trig.cpl == LTC_HF);
	r.smart.type = LSM_WIDTH;
	CHECK(lc584_trig_set(&bus, &r, 1, false, LTC_HF, 8192, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_trig_set(&bus, &r, 1, false, LTC_DC | LTC_WINDOW, 8192, lc584_delay, &m) == -EINVAL);
	r.smart.type = LSM_EDGE;
	/* a window: the comparator's mode 2, both outputs inverted, the lower level on the trigger DAC, the upper one on the
	 * validate DAC, half the hysteresis inwards; the edge's program, with a hold-off, too */
	k = lc584_two_levels(&r, 2, false, LTC_AC | LTC_WINDOW, -1, 2);
	CHECK(k == 7492 && r.second == 9892);
	CHECK(lc584_trig_set(&bus, &r, 2, false, LTC_AC | LTC_WINDOW, (uint16_t)k, lc584_delay, &m) == 0);
	CHECK(memcmp(m.lc_trctl, "\x03\x02\x03\x02\x03\xb1\x03\x02\x03\x02", 10) == 0);
	CHECK(m.lc_dac[1][3] == 7492 && m.lc_dac[1][4] == 9892 && m.lc_dac[1][7] == 0x3fff && m.lc_dac[1][8] == 0x3fff &&
	    m.lc_dac[0][3] == 0x3fff && m.lc_dac[0][4] == 0x3fff);
	CHECK(memcmp(&m.lmst[0x18], "\x00\x10\x2f\x20\x1e", 5) == 0 && memcmp(&m.lmst[0x10], "\x00\x00\x29\x20\xa7", 5) == 0);
	CHECK(m.lmst[7] == 0x41 && m.lmst[0xf] == 0x20 && m.lmst[0x17] == 0xc0);
	CHECK(lc584_hold_set(&r, 0, 3) == 0 && lc584_trig_set(&bus, &r, 2, false, LTC_DC | LTC_WINDOW, 7492, lc584_delay, &m) == 0);
	CHECK(m.lc_trctl[5] == 0xb2 && m.lmst[0x17] == 0x82 && m.lmst[0x1a] == 0x2b && m.lc_dac[1][4] == 9892);
	CHECK(lc584_hold_set(&r, 0, 0) == 0);
	CHECK(lc584_trig_set(&bus, &r, 2, true, LTC_DC | LTC_WINDOW, 7492, lc584_delay, &m) == -EINVAL &&
	    lc584_trig_set(&bus, &r, 2, false, LTC_HF | LTC_WINDOW, 7492, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_trig_set(&bus, &r, 2, false, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[5] == 0x02 && m.lc_dac[1][4] == 0x3fff);
	CHECK(lc584_trig_off(&bus, &r, lc584_delay, &m) == 0 && m.lc_trctl[5] == 0x02);
	/* the pick-off follows the source, and a front-end change keeps it */
	CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
	CHECK((m.lc_fe[0] & LFE_TRIG) && !(m.lc_fe[2] & LFE_TRIG) && m.lmst[0x19] == 0x01);
	CHECK(lc584_fe_set(&bus, &r, 0, LFE_NORMAL(0) | LFE_BWL_25M, lc584_delay, &m) == 0);
	CHECK(m.lc_fe[0] == (LFE_NORMAL(0) | LFE_BWL_25M | LFE_TRIG) && r.fe[0] == m.lc_fe[0]);
	CHECK(lc584_trig_set(&bus, &r, 6, false, LTC_DC, 0, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_trig_set(&bus, &r, 0, false, 3, 0, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, LDAC_CODE_MAX, lc584_delay, &m) == -EINVAL);

	for (i = 0; i < sizeof(geo) / sizeof(geo[0]); i++) {
		CHECK(lc584_rate_set(&r, geo[i].div) == 0);
		for (j = 0; j < 40; j++) {
			m.lc_trig_ps = 1000 + 7770 * j;
			m.lc_trig_per_ps = 1234560;
			CHECK(lc584_acq_arm_trig(&bus, &r, geo[i].n, geo[i].delay) == 0);
			/* at the fast rates the mock's bus cycles take longer than the record */
			CHECK(lc584_acq_poll(&bus, &st) == 0 && (!lc584_acq_ended(st) || geo[i].div < 40));
			CHECK(geo[i].div < 400 || st == 0x8a);	/* not busy yet is not the end */
			lc584_delay(&m, 50);
			CHECK(lc584_acq_poll(&bus, &st) == 0 && lc584_acq_ended(st));
			CHECK(lc584_acq_take(&bus, &r, &ai) == 0 && ai.trig && !m.lc_run);
			CHECK(lc584_acq_transfer(&bus, &r, &ai) == 0);
			CHECK(ai.pos > r.delay && ai.pos <= r.delay + 1);
			/* sample 0 of the record is the event less pos */
			first = (uint64_t)(m.lc_trig_at - ai.pos + 0.5);
			CHECK(fabs(m.lc_trig_at - ai.pos - (double)first) < 0.03);
			for (bad = 0, st = 0; st < 100; st++)
				bad += (uint8_t)(m.lbuf[1][st] >> 8) != (uint8_t)mock_lc584_code(1, first + st);
			bad += (uint8_t)(m.lbuf[1][geo[i].n - 1] >> 8) != (uint8_t)mock_lc584_code(1, first + geo[i].n - 1);
			CHECK(bad == 0);
		}
	}
	/* post-trigger delay: the record starts that long after the event */
	{
		static const int32_t post[] = { 1, 43, 64, 1000, 5000000 };	/* the last: more blocks than 16 bits */

		CHECK(lc584_rate_set(&r, 40) == 0);
		CHECK(lc584_acq_arm_trig(&bus, &r, 1072, -LC584_POST_MAX - 1) == -EINVAL);
		CHECK(lc584_acq_arm_trig(&bus, &r, 1072, 1073) == -EINVAL);
		for (i = 0; i < 5; i++) {
			m.lc_trig_ps = 54321;
			CHECK(lc584_acq_arm_trig(&bus, &r, 1072, -post[i]) == 0);
			lc584_delay(&m, 100);
			CHECK(lc584_acq_poll(&bus, &st) == 0 && lc584_acq_ended(st));
			CHECK(lc584_acq_take(&bus, &r, &ai) == 0 && lc584_acq_transfer(&bus, &r, &ai) == 0);
			CHECK(ai.pos > r.delay && ai.pos <= r.delay + 1 && r.delay <= -post[i] + 1);
			first = (uint64_t)(m.lc_trig_at - ai.pos + 0.5);
			for (bad = 0, j = 0; j < 1072; j++)
				bad += (uint8_t)(m.lbuf[2][j] >> 8) != (uint8_t)mock_lc584_code(2, first + j);
			CHECK(bad == 0);
		}
	}
	/* the longest record: one MAM424 a path, by its type */
	r.mam_st &= (uint8_t)~MAM_ST_256K;
	CHECK(lc584_acq_max(&r) == LC584_ACQ_MAX_32K && lc584_acq_arm(&bus, &r, LC584_ACQ_MAX) == -EINVAL);
	r.mam_st |= MAM_ST_256K;
	m.lc_mam_256k = true;
	CHECK(lc584_acq_max(&r) == LC584_ACQ_MAX && LC584_ACQ_MAX >= 2048000 + 1024);
	{
		/* one chip to its last block, one block more, and both; stops all round the ring, on each chip and on the seam */
		static const uint32_t len[] = { 1048256, 1048320, LC584_ACQ_MAX };
		unsigned on_b = 0, from_b = 0, seam = 0;

		for (i = 0; i < 3; i++)
			for (k = 0; k < 6; k++) {
				const uint32_t ring = ((len[i] + 63) / 64 + 5) * 64;
				/* the stop block: the event's block + post + 1, here on 0, 1, chip b's 0 and 1, and two others */
				const uint32_t want[] = { 0, 1, 0x4000, 0x4001, 20000, ring / 64 - 1 };
				const uint32_t post = len[i] / 2 / 64 + 2, w = want[k] % (ring / 64);
				uint64_t blk = (uint64_t)w + 3 * (ring / 64) - post;

				m.lc_trig_ps = blk * 64 * 10000 - 300000;
				CHECK(lc584_acq_arm_trig(&bus, &r, len[i], (int32_t)(len[i] / 2)) == 0);
				CHECK((r.seglen > LC584_MAM_CHIP) == (len[i] > 1048256));
				lc584_delay(&m, 200);
				CHECK(lc584_acq_poll(&bus, &st) == 0 && lc584_acq_ended(st));
				CHECK(lc584_acq_take(&bus, &r, &ai) == 0);
				CHECK(ai.stop == m.lc_samples / 64 % r.seglen);
				CHECK(lc584_acq_transfer(&bus, &r, &ai) == 0);
				on_b += ai.stop >= LC584_MAM_CHIP;
				from_b += ai.rs >= LC584_MAM_CHIP;
				seam += ai.stop == LC584_MAM_CHIP || ai.stop == 0;
				first = (uint64_t)(m.lc_trig_at - ai.pos + 0.5);
				for (bad = 0, j = 0; j < len[i]; j++)
					bad += (uint8_t)(m.lbuf[3][j] >> 8) != (uint8_t)mock_lc584_code(3, first + j);
				CHECK(bad == 0);
			}
		CHECK(on_b >= 3 && from_b >= 3 && seam >= 3);
	}
	/* no event, or no source: it waits until it is stopped, and the record is the forced one */
	CHECK(lc584_rate_set(&r, 40) == 0);
	m.lc_trig_ps = 0;
	CHECK(lc584_acq_arm_trig(&bus, &r, 1072, 536) == 0);
	lc584_delay(&m, 50);
	CHECK(lc584_acq_poll(&bus, &st) == 0 && (st & LMTB_ST_WAIT) && !lc584_acq_ended(st));
	CHECK(lc584_acq_stop(&bus, &r, &ai) == 0 && !ai.trig && lc584_acq_transfer(&bus, &r, &ai) == 0);
	CHECK(lc584_trig_off(&bus, &r, lc584_delay, &m) == 0);
	CHECK(!(m.lc_fe[0] & LFE_TRIG) && m.lmst[0x19] == 0 && m.lc_dac[0][3] == 0x3fff);
	m.lc_trig_ps = 1000;
	lc584_acq_check(&m, &r, 10000);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* a hybrid like the instrument's: from 260 counts/V at low codes to 3760 at high ones, 1000 near code 8000 */
static double var_curve(double code, int step)
{
	return (step == 1 ? 1.0 : step == 2 ? 1.98 : 4.95) * 260 * exp(log(3760 / 260.0) / (1 + exp(-(code - 8000) / 1350)));
}

/* VAR: the path of each V/div, the code of its sensitivity, the table's values, the limits, the DACs */
void test_lc584_var(void)
{
	static const int steps[] = { 1, 2, 5 };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct lc584_vcal v;
	double vd, s, worst = 0;
	unsigned code, i;
	int k, range, j;

	lc584_setup(&m, &port);
	memset(&r, 0, sizeof(r));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_var_point(&r, 0, 0.7, CPL_DC1M, &range, &v) == -ENODATA);		/* no data yet */
	for (k = 0; k < 4; k++) {
		CHECK(lc584_var_att(&r, k, 9.85, 97.0) == 0);
		for (i = 0; i < 3; i++)
			for (code = 3072; code <= 13312; code += 1024)
				CHECK(lc584_var_add(&r, k, steps[i], code, var_curve(code, steps[i]), 9000 - code / 40.0,
				    -6.2e-5) == 0);
		for (j = 0; j < LC584_RANGES; j++)
			r.vcal[k][j] = (struct lc584_vcal){ .gain = (uint16_t)(1000 + j), .zero = 8000, .per_div = -50,
				.valid = true };
	}
	CHECK(lc584_var_att(&r, 0, 0.5, 97) == -EINVAL && lc584_var_att(&r, 4, 9.85, 97) == -EINVAL);
	CHECK(lc584_var_add(&r, 0, 1, 13312, 4000, 9000, -6e-5) == -EINVAL);	/* not above the last code */
	CHECK(lc584_var_add(&r, 0, 1, 14000, 3000, 9000, -6e-5) == -EINVAL);	/* sensitivity falls */
	CHECK(lc584_var_add(&r, 0, 3, 14000, 4000, 9000, -6e-5) == -EINVAL && lc584_var_add(&r, 0, 1, 14000, 4000,
	    9000, 6e-5) == -EINVAL);
	/* the values of the table are its entries */
	CHECK(lc584_var_point(&r, 1, 0.5, CPL_DC1M, &range, &v) == 0 && range == M93_RANGE_MIN + 7 && v.gain == 1007);
	CHECK(lc584_var_point(&r, 1, 0.002, CPL_DC1M, &range, &v) == 0 && range == M93_RANGE_MIN && v.gain == 1000);
	CHECK(lc584_var_point(&r, 1, 5.0, CPL_DC1M, &range, &v) == 0 && range == M93_RANGE_MAX && v.gain == 1010);
	/* any other: the path of the table's setting below, the code of 32 counts a division */
	for (vd = 0.00201; vd < 10; vd *= 1.0137) {
		const int jj = vd < 0.005 ? 0 : vd < 0.01 ? 1 : vd < 0.1 ? 2 : vd < 1 ? 5 : 8;
		const double att = vd < 0.1 ? 1 : vd < 1 ? 9.85 : 97.0, want = LC584_COUNTS_PER_DIV * att / vd;
		const int st = vd < 0.005 ? 5 : vd < 0.01 ? 2 : 1;

		if (lc584_var_point(&r, 2, vd, CPL_DC1M, &range, &v) != 0) {
			CHECK(0);
			continue;
		}
		CHECK(range >= M93_RANGE_MIN + jj && (lc584_fe_word(2, range, CPL_DC1M, 0) & LFE_ATT1M_100) ==
		    (lc584_fe_word(2, M93_RANGE_MIN + jj, CPL_DC1M, 0) & LFE_ATT1M_100));
		s = var_curve(v.gain, st);
		/* one code is 0.03 % at most here; the cubic between knots 1024 apart on this smooth curve, 0.5 % */
		if (fabs(s / want - 1) > worst)
			worst = fabs(s / want - 1);
		CHECK(fabs(v.zero - (9000 - v.gain / 40.0)) <= 1.0);
		CHECK(fabs(v.per_div - LC584_COUNTS_PER_DIV / (-6.2e-5 * want)) < 0.01 * fabs(v.per_div));
	}
	CHECK(worst < 0.005);
	/* 10 V: /100, x1; beyond the ends: refused */
	CHECK(lc584_var_point(&r, 0, 10.0, CPL_DC1M, &range, &v) == 0 && range == M93_RANGE_MAX + 1 &&
	    (lc584_fe_word(0, range, CPL_DC1M, 0) & LFE_ATT1M_100) == LFE_ATT1M_100);
	CHECK(lc584_var_point(&r, 0, 10.5, CPL_DC1M, &range, &v) == -EINVAL && lc584_var_point(&r, 0, 0.0019, CPL_DC1M, &range, &v) ==
	    -EINVAL);
	CHECK(lc584_var_point(&r, 0, 0.0999, CPL_DC1M, &range, &v) == 0 && lc584_var_point(&r, 0, 0.051, CPL_DC1M, &range, &v) == 0);
	r.var[0].att[1] = 50;		/* 10 V would need 160 counts/V: below the first knot */
	CHECK(lc584_var_point(&r, 0, 10.0, CPL_DC1M, &range, &v) == -ENODATA);
	/* the DACs and the front end */
	CHECK(lc584_vert_var(&bus, &r, 1, 0.7, CPL_DC1M, 0.5f, 0, lc584_delay, &m) == 0);
	CHECK(lc584_var_point(&r, 1, 0.7, CPL_DC1M, &range, &v) == 0);
	CHECK(m.lc_dac[0][LDAC_GAIN(1)] == v.gain && r.fe[1] == m.lc_fe[1] && r.fe[1] == lc584_fe_word(1, range, CPL_DC1M, 0));
	CHECK(fabsf(r.vdiv[1] - 0.7f) < 1e-6f && r.range[1] == M93_RANGE_MIN + 7 && fabsf(r.offset_div[1] - 0.5f) < 0.02f);
	CHECK(lc584_vert_var(&bus, &r, 1, 0.5, CPL_DC1M, 0, 0, lc584_delay, &m) == 0 && r.gain[1] == 1007 &&
	    fabsf(r.vdiv[1] - 0.5f) < 1e-6f);
	CHECK(lc584_vert_var(&bus, &r, 1, 10.0, CPL_DC1M, 0, 0, lc584_delay, &m) == 0 && r.range[1] == M93_RANGE_MAX);
	CHECK(lc584_vert_var(&bus, &r, 1, 0.7, CPL_DC1M, 0, LFE_DC, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 3, CPL_DC1M, 0, 0, lc584_delay, &m) == 0 &&
	    fabsf(r.vdiv[1] - 0.02f) < 1e-6f);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/*
 * Peak detect and the histogram: the record of the acquisition ai, whose first sample is `first`, again with columns of
 * width samples and the counts of hn samples from h0 on, 0: none. Both are of all the samples, each in one column, and the
 * record in the buffer memory is as before.
 */
static void peaks_check(struct mock9304 *m, struct lc584_regs *r, struct lc584_acq_info ai, uint64_t first, uint32_t width,
    uint8_t inputs, uint32_t h0, uint32_t hn)
{
	static uint32_t counts[4 * 256 + 1], want[256];
	const struct lc584_hist h = { inputs, h0, hn, counts };
	static int8_t out[4 * 2 * 3100], got[3100];
	const struct lc584_acq_info was = ai;
	struct lc584_peaks p = { inputs, width, 1, out };
	unsigned k, n = 0, j, i, bad = 0, c, count;
	uint8_t rec[4];

	while (p.count * width / r->comb < r->n)
		p.count++;
	count = p.count;
	memset(out, 0x55, sizeof(out));
	for (k = 0; k < 4; k++)
		memset(m->lbuf[k], 0x5a, sizeof(got) * 2);
	memset(counts, 0x55, sizeof(counts));
	CHECK(lc584_acq_transfer_find(&bus, r, &ai, &p, hn != 0 ? &h : NULL) == 0);
	CHECK(memcmp(ai.min, was.min, 4) == 0 && memcmp(ai.max, was.max, 4) == 0 && ai.pos == was.pos);
	for (k = 0; k < 4; k++) {
		if (!(inputs & (1u << k)) || (c = lc584_in_recs(r, (int)k, rec)) == 0)
			continue;
		for (j = 0; j < count; j++) {
			int lo = 127, hi = -128;

			for (i = j * width / c * c; i < (j + 1) * width / c * c && i < r->n * c; i++) {
				const int v = mock_lc584_code(LC584_FE_REC((int)k), first + i);

				lo = v < lo ? v : lo;
				hi = v > hi ? v : hi;
			}
			bad += out[2 * (n * count + j)] != lo || out[2 * (n * count + j) + 1] != hi;
		}
		CHECK(lc584_in_read(&bus, r, (int)k, 0, got, 3000, 1, false) == 0);
		for (i = 0; i < 3000; i++)
			bad += got[i] != mock_lc584_code(LC584_FE_REC((int)k), first + i);
		memset(want, 0, sizeof(want));
		for (i = h0 / c * c; hn != 0 && i < (h0 + hn) / c * c && i < r->n * c; i++)
			want[mock_lc584_code(LC584_FE_REC((int)k), first + i) + 128]++;
		if (hn != 0)
			bad += memcmp(want, counts + 256 * n, sizeof(want)) != 0;
		n++;
	}
	CHECK(bad == 0 && n > 0);
	CHECK(counts[hn != 0 ? 256 * n : 0] == 0x55555555);
	CHECK(out[2 * n * count] == 0x55);			/* and no more */
}

/* the crossings of an input in the mock's buffer memory by a look at every sample; as lc584_crossings() */
static unsigned cross_soft(const struct mock9304 *m, const struct lc584_regs *r, const struct lc584_cross *x, int k, uint32_t *at)
{
	uint8_t rec[4];
	const unsigned c = lc584_in_recs(r, k, rec);
	const uint32_t h0 = x->first / c, end = (x->first + x->n) / c, h1 = end < r->n ? end : r->n;
	const float lv = x->level[k], half = x->hyst[k] / 2;
	uint32_t i, last = 0;
	unsigned n = 0, j;
	int side = 0, s;

#define Y(d, p)	((float)(int8_t)(m->lbuf[rec[d]][p] >> 8))
	for (i = h0; i < h1 && n < x->max; i++) {
		if (i > h0 && (Y(0, i) >= lv) != (Y(0, i - 1) >= lv))
			last = i;
		s = Y(0, i) >= lv + half && Y(0, i) >= lv ? 1 : Y(0, i) < lv - half ? -1 : 0;
		if (s == 0 || s == side)
			continue;
		if (side != 0) {
			float a = 0, b = 0;

			for (j = 0; j < c; j++) {
				const float y0 = Y(j, last - 1), y1 = j + 1 < c ? Y(j + 1, last - 1) : Y(0, last);

				if ((y0 >= lv) != (s > 0) && (y1 >= lv) == (s > 0)) {
					a = (float)j;
					b = (lv - y0) / (y1 - y0);
				}
			}
			at[n++] = (uint32_t)((((float)0 + a + b) * LC584_CROSS_FRAC) + 0.5f) + (last - 1) * c * LC584_CROSS_FRAC +
			    (s > 0 ? LC584_CROSS_UP : 0);
		}
		side = s;
	}
#undef Y
	return n;
}

/* the crossings of levels: slow and fast signals, noise that fills the lists, parts of the record, all numbers of digitizers */
void test_lc584_cross(void)
{
	static const uint8_t masks[] = { 0xf, 0x5, 0x2 };
	static struct lc584_cross x;
	static uint32_t want[LC584_CROSS_MAX];
	static struct mock9304 m;
	static struct lc584_regs r;
	struct bus_port port;
	struct model_info mi;
	struct lc584_acq_info ai;
	unsigned a, t, k, i, bad = 0, total = 0, again = 0, ends = 0, full = 0, none = 0;
	uint32_t rnd = 584;
	uint8_t rec[4];

	lc584_setup(&m, &port);
	m.lc_mam_256k = true;
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	r.mam_st |= MAM_ST_256K;
	for (a = 0; a < sizeof(masks); a++) {
		CHECK(lc584_use(&bus, &r, masks[a], lc584_delay, &m) == 0 && lc584_period_set(&r, 1000) == 0);
		CHECK(lc584_acq(&bus, &r, 60000 * r.comb, 0, lc584_delay, &m, &ai) == 0 && r.n >= 60000);
		for (t = 0; t < 40; t++) {
			/* a signal an input, seen by its digitizers in turn: from 3 samples a period to one in ten records */
			for (k = 0; k < 4; k++) {
				const unsigned c = lc584_in_recs(&r, (int)k, rec);
				const double per = 3 * pow(2.2, (t * 7 + k * 5) % 16), ph = (t * 13 + k * 3) % 10 / 10.0;
				const int noise = (t + k) % 4 * 6, shape = (t / 4 + k) % 4;

				for (i = 0; c != 0 && i < r.n * c; i++) {
					double p = i / per + ph, y;
					const float amp = shape == 3 ? 0 : 60;

					p -= floor(p);
					y = shape == 0 ? sin(2 * M_PI * p) : shape == 1 ? (p < 0.3 ? 1 : -1) : fabs(4 * p - 2) - 1;
					rnd = rnd * 1103515245u + 12345u;
					y = y * amp + (noise != 0 ? (int)((rnd >> 16) % (2 * noise + 1)) - noise : 0);
					m.lbuf[rec[i % c]][i / c] = (uint16_t)((uint8_t)(int8_t)lrint(y) << 8);
				}
				x.level[k] = (float)((int)(t * 11 + k * 7) % 40 - 20) / (t % 3 + 1.0f);
				x.hyst[k] = t % 5 == 4 ? 0 : (float)(t % 5) * 5.3f;
			}
			x.inputs = t % 4 == 3 ? masks[a] & 0x6 : 0xf;
			x.first = t % 3 == 0 ? 0 : 137 * t;
			x.n = t % 5 == 0 ? 60000 * r.comb : 1000 * (t + 1);
			x.max = t % 6 == 5 ? 7 : t % 6 == 4 ? 1 : LC584_CROSS_MAX;
			m.lc_mnx_null = t & 1;
			CHECK(lc584_crossings(&bus, &r, &x) == 0 && x.odd == 0 && x.scans > 0);
			again += x.again;
			ends += x.ends;
			for (k = 0; k < 4; k++) {
				const bool in = (x.inputs & (1u << k)) && lc584_in_recs(&r, (int)k, rec) != 0;
				const unsigned n = in ? cross_soft(&m, &r, &x, (int)k, want) : 0;

				bad += n != x.count[k] || memcmp(want, x.at[k], n * sizeof(want[0])) != 0;
				total += n;
				full += n == LC584_CROSS_MAX;
				none += in && n == 0;
			}
		}
		/* the record can still be read, and the next transfer finds its extremes */
		CHECK(lc584_acq(&bus, &r, 3000, 0, lc584_delay, &m, &ai) == 0 && m.mtc_left == 0);
	}
	CHECK(bad == 0 && total > 10000 && again > 5 && ends > 0 && full > 20 && none > 5);
	/* levels out of the ADC's range are never crossed; nothing to look at */
	x = (struct lc584_cross){ .inputs = 2, .first = 0, .n = 1000, .max = 10, .level = { 0, 127 }, .hyst = { 0, 1 } };
	CHECK(lc584_crossings(&bus, &r, &x) == 0 && x.count[1] == 0 && x.scans == 0);
	x.level[1] = -128;
	CHECK(lc584_crossings(&bus, &r, &x) == 0 && x.count[1] == 0 && x.scans == 0);
	x.n = 1;
	CHECK(lc584_crossings(&bus, &r, &x) == -EINVAL);
	x.n = 1000;
	x.max = LC584_CROSS_MAX + 1;
	CHECK(lc584_crossings(&bus, &r, &x) == -EINVAL);
	CHECK(m.violations == 0);
	/* a search that fails at any point leaves nothing behind that stops the next record */
	CHECK(lc584_use(&bus, &r, 0xf, lc584_delay, &m) == 0 && lc584_period_set(&r, 1000) == 0);
	x = (struct lc584_cross){ .inputs = 0xf, .first = 0, .n = 3000, .max = LC584_CROSS_MAX, .hyst = { 9, 9, 9, 9 } };
	for (k = 1, again = 0; k < 5000; k += 1 + k / 16) {
		int rv;

		CHECK(lc584_acq(&bus, &r, 3000, 0, lc584_delay, &m, &ai) == 0 && m.mtc_left == 0);
		for (t = 0; t < 4; t++)
			for (i = 0; i < r.n; i++)
				m.lbuf[t][i] = i / (1 + 40 * t) % 2 ? 0x3000 : 0xd000;
		m.lc_fail = k;
		rv = lc584_crossings(&bus, &r, &x);
		again += x.again;
		CHECK(rv == (m.lc_fail == 0 ? -EIO : 0));
		if (rv == 0)
			break;
	}
	CHECK(k > 50 && k < 5000 && again > 5);
	m.lc_fail = 0;
	CHECK(lc584_acq(&bus, &r, 3000, 0, lc584_delay, &m, &ai) == 0);
	/* a count that something has left behind: no transfer works, until lc584_init() */
	m.mtc_left = m.mtc[5] = 200;
	CHECK(lc584_acq(&bus, &r, 3000, 0, lc584_delay, &m, &ai) == -EIO);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0 && m.mtc_left == 0);
	CHECK(lc584_acq(&bus, &r, 3000, 0, lc584_delay, &m, &ai) == 0);
	mock9304_free(&m);
}

/*
 * Channel use: for every choice of inputs the mock follows the path word, digitizerInSel, the front-end outputs and the
 * interleave clock to what each digitizer samples when, so a merged record is the input's own samples in order.
 */
void test_lc584_use(void)
{
	static const uint8_t masks[] = { 0x1, 0x3, 0x2, 0x5, 0xf, 0x4, 0x9, 0x8, 0x6, 0xa, 0xc, 0xf };
	static const uint32_t periods[] = { 125, 250, 500, 1000, 10000, 100000 };
	static const unsigned decims[] = { 1, 2, 3, 4, 5, 6, 8, 10 };
	static int8_t got[3100];
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct lc584_acq_info ai;
	static uint32_t want[4 * 256];
	unsigned a, p, d, j, bad;
	unsigned set;
	uint8_t st = 0, rec[4];
	uint64_t first;
	int k, mark;

	lc584_setup(&m, &port);
	m.lc_mam_256k = true;
	memset(&ai, 0, sizeof(ai));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	r.mam_st |= MAM_ST_256K;
	r.trig_skew_ps = 0;
	/* digitizer 2 (ch3's own) lies 8 steps low against digitizer 1, and an ADC of digitizer 4 needs 5 more at 8 GS/s */
	r.trim[2] = (struct lc584_trim){ .gain = { 0x210, 0x210, 0x210, 0x210 }, .offset = { 0x201, 0x202, 0x203, 0x204 },
	    .valid = true };
	r.ref_offset[LC584_FE_REC(2)] = -8;
	r.ilv[LC584_ILV_1FF].offset[3][1] = 5;
	r.trims_known = false;
	CHECK(lc584_trig_set(&bus, &r, 3, false, LTC_DC, 8192, lc584_delay, &m) == 0);
	CHECK(lc584_late_set(&r, 4, 0, 0) == -EINVAL && lc584_late_set(&r, -1, 0, 0) == -EINVAL &&
	    lc584_late_set(&r, 0, LC584_ILVS + 1, 0) == -EINVAL && lc584_late_set(&r, 0, 0, LC584_LATE_MAX_PS + 1) == -EINVAL &&
	    lc584_late_set(&r, 0, 0, -LC584_LATE_MAX_PS - 1) == -EINVAL && r.late[0][0] == 0);
	CHECK(lc584_use(&bus, &r, 0, lc584_delay, &m) == -EINVAL && lc584_use(&bus, &r, 7, lc584_delay, &m) == -EINVAL);
	for (a = 0; a < sizeof(masks); a++) {
		CHECK(lc584_use(&bus, &r, masks[a], lc584_delay, &m) == 0);
		CHECK(r.comb == (masks[a] == 0xf ? 1 : (masks[a] & (masks[a] - 1)) ? 2 : 4));
		CHECK(lc584_acq_max(&r) == (r.comb == 1 ? LC584_ACQ_MAX : (LC584_ACQ_MAX - 1) * r.comb));
		CHECK((m.lc_fe[3] & LFE_TRIG) && r.fe[3] == m.lc_fe[3]);	/* the trigger source, acquired or not */
		for (p = 0; p < sizeof(periods) / sizeof(periods[0]); p++) {
			const uint32_t n = 3000 + 7 * p, delay = n / 3 + p;

			if (periods[p] * r.comb < 500) {
				CHECK(lc584_period_set(&r, periods[p]) == -EINVAL);
				continue;
			}
			CHECK(lc584_period_set(&r, periods[p]) == 0 && lc584_period_ps(&r) == periods[p]);
			/* the trigger's mark is later by its input's time for this use and rate, and by no other's */
			set = r.comb == 1 ? (periods[p] == 500 ? LC584_ILV_4F : LC584_ILVS) :
			    r.comb == 2 ? (periods[p] == 250 ? LC584_ILV_2F : LC584_ILV_2) :
			    periods[p] == 125 ? LC584_ILV_1FF : periods[p] == 250 ? LC584_ILV_1F : LC584_ILV_1;
			for (j = 0; j < 4 * (LC584_ILVS + 1); j++)
				CHECK(lc584_late_set(&r, (int)(j / (LC584_ILVS + 1)), j % (LC584_ILVS + 1), 1700) == 0);
			mark = (int)(a * 170) - 850;
			CHECK(lc584_late_set(&r, 3, set, mark) == 0);
			for (j = 0; j < 5; j++) {
				m.lc_trig_ps = 1000 + 3310 * j;
				m.lc_trig_per_ps = 1234560;
				CHECK(lc584_acq_arm_trig(&bus, &r, n, (int64_t)delay) == 0);
				CHECK(m.lc_in_ps == periods[p] && m.lc_comb == r.comb);
				lc584_delay(&m, 50);
				CHECK(lc584_acq_poll(&bus, &st) == 0 && lc584_acq_ended(st));
				CHECK(lc584_acq_take(&bus, &r, &ai) == 0 && lc584_acq_transfer(&bus, &r, &ai) == 0);
				/* the trigger within the digitizers' turn */
				CHECK(ai.pos > (double)delay - r.comb && ai.pos <= delay + r.comb);
				first = (uint64_t)(m.lc_trig_at + (double)mark / periods[p] - ai.pos + 0.5);
				CHECK(fabs(m.lc_trig_at + (double)mark / periods[p] - ai.pos - (double)first) < 0.09 &&
				    first % r.comb == 0);
				for (k = 0; k < 4; k++) {
					const unsigned c = lc584_in_recs(&r, k, rec);

					if (!(masks[a] & (1u << k))) {
						CHECK(c == 0 && lc584_in_read(&bus, &r, k, 0, got, 10, 1, false) == -EINVAL);
						continue;
					}
					CHECK(c == r.comb);
					for (d = 0; d < sizeof(decims) / sizeof(decims[0]); d++) {
						const unsigned at = (j * 3 + d) % 7, pts = (n - at) / decims[d];
						unsigned i;

						CHECK(lc584_in_read(&bus, &r, k, at, got, pts, decims[d], d & 1) == 0);
						for (bad = 0, i = 0; i < pts; i++)
							bad += got[i] != mock_lc584_code(LC584_FE_REC(k), first + at + i * decims[d]);
						CHECK(bad == 0);
					}
				}
				/* columns of a turn of the digitizers up to nearly the record, whole turns or not */
				/* and a part of it, from the start, to the end, across and at the ends of columns, or none */
				{
					const uint32_t w = r.comb + j + (j == 4 ? 990 : j == 3 ? 100 : 0);
					const uint32_t part[5][2] = { { 0, 1000 }, { 1234, n }, { 0, 0 }, { w * 3, w * 7 }, { w + 7, 1500 } };

					peaks_check(&m, &r, ai, first, w, j & 1 ? 0xf : masks[a], part[j][0], part[j][1]);
				}
			}
		}
		{
			const struct lc584_peaks thin = { 0xf, r.comb - 1, 1, got }, late = { 0xf, 1000, 5, got };

			CHECK(lc584_acq_transfer_find(&bus, &r, &ai, &thin, NULL) == -EINVAL);
			CHECK(lc584_acq_transfer_find(&bus, &r, &ai, &late, NULL) == -EINVAL);
			CHECK(lc584_acq_transfer_find(&bus, &r, &ai, NULL, &(struct lc584_hist){ 0xf, 0, 0, want }) == -EINVAL);
			CHECK(lc584_acq_transfer_find(&bus, &r, &ai, NULL, &(struct lc584_hist){ 0xf, 5000, 100, want }) == -EINVAL);
			/* without columns; the last 1000 samples and more than there are */
			CHECK(lc584_acq_transfer_find(&bus, &r, &ai, NULL, &(struct lc584_hist){ masks[a], 2000, 9999, want }) == 0);
			for (bad = 0, k = 0; k < 256; k++)
				bad += want[k];
			CHECK(bad == r.n * r.comb - 2000);
		}
		/* the front ends keep the switchyard's outputs when the vertical settings change */
		for (k = 0; k < 4; k++)
			CHECK(lc584_fe_set(&bus, &r, k, lc584_fe_word(k, M93_RANGE_MIN + 6, CPL_DC1M, 0), lc584_delay, &m) == 0);
		CHECK(lc584_acq(&bus, &r, 1000, 0, lc584_delay, &m, &ai) == 0);
	}
	/* trims: digitizer 3's own at rest, those of the set and of the input's own digitizer at 8 GS/s on ch3 */
	{
		const uint16_t mid[4] = { 0x200, 0x200, 0x200, 0x200 }, off3[4] = { 0x1f8, 0x1fd, 0x1f8, 0x1f8 };
		const uint16_t off[4] = { 0x201, 0x202, 0x203, 0x204 }, g[4] = { 0x210, 0x210, 0x210, 0x210 };
		uint8_t want[10];

		memcpy(want, m.lc_di[2], 10);
		CHECK(lc584_di_trim(&bus, 2, g, off) == 0 && memcmp(want, m.lc_di[2], 10) == 0);
		CHECK(m.lc_delay[0][0] == 90 && m.lc_delay[1][7] == 90);
		CHECK(lc584_use(&bus, &r, 0x4, lc584_delay, &m) == 0 && lc584_period_set(&r, 125) == 0);
		CHECK(lc584_acq(&bus, &r, 1000, 0, lc584_delay, &m, &ai) == 0);
		memcpy(want, m.lc_di[3], 10);
		CHECK(lc584_di_trim(&bus, 3, mid, off3) == 0 && memcmp(want, m.lc_di[3], 10) == 0);
		CHECK(m.lc_delay[0][0] == 62 && m.lc_delay[1][4] == 126);
	}
	memset(r.late, 0, sizeof(r.late));
	/* from the undivided clock back to four inputs: 2 GS/s, and lc584_init from there; the mock watches the order */
	CHECK(lc584_use(&bus, &r, 0xf, lc584_delay, &m) == 0 && lc584_period_ps(&r) == 500);
	CHECK(lc584_acq(&bus, &r, 1000, 0, lc584_delay, &m, &ai) == 0 && m.lc_in_ps == 500);
	CHECK(lc584_use(&bus, &r, 0x2, lc584_delay, &m) == 0 && lc584_period_set(&r, 125) == 0);
	CHECK(lc584_acq(&bus, &r, 1000, 0, lc584_delay, &m, &ai) == 0 && m.lc_in_ps == 125);
	/* the longest record on one input: 8 M, over both MAM chips */
	CHECK(lc584_period_set(&r, 250) == 0);
	m.lc_trig_ps = 1500000000;
	CHECK(lc584_acq_arm_trig(&bus, &r, lc584_acq_max(&r), 4000000) == 0);
	lc584_delay(&m, 10);
	CHECK(lc584_acq_poll(&bus, &st) == 0 && lc584_acq_ended(st));
	CHECK(lc584_acq_take(&bus, &r, &ai) == 0 && lc584_acq_transfer(&bus, &r, &ai) == 0);
	first = (uint64_t)(m.lc_trig_at - ai.pos + 0.5);
	for (bad = 0, j = 0; j < 8380000; j += 419000) {
		CHECK(lc584_in_read(&bus, &r, 1, j, got, 3000, 1, false) == 0);
		for (d = 0; d < 3000; d++)
			bad += got[d] != mock_lc584_code(LC584_FE_REC(1), first + j + d);
	}
	CHECK(bad == 0);
	CHECK(lc584_acq_arm(&bus, &r, lc584_acq_max(&r) + 1) == -EINVAL);
	CHECK(lc584_period_set(&r, 125) == 0 && lc584_acq(&bus, &r, 1000, 0, lc584_delay, &m, &ai) == 0);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0 && r.comb == 1);
	m.lc_trig_ps = 0;
	lc584_acq_check(&m, &r, 1000);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the board's EEPROM: the records up to STd2, delays of code / 1000 ns + unit for up to 10 ns, ten times that up to 100 */
static void std_eeprom(uint8_t *ee)
{
	static const struct { const char *tag; unsigned size; } recs[] = {
		{ "9615-3 S23D", 16 }, { "9614-3 E", 88 }, { "9614-3 D", 192 }, { "9614-3 C", 192 }, { "9614-3 A", 192 },
		{ "9614-3 STd1", 204 }, { "9614-3 STd2", 204 },
	};
	unsigned i, k, j, off = 0x14;		/* the order is not fixed */

	memset(ee, 0xff, 2048);
	memcpy(ee, "9614", 4);
	for (i = 0; i < 7; off += recs[i++].size) {
		memset(ee + off, 0, recs[i].size);
		memcpy(ee + off, recs[i].tag, strlen(recs[i].tag));
		for (k = 0; i >= 5 && k < 24; k++) {
			const uint32_t code = 0x200 + 0x800 * (k % 6);
			union { float f; uint32_t u; } v = {
				.f = (float)((code / 1000.0 + (i - 5) + k / 12 * 0.5) * (k / 6 % 2 ? 10 : 1) * 1e-9) };

			for (j = 0; j < 4; j++) {
				ee[off + 12 + 8 * k + j] = (uint8_t)(code >> 8 * j);
				ee[off + 16 + 8 * k + j] = (uint8_t)(v.u >> 8 * j);
			}
		}
	}
}

/* one of the external input's lines: two points of code and volts */
static void ext_line(uint8_t *p, uint32_t c0, float v0, uint32_t c1, float v1)
{
	const union { float f; uint32_t u; } v[2] = { { v0 }, { v1 } };
	int j;

	for (j = 0; j < 4; j++) {
		p[j] = (uint8_t)(c0 >> 8 * j);
		p[4 + j] = (uint8_t)(v[0].u >> 8 * j);
		p[8 + j] = (uint8_t)(c1 >> 8 * j);
		p[12 + j] = (uint8_t)(v[1].u >> 8 * j);
	}
}

/* the sources that are no channel: the external input by the factory's lines, its divider and its 50 ohm; and the mains */
void test_lc584_ext(void)
{
	/* as a board has them: the threshold of each comparator for a rising and a falling edge */
	static const float zero[2][2] = { { 8122.5f, 8301.6f }, { 8167.0f, 8345.0f } }, k[2][2] = { { 3203.2f, 3209.0f }, { 3170.3f, 3180.5f } };
	static uint8_t ee[LC584_EE_SIZE];
	static struct mock9304 m;
	struct bus_port port;
	static struct lc584_regs r;
	struct model_info mi;
	struct lc584_acq_info ai = { .it = 100, .rt = 50, .mrt = 0x40 };
	unsigned i, bad, code;
	uint8_t *e = NULL;
	double pos[3];
	float v;

	memset(&r, 0, sizeof(r));
	lc584_setup(&m, &port);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	/* 9.3.0's line without a record */
	CHECK(lc584_two_levels(&r, LC584_SRC_EXT, false, LTC_DC, 0, 1) == 8102 && lc584_two_levels(&r, LC584_SRC_EXT, true, LTC_DC, 0, 1) == 8282);
	CHECK(lc584_two_levels(&r, LC584_SRC_EXT, false, LTC_HF, 1, 1) == 11392 && fabsf(lc584_level_hyst(&r, LC584_SRC_EXT) - LC584_EXT_HYST_V) < 1e-6f);
	CHECK(lc584_ext_set(&bus, &r, true, false) == 0 && m.lc_trtv == 0x80);
	CHECK(lc584_two_levels(&r, LC584_SRC_EXT, false, LTC_HF, 5, 1) == 11392 && fabsf(lc584_level_hyst(&r, LC584_SRC_EXT) - 0.14f) < 1e-6f);
	/* the EEPROM's record; an implausible one leaves them */
	std_eeprom(ee);
	CHECK(lc584_std_parse(&r, ee, log_fn, NULL) == 0 && r.std_valid && !r.ext.valid);
	for (i = 0; i + 88 < sizeof(ee) && e == NULL; i++)
		e = memcmp(ee + i, "9614-3 E", 8) == 0 ? ee + i : NULL;
	CHECK(e != NULL);
	if (e == NULL)
		return;
	ext_line(e + 12, 0, 0, 0, 0);
	{
		const union { float f; uint32_t u; } path = { 10.367e-9f }, att = { 5.37825f };

		for (i = 0; i < 4; i++) {
			e[12 + i] = (uint8_t)(path.u >> 8 * i);
			e[20 + i] = (uint8_t)(att.u >> 8 * i);
		}
	}
	for (i = 0; i < 4; i++)
		ext_line(e + 24 + 16 * i, 5632, (5632 - zero[i / 2][i % 2]) / k[i / 2][i % 2], 10752, (10752 - zero[i / 2][i % 2]) / k[i / 2][i % 2]);
	e[24 + 7] ^= 0x80;				/* a sign */
	CHECK(lc584_std_parse(&r, ee, log_fn, NULL) == 0 && !r.ext.valid);
	e[24 + 7] ^= 0x80;
	CHECK(lc584_std_parse(&r, ee, log_fn, NULL) == 0 && r.ext.valid && r.ext.div5 && !r.ext.ohm50 && r.ext.path_ps == 10367);
	/* the factory's line for each edge, within 4 codes, a little more than 1 mV; a window has both comparators */
	for (i = bad = 0; i <= 48; i++) {
		r.ext.div5 = i % 2;
		v = -1.2f + 0.05f * (float)i;
		const float at = i % 2 ? v * 5 : v, in = i % 2 ? at / 5.37825f : v;

		code = lc584_two_levels(&r, LC584_SRC_EXT, false, LTC_DC, at, 0);
		bad += fabsf((float)code - zero[0][0] - k[0][0] * in) > 4;
		code = lc584_two_levels(&r, LC584_SRC_EXT, true, LTC_AC, at, 0);
		bad += fabsf((float)code - zero[0][1] - k[0][1] * in) > 4;
		code = lc584_two_levels(&r, LC584_SRC_EXT, false, LTC_DC | LTC_WINDOW, at, at / 2);
		bad += fabsf((float)code - zero[0][1] - k[0][1] * in) > 4;
		bad += fabsf((float)r.second - zero[1][0] - k[1][0] * in / 2) > 4;
	}
	CHECK(bad == 0);
	/* its comparator and its input of the MST429; the front ends keep out of it */
	CHECK(lc584_trig_set(&bus, &r, 1, false, LTC_DC, 8192, lc584_delay, &m) == 0 && (m.lc_fe[1] & LFE_TRIG));
	r.ext.div5 = false;
	CHECK(lc584_trig_set(&bus, &r, LC584_SRC_EXT, true, LTC_HFREJ, 0x1234, lc584_delay, &m) == 0);
	for (i = 0; i < 4; i++)
		CHECK(!(m.lc_fe[i] & LFE_TRIG));
	CHECK(memcmp(m.lc_trctl, "\x03\x02\x03\x02\x03\x02\x03\x02\x03\x38", 10) == 0 && m.lc_trtv == 0xa0);
	CHECK(m.lc_dac[2][3] == 0x1234 && m.lc_dac[2][4] == 0x3fff && m.lc_dac[0][3] == 0x3fff && m.lc_dac[0][7] == 0x3fff && m.lc_dac[1][3] == 0x3fff);
	CHECK(memcmp(&m.lmst[0x18], "\x01\x00\x2f\x20\x1e", 5) == 0 && memcmp(&m.lmst[0x10], "\x00\x00\x29\x20\xa7", 5) == 0);
	r.second = 0x2345;
	CHECK(lc584_trig_set(&bus, &r, LC584_SRC_EXT, false, LTC_DC | LTC_WINDOW, 0x1234, lc584_delay, &m) == 0);
	CHECK(m.lc_trctl[9] == 0xb2 && m.lc_dac[2][3] == 0x1234 && m.lc_dac[2][4] == 0x2345 && m.lmst[0x18] == 0x01);
	/* the SMART triggers: the pattern goes to where a channel's does */
	CHECK(lc584_smart_set(&r, LSM_WIDTH, 0, 200000) == 0 && lc584_trig_set(&bus, &r, LC584_SRC_EXT, false, LTC_DC, 8192, lc584_delay, &m) == 0);
	CHECK(m.lmst[0x18] == 0x81 && m.lmst[0x19] == 0 && m.lmst[0x10] == 0 && m.lmst[0x11] == 0 && m.lmst[0x17] == 0xc4);
	CHECK(lc584_smart_set(&r, LSM_RUNT, 0, 200000) == 0 && lc584_trig_set(&bus, &r, LC584_SRC_EXT, false, LTC_DC, 8192, lc584_delay, &m) == 0);
	CHECK(m.lmst[0x18] == 0x81 && m.lmst[0x19] == 0 && m.lmst[0x10] == 0x81 && m.lmst[0x11] == 0 && m.lmst[0x08] == 0);
	/* the mains: no comparator, both slopes; always an edge */
	for (i = 0; i < 2; i++) {
		CHECK(lc584_trig_set(&bus, &r, LC584_SRC_LINE, i, LTC_DC, 0, lc584_delay, &m) == 0);
		CHECK(memcmp(&m.lmst[0x18], i ? "\x10\x00\x2f\x20\x1e" : "\x30\x00\x2f\x20\x1e", 5) == 0 && m.lmst[0x17] == 0xc0 && m.lmst[0x10] == 0);
		CHECK(memcmp(m.lc_trctl, "\x03\x02\x03\x02\x03\x02\x03\x02\x03\x02", 10) == 0 && m.lc_dac[2][3] == 0x3fff && m.lc_trtv == 0xa0);
	}
	CHECK(lc584_trig_set(&bus, &r, LC584_SRC_LINE, false, LTC_AC, 0, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_smart_set(&r, LSM_EDGE, 0, 0) == 0 && lc584_hold_set(&r, 0, 3) == 0);
	CHECK(lc584_trig_set(&bus, &r, LC584_SRC_LINE, false, LTC_DC, 0, lc584_delay, &m) == 0 && m.lmst[0x17] == 0x82 && m.lmst[0x18] == 0x30);
	CHECK(lc584_hold_set(&r, 0, 0) == 0);
	/* the relays get their time, but only when one moved */
	for (i = 0; i < 6; i++) {
		static const uint8_t set[6] = { 0, 1, 1, 0, 2, 0 };	/* bit 0 the divider, bit 1 50 ohm */
		const uint64_t t0 = m.t_ns;

		r.allow_50ohm = true;
		CHECK(lc584_ext_set(&bus, &r, set[i] & 1, set[i] >> 1) == 0);
		CHECK(lc584_trig_set(&bus, &r, LC584_SRC_EXT, false, LTC_DC, 8192, lc584_delay, &m) == 0);
		CHECK((m.t_ns - t0 >= LC584_EXT_RELAY_MS * 1000000u) == (i > 0 && set[i] != set[i - 1]));
	}
	/* their paths against a channel's 12.4 ns, in samples of 500 ps; only the fraction is left of it. A shorter one is less late */
	CHECK(lc584_rate_set(&r, 2) == 0);
	for (i = 0; i < 3; i++) {
		CHECK(lc584_trig_set(&bus, &r, i == 0 ? 2 : i == 1 ? LC584_SRC_EXT : LC584_SRC_LINE, false, LTC_DC, 8192, lc584_delay, &m) == 0);
		pos[i] = lc584_trig_pos(&r, &ai);
	}
	CHECK(fabs(remainder(pos[1] - pos[0] - (12.4 - 10.367 + 1.8) / 0.5, 1)) < 0.003 && fabs(remainder(pos[2] - pos[0] - 12.4 / 0.5, 1)) < 0.003);
	/* 50 ohm: only with the overload watch, which takes it off again; until it is set anew */
	r.allow_50ohm = false;
	CHECK(lc584_ext_set(&bus, &r, false, true) == -EPERM && !r.ext.ohm50 && m.lc_trtv == 0xa0);
	r.allow_50ohm = true;
	CHECK(lc584_ext_set(&bus, &r, true, true) == 0 && m.lc_trtv == 0x90);
	CHECK(lc584_trig_set(&bus, &r, 1, false, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trtv == 0x90);	/* whatever triggers */
	CHECK(lc584_overload_poll(&bus, &r) == 0);
	m.lc_sdrov_hi = 0x9f;							/* the channels' bits are not on 50 ohm */
	CHECK(lc584_overload_poll(&bus, &r) == LC584_OVL_EXT);
	CHECK(lc584_overload_ground(&bus, &r, LC584_OVL_EXT, lc584_delay, &m) == 0 && m.lc_trtv == 0x80 && r.overload == LC584_OVL_EXT);
	CHECK(lc584_overload_poll(&bus, &r) == 0);
	CHECK(lc584_ext_set(&bus, &r, false, false) == 0 && r.overload == 0 && m.lc_trtv == 0xa0);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the SMART triggers: 9.3.0's programs, the limits' coding, the delay lines' curves from the EEPROM */
void test_lc584_smart(void)
{
	static const struct {
		int type;
		uint64_t lt, gt;
		uint8_t u3[5], u2[5], valcasc, sync;	/* pattern, lat, time, cond */
	} t[] = {
		{ LSM_WIDTH, 0, 100000, { 0x80, 1, 0x29, 0x4a, 0x02 }, { 0, 0, 0x29, 0x20, 0xa7 }, 0x41, 0xc4 },
		{ LSM_WIDTH, 100000, 0, { 0x80, 1, 0x29, 0x4a, 0x03 }, { 0, 0, 0x29, 0x20, 0xa7 }, 0x41, 0xc4 },
		{ LSM_WIDTH, 1000000, 100000, { 0x80, 1, 0x29, 0x4a, 0x00 }, { 0, 0, 0x29, 0x4c, 0x9f }, 0x51, 0xc4 },
		{ LSM_WIDTH, 100000, 1000000, { 0x80, 1, 0x29, 0x4a, 0x01 }, { 0, 0, 0x29, 0x4c, 0x9f }, 0x51, 0xc4 },
		{ LSM_INTERVAL, 0, 100000, { 0, 1, 0x27, 0x4a, 0x0a }, { 0, 0, 0x29, 0x20, 0xa7 }, 0x41, 0xc0 },
		{ LSM_INTERVAL, 100000, 0, { 0, 1, 0x27, 0x4a, 0x0b }, { 0, 0, 0x29, 0x20, 0xa7 }, 0x41, 0xc0 },
		{ LSM_INTERVAL, 1000000, 100000, { 0, 1, 0x27, 0x4a, 0x08 }, { 0, 0, 0x27, 0x4c, 0x9f }, 0x51, 0xc0 },
		{ LSM_INTERVAL, 100000, 1000000, { 0, 1, 0x27, 0x4a, 0x09 }, { 0, 0, 0x27, 0x4c, 0x9f }, 0x51, 0xc0 },
	};
	static uint8_t ee[LC584_EE_SIZE];
	static struct mock9304 m;
	struct bus_port port;
	static struct lc584_regs r;
	struct model_info mi;
	uint64_t ps;
	uint32_t tm;
	unsigned i, bad = 0;

	/* the coding, back to a time: 13 ns and (units + 1) x 2 ns, within one count */
	for (ps = LC584_LINE_PS; ps <= LC584_SMART_MAX_PS; ps += 1 + ps / 97) {
		const uint8_t v = lc584_smart_time(ps, &tm);
		const uint64_t n = ((uint64_t)tm + 1) / 2 * 16 + (v & 15), back = (n + 1) * 2000 + 13000;

		bad += (v & 0xf0) != 0x40 || (tm & 1) == 0 || back > ps || ps - back >= 2000;
	}
	CHECK(bad == 0);
	lc584_setup(&m, &port);
	std_eeprom(m.lc_ee);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_smart_set(&r, LSM_WIDTH, 99999, 0) == -ENOENT && lc584_smart_set(&r, LSM_SLEW + 1, 200000, 0) == -EINVAL);
	CHECK(lc584_smart_set(&r, LSM_INTERVAL, 0, LC584_SMART_MAX_PS + 1) == -EINVAL && r.smart.type == LSM_EDGE);
	CHECK(lc584_hold_set(&r, 50000, 0) == -ENOENT);
	CHECK(!r.std_valid && lc584_ee_read(&bus, ee, NULL, log_fn, NULL) == 0 && memcmp(ee, m.lc_ee, sizeof(ee)) == 0 &&
	    lc584_std_parse(&r, ee, log_fn, NULL) == 0 && r.std_valid);
	CHECK(r.std[1][1][1][5].code == 0x2a00 && fabsf(r.std[1][1][1][5].s - 122.52e-9f) < 1e-12f);
	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		const bool two = t[i].lt != 0 && t[i].gt != 0, iv = t[i].type == LSM_INTERVAL;

		memset(m.lmst, 0xee, sizeof(m.lmst));
		m.lc_dac[2][8] = m.lc_dac[2][7] = 0x1111;
		CHECK(lc584_smart_set(&r, t[i].type, t[i].lt, t[i].gt) == 0);
		CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
		CHECK(memcmp(&m.lmst[0x18], t[i].u3, 5) == 0 && memcmp(&m.lmst[0x10], t[i].u2, 5) == 0);
		/* the chip measures low pulses: positive ones are inverted */
		CHECK(m.lc_trctl[1] == (iv ? 0x02 : 0x32));
		CHECK(lc584_trig_set(&bus, &r, 0, true, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == (iv ? 0x32 : 0x02));
		CHECK(memcmp(&m.lmst[0x08], "\x00\x00\x29\x20\xa7", 5) == 0 && memcmp(&m.lmst[0], "\x00\x00\x29\x20\xa7", 5) == 0);
		CHECK(m.lmst[7] == t[i].valcasc && m.lmst[0xf] == 0x20 && m.lmst[0x17] == t[i].sync && m.lmst[0x1f] == 0xff);
		/* 100 ns: 42 counts, 1 us: 492 */
		CHECK(memcmp(&m.lmtb[0x20], "\x00\x00\x00\x03", 4) == 0);
		CHECK(memcmp(&m.lmtb[0x24], two ? "\x00\x00\x00\x3b" : "\x00\x00\x00\x00", 4) == 0);
		/* 10 ns on the first unit's line is code 10000 (9500 for intervals), 1000 less on the second */
		CHECK(abs((int)m.lc_dac[2][8] - (iv ? 9500 : 10000)) <= 1);
		CHECK(two ? abs((int)m.lc_dac[2][7] - (iv ? 8500 : 9000)) <= 1 : m.lc_dac[2][7] == 0x1111);
	}
	/* below 100 ns: the lines alone, less 0.9 or 0.12 ns for "not longer"; 1000 a ns, 100 on the long range */
	{
		static const struct { int type; uint64_t lt, gt; uint8_t t3, t2; int c3, c2; } s[] = {
			{ LSM_WIDTH, 0, 50000, 0xa0, 0x20, 5000, 0 }, { LSM_WIDTH, 50000, 0, 0xa0, 0x20, 4910, 0 },
			{ LSM_WIDTH, 0, 5000, 0xe0, 0x20, 5000, 0 }, { LSM_WIDTH, 5000, 0, 0xe0, 0x20, 4880, 0 },
			{ LSM_WIDTH, 0, 99999, 0xa0, 0x20, 10000, 0 }, { LSM_WIDTH, 0, 10000, 0xa0, 0x20, 1000, 0 },
			{ LSM_WIDTH, 0, 9999, 0xe0, 0x20, 9999, 0 }, { LSM_WIDTH, 0, 600, 0xe0, 0x20, 600, 0 },
			{ LSM_WIDTH, 60000, 20000, 0xa0, 0xa0, 2000, 4910 }, { LSM_WIDTH, 20000, 60000, 0xa0, 0xa0, 1910, 5000 },
			{ LSM_WIDTH, 1000000, 5000, 0xe0, 0x4c, 5000, 9000 }, { LSM_INTERVAL, 0, 5000, 0xe0, 0x20, 4500, 0 },
			{ LSM_INTERVAL, 50000, 0, 0xa0, 0x20, 4410, 0 }, { LSM_DROPOUT, 0, 2000, 0xe0, 0x20, 1500, 0 },
			{ LSM_DROPOUT, 0, 50000, 0xa0, 0x20, 4500, 0 },
		};

		for (i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
			m.lc_dac[2][8] = m.lc_dac[2][7] = 0;
			CHECK(lc584_smart_set(&r, s[i].type, s[i].lt, s[i].gt) == 0);
			CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
			CHECK(m.lmst[0x1b] == s[i].t3 && m.lmst[0x13] == s[i].t2);
			CHECK(abs((int)m.lc_dac[2][8] - s[i].c3) <= 1 && abs((int)m.lc_dac[2][7] - s[i].c2) <= 1);
			CHECK(memcmp(&m.lmtb[0x20], "\x00\x00\x00\x00", 4) == 0 && m.lmtb[0x27] == (s[i].t2 == 0x4c ? 0x3b : 0));
		}
		CHECK(lc584_smart_set(&r, LSM_WIDTH, 599, 0) == -EINVAL && lc584_smart_set(&r, LSM_INTERVAL, 0, 1999) == -EINVAL);
		CHECK(lc584_smart_set(&r, LSM_DROPOUT, 0, 1999) == -EINVAL);
	}
	/* a dropout: one time, no "shorter than" */
	CHECK(lc584_smart_set(&r, LSM_DROPOUT, 200000, 0) == -EINVAL && lc584_smart_set(&r, LSM_DROPOUT, 0, 0) == -EINVAL);
	CHECK(lc584_smart_set(&r, LSM_DROPOUT, 200000, 300000) == -EINVAL && lc584_smart_set(&r, LSM_DROPOUT, 0, 100000) == 0);
	CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == 0x02);
	CHECK(memcmp(&m.lmst[0x18], "\x00\x01\x27\x4a\x0e", 5) == 0 && memcmp(&m.lmst[0x10], "\x00\x00\x29\x20\xa7", 5) == 0);
	CHECK(m.lmst[7] == 0x41 && m.lmst[0xf] == 0x20 && m.lmst[0x17] == 0xc2 && m.lmst[0x1f] == 0xff);
	CHECK(memcmp(&m.lmtb[0x20], "\x00\x00\x00\x03\x00\x00\x00\x00", 8) == 0 && abs((int)m.lc_dac[2][8] - 9500) <= 1);
	/* a runt: both units on the source whatever the limits, the second level on the validate DAC, off again afterwards */
	{
		static const struct { uint64_t lt, gt; uint8_t t3, c3, t2; } s[] = {
			{ 0, 0, 0x20, 0x06, 0x20 }, { 0, 100000, 0x4a, 0x02, 0x20 }, { 100000, 0, 0x4a, 0x03, 0x20 },
			{ 1000000, 100000, 0x4a, 0x00, 0x4c }, { 100000, 1000000, 0x4a, 0x01, 0x4c }, { 0, 600, 0xe0, 0x02, 0x20 },
		};

		r.level[0].scale = 1.05f;
		r.level[0].centre = 0.1f;
		r.level[0].hyst = 0.34f;
		CHECK(abs((int)lc584_second_code(&r, 0, 2) - (int)lc584_trig_code(&r, 0, 2.1f)) <= 1);
		r.second = lc584_second_code(&r, 0, 2);
		CHECK(r.second > 8192);
		for (i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
			const uint8_t u3[] = { 0x80, 1, 0x39, s[i].t3, s[i].c3 }, u2[] = { 0x80, 1, 0x39, s[i].t2, 0x9f };

			CHECK(lc584_smart_set(&r, LSM_RUNT, s[i].lt, s[i].gt) == 0 && r.smart.type == LSM_RUNT);
			CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == 0x32);
			CHECK(memcmp(&m.lmst[0x18], u3, 5) == 0 && memcmp(&m.lmst[0x10], u2, 5) == 0);
			CHECK(m.lmst[7] == 0x51 && m.lmst[0xf] == 0xa0 && m.lmst[0x17] == 0xc4 && m.lmst[0x1f] == 0xff);
			CHECK(m.lc_dac[0][LDAC_VALI(0)] == r.second);
			CHECK(m.lmtb[0x23] == (s[i].t3 == 0x4a ? 3 : 0) && m.lmtb[0x27] == (s[i].t2 == 0x4c ? 0x3b : 0));
		}
		CHECK(lc584_trig_set(&bus, &r, 0, true, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == 0x02);
		CHECK(lc584_smart_set(&r, LSM_RUNT, 0, 599) == -EINVAL);
		/* a slew rate: the same units and times, not inverted for rising edges, another path */
		for (i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
			const uint8_t u3[] = { 0, 1, 0x38, s[i].t3, s[i].c3 }, u2[] = { 0, 1, 0x38, s[i].t2, 0x9f };

			m.lc_dac[2][8] = 0;
			CHECK(lc584_smart_set(&r, LSM_SLEW, s[i].lt, s[i].gt) == 0 && r.smart.type == LSM_SLEW);
			CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == 0x02);
			CHECK(memcmp(&m.lmst[0x18], u3, 5) == 0 && memcmp(&m.lmst[0x10], u2, 5) == 0);
			CHECK(m.lmst[7] == 0x51 && m.lmst[0xf] == 0x48 && m.lmst[0x17] == 0xc1 && m.lmst[0x1f] == 0xff);
			CHECK(m.lc_dac[0][LDAC_VALI(0)] == r.second);
			CHECK(m.lmtb[0x23] == (s[i].t3 == 0x4a ? 3 : 0) && m.lmtb[0x27] == (s[i].t2 == 0x4c ? 0x3b : 0));
			/* the widths' curve: 10 ns is 10000, 600 ps 600 */
			CHECK(abs((int)m.lc_dac[2][8] - (s[i].t3 == 0x4a ? 10000 : s[i].t3 == 0xe0 ? 600 : 0)) <= 1);
		}
		CHECK(lc584_trig_set(&bus, &r, 0, true, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == 0x32);
		CHECK(lc584_smart_set(&r, LSM_SLEW, 599, 0) == -EINVAL);
		/* the trigger comparator: a runt's first level, a slew's last one; the lower one of the others */
		for (i = 0; i < 6; i++) {
			const int type = i < 2 ? LSM_RUNT : i < 4 ? LSM_SLEW : LSM_WIDTH;
			const bool neg = i & 1, upper = i == 1 || i == 2;
			uint16_t code;

			CHECK(lc584_smart_set(&r, type, 0, 100000) == 0);
			code = lc584_two_levels(&r, 0, neg, LTC_DC, -1, 2);
			CHECK(code == lc584_trig_code(&r, 0, upper ? 2 : -1) && r.second == lc584_second_code(&r, 0, upper ? -1 : 2));
		}
		{
			const struct lc584_acq_info ai = { .it = 1000 };
			double p;

			r.smart.type = LSM_RUNT;
			p = lc584_trig_pos(&r, &ai);
			r.smart.type = LSM_SLEW;	/* 2 ns earlier; whole samples are the record's start */
			p = (p - lc584_trig_pos(&r, &ai)) * lc584_period_ps(&r) / 1000 + 4;
			CHECK(fabs(p - floor(p + 0.5)) < 1e-6);
		}
		CHECK(lc584_smart_set(&r, LSM_DROPOUT, 0, 100000) == 0);
		CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
		CHECK(m.lc_dac[0][LDAC_VALI(0)] == LDAC_CODE_MAX && m.lmst[0xf] == 0x20 && m.lmst[7] == 0x41);
		r.level[0].scale = 1;
		r.level[0].centre = 0;
	}
	/* falling edges of an interval: the comparator inverted; no limit: the edge again, its timers 0 */
	CHECK(lc584_trig_set(&bus, &r, 0, true, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == 0x32);
	CHECK(lc584_smart_set(&r, LSM_WIDTH, 0, 0) == 0 && r.smart.type == LSM_EDGE);
	CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
	CHECK(memcmp(&m.lmst[0x18], "\x00\x01\x2f\x20\x1e", 5) == 0 && m.lmst[7] == 0x41 && m.lmst[0x17] == 0xc0);
	CHECK(memcmp(&m.lmtb[0x20], "\x00\x00\x00\x00\x00\x00\x00\x00", 8) == 0);
	/* the edge's hold-off: a time with the intervals' curve, a count with the line at 0 */
	{
		static const struct { uint64_t ps; uint32_t ev; uint8_t t3, c3, sync; uint32_t t1; int dac; } s[] = {
			{ 1000000, 0, 0x4c, 0x02, 0x80, 0x3b, 9500 }, { 100000, 0, 0x4a, 0x02, 0x80, 3, 9500 },
			{ 50000, 0, 0xa0, 0x02, 0x80, 0, 4500 }, { 5000, 0, 0xe0, 0x02, 0x80, 0, 4500 },
			{ 0, 1, 0x30, 0x06, 0x82, 0, 0 }, { 0, 16, 0x3f, 0x06, 0x82, 0, 0 }, { 0, 17, 0x10, 0x06, 0x82, 1, 0 },
			{ 0, 33, 0x10, 0x06, 0x82, 3, 0 }, { 0, LC584_HOLD_EVENTS_MAX, 0x1e, 0x06, 0x82, 12499997, 0 },
		};
		const struct lc584_acq_info ai = { .it = 1000 };
		double p;

		for (i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
			const uint8_t u3[] = { 0, 1, 0x2b, s[i].t3, s[i].c3 };

			m.lc_dac[2][8] = 0x1111;
			CHECK(lc584_hold_set(&r, s[i].ps, s[i].ev) == 0);
			CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_trctl[1] == 0x02);
			CHECK(memcmp(&m.lmst[0x18], u3, 5) == 0 && memcmp(&m.lmst[0x10], "\x00\x00\x29\x20\xa7", 5) == 0);
			CHECK(m.lmst[7] == 0x41 && m.lmst[0xf] == 0x20 && m.lmst[0x17] == s[i].sync && m.lmst[0x1f] == 0xff);
			CHECK((m.lmtb[0x20] * 16777216u + m.lmtb[0x21] * 65536u + m.lmtb[0x22] * 256u + m.lmtb[0x23]) == s[i].t1);
			CHECK(abs((int)m.lc_dac[2][8] - s[i].dac) <= 1);
		}
		CHECK(lc584_hold_set(&r, 1999, 0) == -EINVAL && lc584_hold_set(&r, LC584_SMART_MAX_PS + 1, 0) == -EINVAL);
		CHECK(lc584_hold_set(&r, 5000, 1) == -EINVAL && lc584_hold_set(&r, 0, LC584_HOLD_EVENTS_MAX + 1) == -EINVAL);
		p = lc584_trig_pos(&r, &ai);
		/* not with a SMART trigger */
		CHECK(lc584_smart_set(&r, LSM_DROPOUT, 0, 100000) == 0 &&
		    lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
		CHECK(memcmp(&m.lmst[0x18], "\x00\x01\x27\x4a\x0e", 5) == 0 && m.lmst[0x17] == 0xc2 && m.lmtb[0x23] == 3);
		p = (p - lc584_trig_pos(&r, &ai)) * lc584_period_ps(&r) - LC584_EVENTS_SKEW_PS;	/* and whole samples */
		CHECK(fabs(p / lc584_period_ps(&r) - floor(p / lc584_period_ps(&r) + 0.5)) < 1e-6);
		CHECK(lc584_smart_set(&r, LSM_EDGE, 0, 0) == 0 && lc584_hold_set(&r, 0, 0) == 0);
		CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
		CHECK(memcmp(&m.lmst[0x18], "\x00\x01\x2f\x20\x1e", 5) == 0 && m.lmst[0x17] == 0xc0 && m.lmtb[0x23] == 0);
	}
	/* as the scope's answers: from anywhere, the slave's address first */
	m.iic_quirk = true;
	for (i = 0; i < LC584_EE_SIZE; i += 255) {
		m.iic_off = i;
		memset(ee, 0, sizeof(ee));
		CHECK(lc584_ee_read(&bus, ee, NULL, log_fn, NULL) == 0 && memcmp(ee, m.lc_ee, sizeof(ee)) == 0);
	}
	m.iic_quirk = false;
	/* a wrong record: refused, the lines at the default */
	m.lc_ee[0x1f] ^= 1;
	CHECK(lc584_ee_read(&bus, ee, NULL, log_fn, NULL) == 0 && lc584_std_parse(&r, ee, log_fn, NULL) == -ENOENT && !r.std_valid);
	CHECK(lc584_smart_set(&r, LSM_WIDTH, 0, 50000) == -ENOENT && lc584_smart_set(&r, LSM_WIDTH, 100000, 0) == 0);
	CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0 && m.lc_dac[2][8] == 0x1000);
	CHECK(m.violations == 0);
}

static double ris_signal(double t)			/* t in samples of 500 ps after the trigger */
{
	return 100 * sin(t * 0.83 + 0.4) + 20 * sin(t * 2.1);
}

/* RIS: every point of the grid from a sample next to it, for any grid; and the driver's trigger place */
void test_lc584_ris(void)
{
	static const struct { unsigned bins, points, decim; int64_t q0; } t[] = {
		{ 25, 134, 1, -50 }, { 25, 542, 1, -271 }, { 25, 1024, 5, -2500 }, { 25, 1024, 10, 7777 }, { 10, 1024, 10, -10 },
		{ 10, 4096, 3, -999 }, { 5, 1024, 7, -7168 }, { 2, 1024, 40, 123456789 }, { 25, 16, 1, 0 }, { 25, 1024, 25, -3 },
	};
	static double out[4096];
	struct lc584_ris q;
	unsigned i, k, m, n, c, j, js, is, bad, trig;
	uint32_t rec, i0;
	int64_t delay;
	float err;

	CHECK(lc584_ris_init(&q, 26, 100, 1, 0) == -EINVAL && lc584_ris_init(&q, 25, 0, 1, 0) == -EINVAL);
	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		static uint8_t from[4096];

		CHECK(lc584_ris_init(&q, t[i].bins, t[i].points, t[i].decim, t[i].q0) == 0);
		rec = lc584_ris_rec(&q, &delay);
		CHECK(q.need >= 1 && q.need <= t[i].bins && rec >= LC584_ACQ_MIN);
		memset(from, 0, sizeof(from));
		srand(i + 1);
		for (trig = bad = 0; trig < 3000 && q.have < q.need; trig++) {
			/* the trigger within a sample of its place, either side */
			const double pos = (double)delay - 1 + 2.0 * rand() / RAND_MAX;

			c = lc584_ris_class(&q, pos, &err);
			bad += c >= t[i].bins || err > 0.5001f;
			n = lc584_ris_points(&q, pos, &j, &js, &i0, &is);
			bad += (n != 0) != (q.err[c] >= 0);
			if (n == 0 || q.err[c] < 0.9f)
				continue;
			q.err[c] = err;
			q.have++;
			for (k = 0; k < n; k++) {
				m = j + k * js;
				bad += m >= t[i].points || i0 + k * is >= rec || from[m]++ != 0;
				out[m] = ris_signal(i0 + k * is - pos);
			}
		}
		CHECK(bad == 0 && q.have == q.need && trig >= q.need);
		for (m = bad = 0; m < t[i].points; m++) {
			const double x = (double)(t[i].q0 + (int64_t)m * t[i].decim) / t[i].bins;

			bad += from[m] != 1 || fabs(out[m] - ris_signal(x)) > 126 * 0.51 / t[i].bins;
		}
		CHECK(bad == 0);
	}
}

/* Sequence: the segments' places, each with its own trigger, time stamp and samples; read in any order, more than once */
void test_lc584_seq(void)
{
	static const struct { unsigned count; uint8_t inputs; uint32_t ps, n; } t[] = {	/* n 0: the longest there is */
		{ 2, 0xf, 1000, 0 }, { 3, 0xf, 10000, 0 }, { 7, 0x6, 250, 1000 }, { 50, 0x2, 125, 5000 }, { 1000, 0xf, 500, 0 },
		{ 999, 0x3, 500, 0 }, { LC584_SEQ_MAX, 0xf, 2000, 0 }, { LC584_SEQ_MAX, 0x2, 250, 0 }, { 20, 0x9, 100000, 1000 },
		{ 10, 0xf, 1000000, 1000 },
	};
	static struct lc584_acq_info info[LC584_SEQ_MAX];
	static double at[LC584_SEQ_MAX];
	static uint64_t ts[LC584_SEQ_MAX], ev[LC584_SEQ_MAX];
	static int8_t got[4096];
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	unsigned i, k, q, j, bad, on_b, ends, stale = 0;
	uint8_t st = 0;
	uint64_t t0, end;

	lc584_setup(&m, &port);
	m.lc_mam_256k = true;
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	r.mam_st |= MAM_ST_256K;
	r.trig_skew_ps = 0;
	CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
	CHECK(lc584_seq_max(&r, 0) == 0 && lc584_seq_max(&r, LC584_SEQ_MAX + 1) == 0);
	CHECK(lc584_seq_max(&r, 2) == (0x4000 - 5) * 64 && lc584_seq_max(&r, LC584_SEQ_MAX) == 64);
	CHECK(lc584_seq_max(&r, 1000) == (32 - 5) * 64);
	r.mam_st &= (uint8_t)~MAM_ST_256K;
	CHECK(lc584_seq_max(&r, 1) == LC584_ACQ_MAX_32K && lc584_seq_max(&r, 4) == (512 - 5) * 64);
	r.mam_st |= MAM_ST_256K;
	CHECK(lc584_seq_arm(&bus, &r, lc584_seq_max(&r, 20) + 1, 0, 20) == -EINVAL);

	/* no answer to one of a segment's accesses (the last one's: nothing starts after it): seen at the end, once, and not again later */
	{
		const uint32_t before = bus.berr_count;

		CHECK(lc584_seq_arm(&bus, &r, 1000, 200, 5) == 0);
		m.lc_mam_absent = 1u << (3 * 8 + 3 * 2);
		CHECK(lc584_seq_next(&bus, &r, 4, 5, &info[0]) == -EIO && bus.berr_count == before + 1 && !bus.held);
		m.lc_mam_absent = 0;
		CHECK(lc584_acq_poll(&bus, &st) == 0 && lc584_acq_stop(&bus, &r, &info[0]) != -EIO && bus.berr_count == before + 1);
	}
	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		uint32_t n;

		CHECK(lc584_use(&bus, &r, t[i].inputs, lc584_delay, &m) == 0 && lc584_period_set(&r, t[i].ps) == 0);
		n = t[i].n != 0 ? t[i].n : lc584_seq_max(&r, t[i].count);
		m.lc_nrec = 0;
		m.lc_step = 100003;
		m.lc_trig_ps = 3000000;
		m.lc_trig_per_ps = 7654320;
		CHECK(lc584_seq_arm(&bus, &r, n, n / 4, t[i].count) == 0);
		for (k = bad = ends = 0; k < t[i].count; k++) {
			t0 = m.t_ns;
			bad += lc584_acq_poll(&bus, &st) != 0;
			for (j = 0, end = 0; j < 9000 && !lc584_acq_complete(&r, st, m.lc_done && k % 3 != 0, m.t_ns - t0, &end); j++) {
				stale += lc584_acq_ended(st);	/* the last segment's, or a block early */
				m.t_ns += 1000;
				bad += lc584_acq_poll(&bus, &st) != 0;
			}
			ends += lc584_acq_ended(st);
			ev[k] = m.lc_t0 * 1000u + (uint64_t)(m.lc_trig_at * (double)m.lc_in_ps + 0.5);
			at[k] = m.lc_trig_at;
			ts[k] = m.lc_ts;
			t0 = m.t_ns;
			m.status_reads = m.page_writes = m.ctrl_writes = 0;
			bad += lc584_seq_next(&bus, &r, k, t[i].count, &info[k]) != 0 || info[k].ts != ts[k];
			/* the dead time's bus cycles, 400 ns each here, and the adapter's own; five more for a ring on two chips */
			bad += m.t_ns - t0 > (r.seglen > LC584_MAM_CHIP ? 48 : 32) * 400u || m.status_reads != 1 || m.page_writes > 9;
			bad += m.ctrl_writes > (r.seglen > LC584_MAM_CHIP ? 24 : 16) || bus.held;
			st = 0;
		}
		CHECK(bad == 0 && ends == t[i].count && !m.lc_run);
		/* the triggers' distances by the stamps, to the interpolator's step */
		for (k = 1; k < t[i].count; k++) {
			const int64_t d = lc584_trig_time(&r, &info[k]) - lc584_trig_time(&r, &info[0]) - (int64_t)(ev[k] - ev[0]);

			bad += d > 20 || d < -20;
		}
		CHECK(bad == 0);
		/* every one, or a few hundred, backwards and the first of them twice */
		for (q = bad = on_b = 0; q < t[i].count + 1; q += t[i].count > 300 ? 17 : 1) {
			const uint32_t pts = n < sizeof(got) ? n : sizeof(got);
			const int in = __builtin_ctz(t[i].inputs);
			uint64_t first;

			k = (t[i].count * 2 - 1 - q) % t[i].count;
			lc584_seq_select(&r, k);
			on_b += r.base >= LC584_MAM_CHIP;
			bad += (r.base % LC584_MAM_CHIP) + r.seglen > LC584_MAM_CHIP;
			{
				const double pos = lc584_trig_pos(&r, &info[k]);

				bad += lc584_acq_transfer(&bus, &r, &info[k]) != 0 || fabs(pos - info[k].pos) > 1e-9;
			}
			first = (uint64_t)(at[k] - info[k].pos + 0.5);
			bad += fabs(at[k] - info[k].pos - (double)first) > 0.09;
			bad += fabs(info[k].pos - n / 4) > r.comb;
			bad += lc584_in_read(&bus, &r, in, n - pts, got, pts, 1, false) != 0;
			for (j = 0; j < pts; j++)
				bad += got[j] != mock_lc584_code(LC584_FE_REC(in), first + n - pts + j + m.lc_step * k);
		}
		CHECK(bad == 0 && (on_b > 0 || t[i].n != 0));
	}
	CHECK(stale > 10);
	/* and a plain record after it, from the memory's start */
	CHECK(lc584_use(&bus, &r, 0xf, lc584_delay, &m) == 0 && lc584_rate_set(&r, 40) == 0);
	CHECK(lc584_trig_off(&bus, &r, lc584_delay, &m) == 0);
	m.lc_trig_ps = 0;
	m.lc_step = 0;
	lc584_acq_check(&m, &r, 10000);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the time base: the dividers, the best one for a period, the FD code at the start */
void test_lc584_rate(void)
{
	static const uint32_t ns[] = { 2, 4, 5, 8, 10, 20, 40, 80, 160, 200, 400, 4000, 400000, 4000000 };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	unsigned i;

	lc584_setup(&m, &port);
	memset(&r, 0, sizeof(r));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_period_ps(&r) == LC584_SAMPLE_PS);
	CHECK(lc584_rate_set(&r, 1) == -EINVAL && lc584_rate_set(&r, 16) == -EINVAL && lc584_period_ps(&r) == 10000);
	CHECK(lc584_rate_set(&r, 100) == -EINVAL && lc584_rate_set(&r, 250) == -EINVAL && lc584_period_ps(&r) == 10000);
	for (i = 0; i < sizeof(ns) / sizeof(ns[0]); i++) {
		CHECK(lc584_rate_set(&r, ns[i]) == 0 && lc584_period_ps(&r) == 250ull * ns[i]);
		lc584_acq_check(&m, &r, 2000);
		CHECK(m.lc_period_ps == 250ull * ns[i]);
		CHECK(((m.mcg[1] & MCG_CS_ENMTB) != 0) == (ns[i] >= 200));
	}
	/* the longest period that divides the one asked for: up to 10 ns as before */
	const uint64_t x = 10000;
	CHECK(lc584_rate_best(&r, 500, x) == 2 && lc584_rate_best(&r, 1000, x) == 4 && lc584_rate_best(&r, 1250, x) == 5);
	CHECK(lc584_rate_best(&r, 2000, x) == 8 && lc584_rate_best(&r, 5000, x) == 20 && lc584_rate_best(&r, 10000, x) == 40);
	CHECK(lc584_rate_best(&r, 20000, x) == 40 && lc584_rate_best(&r, 7500, x) == 10 && lc584_rate_best(&r, 3000, x) == 4);
	CHECK(lc584_rate_best(&r, 250, x) == 0 && lc584_rate_best(&r, 0, x) == 0 && lc584_rate_best(&r, 1100, x) == 0);
	/* longer ones up to max_ps: tb584 at 20, 50 us/div, 1 ms/div, 100 ms/div (1072 points, a 10 k record) */
	CHECK(lc584_rate_best(&r, 200000, 21440) == 80 && lc584_rate_best(&r, 400000, 42880) == 160);
	CHECK(lc584_rate_best(&r, 500000, 53600) == 200 && lc584_rate_best(&r, 1000000, 107200) == 400);
	CHECK(lc584_rate_best(&r, 10000000, 1072000) == 4000 && lc584_rate_best(&r, 1000000000, 107200000) == 400000);
	CHECK(lc584_rate_best(&r, 300000, 40000) == 80 && lc584_rate_best(&r, 300000, 75000) == 300);
	CHECK(lc584_rate_best(&r, 300000, 150000) == 600 && lc584_rate_best(&r, 75000, 80000) == 300);
	CHECK(lc584_rate_best(&r, 1000000, 1000000000000ull) == 4000 && lc584_rate_best(&r, 60000, 60000) == 80);
	r.s2edge = false;
	CHECK(lc584_rate_best(&r, 1000, x) == 2 && lc584_rate_best(&r, 10000, x) == 20);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* decimated record reads, from any first sample */
void test_lc584_rec_read(void)
{
	static int8_t got[3000];
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct lc584_acq_info ai;
	uint64_t t0;
	unsigned i, bad;
	int ch;

	lc584_setup(&m, &port);
	memset(&r, 0, sizeof(r));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_acq(&bus, &r, 20000, 1, lc584_delay, &m, &ai) == 0);
	t0 = m.lc_samples / 64 * 64 - (r.post * 64u + r.delay - 21);
	for (ch = 0; ch < 8; ch++) {			/* 4..7: the same with stride */
		CHECK(lc584_rec_read(&bus, ch & 3, 0, got, 2000, 1, ch > 3) == 0);
		for (bad = 0, i = 0; i < 2000; i++)
			bad += got[i] != mock_lc584_code(ch & 3, t0 + i);
		CHECK(bad == 0);
		CHECK(lc584_rec_read(&bus, ch & 3, 777, got, 1000, 19, ch > 3) == 0);
		for (bad = 0, i = 0; i < 1000; i++)
			bad += got[i] != mock_lc584_code(ch & 3, t0 + 777 + 19 * i);
		CHECK(bad == 0);
	}
	CHECK(lc584_rec_read(&bus, 0, 0, got, 1, 1000, false) == 0 && got[0] == mock_lc584_code(0, t0));
	CHECK(lc584_rec_read(&bus, 1, 5, got, 1, 1000, true) == 0 && got[0] == mock_lc584_code(1, t0 + 5));
	CHECK(lc584_rec_read(&bus, 0, 0, got, 10, 0, false) == -EINVAL);
	CHECK(lc584_rec_read(&bus, 4, 0, got, 10, 1, false) == -EINVAL);
	CHECK(lc584_rec_read(&bus, 0, LC584_BUF_WORDS - 10, got, 11, 1, false) == -EINVAL);
	CHECK(lc584_rec_read(&bus, 0, LC584_BUF_WORDS - 10, got, 10, 1, false) == 0);
	CHECK(lc584_rec_read(&bus, 0, LC584_BUF_WORDS - 10, got, 10, 1, true) == 0);	/* by blocks at the end */

	/* by the transfer where it pays, a page at a time; one that fails is done again by words, and then there is none */
	{
		static const unsigned decims[] = { 1, 2, 7, 19 };
		unsigned d, way, pts;

		for (d = 0; d < 4; d++)
			for (way = 0; way < 4; way++)		/* transfer; fails in it; none left; port without one */
				for (pts = 1; pts <= 1000; pts = pts * 3 + 7) {
					const unsigned min = decims[d] == 1 ? 100 : 20;

					m.no_dma = way == 2;
					m.dma_fail = way == 1 ? (pts + 1) / 2 : 0;
					port.rd_high = way == 3 ? NULL : mock9304_port_template.rd_high;
					m.dma = 0;
					memset(got, 0x55, sizeof(got));
					CHECK(lc584_rec_read(&bus, 2, 333, got, pts, decims[d], decims[d] > 1) == 0);
					for (bad = 0, i = 0; i < pts; i++)
						bad += got[i] != mock_lc584_code(2, t0 + 333 + decims[d] * i);
					CHECK(bad == 0 && got[pts] == 0x55);
					CHECK(m.dma == (way == 0 && pts >= min ? pts : 0));
				}
		port.rd_high = mock9304_port_template.rd_high;
		m.no_dma = false;
		/* over a page's end (word 65536) */
		for (i = 0; i < 70000; i++)
			m.lbuf[1][i] = (uint16_t)((i * 7 + (i >> 8)) << 8);
		for (d = 0; d < 4; d++) {
			m.dma = 0;
			CHECK(lc584_rec_read(&bus, 1, 65000, got, 250, decims[d], true) == 0);
			for (bad = 0, i = 0; i < 250; i++)
				bad += (uint8_t)got[i] != (uint8_t)((65000 + i * decims[d]) * 7 + ((65000 + i * decims[d]) >> 8));
			CHECK(bad == 0 && m.dma >= 200);
		}
		m.lc_fail = 100;			/* a cycle without an answer */
		CHECK(lc584_rec_read(&bus, 1, 0, got, 500, 2, true) == -EIO);
		CHECK((bus.ctrl & (CTRL_PP1 | CTRL_PP2)) == CTRL_PP1);
		CHECK(lc584_rec_read(&bus, 1, 0, got, 500, 2, true) == 0);
	}
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the software trigger */
void test_lc584_edge(void)
{
	static int8_t s[1000];
	double pos;
	unsigned i;

	/* a triangle from -40 to +40 counts, a count per sample */
	for (i = 0; i < 1000; i++)
		s[i] = (int8_t)((i % 160 < 80 ? (int)(i % 160) : 160 - (int)(i % 160)) - 40);
	CHECK(lc584_edge(s, 0, 1000, 0, 4, false, &pos) && fabs(pos - 40) < 1e-9);
	CHECK(lc584_edge(s, 41, 1000, 0, 4, false, &pos) && fabs(pos - 200) < 1e-9);
	CHECK(lc584_edge(s, 0, 1000, 0, 4, true, &pos) && fabs(pos - 120) < 1e-9);
	CHECK(lc584_edge(s, 0, 1000, 2.5f, 4, false, &pos) && fabs(pos - 42.5) < 1e-9);
	CHECK(lc584_edge(s, 0, 1000, -2.5f, 4, true, &pos) && fabs(pos - 122.5) < 1e-9);
	CHECK(!lc584_edge(s, 201, 360, 0, 4, false, &pos));
	CHECK(!lc584_edge(s, 0, 1000, 41, 4, false, &pos));		/* above the top */
	CHECK(!lc584_edge(s, 0, 1000, -38, 4, false, &pos));		/* never 4 below the level */
	/* noise round the level is no edge until the trace has been down by the hysteresis */
	memset(s, 0, sizeof(s));
	for (i = 0; i < 1000; i++)
		s[i] = (int8_t)(i % 2 ? 2 : -2);
	CHECK(!lc584_edge(s, 0, 1000, 0, 4, false, &pos));
	s[600] = -4;
	CHECK(lc584_edge(s, 0, 1000, 0, 4, false, &pos) && fabs(pos - (600 + 2 / 3.0)) < 1e-6);
	CHECK(!lc584_edge(s, 601, 1000, 0, 4, false, &pos));
	/* an edge just before from, from itself */
	CHECK(!lc584_edge(s, 601, 602, 0, 4, false, &pos));
	CHECK(lc584_edge(s, 600, 602, 0, 4, false, &pos) && fabs(pos - (600 + 2 / 3.0)) < 1e-6);
	CHECK(!lc584_edge(s, 600, 601, 0, 4, false, &pos));
}

/* 50 ohm, Grounded, the overload watch, the ADC0858 and the probe codes */
void test_lc584_coupling(void)
{
	static const struct { uint8_t v, code; } pr[] = {
		{ 255, LPR_NONE }, { 242, LPR_NONE }, { 241, LPR_X1 }, { 204, LPR_X1 }, { 203, LPR_X10 }, { 196, LPR_X10 },
		{ 175, LPR_X10 }, { 172, LPR_X100 }, { 118, LPR_X1A }, { 100, LPR_X2 }, { 90, LPR_X5 }, { 70, LPR_X20 },
		{ 60, LPR_X50 }, { 57, LPR_X50 }, { 50, LPR_X200 }, { 40, LPR_X500 }, { 38, LPR_X1000 }, { 28, LPR_X10A },
		{ 20, LPR_BUS }, { 10, LPR_BUSINT }, { 5, LPR_SHORT }, { 0, LPR_SHORT },
	};
	static const int steps[] = { 1, 2, 5 };
	const struct lc584_lz lz = { .att = { 0.95f, 9.2f }, .kappa = -0.94f, .zero = { 17000, 17100, 17200 },
		.slope = { -1.06f, -1.05f, -1.07f }, .shift = { 12, -30 } };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct lc584_lz bad;
	struct lc584_vcal v, w;
	uint8_t adc[8];
	double vd, s, z1;
	unsigned i, code;
	int k, j, range, range2;

	lc584_setup(&m, &port);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(r.cpl[0] == CPL_DC1M && !r.allow_50ohm);
	for (k = 0; k < 4; k++) {
		CHECK(lc584_var_att(&r, k, 9.85, 97.0) == 0);
		for (i = 0; i < 3; i++)
			for (code = 3072; code <= 13312; code += 1024)
				CHECK(lc584_var_add(&r, k, steps[i], code, var_curve(code, steps[i]), 9000 - code / 40.0,
				    -6.2e-5) == 0);
		for (j = 0; j < LC584_RANGES; j++)
			r.vcal[k][j] = (struct lc584_vcal){ .gain = (uint16_t)(5000 + 100 * j), .zero = 8000, .per_div = -50,
				.valid = true };
	}
	/* the words */
	CHECK(lc584_fe_word(0, M93_RANGE_MIN + 2, CPL_DC50, 0) == 0x104d02);
	CHECK(lc584_fe_word(1, M93_RANGE_MIN + 5, CPL_DC50, LFE_BWL_25M) == 0x422d02);
	CHECK(lc584_fe_word(0, M93_RANGE_MIN, CPL_DC50, 0) == (0x104d02 | LFE_GAIN_X5));
	CHECK(lc584_fe_word(3, M93_RANGE_MIN + 8, CPL_GND, 0) == 0x406c02);
	/* not measured; implausible data */
	CHECK(lc584_var_point(&r, 0, 0.1, CPL_DC50, &range, &v) == -ENODATA && lc584_var_point(&r, 0, 0.1, CPL_GND, &range, &v) ==
	    -ENODATA);
	bad = lz;
	bad.att[0] = 9.2f;
	CHECK(lc584_lz_set(&r, 1, &bad) == -EINVAL);
	bad = lz;
	bad.kappa = 0.94f;
	CHECK(lc584_lz_set(&r, 1, &bad) == -EINVAL);
	bad = lz;
	bad.slope[2] = NAN;
	CHECK(lc584_lz_set(&r, 1, &bad) == -EINVAL && lc584_lz_set(&r, 4, &lz) == -EINVAL);
	for (k = 0; k < 4; k++)
		CHECK(lc584_lz_set(&r, k, &lz) == 0);
	/* 50 ohm at every V/div up to 1 V, those of the table too: the sensitivity, the zero and the offset's direction */
	for (vd = 0.002; vd < 1.0; vd *= 1.0137) {
		const int st = vd < 0.005 ? 2 : vd < 0.01 ? 1 : 0;
		const double want = LC584_COUNTS_PER_DIV * (double)lz.att[vd >= 0.1] / vd;

		if (lc584_var_point(&r, 2, vd, CPL_DC50, &range, &v) != 0) {
			CHECK(0);
			continue;
		}
		CHECK(!(lc584_fe_word(2, range, CPL_DC50, 0) & LFE_ATT50_1) == (vd >= 0.1));
		s = var_curve(v.gain, steps[st]);
		CHECK(fabs(s / want - 1) < 0.005);
		z1 = 9000 - v.gain / 40.0;
		CHECK(fabs(v.zero - (lz.zero[st] + lz.slope[st] * z1 + (vd >= 0.1 ? lz.shift[0] : 0))) <= 1);
		CHECK(v.per_div > 0 && fabs(v.per_div * 6.2e-5 * 0.94 * want / LC584_COUNTS_PER_DIV - 1) < 0.01);
	}
	CHECK(lc584_var_point(&r, 2, 1.0, CPL_DC50, &range, &v) == 0 && lc584_var_point(&r, 2, 1.01, CPL_DC50, &range, &v) == -EINVAL);
	/* a little beyond the last knot, no further */
	r.var[2].n[2] = 7;
	s = LC584_COUNTS_PER_DIV * (double)lz.att[0] / exp((double)r.var[2].k[2][6].ln_s);
	CHECK(s > 0.003 && s < 0.004);
	CHECK(lc584_var_point(&r, 2, s * 0.95, CPL_DC50, &range, &v) == 0 && v.gain > r.var[2].k[2][6].code);
	CHECK(lc584_var_point(&r, 2, s * 0.85, CPL_DC50, &range, &v) == -ENODATA);
	r.var[2].n[2] = 11;
	/* Grounded: the 1 Mohm entry's gain */
	for (vd = 0.002; vd <= 10; vd *= 1.27)
		CHECK(lc584_var_point(&r, 1, vd, CPL_DC1M, &range, &v) == 0 && lc584_var_point(&r, 1, vd, CPL_GND, &range2, &w) == 0 &&
		    range == range2 && v.gain == w.gain && fabsf(w.per_div * lz.kappa / v.per_div - 1) < 1e-5f);
	CHECK(lc584_var_point(&r, 1, 0.01, CPL_GND, &range, &v) == 0 && v.gain == 5200 &&
	    abs(v.zero - (int)lround(17000 - 1.06 * (9000 - 130) - 30)) <= 1);

	/* nobody watches: refused, and nothing changes */
	i = m.nframes;
	CHECK(lc584_vert_var(&bus, &r, 1, 0.05, CPL_DC50, 0, 0, lc584_delay, &m) == -EPERM && m.nframes == i && r.cpl[1] == CPL_DC1M);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 4, CPL_DC50, 0, 0, lc584_delay, &m) == -EINVAL);
	r.allow_50ohm = true;
	m.lc_sdrov_hi = 0x8f;
	CHECK(lc584_overload_poll(&bus, &r) == 0);		/* on 1 Mohm: none */
	m.lc_sdrov_hi = 0x80;
	/* the relays first, then the clamp */
	m.nframes = 0;
	CHECK(lc584_vert_var(&bus, &r, 1, 0.05, CPL_DC50, 1.5f, LFE_BWL_200M, lc584_delay, &m) == 0 && r.cpl[1] == CPL_DC50);
	CHECK(m.nframes >= 3 && m.frames[0].val == 0x414d00 && m.frames[1].val == 0x414d04 && m.frames[2].val == 0x414d02 &&
	    m.lc_fe[1] == 0x414d02);
	CHECK(lc584_var_point(&r, 1, 0.05, CPL_DC50, &range, &v) == 0 && m.lc_dac[0][LDAC_GAIN(1)] == v.gain &&
	    m.lc_dac[0][LDAC_OFFSET(1)] == (uint16_t)(v.zero + 1.5f * v.per_div + 0.5f) && fabsf(r.offset_div[1] - 1.5f) < 0.02f);
	CHECK(lc584_overload_poll(&bus, &r) == 0);
	/* the 1 Mohm amplifier on the path, or not clamped: not with the termination */
	CHECK(lc584_fe_set(&bus, &r, 1, 0x414d00, lc584_delay, &m) == -EINVAL && lc584_fe_set(&bus, &r, 1, 0x414f02, lc584_delay, &m) ==
	    -EINVAL);
	/* overloads: of an input on 1 Mohm, then of this one */
	m.lc_sdrov_hi = 0x8d;
	CHECK(lc584_overload_poll(&bus, &r) == 0);
	m.lc_sdrov_hi = 0x82;
	CHECK(lc584_overload_poll(&bus, &r) == 2);
	m.nframes = 0;
	CHECK(lc584_overload_ground(&bus, &r, 2, lc584_delay, &m) == 0);
	CHECK(m.nframes == 1 && m.lc_fe[1] == 0x416c02 && r.cpl[1] == CPL_GND && r.overload == 2 && r.vdiv[1] == 0.05f &&
	    fabsf(r.offset_div[1] - 1.5f) < 0.02f);
	CHECK(lc584_overload_poll(&bus, &r) == 0);
	CHECK(lc584_vert_var(&bus, &r, 0, 0.05, CPL_DC50, 0, 0, lc584_delay, &m) == 0 && r.overload == 2);
	m.lc_sdrov_hi = 0x80;
	CHECK(lc584_vert_var(&bus, &r, 1, 0.05, CPL_DC50, 0, 0, lc584_delay, &m) == 0 && r.overload == 0);
	/* set by hand, without V/div: off all the same */
	r.vdiv[1] = 0;
	CHECK(lc584_overload_ground(&bus, &r, 2, lc584_delay, &m) == -ENODATA && m.lc_fe[1] == 0x406c02 && r.overload == 2);
	/* back to 1 Mohm: the clamp opens last, at /100 */
	m.nframes = 0;
	CHECK(lc584_vert_var(&bus, &r, 0, 0.05, CPL_DC1M, 0, 0, lc584_delay, &m) == 0 && m.nframes == 3 && m.lc_fe[0] == 0x107600);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0 && r.overload == 0 && r.cpl[1] == CPL_DC1M && r.allow_50ohm &&
	    r.lz[1].kappa == lz.kappa);

	/* the ADC */
	for (i = 0; i < 8; i++)
		m.lc_adc[i] = (uint8_t)(196 - 23 * i);
	for (j = 0; j < 3; j++) {
		memset(adc, 0, sizeof(adc));
		CHECK(m93xx_wdadc_scan(&bus, LC584_SER_WINDOW, adc) == 0 && memcmp(adc, m.lc_adc, sizeof(adc)) == 0);
		m.t_ns += 20000;
	}
	CHECK(m.lc_adc_scans == 3);
	m.lc_adc_dead = true;
	CHECK(m93xx_wdadc_scan(&bus, LC584_SER_WINDOW, adc) == -ETIMEDOUT);
	for (i = 0; i < sizeof(pr) / sizeof(pr[0]); i++)
		CHECK(lc584_probe_code(pr[i].v) == pr[i].code);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the scope finds its inputs' 0 V by itself: lc584_zero_run() */
static double zero_curve(double code, int step)
{
	return var_curve(code, step);
}

static double zero_level(struct mock9304 *m, struct lc584_regs *r, int k)
{
	int8_t s[200];
	struct lc584_acq_info ai;
	int i, sum = 0;

	CHECK(lc584_acq(&bus, r, 200, 1, lc584_delay, m, &ai) == 0 && lc584_in_read(&bus, r, k, 0, s, 200, 1, false) == 0);
	for (i = 0; i < 200; i++)
		sum += s[i];
	return sum / 200.0;
}

/* the ProBus probes: records like an AP020's, one that is not known, records that make no sense, the ports */
static void put_float(uint8_t *p, float f)
{
	uint32_t v;

	memcpy(&v, &f, 4);
	p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

void test_probus(void)
{
	/* made up, but for the numbers of the ports and couplings */
	uint8_t rom[PROBUS_ROM] = { 0x01, 8, 0, 'A', 'P', '0', '2', '0', 0x04, 6, 0x12, 0x34, 0xab, 0xcd, 0x11, 6, 0, 0, 0, 0,
	    0x15, 6, 0, 0, 0, 0, 0x21, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0x22, 11, 0, 0, 0, 0, 0, 0, 0, 0, 1,
	    0x24, 7, 1, 0x46, 0x42, 1, 0, 0x34, 6, 0, 0x10, 0, 0x42, 0x36, 4, 2, 4 };
	static const struct { double v; unsigned code; } sets[] = {
		{ 0, 0x8000 }, { 1, 0xb334 }, { -1, 0x4ccd }, { 2.25, 0xe667 }, { -3, 0x199a }, { 0, 0x8000 } };	/* +-2 V is its range */
	uint8_t got[PROBUS_ROM], bad[PROBUS_ROM];
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct probus p;
	unsigned i, n, code;

	put_float(rom + 16, 10);
	put_float(rom + 22, 0.1f);
	put_float(rom + 28, 2.5f);
	put_float(rom + 32, 5.0f / 65536);
	put_float(rom + 38, -2);
	put_float(rom + 42, 2);
	lc584_setup(&m, &port);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	memset(m.pb_port, 0xff, sizeof(m.pb_port));
	memset(m.pb_high, 0xff, sizeof(m.pb_high));
	CHECK(probus_read(&bus, 2, got, NULL) != 0 && probus_read(&bus, 4, got, NULL) == -EINVAL);	/* no probe */
	memcpy(m.pb_rom[2], rom, sizeof(rom));
	CHECK(probus_read(&bus, 2, got, NULL) == 0 && memcmp(got, rom, sizeof(rom)) == 0);
	CHECK(probus_read(&bus, 1, got, NULL) != 0 && probus_read(&bus, 2, got, NULL) == 0);
	CHECK(probus_parse(got, &p) == 0 && p.on && strcmp(p.name, "AP020") == 0 && strcmp(p.serial, "1234ABCD") == 0 &&
	    p.atten == 10 && p.vdiv_max == 0.1f && p.lo == -2 && p.hi == 2 && p.own == 0 && p.has_ac && p.ctl_dc == 0x10 && p.ctl_ac == 0x42);
	/* the code reaches the latch and the port whole, and the latch is closed when the low byte comes */
	for (i = 0; i < sizeof(sets) / sizeof(sets[0]); i++) {
		CHECK(probus_set(&bus, 2, &p, false, sets[i].v, NULL) == PROBUS_SETTLE_MS && p.set && !p.ac);
		code = (unsigned)m.pb_high[2] << 8 | m.pb_port[2][0];
		CHECK(code == sets[i].code && code == p.code);
		CHECK(fabs((double)p.volts - (sets[i].v > 2 ? 2 : sets[i].v < -2 ? -2 : sets[i].v)) < 5.0 / 65536 + 1e-6);
		CHECK(m.pb_port[2][1] == 0x10);
	}
	n = m.pb_writes;
	CHECK(probus_set(&bus, 2, &p, false, 0, NULL) == 0 && m.pb_writes == n);	/* nothing new */
	CHECK(probus_set(&bus, 2, &p, true, 0, NULL) == PROBUS_SETTLE_AC_MS && m.pb_port[2][1] == 0x42 && p.ac);
	CHECK(probus_set(&bus, 2, &p, true, 0.5, NULL) == PROBUS_SETTLE_MS);
	CHECK(m.pb_writes == n + 8 && pcd8584_write(&bus, LC584_IIC(2), 0x50, 0, NULL) == -EPERM && m.pb_writes == n + 8);
	m.pb_rom[2][0] = 0;		/* pulled off: an error, and everything again on the next one */
	CHECK(probus_set(&bus, 2, &p, true, 0.5, NULL) == 0);
	CHECK(probus_set(&bus, 2, &p, true, 0.6, NULL) < 0 && !p.set);
	m.pb_rom[2][0] = 1;
	CHECK(probus_set(&bus, 2, &p, true, 0.6, NULL) >= 0 && p.set && m.pb_writes == n + 12);

	/* others */
	memcpy(bad, rom, sizeof(bad));
	bad[6] = '5';
	CHECK(probus_parse(bad, &p) == -ENOTSUP && !p.on && strcmp(p.name, "AP050") == 0);
	CHECK(probus_set(&bus, 2, &p, false, 0, NULL) == -EINVAL);
	memcpy(bad, rom, sizeof(bad));
	bad[60] = 0;				/* without the list of couplings: DC only */
	CHECK(probus_parse(bad, &p) == 0 && !p.has_ac && probus_set(&bus, 2, &p, true, 0, NULL) == -EINVAL);
	for (i = 1; i < 62; i += rom[i]) {	/* a length of 1, and one beyond the end */
		memcpy(bad, rom, sizeof(bad));
		bad[i] = 1;
		CHECK(probus_parse(bad, &p) == -EINVAL && !p.on);
		bad[i] = 0xff;
		CHECK(probus_parse(bad, &p) != 0 && !p.on);
	}
	memset(bad, 0xff, sizeof(bad));
	CHECK(probus_parse(bad, &p) == -EINVAL);
	memset(bad, 0, sizeof(bad));
	CHECK(probus_parse(bad, &p) == -EINVAL);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

void test_lc584_zero(void)
{
	static const int steps[] = { 1, 2, 5 };
	static const double drift[4][2] = { { 9, -7 }, { 17.4, -15 }, { -231, 240 }, { 23, -20 } };
	static const enum m93xx_coupling cpls[] = { CPL_DC1M, CPL_AC1M, CPL_DC50, CPL_GND };
	const struct lc584_lz lz = { .att = { 1, 10 }, .kappa = -1, .zero = { 16500, 16500, 16500 }, .slope = { -1, -1, -1 } };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r = { 0 };
	struct lc584_vcal v;
	unsigned done, code, i, n;
	uint32_t fe[4];
	double vd;
	int k, c, range;

	lc584_setup(&m, &port);
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	r.allow_50ohm = true;
	m.lc_curve = zero_curve;
	m.lc_kappa = -6.2e-5;
	CHECK(lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) == -ENODATA && done == 0);
	for (k = 0; k < 4; k++) {
		CHECK(lc584_var_att(&r, k, 10, 100) == 0);
		for (i = 0; i < 3; i++)
			for (code = 3072; code <= 13312; code += 1024)
				CHECK(lc584_var_add(&r, k, steps[i], code, var_curve(code, steps[i]), 8000, m.lc_kappa) == 0);
		CHECK(lc584_lz_set(&r, k, &lz) == 0);
		/* the table's own zeros: older ones */
		for (i = 0; i < LC584_RANGES; i++) {
			CHECK(lc584_var_point(&r, k, m93xx_range_vdiv(M93_RANGE_MIN + (int)i) * 1.001, CPL_DC1M, &range, &v) == 0);
			v.zero = 7990;
			r.vcal[k][i] = v;
		}
		m.lc_zero[k][0] = 8000 + drift[k][0];
		m.lc_zero[k][1] = 8500 + drift[k][1];
		m.lc_volts[k] = 3;			/* kept out by the clamp */
	}
	/* no V/div yet: nothing to come back to */
	CHECK(lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) == -ENODATA);
	for (c = 0; c < 4; c++) {
		const int path = cpls[c] == CPL_DC1M || cpls[c] == CPL_AC1M ? 0 : 1;

		lc584_zero_clear(&r);
		for (k = 0; k < 4; k++)
			CHECK(lc584_vert_var(&bus, &r, k, k == 0 ? 0.002 : 0.05, cpls[c], k == 3 ? 1.5f : 0, k == 1 ? LFE_BWL_25M : 0,
			    lc584_delay, &m) == 0);
		memcpy(fe, m.lc_fe, sizeof(fe));
		m.nframes = 0;
		/* channel 3 stays out */
		CHECK(lc584_zero_run(&bus, &r, 0xb, lc584_delay, &m, &done) == 0 && done == 0xb);
		CHECK(!r.zset[2][path] && memcmp(fe, m.lc_fe, sizeof(fe)) == 0 && r.cpl[1] == cpls[c] && r.offset_div[3] > 1.48f &&
		    r.offset_div[3] < 1.52f);
		for (i = 0, n = 0; i < m.nframes && i < sizeof(m.frames) / sizeof(m.frames[0]); i++) {
			const uint32_t w = m.frames[i].val;

			/* the coupling and attenuator relays of the 1 Mohm path rest; nobody terminates meanwhile but at the end */
			if (m.frames[i].dev >= 0x10 && m.frames[i].dev < 0x14 && (w & LFE_CLAMP) != 0 && (w & LFE_GAIN_X5) != 0) {
				n++;
				if (path == 0)
					CHECK((w & LFE_DC) == (cpls[c] == CPL_AC1M ? 0 : LFE_DC) && (w & LFE_HZ) != 0);
			}
		}
		CHECK(n >= 3);
		for (k = 0; k < 4; k++)
			if (k != 2)
				CHECK(fabs((double)r.zshift[k][path] - drift[k][path]) < 1);
		m.lc_volts[0] = m.lc_volts[1] = m.lc_volts[2] = m.lc_volts[3] = 0;
		/* at every setting the trace is where it should be: a code is 1.1 counts at 2 mV/div */
		CHECK(lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) == 0 && done == 0xf);
		for (vd = 0.002; vd <= (cpls[c] == CPL_DC50 ? 1.0 : 10.0); vd *= c == 0 ? 1.26 : 2.7)
			for (k = 0; k < 4; k++) {
				CHECK(lc584_vert_var(&bus, &r, k, vd, cpls[c], -1, 0, lc584_delay, &m) == 0);
				CHECK(fabs(zero_level(&m, &r, k) + LC584_COUNTS_PER_DIV) < 2.5);
			}
		CHECK(lc584_vert_var(&bus, &r, 0, 0.01, cpls[c], 0, 0, lc584_delay, &m) == 0);	/* a value of the table */
		CHECK(fabs(zero_level(&m, &r, 0)) < 1);
		for (k = 0; k < 4; k++)
			m.lc_volts[k] = 3;
	}
	/* at a slow time base too, and in no time: the rate stays */
	CHECK(lc584_period_set(&r, 100000000) == 0);
	i = r.div_n;
	{
		const uint64_t t0 = m.t_ns;

		CHECK(lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) == 0 && r.div_n == i && m.t_ns - t0 < 400000000);
	}
	/* the levels wander from record to record as on the scope: every run finds all four, each time the same within some codes */
	{
		double worst = 0;
		unsigned bad = 0;

		m.lc_wander = 0.9;
		for (i = 0; i < 300; i++) {
			bad += lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) != 0 || done != 0xf;
			for (k = 0; k < 4; k++)
				worst = fmax(worst, fabs((double)r.zshift[k][1] - drift[k][1]));
		}
		CHECK(bad == 0 && worst > 0.5 && worst < 4);
		m.lc_wander = 0;
	}
	/* an overload's mark stays */
	r.overload = 2;
	CHECK(lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) == 0 && r.overload == 2);
	/* one that cannot be: the others get theirs, this one keeps what it had */
	m.lc_zero[1][1] = 13000;
	m.lc_zero[0][1] += 5;
	CHECK(lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) == -ERANGE && done == 0xd);
	CHECK(fabs((double)r.zshift[1][1] - drift[1][1]) < 1 && fabs((double)r.zshift[0][1] - drift[0][1] - 5) < 1);
	/* one input on all digitizers */
	CHECK(lc584_use(&bus, &r, 0x1, lc584_delay, &m) == 0);
	CHECK(lc584_zero_run(&bus, &r, 0xf, lc584_delay, &m, &done) == 0 && done == 1);
	lc584_zero_clear(&r);
	CHECK(lc584_var_point(&r, 0, 0.01, CPL_DC1M, &range, &v) == 0 && v.zero == 7990);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* when the zeros are due again: a made-up day like the measured start of 2026-12-30, the front ends 5 minutes behind the board */
static double plan_board(double t)
{
	return 26 - 9 * exp(-t / 150) - 5.5 * exp(-t / 900) + (t < 10800 ? 0 : fmin((t - 10800) / 1800, 1) * 5);
}

void test_lc584_zero_plan(void)
{
	/* codes per division at 2, 5, 10, 50 mV/div; the most runs in the first 20 minutes and to the end of the first hour */
	static const struct { float codes; int start, hour; } set[] = { { 29, 21, 33 }, { 73, 18, 25 }, { 145, 13, 17 }, { 727, 8, 11 } };
	struct lc584_zero_plan z = { 0 };
	unsigned v, i, rnd = 1;

	/* one after the other: at once, a minute later, then as the drift has it */
	CHECK(lc584_zero_due(&z, 5, 20, 29) && lc584_zero_wait(&z, 29) == 0);
	lc584_zero_took(&z, 5, 20, true, 100);
	CHECK(!lc584_zero_due(&z, 64, 30, 29) && lc584_zero_due(&z, 65, 20, 29));
	lc584_zero_took(&z, 65, 20, true, 106);				/* 6 codes a minute */
	CHECK(lc584_zero_wait(&z, 29) == LC584_ZERO_MIN_S && fabs(lc584_zero_wait(&z, 200) - 100) < 1e-3);
	CHECK(lc584_zero_wait(&z, -200) == lc584_zero_wait(&z, 200) && lc584_zero_wait(&z, 5000) == 120 && lc584_zero_wait(&z, 0) == 120);
	/* the temperature: a jump, no sooner than a minute later */
	CHECK(!lc584_zero_due(&z, 130, 21.9f, 5000) && lc584_zero_due(&z, 130, 22.1f, 5000) && lc584_zero_due(&z, 130, 17.9f, 5000) &&
	    !lc584_zero_due(&z, 120, 22.1f, 5000));
	lc584_zero_took(&z, 185, 20, true, 106);
	lc584_zero_took(&z, 425, 20, true, 106);
	CHECK(lc584_zero_wait(&z, 29) == 480);
	/* one by hand in between is only noise and changes nothing; one that moved counts */
	lc584_zero_took(&z, 430, 20, true, 109);
	lc584_zero_took(&z, 500, 20, true, 107.4f);
	CHECK(lc584_zero_wait(&z, 29) == 480 && !lc584_zero_due(&z, 979, 20, 29) && lc584_zero_due(&z, 981, 20, 29));
	lc584_zero_took(&z, 525, 20, true, 116);
	CHECK(lc584_zero_wait(&z, 29) == LC584_ZERO_MIN_S && fabs(lc584_zero_wait(&z, 290) - 145) < 1e-3);
	/* one that failed: a minute; the drift counts on from the last good one */
	lc584_zero_took(&z, 700, 21, false, 0);
	CHECK(z.miss && lc584_zero_wait(&z, 5000) == LC584_ZERO_MIN_S && !lc584_zero_due(&z, 759, 21, 29) && lc584_zero_due(&z, 760, 21, 29));
	lc584_zero_took(&z, 760, 21, true, 116);
	CHECK(!z.miss && z.rate == 0 && fabs(lc584_zero_wait(&z, 29) - 470) < 1e-3);
	lc584_zero_took(&z, 90000, 21, true, 117);
	CHECK(lc584_zero_wait(&z, 29) == LC584_ZERO_MAX_S);
	z.set = false;							/* new tables */
	CHECK(!lc584_zero_due(&z, 90050, 21, 29) && lc584_zero_due(&z, 90060, 21, 29));

	for (v = 0; v < sizeof(set) / sizeof(set[0]); v++) {
		double fe = 12, shift = 0, t, worst[3] = { 0 };
		int runs[3] = { 0 };

		memset(&z, 0, sizeof(z));
		for (t = 0; t < 28800; t++) {
			const int p = t < 1200 ? 0 : t < 3600 ? 1 : 2;
			const double temp = plan_board(t) + 0.5 * sin(t / 47) + 0.2 * sin(t / 13);	/* moving air */
			double zero;

			fe += (plan_board(t) - fe) / 300;
			zero = 5 * (fe - 12);
			if (lc584_zero_due(&z, t, (float)temp, set[v].codes)) {
				for (shift = zero - 3, i = 0; i < 12; i++) {		/* 0.5 codes in the rms */
					rnd = rnd * 1103515245u + 12345u;
					shift += 0.5 * ((rnd >> 16 & 0x7fff) / 32768.0);
				}
				lc584_zero_took(&z, t, (float)temp, true, (float)shift);
				runs[p]++;
			}
			if (t < 10800)		/* then the room gets 5 degrees warmer */
				worst[p] = fmax(worst[p], fabs(shift - zero) / (double)set[v].codes);
		}
		CHECK(runs[0] >= 5 && runs[0] <= set[v].start && runs[0] + runs[1] <= set[v].hour && runs[2] >= 5 && runs[2] <= 32);
		CHECK(worst[0] < 0.25 && worst[1] < 0.1 && worst[2] < 0.06);
	}
}

/* V/div from the calibration table, the front-end word, the offset, the file image */
void test_lc584_vert(void)
{
	static const uint16_t mid[4] = { DI_TRIM_MID, DI_TRIM_MID, DI_TRIM_MID, DI_TRIM_MID };
	static uint8_t img[M93_CAL_IMAGE_MAX];
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r, r2;
	uint8_t frame[10];
	int n, k;

	lc584_setup(&m, &port);
	memset(&r, 0, sizeof(r));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_fe_word(0, M93_RANGE_MIN, CPL_DC1M, 0) == (LFE_NORMAL(0) | LFE_GAIN_X5));
	CHECK(lc584_fe_word(1, M93_RANGE_MIN + 1, CPL_DC1M, 0) == (LFE_NORMAL(1) | LFE_GAIN_X2));
	CHECK(lc584_fe_word(2, M93_RANGE_MIN + 4, CPL_AC1M, LFE_BWL_25M) == ((LFE_NORMAL(2) & ~LFE_DC) | LFE_BWL_25M));
	CHECK(lc584_fe_word(0, M93_RANGE_MIN + 6, CPL_DC1M, 0) == 0x107e00);	/* 200 mV, /10: the calibration's */
	CHECK(lc584_fe_word(3, M93_RANGE_MIN + 7, CPL_DC1M, 0) == (LFE_OUT(3) | 0x7e00));
	CHECK(lc584_fe_word(3, M93_RANGE_MIN + 8, CPL_DC1M, 0) == (LFE_OUT(3) | 0x6e00));	/* 1 V: /100 */
	CHECK(lc584_fe_word(3, M93_RANGE_MAX, CPL_DC1M, LFE_BWL_200M) == (LFE_OUT(3) | 0x6e00 | LFE_BWL_200M));

	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, CPL_DC1M, 0, 0, lc584_delay, &m) == -ENODATA);
	r.vcal[1][6] = (struct lc584_vcal){ .gain = 9503, .zero = 8799, .per_div = 32 / -0.0976f, .valid = true };
	CHECK(lc584_vert_set(&bus, &r, 4, M93_RANGE_MIN + 6, CPL_DC1M, 0, 0, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, CPL_DC1M, 0, 3, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, CPL_DC1M, 0, 0, lc584_delay, &m) == 0);
	CHECK(m.lc_fe[1] == lc584_fe_word(1, M93_RANGE_MIN + 6, CPL_DC1M, 0) && r.fe[1] == m.lc_fe[1]);
	CHECK(m.lc_dac[0][LDAC_GAIN(1)] == 9503 && m.lc_dac[0][LDAC_OFFSET(1)] == 8799);
	CHECK(r.range[1] == M93_RANGE_MIN + 6 && r.cpl[1] == CPL_DC1M && r.offset_div[1] == 0);
	/* 2 div up: the code goes down by 2 x 328 */
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, CPL_AC1M, 2, LFE_BWL_200M, lc584_delay, &m) == 0);
	CHECK(m.lc_dac[0][LDAC_OFFSET(1)] == 8799 - 656 && fabs(r.offset_div[1] - 2) < 0.01 && r.cpl[1] == CPL_AC1M);
	CHECK(m.lc_fe[1] == ((LFE_OUT(1) | 0x7a00) | LFE_BWL_200M));
	/* the DAC's end */
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, CPL_DC1M, 100, 0, lc584_delay, &m) == 0);
	CHECK(m.lc_dac[0][LDAC_OFFSET(1)] == 0 && r.offset_div[1] < 27 && r.offset_div[1] > 26);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, CPL_DC1M, -100, 0, lc584_delay, &m) == 0);
	CHECK(m.lc_dac[0][LDAC_OFFSET(1)] == LDAC_CODE_MAX);
	/* init forgets the setting, not the table */
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(r.range[1] == 0 && r.vcal[1][6].valid);

	/* the ADC trims go with the table, and to the digitizer */
	r.trims_known = false;
	r.trim[2] = (struct lc584_trim){ .gain = { 0x1ff, 0x20a, 0x1fb, 0x1ec },
		.offset = { 0x211, 0x1ec, 0x201, 0x201 }, .valid = true };
	CHECK(lc584_trims_apply(&bus, &r) == 0);
	memcpy(frame, m.lc_di[2], sizeof(frame));
	CHECK(lc584_di_trim(&bus, 2, mid, mid) == 0 && memcmp(frame, m.lc_di[2], sizeof(frame)) != 0);
	CHECK(lc584_di_trim(&bus, 2, r.trim[2].gain, r.trim[2].offset) == 0 &&
	    memcmp(frame, m.lc_di[2], sizeof(frame)) == 0);
	CHECK(lc584_trims_apply(&bus, &r) == 0 && memcmp(frame, m.lc_di[2], sizeof(frame)) == 0);	/* known: not again */
	r.trim[1] = (struct lc584_trim){ .gain = { 0x400 }, .valid = true };
	r.trims_known = false;
	CHECK(lc584_trims_apply(&bus, &r) == -EINVAL);
	r.trim[1].valid = false;

	CHECK(lc584_var_att(&r, 3, 9.85, 97.0) == 0 && lc584_var_add(&r, 3, 1, 4000, 310, 9100, -6e-5) == 0);
	CHECK(lc584_level_set(&r, 0, 1.06f, -0.04f, 0.34f) == 0 && lc584_level_set(&r, 3, 1.053f, -0.01f, 0.29f) == 0);
	{	/* init keeps the levels as it does the table */
		struct lc584_regs r3 = r;

		CHECK(lc584_init(&bus, &mi, &r3, lc584_delay, &m, log_fn, NULL) == 0 && r3.level[3].scale == 1.053f);
		CHECK(lc584_init(&bus, &mi, &r3, lc584_delay, &m, log_fn, NULL) == 0);
		for (k = 0; k < 4; k++)
			r.fe[k] = r3.fe[k];
	}
	CHECK(lc584_lz_set(&r, 3, &(struct lc584_lz){ .att = { 0.945f, 9.1f }, .kappa = -0.94f }) == 0);
	CHECK(lc584_late_set(&r, 0, LC584_ILV_4F, -95) == 0 && lc584_late_set(&r, 3, LC584_ILVS, 414) == 0);
	n = lc584_cal_pack(&r, img, sizeof(img));
	CHECK(n > 0 && lc584_cal_pack(&r, img, (unsigned)n - 1) == -ENOSPC);
	memset(&r2, 0, sizeof(r2));
	CHECK(lc584_cal_unpack(&r2, img, (unsigned)n) == 0);
	CHECK(memcmp(r2.ilv, r.ilv, sizeof(r.ilv)) == 0 && r2.ilv[LC584_ILV_1FF].delay[3][0] == 126);
	CHECK(memcmp(r2.vcal, r.vcal, sizeof(r.vcal)) == 0 && memcmp(r2.trim, r.trim, sizeof(r.trim)) == 0);
	CHECK(memcmp(r2.var, r.var, sizeof(r.var)) == 0 && r2.var[3].n[0] == 1);
	for (k = 0; k < 4; k++)
		CHECK(r2.level[k].scale == r.level[k].scale && r2.level[k].centre == r.level[k].centre &&
		    lc584_level_hyst(&r2, k) == lc584_level_hyst(&r, k));
	CHECK(r2.level[3].hyst == 0.29f && r2.level[1].scale == 0);
	CHECK(memcmp(r2.lz, r.lz, sizeof(r.lz)) == 0 && r2.lz[3].att[1] == 9.1f);
	CHECK(memcmp(r2.late, r.late, sizeof(r.late)) == 0 && r2.late[0][0] == -95 && r2.late[3][LC584_ILVS] == 414);
	{	/* a version-7 file, as on the card now: without the trigger's place */
		static uint8_t v7[M93_CAL_IMAGE_MAX];
		unsigned t = (unsigned)n - 4 - (unsigned)sizeof(r.late), j;
		uint32_t sum = 0;

		memcpy(v7, img, t);
		v7[4] = 7;
		v7[6] = (uint8_t)((t - 8) >> 8);
		v7[7] = (uint8_t)(t - 8);
		for (j = 0; j < t; j++)
			sum += v7[j];
		for (j = 0; j < 4; j++)
			v7[t + j] = (uint8_t)(sum >> (24 - 8 * j));
		CHECK(t + 4 == 5988);				/* the size of the copy of 2026-12-30 */
		memset(&r2, 0x5a, sizeof(r2));
		CHECK(lc584_cal_unpack(&r2, v7, t + 4) == 0 && memcmp(r2.lz, r.lz, sizeof(r.lz)) == 0 &&
		    memcmp(r2.level, r.level, sizeof(r.level)) == 0);
		for (j = 0; j < 4 * (LC584_ILVS + 1); j++)
			CHECK(r2.late[j / (LC584_ILVS + 1)][j % (LC584_ILVS + 1)] == 0);
		v7[4] = 8;
		CHECK(lc584_cal_unpack(&r2, v7, t + 4) == -EINVAL);
	}
	{	/* a version-6 file: all but the 50 ohm path */
		static uint8_t v6[M93_CAL_IMAGE_MAX];
		unsigned t = (unsigned)n - 4 - (unsigned)(sizeof(r.lz) + sizeof(r.late)), j;
		uint32_t sum = 0;

		memcpy(v6, img, t);
		v6[4] = 6;
		v6[6] = (uint8_t)((t - 8) >> 8);
		v6[7] = (uint8_t)(t - 8);
		for (j = 0; j < t; j++)
			sum += v6[j];
		for (j = 0; j < 4; j++)
			v6[t + j] = (uint8_t)(sum >> (24 - 8 * j));
		memset(&r2, 0x5a, sizeof(r2));
		CHECK(lc584_cal_unpack(&r2, v6, t + 4) == 0 && memcmp(r2.level, r.level, sizeof(r.level)) == 0 &&
		    memcmp(r2.ref_offset, r.ref_offset, sizeof(r.ref_offset)) == 0 && r2.lz[0].att[0] == 0 && r2.lz[3].kappa == 0);
		v6[4] = 7;
		CHECK(lc584_cal_unpack(&r2, v6, t + 4) == -EINVAL);
	}
	{	/* a version-5 file: the levels without their hysteresis */
		static uint8_t v5[M93_CAL_IMAGE_MAX];
		unsigned t = (unsigned)n - 4 - (unsigned)(sizeof(r.level) + sizeof(r.lz) + sizeof(r.late)), j;
		uint32_t sum = 0;

		memcpy(v5, img, t);
		for (j = 0; j < 4; j++, t += 8)
			memcpy(v5 + t, &r.level[j], 8);
		v5[4] = 5;
		v5[6] = (uint8_t)((t - 8) >> 8);
		v5[7] = (uint8_t)(t - 8);
		for (j = 0; j < t; j++)
			sum += v5[j];
		for (j = 0; j < 4; j++)
			v5[t + j] = (uint8_t)(sum >> (24 - 8 * j));
		memset(&r2, 0x5a, sizeof(r2));
		CHECK(lc584_cal_unpack(&r2, v5, t + 4) == 0 && memcmp(r2.ref_offset, r.ref_offset, sizeof(r.ref_offset)) == 0);
		CHECK(r2.lz[3].att[0] == 0 && r2.level[0].scale == 1.06f && r2.level[0].centre == -0.04f && r2.level[3].scale == 1.053f &&
		    r2.level[3].centre == -0.01f && r2.level[1].scale == 0);
		for (j = 0; j < 4; j++)
			CHECK(lc584_level_hyst(&r2, (int)j) == LC584_HYST_DIV);
	}
	{	/* a version-4 file: all but the levels, which go back to nominal */
		static uint8_t v4[M93_CAL_IMAGE_MAX];
		unsigned t = (unsigned)n - 4 - (unsigned)(sizeof(r.level) + sizeof(r.lz) + sizeof(r.late)), j;
		uint32_t sum = 0;

		memcpy(v4, img, t);
		v4[4] = 4;
		v4[6] = (uint8_t)((t - 8) >> 8);
		v4[7] = (uint8_t)(t - 8);
		for (j = 0; j < t; j++)
			sum += v4[j];
		for (j = 0; j < 4; j++)
			v4[t + j] = (uint8_t)(sum >> (24 - 8 * j));
		memset(&r2, 0x5a, sizeof(r2));
		CHECK(lc584_cal_unpack(&r2, v4, t + 4) == 0 && memcmp(r2.ilv, r.ilv, sizeof(r.ilv)) == 0 &&
		    memcmp(r2.ref_offset, r.ref_offset, sizeof(r.ref_offset)) == 0 && r2.level[0].scale == 0 && r2.level[3].centre == 0);
		v4[4] = 5;
		CHECK(lc584_cal_unpack(&r2, v4, t + 4) == -EINVAL);
	}
	{	/* a version-2 file (the table and the trims) from before VAR */
		static uint8_t v2[M93_CAL_IMAGE_MAX];
		unsigned t = 8 + (unsigned)(sizeof(r.vcal) + sizeof(r.trim)), j;
		uint32_t sum = 0;

		memcpy(v2, img, t);
		v2[4] = 2;
		v2[6] = (uint8_t)((t - 8) >> 8);
		v2[7] = (uint8_t)(t - 8);
		for (j = 0; j < t; j++)
			sum += v2[j];
		v2[t] = (uint8_t)(sum >> 24);
		v2[t + 1] = (uint8_t)(sum >> 16);
		v2[t + 2] = (uint8_t)(sum >> 8);
		v2[t + 3] = (uint8_t)sum;
		memset(&r2, 0x5a, sizeof(r2));
		CHECK(lc584_cal_unpack(&r2, v2, t + 4) == 0 && memcmp(r2.trim, r.trim, sizeof(r.trim)) == 0 &&
		    r2.var[3].n[0] == 0 && r2.var[0].att[0] == 0 && r2.ilv[LC584_ILV_1F].delay[0][0] == 93 &&
		    r2.ref_offset[1] == 0);
		v2[4] = 4;
		CHECK(lc584_cal_unpack(&r2, v2, t + 4) == -EINVAL);
	}
	{	/* a version-1 file (the table alone) from before the trims */
		static uint8_t v1[1024];
		unsigned t = 8 + (unsigned)sizeof(r.vcal), j;
		uint32_t sum = 0;

		memcpy(v1, img, t);
		v1[4] = 1;
		v1[6] = (uint8_t)((t - 8) >> 8);
		v1[7] = (uint8_t)(t - 8);
		for (j = 0; j < t; j++)
			sum += v1[j];
		v1[t] = (uint8_t)(sum >> 24);
		v1[t + 1] = (uint8_t)(sum >> 16);
		v1[t + 2] = (uint8_t)(sum >> 8);
		v1[t + 3] = (uint8_t)sum;
		memset(&r2, 0x5a, sizeof(r2));
		CHECK(lc584_cal_unpack(&r2, v1, t + 4) == 0 && memcmp(r2.vcal, r.vcal, sizeof(r.vcal)) == 0 &&
		    !r2.trim[0].valid && !r2.trim[2].valid);
		CHECK(lc584_cal_unpack(&r2, v1, t + 3) == -EINVAL);
	}
	img[20] ^= 1;
	CHECK(lc584_cal_unpack(&r2, img, (unsigned)n) == -EINVAL);
	img[20] ^= 1;
	CHECK(lc584_cal_unpack(&r2, img, (unsigned)n - 1) == -EINVAL);
	for (k = 0; k < 4; k++)
		CHECK(r.fe[k] == m.lc_fe[k]);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}
