/*
 * Host tests for the portable bus, model and panel code against simulated hardware.
 * Run: make -C sw/host
 */
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bus.h"
#include "fp.h"
#include "fp_map.h"
#include "mock9304.h"
#include "model.h"
#include "ui.h"
#include "wave_sim.h"

static int failures, checks;

void test_math(int *checks, int *failures);
void test_demod(int *checks, int *failures);

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

static bool verbose;

static void log_fn(void *arg, const char *fmt, ...)
{
	va_list ap;

	(void)arg;
	if (!verbose)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static struct bus bus;		/* large (trace ring): static */

static void setup(struct mock9304 *m, struct bus_port *port)
{
	mock9304_init(m);
	mock9304_port(m, port);
	bus_init(&bus, port, 0);
	bus_acq_reset(&bus, false);
}

static void test_bus_basics(void)
{
	struct mock9304 m;
	struct bus_port port;
	uint16_t w;
	uint8_t b;
	unsigned pw;

	setup(&m, &port);
	CHECK(m.busen);
	CHECK((m.ctrl & CTRL_SAFE) == CTRL_SAFE);

	/* silent address: -EIO, BERR counted and cleared */
	CHECK(bus_read16(&bus, 0x03700000, &w) == -EIO);
	CHECK(bus.berr_count == 1);
	CHECK(!m.berr);
	CHECK(bus_read16(&bus, 0x03100000, &w) == 0);

	/* PAGE written once per 128 KB window */
	pw = m.page_writes;
	bus_read16(&bus, 0x03100000, &w);
	bus_read16(&bus, 0x03100010, &w);
	CHECK(m.page_writes == pw);
	bus_read16(&bus, 0x03120000, &w);
	CHECK(m.page_writes == pw + 1);

	/* odd 8-bit register through BA0F on the even lane */
	CHECK(bus_write8(&bus, 0x03080003, 0x5a) == 0);
	CHECK(m.opt_odd == 0x5a);
	CHECK(bus_read8(&bus, 0x03080003, &b) == 0 && b == 0x5a);
	CHECK(bus_read16(&bus, 0x03080001, &w) == -EINVAL);

	/* nothing answers at the wrong _CCPU level */
	bus_ctrl(&bus, CTRL_PP1, CTRL_PP1);
	CHECK(!bus_probe(&bus, M93_BUF(3), 2));
	bus_ctrl(&bus, CTRL_PP1, 0);
	CHECK(bus_probe(&bus, M93_BUF(3), 2));
	/* the DAC is write-only: writes are acknowledged, reads never */
	CHECK(bus_write16(&bus, M93_DAC, 0x7fff) == 0 && !bus_probe(&bus, M93_DAC, 2));

	CHECK(m.violations == 0);
	mock9304_free(&m);
}

static void test_block_and_trace(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct bus_trace_entry e;
	uint16_t out[300], in[300];
	unsigned i;

	setup(&m, &port);
	bus_trace_enable(&bus, true);
	for (i = 0; i < 300; i++)
		out[i] = (uint16_t)((i & 0xff) << 8);
	/* crosses a 128 KB page */
	CHECK(bus_write16_block(&bus, 0x0201ff00, out, 300) == 0);
	CHECK(bus_read16_block(&bus, 0x0201ff00, in, 300) == 0);
	for (i = 0; i < 300; i++)
		CHECK((in[i] & 0xff00) == out[i]);
	CHECK(bus_trace_count(&bus) == 2);
	CHECK(bus_trace_get(&bus, 1, &e) == 1 && e.op == BUS_RD16 && e.addr == 0x0201ff00 && e.data == 300);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

static void test_serial(void)
{
	struct mock9304 m;
	struct bus_port port;
	uint8_t tx[2] = { 0xa5, 0x3c }, rx[2];

	setup(&m, &port);
	CHECK(bus_serial(&bus, M93_SER_STATUS, NULL, rx, 8, SER_STROBE_BEFORE | SER_END) == 0);
	CHECK(rx[0] == 0xc5);
	CHECK(m.ser_clocks == 8);
	CHECK(m.ctrl & CTRL_SER_N);		/* back in parallel mode */

	m.ser_in = 0;
	bus_serial(&bus, 0x01410000, tx, NULL, 16, SER_STROBE_AFTER);
	CHECK((m.ser_in & 0xffff) == 0xa53c);
	CHECK(m.ser_dev == 0x10);
	m.ser_in = 0;
	bus_serial(&bus, 0x01410000, tx, NULL, 16, SER_LSB_FIRST);
	CHECK((m.ser_in & 0xffff) == 0x3ca5);	/* frame bits reversed on the wire */
	m.ser_in = 0;
	bus_serial(&bus, 0x01410000, tx, NULL, 8, 0);
	CHECK((m.ser_in & 0xff) == 0xa5);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

static void test_identify(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	uint32_t pts;

	setup(&m, &port);
	m.ccpu_pp1 = true;		/* the level is found, whichever it is */
	CHECK(model_detect(&bus, &mi, log_fn, NULL) == 0);
	CHECK(mi.family == FAMILY_93XX);
	CHECK(mi.cls == 0);
	CHECK(mi.ccpu_pp1);
	CHECK(strcmp(mi.name, "9304") == 0);

	CHECK(m93xx_mem_size(&bus, 0, 1u << 20, &pts, log_fn, NULL) == 0);
	CHECK(pts == 50 * 1024);
	m.status_reg = 0x85;
	CHECK(model_detect(&bus, &mi, log_fn, NULL) == 0);
	CHECK(strcmp(mi.name, "931x") == 0);

	/* BBB 2026-11-14: the DAC is on the 9304's CPU card; the channel 4 buffer finds the _CCPU level */
	m.status_reg = 0xc0;
	m.no_dac = true;
	CHECK(model_detect(&bus, &mi, log_fn, NULL) == 0);
	CHECK(strcmp(mi.name, "9304") == 0 && mi.ccpu_pp1);
	m.no_dac = false;

	/* an odd 8-bit read (the LC584 signature) must not leave BA0F on for the next word access */
	{
		uint8_t b;
		uint16_t w;

		bus_read8(&bus, 0x03080003u, &b);
		CHECK(bus_read16(&bus, M93_BUF(3), &w) == 0);
		CHECK((bus.ctrl & CTRL_BA0F) == 0);
	}

	m.ccpu_pp1 = false;
	m.busen = false;		/* no main board answers at all */
	CHECK(model_detect(&bus, &mi, log_fn, NULL) == -ENODEV);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* BBB 2026-12-12: the LC584's 9614-3 rev E answers in the register window with PP1 = 1, MTC428 revision 0x1d */
static void test_identify_lc584(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;

	setup(&m, &port);
	m.lc584 = true;
	m.mtc[MTC428_REV] = 0x1d;
	m.mtc[MTC428_DRAM_INC] = 0x01;
	CHECK(model_detect(&bus, &mi, log_fn, NULL) == 0);
	CHECK(mi.family == FAMILY_LC584 && strcmp(mi.name, "LC584") == 0 && mi.ccpu_pp1);
	CHECK((bus.ctrl & (CTRL_PP1 | CTRL_PP2)) == CTRL_PP1);
	CHECK(m.mtc[MTC428_DRAM_INC] == 0x01);		/* restored after the write test */

	/* the earlier programming: signature 0x96 at +7 (odd, BA0F), and no write */
	m.mtc[MTC428_REV] = 0x02;
	m.mtc[MTC428_SIG] = 0x96;
	m.mtc[MTC428_DRAM_INC] = 0x33;
	CHECK(model_detect(&bus, &mi, log_fn, NULL) == 0 && mi.family == FAMILY_LC584);
	CHECK(m.mtc[MTC428_DRAM_INC] == 0x33);

	m.mtc[MTC428_SIG] = 0x00;
	CHECK(model_detect(&bus, &mi, log_fn, NULL) == -ENODEV);
	CHECK(mi.family == FAMILY_UNKNOWN);
	CHECK((bus.ctrl & (CTRL_PP1 | CTRL_PP2)) == 0);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* BBB 2026-12-12: PP1 = PP2 = 1 is the buffer window, and each read returns the previous access's word */
static void test_lc584_buffer(void)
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

/* BBB 2026-12-13: the set-up of docs/04 §6 ran on the instrument; SDROV read 80ff before it */
static void test_lc584_init(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;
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
static void test_lc584_calbnc(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;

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
static void test_lc584_cal(void)
{
	static const uint16_t gain[4] = { 0x201, 0x202, 0x203, 0x204 };		/* ADC a..d */
	static const uint16_t offset[4] = { 0x101, 0x102, 0x103, 0x3ff };
	static const uint16_t field[8] = { 0x201, 0x101, 0x204, 0x3ff, 0x202, 0x102, 0x203, 0x103 };
	static const uint16_t high[4] = { 0x200, 0x400, 0x200, 0x200 };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;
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
static void test_lc584_acq(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;
	struct lc584_acq_info ai;

	lc584_setup(&m, &port);
	memset(&ai, 0, sizeof(ai));
	memset(&r, 0x5a, sizeof(r));				/* lc584_init sets what the acquisition needs */
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_acq_transfer(&bus, &r, &ai) == -EINVAL);	/* nothing acquired */
	CHECK(lc584_acq_arm(&bus, &r, LC584_ACQ_MIN - 1) == -EINVAL);
	CHECK(lc584_acq_arm(&bus, &r, LC584_ACQ_MAX + 1) == -EINVAL);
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
static void test_lc584_trig(void)
{
	static const struct { uint32_t n, delay, div; } geo[] = {
		{ 1072, 536, 40 }, { 1072, 0, 40 }, { 1072, 107, 40 }, { 1072, 1072, 40 }, { 10000, 5000, 40 },
		{ 1000, 500, 2 }, { 2000, 400, 5 }, { 10000, 5000, 400 },
	};
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;
	struct lc584_acq_info ai;
	unsigned i, j, bad;
	uint64_t first;
	uint8_t st = 0;

	lc584_setup(&m, &port);
	memset(&ai, 0, sizeof(ai));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_acq_arm_trig(&bus, &r, 1072, 536) == -EINVAL);		/* no trigger set */
	CHECK(r.trig_skew_ps == LC584_TRIG_SKEW_PS);
	r.trig_skew_ps = 0;							/* the mock has none */
	CHECK(lc584_trig_code(0) == 8192 && lc584_trig_code(-3) == 5192 && lc584_trig_code(9) == LDAC_CODE_MAX - 1 &&
	    lc584_trig_code(-9) == 0);
	CHECK(lc584_trig_set(&bus, &r, 2, true, LTC_HFREJ, 0x1234, lc584_delay, &m) == 0);
	CHECK(m.lc_fe[2] == (LFE_NORMAL(2) | LFE_TRIG) && !(m.lc_fe[0] & LFE_TRIG));
	CHECK(memcmp(m.lc_trctl, "\x03\x02\x03\x02\x03\x38\x03\x02\x03\x02", 10) == 0 && m.lc_trtv == 0xa0);
	CHECK(m.lc_dac[1][3] == 0x1234 && m.lc_dac[1][7] == 0x3fff && m.lc_dac[0][3] == 0x3fff && m.lc_dac[2][3] == 0x3fff);
	CHECK(m.lc_dac[1][1] == LDAC_GAIN_NOM && m.lc_dac[2][1] == 0x3fff);	/* gains and the CAL BNC as they were */
	CHECK(memcmp(&m.lmst[0x18], "\x00\x10\x2f\x20\x1e", 5) == 0 && memcmp(&m.lmst[0x10], "\x00\x00\x29\x20\xa7", 5) == 0);
	CHECK(m.lmst[7] == 0x41 && m.lmst[0xf] == 0x20 && m.lmst[0x17] == 0xc0 && m.lmst[0x1f] == 0xff);
	/* the pick-off follows the source, and a front-end change keeps it */
	CHECK(lc584_trig_set(&bus, &r, 0, false, LTC_DC, 8192, lc584_delay, &m) == 0);
	CHECK((m.lc_fe[0] & LFE_TRIG) && !(m.lc_fe[2] & LFE_TRIG) && m.lmst[0x19] == 0x01);
	CHECK(lc584_fe_set(&bus, &r, 0, LFE_NORMAL(0) | LFE_BWL_25M, lc584_delay, &m) == 0);
	CHECK(m.lc_fe[0] == (LFE_NORMAL(0) | LFE_BWL_25M | LFE_TRIG) && r.fe[0] == m.lc_fe[0]);
	CHECK(lc584_trig_set(&bus, &r, 4, false, LTC_DC, 0, lc584_delay, &m) == -EINVAL);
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
static void test_lc584_var(void)
{
	static const int steps[] = { 1, 2, 5 };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;
	struct lc584_vcal v;
	double vd, s, worst = 0;
	unsigned code, i;
	int k, range, j;

	lc584_setup(&m, &port);
	memset(&r, 0, sizeof(r));
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(lc584_var_point(&r, 0, 0.7, &range, &v) == -ENODATA);		/* no data yet */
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
	CHECK(lc584_var_point(&r, 1, 0.5, &range, &v) == 0 && range == M93_RANGE_MIN + 7 && v.gain == 1007);
	CHECK(lc584_var_point(&r, 1, 0.002, &range, &v) == 0 && range == M93_RANGE_MIN && v.gain == 1000);
	CHECK(lc584_var_point(&r, 1, 5.0, &range, &v) == 0 && range == M93_RANGE_MAX && v.gain == 1010);
	/* any other: the path of the table's setting below, the code of 32 counts a division */
	for (vd = 0.00201; vd < 10; vd *= 1.0137) {
		const int jj = vd < 0.005 ? 0 : vd < 0.01 ? 1 : vd < 0.1 ? 2 : vd < 1 ? 5 : 8;
		const double att = vd < 0.1 ? 1 : vd < 1 ? 9.85 : 97.0, want = LC584_COUNTS_PER_DIV * att / vd;
		const int st = vd < 0.005 ? 5 : vd < 0.01 ? 2 : 1;

		if (lc584_var_point(&r, 2, vd, &range, &v) != 0) {
			CHECK(0);
			continue;
		}
		CHECK(range >= M93_RANGE_MIN + jj && (lc584_fe_word(2, range, false, 0) & LFE_ATT1M_100) ==
		    (lc584_fe_word(2, M93_RANGE_MIN + jj, false, 0) & LFE_ATT1M_100));
		s = var_curve(v.gain, st);
		/* one code is 0.03 % at most here; the cubic between knots 1024 apart on this smooth curve, 0.5 % */
		if (fabs(s / want - 1) > worst)
			worst = fabs(s / want - 1);
		CHECK(fabs(v.zero - (9000 - v.gain / 40.0)) <= 1.0);
		CHECK(fabs(v.per_div - LC584_COUNTS_PER_DIV / (-6.2e-5 * want)) < 0.01 * fabs(v.per_div));
	}
	CHECK(worst < 0.005);
	/* 10 V: /100, x1; beyond the ends: refused */
	CHECK(lc584_var_point(&r, 0, 10.0, &range, &v) == 0 && range == M93_RANGE_MAX + 1 &&
	    (lc584_fe_word(0, range, false, 0) & LFE_ATT1M_100) == LFE_ATT1M_100);
	CHECK(lc584_var_point(&r, 0, 10.5, &range, &v) == -EINVAL && lc584_var_point(&r, 0, 0.0019, &range, &v) ==
	    -EINVAL);
	CHECK(lc584_var_point(&r, 0, 0.0999, &range, &v) == 0 && lc584_var_point(&r, 0, 0.051, &range, &v) == 0);
	r.var[0].att[1] = 50;		/* 10 V would need 160 counts/V: below the first knot */
	CHECK(lc584_var_point(&r, 0, 10.0, &range, &v) == -ENODATA);
	/* the DACs and the front end */
	CHECK(lc584_vert_var(&bus, &r, 1, 0.7, false, 0.5f, 0, lc584_delay, &m) == 0);
	CHECK(lc584_var_point(&r, 1, 0.7, &range, &v) == 0);
	CHECK(m.lc_dac[0][LDAC_GAIN(1)] == v.gain && r.fe[1] == m.lc_fe[1] && r.fe[1] == lc584_fe_word(1, range, false, 0));
	CHECK(fabsf(r.vdiv[1] - 0.7f) < 1e-6f && r.range[1] == M93_RANGE_MIN + 7 && fabsf(r.offset_div[1] - 0.5f) < 0.02f);
	CHECK(lc584_vert_var(&bus, &r, 1, 0.5, false, 0, 0, lc584_delay, &m) == 0 && r.gain[1] == 1007 &&
	    fabsf(r.vdiv[1] - 0.5f) < 1e-6f);
	CHECK(lc584_vert_var(&bus, &r, 1, 10.0, false, 0, 0, lc584_delay, &m) == 0 && r.range[1] == M93_RANGE_MAX);
	CHECK(lc584_vert_var(&bus, &r, 1, 0.7, false, 0, LFE_DC, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 3, false, 0, 0, lc584_delay, &m) == 0 &&
	    fabsf(r.vdiv[1] - 0.02f) < 1e-6f);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the time base: the dividers, the best one for a period, the FD code at the start */
static void test_lc584_rate(void)
{
	static const uint32_t ns[] = { 2, 4, 5, 8, 10, 20, 40, 80, 160, 200, 400, 4000, 400000, 4000000 };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;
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
static void test_lc584_rec_read(void)
{
	static int8_t got[3000];
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct lc584_regs r;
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
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the software trigger */
static void test_lc584_edge(void)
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

/* V/div from the calibration table, the front-end word, the offset, the file image */
static void test_lc584_vert(void)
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
	CHECK(lc584_fe_word(0, M93_RANGE_MIN, false, 0) == (LFE_NORMAL(0) | LFE_GAIN_X5));
	CHECK(lc584_fe_word(1, M93_RANGE_MIN + 1, false, 0) == (LFE_NORMAL(1) | LFE_GAIN_X2));
	CHECK(lc584_fe_word(2, M93_RANGE_MIN + 4, true, LFE_BWL_25M) == ((LFE_NORMAL(2) & ~LFE_DC) | LFE_BWL_25M));
	CHECK(lc584_fe_word(0, M93_RANGE_MIN + 6, false, 0) == 0x107e00);	/* 200 mV, /10: the calibration's */
	CHECK(lc584_fe_word(3, M93_RANGE_MIN + 7, false, 0) == (LFE_OUT(3) | 0x7e00));
	CHECK(lc584_fe_word(3, M93_RANGE_MIN + 8, false, 0) == (LFE_OUT(3) | 0x6e00));	/* 1 V: /100 */
	CHECK(lc584_fe_word(3, M93_RANGE_MAX, false, LFE_BWL_200M) == (LFE_OUT(3) | 0x6e00 | LFE_BWL_200M));

	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, false, 0, 0, lc584_delay, &m) == -ENODATA);
	r.vcal[1][6] = (struct lc584_vcal){ .gain = 9503, .zero = 8799, .per_div = 32 / -0.0976f, .valid = true };
	CHECK(lc584_vert_set(&bus, &r, 4, M93_RANGE_MIN + 6, false, 0, 0, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, false, 0, 3, lc584_delay, &m) == -EINVAL);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, false, 0, 0, lc584_delay, &m) == 0);
	CHECK(m.lc_fe[1] == lc584_fe_word(1, M93_RANGE_MIN + 6, false, 0) && r.fe[1] == m.lc_fe[1]);
	CHECK(m.lc_dac[0][LDAC_GAIN(1)] == 9503 && m.lc_dac[0][LDAC_OFFSET(1)] == 8799);
	CHECK(r.range[1] == M93_RANGE_MIN + 6 && !r.ac[1] && r.offset_div[1] == 0);
	/* 2 div up: the code goes down by 2 x 328 */
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, true, 2, LFE_BWL_200M, lc584_delay, &m) == 0);
	CHECK(m.lc_dac[0][LDAC_OFFSET(1)] == 8799 - 656 && fabs(r.offset_div[1] - 2) < 0.01 && r.ac[1]);
	CHECK(m.lc_fe[1] == ((LFE_OUT(1) | 0x7a00) | LFE_BWL_200M));
	/* the DAC's end */
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, false, 100, 0, lc584_delay, &m) == 0);
	CHECK(m.lc_dac[0][LDAC_OFFSET(1)] == 0 && r.offset_div[1] < 27 && r.offset_div[1] > 26);
	CHECK(lc584_vert_set(&bus, &r, 1, M93_RANGE_MIN + 6, false, -100, 0, lc584_delay, &m) == 0);
	CHECK(m.lc_dac[0][LDAC_OFFSET(1)] == LDAC_CODE_MAX);
	/* init forgets the setting, not the table */
	CHECK(lc584_init(&bus, &mi, &r, lc584_delay, &m, log_fn, NULL) == 0);
	CHECK(r.range[1] == 0 && r.vcal[1][6].valid);

	/* the ADC trims go with the table, and to the digitizer */
	r.trim[2] = (struct lc584_trim){ .gain = { 0x1ff, 0x20a, 0x1fb, 0x1ec },
		.offset = { 0x211, 0x1ec, 0x201, 0x201 }, .valid = true };
	CHECK(lc584_trims_apply(&bus, &r) == 0);
	memcpy(frame, m.lc_di[2], sizeof(frame));
	CHECK(lc584_di_trim(&bus, 2, mid, mid) == 0 && memcmp(frame, m.lc_di[2], sizeof(frame)) != 0);
	CHECK(lc584_di_trim(&bus, 2, r.trim[2].gain, r.trim[2].offset) == 0 &&
	    memcmp(frame, m.lc_di[2], sizeof(frame)) == 0);
	r.trim[1] = (struct lc584_trim){ .gain = { 0x400 }, .valid = true };
	CHECK(lc584_trims_apply(&bus, &r) == -EINVAL);
	r.trim[1].valid = false;

	CHECK(lc584_var_att(&r, 3, 9.85, 97.0) == 0 && lc584_var_add(&r, 3, 1, 4000, 310, 9100, -6e-5) == 0);
	n = lc584_cal_pack(&r, img, sizeof(img));
	CHECK(n > 0 && lc584_cal_pack(&r, img, (unsigned)n - 1) == -ENOSPC);
	memset(&r2, 0, sizeof(r2));
	CHECK(lc584_cal_unpack(&r2, img, (unsigned)n) == 0);
	CHECK(memcmp(r2.vcal, r.vcal, sizeof(r.vcal)) == 0 && memcmp(r2.trim, r.trim, sizeof(r.trim)) == 0);
	CHECK(memcmp(r2.var, r.var, sizeof(r.var)) == 0 && r2.var[3].n[0] == 1);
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
		    r2.var[3].n[0] == 0 && r2.var[0].att[0] == 0);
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

static void test_init(void)
{
	static const uint8_t mst[] = { 0xbf, 0xff, 0xff, 0xff, 0xff, 0x00, 0x60 };
	static const uint8_t fd[] = { 0x00, 0x00, 0x00, 0x13 };
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct m93xx_regs regs;
	int ch;

	setup(&m, &port);
	CHECK(m93xx_init(&bus, &mi, &regs, log_fn, NULL) == 0);
	CHECK(strcmp(mi.name, "9304") == 0);
	for (ch = 0; ch < 4; ch++) {
		CHECK(mi.mem_points[ch] == 50 * 1024);
		CHECK(m.dac[2 * ch] == DAC_MID && m.dac[2 * ch + 1] == DAC_MID);
	}
	CHECK(m.dac[0x14 >> 1] == DAC_MID);	/* CAL DAC */
	CHECK(memcmp(m.mst, mst, sizeof(mst)) == 0);
	CHECK(regs.swreg == SWREG_NORMAL && regs.mst[0] == 0xbf);
	/* multi-byte MTB411 registers big-endian, one byte each; never armed */
	CHECK(memcmp(&m.mtb[MTB_FD], fd, sizeof(fd)) == 0);
	CHECK(m.mtb[0x04] == 0x00 && m.mtb[0x05] == 0x09);
	CHECK(m.mtb[0x02] == 0xff && m.mtb[0x03] == 0xff);
	CHECK(m.mtb[0x13] == 0x01);
	CHECK(m.mtb[MTB_MODE] == 0x08 && m.mtb[MTB_RUN] == 0x00);
	CHECK((bus.ctrl & CTRL_BA0F) == 0);
	CHECK(m.violations == 0);
	CHECK(regs.fd == 19 && m93xx_sample_ns(&regs) == 200);
	CHECK(m93xx_timebase(&bus, &regs, 1999) == 0 && m.mtb[MTB_FD + 2] == 0x07 && m.mtb[MTB_FD + 3] == 0xcf);
	CHECK(m93xx_acq_fill_ns(&regs) == 160u * 20000u && m93xx_acq_settle_ns(&regs) == 8u * 20000u);
	CHECK(m93xx_timebase(&bus, &regs, 0) == 0 && m93xx_acq_settle_ns(&regs) == 20000u);
	CHECK(m93xx_timebase(&bus, &regs, 0xffffffffu) == 0 && m93xx_sample_ns(&regs) == 42949672960ull);

	/* a failing step does not stop the others */
	memset(m.mst, 0, sizeof(m.mst));
	m.no_dac = true;
	CHECK(m93xx_init(&bus, &mi, &regs, log_fn, NULL) == -EIO);
	CHECK(memcmp(m.mst, mst, sizeof(mst)) == 0);

	/* no main board: stops after the identification */
	memset(m.mst, 0, sizeof(m.mst));
	m.busen = false;
	CHECK(m93xx_init(&bus, &mi, &regs, log_fn, NULL) == -ENODEV);
	CHECK(m.mst[6] == 0);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* MTB411 reads: ff after _DSACK, the registers with the fixed-time read (docs/16 §3.3a) */
static void test_mtb_read(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct model_info mi;
	struct m93xx_regs regs;
	uint8_t b, buf[MTB_LEN];

	setup(&m, &port);
	CHECK(m93xx_init(&bus, &mi, &regs, log_fn, NULL) == 0);
	CHECK(bus_read8(&bus, M93_MTB + MTB_MODE, &b) == 0 && b == 0xff);
	CHECK(m93xx_mtb_read(&bus, 0, buf, MTB_LEN) == 0);
	CHECK(memcmp(buf + 0x20, m.mtb + 0x20, MTB_LEN - 0x20) == 0 && buf[MTB_MODE] == 0x08 && buf[0x05] == 0x09);
	CHECK(buf[MTB_RUN] == 0x0a);				/* ST idle */
	CHECK(buf[MTB_FD + 3] == 19);
	CHECK(m.read_ns == 0);					/* normal timing again */
	CHECK(bus_read8(&bus, M93_MTB + 0x05, &b) == 0 && b == 0xff);
	CHECK(m93xx_mtb_read(&bus, 0x3f, buf, 2) == -EINVAL);
	CHECK(m.violations == 0);

	/* a port without the fixed-time mode: normal reads */
	port.read_fixed = NULL;
	CHECK(m93xx_mtb_read(&bus, 0, buf, 1) == 0 && buf[0] == 0xff);
	mock9304_free(&m);
}

static void test_overload(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct m93xx_overload ov = { 0 };
	unsigned clocks;

	setup(&m, &port);
	m.status_reg = 0xc0 | 0x01;		/* ch1 bit set, but device 12 decides */
	CHECK(m93xx_overload_poll(&bus, &ov) == 0);
	CHECK(ov.polls == 1 && ov.hits[0] == 0 && ov.latched == 0);

	/* device 12 is sampled without a clock */
	clocks = m.ser_clocks;
	m.overload = true;
	m.status_reg = 0xc0 | STATUS_OVL_CH(1) | STATUS_OVL_EXT;
	CHECK(m93xx_overload_poll(&bus, &ov) == ((1u << 1) | (1u << M93_OVL_EXT)));
	CHECK(m.ser_clocks - clocks == 8);	/* the status byte only */
	CHECK(ov.status == (0xc0 | 0x22) && ov.hits[1] == 1 && ov.hits[M93_OVL_EXT] == 1);
	/* reported once, counted every time */
	CHECK(m93xx_overload_poll(&bus, &ov) == 0);
	CHECK(ov.hits[1] == 2);
	m.status_reg = 0xc0 | STATUS_OVL_CH(3);
	CHECK(m93xx_overload_poll(&bus, &ov) == (1u << 3));
	CHECK(ov.latched == ((1u << 1) | (1u << 3) | (1u << M93_OVL_EXT)));
	CHECK((bus.ctrl & CTRL_SER_N) != 0);	/* back in parallel mode */
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

static unsigned waited_ms;

static void fake_delay(void *arg, unsigned ms)
{
	(void)arg;
	waited_ms += ms;
}

static void test_fe(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct m93xx_regs regs = { 0 };
	unsigned n;

	setup(&m, &port);
	/* 6.7.0 tables: 5 V/div DC 1 Mohm, 2 mV/div DC 50 ohm, ground */
	CHECK(m93xx_fe_word(20, CPL_DC1M) == 0x8182);
	CHECK(m93xx_fe_word(10, CPL_DC50) == 0xe047);
	CHECK(m93xx_fe_word(20, CPL_GND) == 0x0182);
	CHECK(m93xx_fe_word(9, CPL_GND) == -EINVAL && m93xx_fe_word(20, 5) == -EINVAL);

	/* 16 bits MSB first into the channel's 594 chain, latched by the strobe */
	CHECK(m93xx_fe_write(&bus, &regs, 0, 0x0182, fake_delay, NULL) == 5);
	CHECK(m.reg594[0] == 0x0182 && regs.fe[0] == 0x0182);
	CHECK(m93xx_fe_write(&bus, &regs, 3, 0x0182, NULL, NULL) == 5);
	CHECK(m.reg594[3] == 0x0182 && m.reg594[1] == 0 && m.reg594[2] == 0);

	/* input and DC never switch together: off -> both on goes through input-only */
	regs.fe[1] = 0x0180;
	n = m.nframes;
	waited_ms = 0;
	CHECK(m93xx_fe_write(&bus, &regs, 1, 0x8182, fake_delay, NULL) == 5);
	CHECK(m.nframes == n + 2 && m.frames[n].val == 0x8180 && m.frames[n + 1].val == 0x8182);
	CHECK(m.frames[n].dev == 0x11 && waited_ms > 0);
	/* both on -> both off keeps DC on for a step */
	n = m.nframes;
	CHECK(m93xx_fe_write(&bus, &regs, 1, 0x0180, NULL, NULL) == 5);
	CHECK(m.nframes == n + 2 && m.frames[n].val == 0x0182 && m.frames[n + 1].val == 0x0180);
	/* a gain-only change is not a relay change */
	regs.fe[1] = 0x8182;
	CHECK(m93xx_fe_write(&bus, &regs, 1, 0x8282, NULL, NULL) == 0);

	/* 50 ohm only when allowed */
	CHECK(m93xx_fe_write(&bus, &regs, 2, 0xe047, NULL, NULL) == -EPERM);
	CHECK(m.reg594[2] == 0 && regs.fe[2] == 0);
	CHECK(m93xx_trig_write(&bus, &regs, TRIG_EXT50) == -EPERM && m.reg594[4] == 0);
	regs.allow_50ohm = true;
	CHECK(m93xx_fe_write(&bus, &regs, 2, 0xe047, NULL, NULL) == 5 && m.reg594[2] == 0xe047);
	CHECK(m93xx_trig_write(&bus, &regs, TRIG_EXT50 | 0x0101) == 0 && m.reg594[4] == 0x0181);

	/* overload: ch3 to DC 1 Mohm, range kept; the external trigger loses TRAC50 */
	CHECK(m93xx_overload_action(&bus, &regs, (1u << 2) | (1u << M93_OVL_EXT), NULL, NULL) ==
	    ((1u << 2) | (1u << M93_OVL_EXT)));
	CHECK(m.reg594[2] == 0xe046 && m.reg594[4] == 0x0101);

	/* device 10: relay bits graded */
	CHECK(m93xx_tvext_write(&bus, &regs, 0x10eb, fake_delay, NULL) == 3 && m.reg594[5] == 0x10eb);
	CHECK(m93xx_tvext_write(&bus, &regs, 0x10ab, fake_delay, NULL) == 0);

	/* _RESET clears the registers; the shadows follow with m93xx_fe_reset */
	bus_acq_reset(&bus, true);
	bus_acq_reset(&bus, false);
	m93xx_fe_reset(&regs);
	CHECK(m.reg594[0] == 0 && m.reg594[2] == 0 && regs.fe[2] == 0 && regs.trig == 0);
	CHECK((bus.ctrl & CTRL_SER_N) != 0);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

static void test_acq(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct m93xx_regs regs = { .swreg = SWREG_NORMAL, .rec = M93_REC_POINTS };

	struct m93xx_acq_info ai;

	setup(&m, &port);
	CHECK((bus_status(&bus) & STATUS_ITMB) != 0);		/* idle: _ITMB high */
	CHECK(m93xx_acq_arm(&bus, &regs, 0) == 0);
	CHECK(m.mst[6] == 0 && m.mmc[0] == MMC_MODE_FORCED && m.mmc[1] == 0);	/* RMIE was off: not written */
	CHECK(m.mtb[MTB_PE] == 0 && m.mtb[MTB_PE + 1] == 9 && m.mtb[MTB_PO + 3] == 0);	/* ring 160 */
	CHECK(m.mtb[MTB_RUN] == 1 && m93xx_acq_ready(&bus) && !m93xx_acq_done(&bus));
	/* forced: ST bit 1 clears, but the acquisition runs on until the stop */
	CHECK(m93xx_acq_force(&bus) == 0);
	CHECK(m.mtb[MTB_FORCE] == 0x00 && m.mtb[MTB_FORCE + 1] == 0x01);
	CHECK(m93xx_acq_info(&bus, &ai) == 0 && (ai.st & MTB_ST_WAIT) == 0 && (ai.st & MTB_ST_BUSY) != 0);
	CHECK(!m93xx_acq_done(&bus));
	CHECK(m93xx_acq_stop(&bus, &regs) == 0);
	CHECK(m.mtb[MTB_RUN] == 0 && !m93xx_acq_ready(&bus));

	/* RMIE left on (roll flip-flop: _ITMB low as soon as armed): arm turns it off */
	regs.swreg |= SWREG_RMIE;
	CHECK(m93xx_acq_arm(&bus, &regs, 0) == 0);
	CHECK(m.mst[6] == SWREG_NORMAL && regs.swreg == SWREG_NORMAL && !m93xx_acq_done(&bus));
	m93xx_acq_stop(&bus, &regs);

	/* a real trigger ends it by itself; RT places the trigger */
	m.trig_fires = true;
	m.rt = 6000;
	m.ea = 3;
	regs.fd = 1999;
	CHECK(m93xx_acq_arm(&bus, &regs, 2) == 0 && m.mtb[MTB_PO + 3] == 2);
	CHECK(m93xx_acq_done(&bus));
	CHECK(m93xx_acq_info(&bus, &ai) == 0 && ai.st == 0x92 && ai.ea == 3 && ai.rt == 6000 && ai.it != 0);
	CHECK(m93xx_acq_trig_pos(&regs, &ai, 128, 2) == 128 - 5.25 - 32 - 3);
	CHECK(m93xx_acq_stop(&bus, &regs) == 0 && !m93xx_acq_done(&bus));
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* 6.7.0's edge trigger words (3c7c4, 3cb10) */
static void test_trig(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct m93xx_regs regs = { .swreg = SWREG_NORMAL };

	setup(&m, &port);
	CHECK(m93xx_fe_write(&bus, &regs, 0, (uint16_t)m93xx_fe_word(18, CPL_DC1M), NULL, NULL) == 5);	/* 1 V */
	CHECK(m93xx_fe_write(&bus, &regs, 1, (uint16_t)m93xx_fe_word(10, CPL_DC1M), NULL, NULL) == 5);	/* 2 mV */
	CHECK(m93xx_trig_edge(&bus, &regs, 0, false, TCPL_DC, 0x7900, NULL, NULL) == 0);
	CHECK(m.reg594[0] == 0x8292 && m.reg594[1] == 0xe046);
	CHECK(m.reg594[4] == 0x8e00 && regs.trig == 0x8e00);	/* CAL40, DC, channel, rising */
	CHECK(m.reg594[5] == TVEXT_EDGE && m.dac[0x12 >> 1] == 0x7900 && regs.thr[0] == 0x7900);
	CHECK(m93xx_trig_edge(&bus, &regs, 0, true, TCPL_DC, 0x7900, NULL, NULL) == 0 && m.reg594[4] == 0x8d00);
	/* source moves to ch2, an inverted range: the pick-off follows, the slope bits flip */
	CHECK(m93xx_trig_edge(&bus, &regs, 1, false, TCPL_DC, 0x7000, NULL, NULL) == 0);
	CHECK(m.reg594[0] == 0x8282 && m.reg594[1] == 0xe056 && m.reg594[4] == 0x8d00);
	CHECK(m93xx_trig_edge(&bus, &regs, 1, false, TCPL_HF, 0x7000, NULL, NULL) == 0 && m.reg594[4] == 0x9f00);
	CHECK(m93xx_trig_edge(&bus, &regs, 1, false, TCPL_AC, 0x7000, NULL, NULL) == 0 && m.reg594[4] == 0x9d00);
	/* bandwidth limit: the second ROM row */
	CHECK(m93xx_fe_write(&bus, &regs, 0, 0x8282 | FE_BWL, NULL, NULL) == 0);
	CHECK(m93xx_trig_edge(&bus, &regs, 0, false, TCPL_DC, 0x7900, NULL, NULL) == 0 && m.reg594[4] == 0xc600);
	CHECK(m93xx_trig_edge(&bus, &regs, 4, false, TCPL_DC, 0, NULL, NULL) == -EINVAL);
	CHECK(m93xx_trig_edge(&bus, &regs, 0, false, 5, 0, NULL, NULL) == -EINVAL);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* threshold calibration against the mock's comparator: -70 codes per count, 600 codes hysteresis */
static void test_tcal(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct m93xx_regs regs = { .swreg = SWREG_NORMAL, .rec = M93_REC_POINTS };
	struct m93xx_tcal_point pts[M93_TCAL_POINTS];
	struct m93xx_tcal *c = &regs.tcal[2][0], *ci = &regs.tcal[2][1];
	uint16_t fe0, fe2;
	int i;

	setup(&m, &port);
	m.cmp = true;
	m.cmp_c0 = 33000;
	m.cmp_slope = -70;
	m.cmp_hyst = 600;
	m.per_code = 30.0 / 0x400;
	m.inv_zero = 8;
	m.level[2] = 5.3;
	regs.offset[2] = 0x7000;
	CHECK(m93xx_timebase(&bus, &regs, 99) == 0);
	CHECK(m93xx_fe_write(&bus, &regs, 2, (uint16_t)m93xx_fe_word(17, CPL_DC1M), NULL, NULL) >= 0);	/* 500 mV */
	CHECK(m93xx_trig_edge(&bus, &regs, 0, true, TCPL_DC, 0x7100, NULL, NULL) == 0);
	fe0 = regs.fe[0];
	fe2 = regs.fe[2];
	CHECK(m93xx_tcal_run(&bus, &regs, 2, false, 20, NULL, NULL, pts) == 0);
	CHECK(c->valid && fabsf(c->slope + 70) < 0.5f && fabsf(c->rise - 33300) < 10 && fabsf(c->fall - 32700) < 10);
	for (i = 0; i < M93_TCAL_POINTS; i++) {
		CHECK(fabsf(pts[i].mean - (5.3f + 30 * (i - 2))) < 1.5f);
		CHECK(abs((int)pts[i].rise - (int)pts[i].fall - 600) <= 2);
	}
	/* everything back: FE words, trigger word, threshold, offset, time base */
	CHECK(regs.fe[0] == fe0 && m.reg594[0] == fe0 && regs.fe[2] == fe2 && m.reg594[2] == fe2);
	CHECK(regs.trig == 0x8d00 && m.reg594[4] == 0x8d00 && m.reg594[5] == TVEXT_EDGE);
	CHECK(regs.thr[0] == 0x7100 && m.dac[0x12 >> 1] == 0x7100 && m.dac[5] == 0x7000 && regs.offset[2] == 0x7000);
	CHECK(regs.fd == 99 && m.mtb[MTB_FD + 3] == 99);
	/* the inverting line: the comparator sees 8 - level, so +70 codes per count and the zero moved */
	CHECK(m93xx_tcal_run(&bus, &regs, 2, true, 20, NULL, NULL, pts) == 0);
	CHECK(ci->valid && fabsf(ci->slope - 70) < 0.5f);
	CHECK(fabsf(ci->rise - (33000 - 70 * 8 - 300)) < 10 && fabsf(ci->fall - (33000 - 70 * 8 + 300)) < 10);
	CHECK(regs.fe[2] == fe2 && m.reg594[2] == fe2);
	/* conversion: calibrated, nominal, clamped, the inverse */
	CHECK(m93xx_tcal_code(&regs, 2, false, 10) == (uint16_t)lroundf(c->rise + 10 * c->slope));
	CHECK(m93xx_tcal_code(&regs, 2, true, -10) == (uint16_t)lroundf(c->fall - 10 * c->slope));
	CHECK(m93xx_tcal_code(&regs, 1, false, 0) == 33230 && m93xx_tcal_code(&regs, 1, true, 0) == 32610);
	CHECK(m93xx_tcal_code(&regs, 1, false, 1000) == 0 && m93xx_tcal_code(&regs, 1, false, -1000) == 0xffff);
	CHECK(m93xx_trig_edge(&bus, &regs, 0, false, TCPL_DC, m93xx_tcal_code(&regs, 0, false, 12), NULL, NULL) == 0);
	CHECK(fabs(m93xx_tcal_counts(&regs, 0) - 12) < 0.02);
	/* an inverting range (200 mV/div on ch3) takes the other line */
	CHECK(m93xx_fe_write(&bus, &regs, 2, 0x0840 | 0x8002, NULL, NULL) >= 0 && (regs.fe[2] & FE_INVERT));
	CHECK(m93xx_tcal_code(&regs, 2, false, 10) == (uint16_t)lroundf(ci->rise + 10 * ci->slope));
	CHECK(m93xx_tcal_code(&regs, 2, true, 10) == (uint16_t)lroundf(ci->fall + 10 * ci->slope));
	CHECK(m93xx_trig_edge(&bus, &regs, 2, true, TCPL_DC, m93xx_tcal_code(&regs, 2, true, -7), NULL, NULL) == 0);
	CHECK(fabs(m93xx_tcal_counts(&regs, 2) + 7) < 0.02);
	CHECK(m93xx_fe_write(&bus, &regs, 1, 0x0840 | 0x8002, NULL, NULL) >= 0);	/* uncalibrated: nominal, mirrored */
	CHECK(m93xx_tcal_code(&regs, 1, false, 0) == 32610 && m93xx_tcal_code(&regs, 1, false, 10) == 33297);
	CHECK(m93xx_fe_write(&bus, &regs, 2, fe2, NULL, NULL) >= 0);
	CHECK(m93xx_trig_edge(&bus, &regs, 0, true, TCPL_DC, 0x7100, NULL, NULL) == 0);
	/* no comparator: no line, the old one stays */
	m.cmp = false;
	CHECK(m93xx_tcal_run(&bus, &regs, 1, false, 20, NULL, NULL, NULL) == -ERANGE && !regs.tcal[1][0].valid);
	CHECK(m93xx_tcal_run(&bus, &regs, 4, false, 20, NULL, NULL, NULL) == -EINVAL);
	/* 50 ohm anywhere: refused */
	regs.trig |= TRIG_EXT50;
	CHECK(m93xx_tcal_run(&bus, &regs, 2, false, 20, NULL, NULL, NULL) == -EBUSY);
	regs.trig &= (uint16_t)~TRIG_EXT50;
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* vertical calibration against the mock's VCAL path: ch2 4 % too much gain, zero at -6 counts */
static void test_vcal(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct m93xx_regs regs = { .swreg = SWREG_NORMAL, .rec = M93_REC_POINTS };
	struct m93xx_vcal_report rep;
	const struct m93xx_vcal *v;
	static const struct { int range; double gain; } want[] = {
		{ 18, 32767 / 1.04 }, { 20, 32767 * 0.4 / 1.04 }, { 10, 32767 / 1.04 },
	};
	uint16_t fe1;
	unsigned i;

	setup(&m, &port);
	m.vert = true;
	m.gerr[1] = 1.04;
	m.zero[1] = -6;
	m.per_code = 30.0 / 0x400;
	regs.gain[1] = regs.offset[1] = DAC_MID;
	CHECK(m93xx_vert_set(&bus, &regs, 1, 17, CPL_DC1M, 0, NULL, NULL) >= 0);
	CHECK(m.dac[2] == DAC_MID && m.dac[3] == DAC_MID && regs.range[1] == 17);	/* not calibrated: mid */
	CHECK(m93xx_trig_write(&bus, &regs, 0x8e00) == 0);
	fe1 = regs.fe[1];
	for (i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
		CHECK(m93xx_vcal_run(&bus, &regs, 1, want[i].range, 20, NULL, NULL, &rep) == 0);
		v = &regs.vcal[1][want[i].range - M93_RANGE_MIN];
		CHECK(v->valid && fabs(v->gain - want[i].gain) < want[i].gain * 0.003);
		CHECK(abs((int)v->zero - (0x7fff + 205)) <= 1 && fabsf(v->per_div - 853.3f) < 5);
		CHECK(fabsf(rep.cpd - 25) < 0.05f && fabsf(rep.zero) < 0.5f);
		/* restored */
		CHECK(regs.fe[1] == fe1 && m.reg594[1] == fe1 && regs.trig == 0x8e00 && m.reg594[4] == 0x8e00);
		CHECK(m.dac[2] == DAC_MID && m.dac[3] == DAC_MID && m.dac[0x14 >> 1] == DAC_MID);
	}
	v = &regs.vcal[1][18 - M93_RANGE_MIN];
	CHECK(m93xx_vert_set(&bus, &regs, 1, 18, CPL_DC1M, 0, NULL, NULL) >= 0);
	CHECK(m.dac[2] == v->gain && m.dac[3] == v->zero && regs.gain[1] == v->gain && regs.offset[1] == v->zero);
	CHECK(m93xx_vert_set(&bus, &regs, 1, 18, CPL_DC1M, -1.5, NULL, NULL) >= 0);
	CHECK(m.dac[3] == (uint16_t)lround(v->zero - 1.5 * v->per_div));
	CHECK((m.reg594[1] & FE_COUPLING_MASK) == 0x8002);
	/* the ground level at the calibrated range is 0 counts, 1 division of VCAL is 25 */
	CHECK(m93xx_vert_set(&bus, &regs, 1, 18, CPL_GND, 0, NULL, NULL) >= 0);
	CHECK(fabs(chan_level_for_test(&m, 1)) < 0.5);
	CHECK(m93xx_vcal_run(&bus, &regs, 1, 9, 20, NULL, NULL, NULL) == -EINVAL);
	CHECK(m93xx_vert_set(&bus, &regs, 1, 21, CPL_DC1M, 0, NULL, NULL) == -EINVAL);
	CHECK(m93xx_range_vdiv(10) == 0.002 && m93xx_range_vdiv(20) == 5 && m93xx_range_vdiv(9) == 0);
	/* the file image: round trip, then damaged, short, wrong version */
	{
		static uint8_t img[M93_CAL_IMAGE_MAX];
		struct m93xx_regs r2 = { 0 };
		int n;

		regs.tcal[3][1] = (struct m93xx_tcal){ 1, 2, 3, true };
		n = m93xx_cal_pack(&regs, img, sizeof(img));
		CHECK(n > 0 && n <= M93_CAL_IMAGE_MAX && m93xx_cal_pack(&regs, img, (unsigned)n - 1) == -ENOSPC);
		CHECK(m93xx_cal_unpack(&r2, img, (unsigned)n) == 0);
		CHECK(memcmp(r2.vcal, regs.vcal, sizeof(regs.vcal)) == 0 && memcmp(r2.tcal, regs.tcal, sizeof(regs.tcal)) == 0);
		memset(&r2, 0, sizeof(r2));
		img[20] ^= 1;
		CHECK(m93xx_cal_unpack(&r2, img, (unsigned)n) == -EINVAL && !r2.vcal[1][8].valid);
		img[20] ^= 1;
		CHECK(m93xx_cal_unpack(&r2, img, (unsigned)n - 1) == -EINVAL);
		img[4]++;
		CHECK(m93xx_cal_unpack(&r2, img, (unsigned)n) == -EINVAL);
	}
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* the 937x calibration image and front-end word (no mock of the 937x board yet) */
static void test_cal937(void)
{
	static uint8_t img[M93_CAL_IMAGE_MAX];
	static struct m93xx_regs a, b;
	int n;

	a.vcal[2][5] = (struct m93xx_vcal){ 0x7942, 0x7b65, 481.6f, true };
	a.vcal_g937[2][5] = 2;
	n = m937x_cal_pack(&a, img, sizeof(img));
	CHECK(n > 0 && n <= M93_CAL_IMAGE_MAX && m937x_cal_pack(&a, img, (unsigned)n - 1) == -ENOSPC);
	CHECK(m937x_cal_unpack(&b, img, (unsigned)n) == 0);
	CHECK(memcmp(b.vcal, a.vcal, sizeof(a.vcal)) == 0 && b.vcal_g937[2][5] == 2);
	img[30] ^= 1;
	CHECK(m937x_cal_unpack(&b, img, (unsigned)n) == -EINVAL);
	img[30] ^= 1;
	CHECK(m93xx_cal_unpack(&b, img, (unsigned)n) == -EINVAL);	/* not a 9304 image */
	/* version 2 carries the threshold lines; a version 1 image (without them) still loads */
	a.tcal937[1][2] = (struct m93xx_tcal){ 37200.0f, 37000.0f, -114.0f, true };
	a.vcal_g937[1][5] = 2;
	a.range[1] = M93_RANGE_MIN + 5;
	n = m937x_cal_pack(&a, img, sizeof(img));
	CHECK(img[4] == 2 && m937x_cal_unpack(&b, img, (unsigned)n) == 0 && b.tcal937[1][2].valid &&
	    b.tcal937[1][2].slope == -114.0f);
	{
		unsigned n1 = 8 + sizeof(a.vcal) + sizeof(a.vcal_g937), i;
		uint32_t s = 0;

		img[4] = 1;
		img[6] = (uint8_t)((n1 - 8) >> 8);
		img[7] = (uint8_t)(n1 - 8);
		for (i = 0; i < n1; i++)
			s += img[i];
		img[n1] = (uint8_t)(s >> 24);
		img[n1 + 1] = (uint8_t)(s >> 16);
		img[n1 + 2] = (uint8_t)(s >> 8);
		img[n1 + 3] = (uint8_t)s;
		memset(&b, 0, sizeof(b));
		CHECK(m937x_cal_unpack(&b, img, n1 + 4) == 0 && b.vcal_g937[2][5] == 2 && !b.tcal937[1][2].valid);
		CHECK(m937x_cal_unpack(&b, img, (unsigned)n) == -EINVAL);
	}
	{
		uint16_t code;

		CHECK(m937x_tcal_code(&a, 1, false, 10, &code) == 0 && code == 37200 - 1140);
		CHECK(m937x_tcal_code(&a, 1, true, 0, &code) == 0 && code == 37000);
		CHECK(m937x_tcal_code(&a, 0, false, 0, &code) == -ENODATA);
		a.range[1] = M93_RANGE_MIN + 4;		/* G0 there: no line */
		CHECK(m937x_tcal_code(&a, 1, false, 0, &code) == -ENODATA);
	}
	/* ch1 of 4: ENC, 1 Mohm, /100, G x5, DC, offset DAC on the VOFF1 high table */
	CHECK(m937x_fe_word(0, 4, 100, 1, true) == (FE937_ENC | FE937_G0 | FE937_1LZ | FE937_10LZ | FE937_10HZ |
	    FE937_DC | FE937_HZ | FE937_1VOFF));
	CHECK((m937x_fe_word(3, 4, 1, 0, false) & (FE937_ENA | FE937_100HZ | FE937_10HZ | FE937_DC)) ==
	    (FE937_ENA | FE937_100HZ));
	/* trigger words (docs/19 §2.22): ch2 DC rising = 0x09 in byte B, _TRIB_T 0x0860, measured on the 9374 */
	CHECK(m937x_trig_words(&a, 1, false, TCPL_DC) == 0 && a.tcpl937[1] == 0x09 && a.tcpl937[0] == 0 &&
	    a.tcpl937[4] == 0 && a.tribt937 == 0x0860);
	CHECK(m937x_trig_words(&a, 0, true, TCPL_AC) == 0 && a.tcpl937[0] == 0x1a && a.tcpl937[1] == 0 &&
	    a.tribt937 == 0x0060);
	a.fe24[3] = FE937_BWL25;
	CHECK(m937x_trig_words(&a, 3, false, TCPL_HF) == 0 && a.tcpl937[3] == 0x1b && a.tribt937 == 0x1860);
	CHECK(m937x_trig_words(&a, 3, false, TCPL_DC) == 0 && a.tcpl937[3] == 0x41);
	CHECK(m937x_trig_words(&a, 4, false, TCPL_DC) == -EINVAL && m937x_trig_words(&a, 0, false, 5) == -EINVAL);
	/* trigger refinement (docs/19 §2.25): the crossing with the slope nearest the estimate, within the window */
	{
		static const int8_t s[12] = { 0, 0, 30, 30, 0, 0, 10, 50, 50, 0, 0, 0 };
		uint16_t w[12];
		double x;
		int i;

		for (i = 0; i < 12; i++)
			w[i] = (uint16_t)((uint8_t)s[i] << 8);
		CHECK(m937x_trig_refine(w, 12, 6.0, 25, false, 3, &x) == 0 && x > 6.37 && x < 6.38);	/* 6 + 15/40 */
		CHECK(m937x_trig_refine(w, 12, 2.0, 15, false, 3, &x) == 0 && x == 1.5);
		CHECK(m937x_trig_refine(w, 12, 8.0, 25, true, 3, &x) == 0 && x == 8.5);
		CHECK(m937x_trig_refine(w, 12, 2.0, 40, false, 3, &x) == -ENOENT);	/* 6.75 is outside */
	}
	/* bandwidth limit on the trigger source: the coupling code moves between rows, the slope stays (docs/19 §2.26) */
	{
		static struct mock9304 m;
		static struct m93xx_regs t;
		struct bus_port port;

		setup(&m, &port);
		t.tsrc937 = 2;
		CHECK(m937x_trig_words(&t, 1, false, TCPL_DC) == 0 && t.tcpl937[1] == 0x09);
		CHECK(m937x_bwl_set(&bus, &t, 1, FE937_BWL25) == 0 && t.tcpl937[1] == 0x41 && (t.fe24[1] & FE937_BWL25));
		CHECK(m937x_bwl_set(&bus, &t, 1, 0) == 0 && t.tcpl937[1] == 0x09 && !(t.fe24[1] & FE937_BWL25));
		CHECK(m937x_trig_words(&t, 1, true, TCPL_AC) == 0 && t.tcpl937[1] == 0x1a);
		CHECK(m937x_bwl_set(&bus, &t, 1, FE937_BWL200) == 0 && t.tcpl937[1] == 0x52);
		CHECK(m937x_bwl_set(&bus, &t, 1, 0) == 0 && m937x_trig_words(&t, 1, false, TCPL_HF) == 0 &&
		    t.tcpl937[1] == 0x1b);
		CHECK(m937x_bwl_set(&bus, &t, 1, FE937_BWL25) == 0 && t.tcpl937[1] == 0x1b);
		CHECK(m937x_bwl_set(&bus, &t, 0, FE937_BWL25) == 0 && t.tcpl937[1] == 0x1b && t.tcpl937[0] == 0);
		CHECK(m937x_bwl_set(&bus, &t, 4, 0) == -EINVAL);
	}
	/* TDC trigger position (docs/19 §2.26): 16 x RT + DRT - 1 + (IT - 300) / 200 base periods, 2 ns at 500 MHz */
	{
		static struct m93xx_regs t;
		struct m93xx_acq_info ai = { .rt = 1, .drt = 4, .it = 400 };

		t.trib = 0x00ef;	/* 500 MHz, DISFD: 4 ns */
		t.fd_clk_ns = 4;
		CHECK(fabs(m937x_acq_trig_pos(&t, &ai, 1024, 3) - (1024 - 8.97 - 19.5 / 4 - 48 - 39.0 / 4)) < 1e-9);
		ai.rt = 0;
		ai.drt = 0;
		ai.it = 0;
		t.tsrc937 = 2;
		t.fe24[1] = FE937_BWL200;
		CHECK(fabs(m937x_acq_trig_pos(&t, &ai, 1024, 3) - (1024 - 8.97 - 19.5 / 4 - 48)) < 1e-9);	/* row 0 */
		t.tcpl937[1] = 0x41;
		CHECK(fabs(m937x_acq_trig_pos(&t, &ai, 1024, 3) - (1024 - 8.97 - 30.6 / 4 - 48)) < 1e-9);
		t.fe24[1] = FE937_BWL25 | FE937_BWL200;
		CHECK(fabs(m937x_acq_trig_pos(&t, &ai, 1024, 3) - (1024 - 8.97 - 31.5 / 4 - 48)) < 1e-9);
	}
	/* time base picks (docs/19 §2.24): DISFD 2n / f_PLL, else the fine divider on an even n */
	{
		uint16_t trib;
		uint32_t fd;

		CHECK(m937x_timebase_pick(4, &trib, &fd) == 0 && trib == 0x00ef && fd == 0);
		CHECK(m937x_timebase_pick(5, &trib, &fd) == 0 && trib == 0x00df);
		CHECK(m937x_timebase_pick(25, &trib, &fd) == 0 && trib == 0x00db);
		CHECK(m937x_timebase_pick(160, &trib, &fd) == 0 && trib == 0x0066 && fd == 1);	/* not 200 MHz DISFD */
		CHECK(m937x_timebase_pick(90, &trib, &fd) == 0 && trib == 0x0057 && fd == 0);	/* 400 MHz n = 9, not 200 MHz DISFD */
		CHECK(m937x_timebase_pick(400, &trib, &fd) == 0 && trib == 0x0066 && fd == 4);	/* 500 MHz first: 80 ns */
		CHECK(m937x_timebase_pick(3000, &trib, &fd) == 0 && trib == 0x0061 && fd == 24);	/* 120 ns: n = 15 */
		CHECK(m937x_timebase_pick(250, &trib, &fd) == 0 && trib == 0x005b && fd == 4);	/* 50 ns: n = 5 */
		CHECK(m937x_timebase_pick(48, &trib, &fd) == 0 && trib != 0x006d);
		CHECK(m937x_timebase_pick(2, &trib, &fd) == -EINVAL && m937x_timebase_pick(3, &trib, &fd) == -EINVAL);
	}
}

/* time order from EA: the ring holds time t at word (seam + t) % ring, the newest sample just before the seam */
static void test_acq_read(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct m93xx_regs regs = { .swreg = SWREG_NORMAL, .rec = M93_REC_POINTS };
	static const unsigned seam_off[4] = { 0, 8, 16, 24 };	/* 24: slow-rate overrun */
	static const uint32_t recs[2] = { M93_REC_POINTS, 1008 };
	static uint16_t buf[M93_REC_MAX];
	unsigned ea, i, k, r, seam, n, ring;
	bool ok;

	setup(&m, &port);
	for (r = 0; r < 2; r++) {
		CHECK(m93xx_record(&bus, &regs, recs[r]) == 0);
		CHECK(m.mtb[0x04] == (recs[r] / 16 + 1) >> 8 && m.mtb[0x05] == ((recs[r] / 16 + 1) & 0xff));
		ring = m93xx_ring_words(&regs);
		CHECK(ring == recs[r] + 32);
		for (ea = 0; ea * 16 < ring; ea++) {
			for (k = 0; k < 4; k++) {
				seam = (ea * 16 + seam_off[k]) % ring;
				for (i = 0; i < ring; i++)
					m.mem[1][i] = (uint8_t)((i + ring - seam) % ring);
				m.ea = (uint8_t)ea;
				m93xx_acq_arm(&bus, &regs, 0);
				CHECK(m.mtb[MTB_PE + 1] == (ring / 16 - 1));
				m93xx_acq_force(&bus);
				m93xx_acq_stop(&bus, &regs);
				CHECK(m93xx_acq_end_block(&bus, &regs, &ea) == 0 && ea == m.ea);
				for (n = 16; n <= regs.rec; n += r == 0 ? 16 : regs.rec - 16) {
					CHECK(m93xx_acq_read(&bus, &regs, 1, ea, buf, n) == 0);
					ok = true;
					for (i = 1; i < n; i++)
						ok &= (buf[i] >> 8) == (((buf[i - 1] >> 8) + 1) & 0xff);
					CHECK(ok);
				}
				/* decimated (docs/20): every d-th of the plain read, across the wrap */
				{
					static const unsigned decims[3] = { 1, 3, 16 };
					int8_t pts[M93_REC_MAX];
					unsigned d;

					CHECK(m93xx_acq_read(&bus, &regs, 1, ea, buf, regs.rec) == 0);
					for (d = 0; d < 3; d++) {
						n = regs.rec / decims[d];
						CHECK(m93xx_acq_read_decim(&bus, &regs, 1, ea, pts, n, decims[d]) == 0);
						ok = true;
						for (i = 0; i < n; i++)
							ok &= (uint8_t)pts[i] ==
							    (buf[regs.rec - n * decims[d] + i * decims[d]] >> 8);
						CHECK(ok);
					}
					CHECK(m93xx_acq_read_decim(&bus, &regs, 1, ea, pts, regs.rec, 2) == -EINVAL);
				}
			}
		}
		CHECK(m93xx_acq_read(&bus, &regs, 1, 0, buf, regs.rec + 1) == -EINVAL);
		CHECK(m93xx_acq_read(&bus, &regs, 4, 0, buf, 16) == -EINVAL);
		m.ea = (uint8_t)(ring / 16);
		m93xx_acq_arm(&bus, &regs, 0);
		m93xx_acq_force(&bus);
		m93xx_acq_stop(&bus, &regs);
		CHECK(m93xx_acq_end_block(&bus, &regs, &ea) == -ERANGE);
	}
	CHECK(m93xx_record(&bus, &regs, 1000) == -EINVAL && m93xx_record(&bus, &regs, M93_REC_MAX + 16) == -EINVAL);
	/* 937x (_TRIB set): LEN is 16 bits of 16-word blocks (docs/19 §2.27) */
	regs.trib = 0x00ef;
	CHECK(m93xx_record(&bus, &regs, M937_REC_MAX) == 0 && m.mtb[0x04] == 0xff && m.mtb[0x05] == 0xff &&
	    m93xx_ring_words(&regs) == 0x100000);
	CHECK(m93xx_record(&bus, &regs, M937_REC_MAX + 16) == -EINVAL);
	CHECK(m93xx_record(&bus, &regs, 0) == -EINVAL && regs.rec == M937_REC_MAX);
	regs.trib = 0;
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

/* Scripted panel: replies byte by byte; checks the frames the CPU sends. */
struct panel_script {
	const uint8_t *reply;
	size_t n, pos;
	uint8_t sent[64];
	size_t nsent;
	int frames;
	bool in_frame;
};

static int ps_begin(void *ctx)
{
	struct panel_script *p = ctx;

	p->in_frame = true;
	p->frames++;
	return 0;
}

static int ps_xchg(void *ctx, uint8_t tx, uint8_t *rx)
{
	struct panel_script *p = ctx;

	if (!p->in_frame)
		return -EIO;
	if (p->nsent < sizeof(p->sent))
		p->sent[p->nsent++] = tx;
	*rx = p->pos < p->n ? p->reply[p->pos++] : 0x00;
	return 0;
}

static void ps_end(void *ctx)
{
	((struct panel_script *)ctx)->in_frame = false;
}

static void test_panel(void)
{
	/* LC584 capture fp2.sr (docs/16 §2.3): init reply in the same transfer, then polls */
	static const uint8_t reply[] = {
		0x5f, 0x0c, 0x00,	/* answer to 81 5A 0D */
		0x00,			/* idle */
		0x5f, 0x0c,		/* heartbeat */
		0x5e, 0x07,		/* alive */
		0x48, 0xec,		/* knob 8, -20 */
		0x4f, 0x1f,		/* knob 15, +31 */
		0xd5,			/* button 0x15 pressed (D5) */
		0x95,			/* released */
		0x7c,			/* not in the protocol */
	};
	struct panel_script ps = { reply, sizeof(reply), 0, { 0 }, 0, 0, false };
	struct fp_link link = { .begin = ps_begin, .xchg = ps_xchg, .end = ps_end, .ctx = &ps };
	struct fp fp;
	struct fp_event ev;
	char name[5];

	fp_open(&fp, &link);
	CHECK(fp_init(&fp, 10) == FP_VERSION);
	CHECK(ps.nsent == 3 && ps.sent[0] == 0x81 && ps.sent[1] == 0x5a && ps.sent[2] == 0x0d);

	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_NONE);
	CHECK(ps.nsent == 4);			/* one 00 for an idle reply */
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_HEARTBEAT && ev.code == 0x0c);
	CHECK(ps.nsent == 6);			/* 00 00 in one frame for a 2-byte message */
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_ALIVE && ev.code == 0x07);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_KNOB && ev.code == 8 && ev.delta == -20);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_KNOB && ev.code == 15 && ev.delta == 31);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_BUTTON && ev.code == 0x15 && ev.pressed);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_BUTTON && ev.code == 0x15 && !ev.pressed);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_UNKNOWN && ev.raw[0] == 0x7c);
	CHECK(ps.frames == 9);

	/* watchdog: no 5F/5E for more than 0xA6 polls */
	CHECK(!fp_watchdog_expired(&fp));
	while (fp.polls_since_sign <= FP_WATCHDOG_POLLS)
		fp_poll(&fp, &ev);
	CHECK(fp_watchdog_expired(&fp));

	CHECK(strcmp(fp_button_name(0x15, name), "C5") == 0);
	CHECK(strcmp(fp_knob_name(0, name), "J10") == 0);
	CHECK(strcmp(fp_knob_name(19, name), "N76") == 0);
	CHECK(strcmp(fp_knob_name(20, name), "?") == 0);
}

/* The real panel keeps -FPCP high while idle (BBB 2026-11-14): with link.ready, no frame then. */
static bool pr_has_msg;
static int pr_waits;

static bool pr_ready(void *ctx)
{
	struct panel_script *p = ctx;

	return pr_has_msg && p->pos < p->n;
}

static void pr_wait(void *ctx)
{
	(void)ctx;
	if (++pr_waits == 5)
		pr_has_msg = true;	/* heartbeat ready after a few poll intervals */
}

static void test_panel_ready(void)
{
	static const uint8_t reply[] = {
		0x00, 0x00, 0x00,	/* no answer inside the init frame */
		0x5f, 0x0c,		/* heartbeat, later */
		0x5e, 0x07,
	};
	struct panel_script ps = { reply, sizeof(reply), 0, { 0 }, 0, 0, false };
	struct fp_link link = { ps_begin, ps_xchg, ps_end, &ps, pr_ready, pr_wait };
	struct fp fp;
	struct fp_event ev;

	pr_has_msg = false;
	pr_waits = 0;
	fp_open(&fp, &link);
	CHECK(fp_init(&fp, 10) == FP_VERSION);	/* waits through idle polls */
	CHECK(pr_waits == 5);
	CHECK(ps.frames == 2);			/* init + the heartbeat poll, none while idle */
	CHECK(fp.errors == 0);
	pr_has_msg = false;
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_NONE && ps.frames == 2);
	pr_has_msg = true;
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_ALIVE && ps.frames == 3);
	pr_has_msg = false;
	pr_waits = 0;
	CHECK(fp_init(&fp, 10) == -ETIMEDOUT && pr_waits == 10);	/* silent panel */
}

/*
 * After a reset the panel holds -FPCP low because it waits for the command (BBB 2026-11-14): fp_init must send
 * 81 5A 0D at once, without polling first. fp_restart reads out queued messages first.
 */
static bool always_ready(void *ctx)
{
	(void)ctx;
	return true;
}

/* queued 5E 07 pending until it is read */
static bool queued_ready(void *ctx)
{
	return ((struct panel_script *)ctx)->pos < 2;
}

static void test_panel_init_after_reset(void)
{
	static const uint8_t reply[] = { 0x5f, 0x0c, 0x00 };
	static const uint8_t queued[] = { 0x5e, 0x07, 0x5f, 0x0c, 0x00 };
	struct panel_script ps = { reply, sizeof(reply), 0, { 0 }, 0, 0, false };
	struct fp_link link = { ps_begin, ps_xchg, ps_end, &ps, always_ready, NULL };
	struct fp fp;

	fp_open(&fp, &link);
	CHECK(fp_init(&fp, 10) == FP_VERSION);
	CHECK(ps.frames == 1 && ps.sent[0] == 0x81);

	ps = (struct panel_script){ queued, sizeof(queued), 0, { 0 }, 0, 0, false };
	link.ready = queued_ready;
	fp_open(&fp, &link);
	CHECK(fp_restart(&fp, 10) == FP_VERSION);
	CHECK(ps.sent[0] == 0x00 && ps.sent[2] == 0x81);	/* 5E 07 read out, then 81 53 06 */
}

static void test_panel_map(void)
{
	int i, buttons = 0, knobs = 0;

	for (i = 0; i < 64; i++)
		buttons += fp_map_button(&fp_map_9304, (uint8_t)i) != NULL;
	for (i = 0; i < 20; i++)
		knobs += fp_map_knob(&fp_map_9304, (uint8_t)i) != NULL;
	CHECK(buttons == 43 && knobs == 11);
	CHECK(strcmp(fp_map_button(&fp_map_9304, 0x37), "AUTO SETUP") == 0);	/* G7 */
	CHECK(strcmp(fp_map_button(&fp_map_9304, 0x2e), "TIMEBASE SETUP") == 0);	/* F6 */
	CHECK(strcmp(fp_map_knob(&fp_map_9304, 3), "DELAY") == 0);
	CHECK(fp_map_button(&fp_map_9304, 64) == NULL && fp_map_knob(&fp_map_9304, 20) == NULL);
	/* knob counts to steps, as 9.3.0 (docs/16 §2.7) */
	{
		static const int up[] = { 1, 1, 1, 1, 1, 1, -1, -1, -1 }, up_n[] = { 0, 1, 0, 0, 1, 0, 0, -1, 0 };
		static const int four[] = { 4, 4, -4, -4, 4 }, four_n[] = { 1, 1, -1, -1, 1 };
		static const int menu[] = { 1, 1, 1, 1, 9, -2, -3, -6, -2 }, menu_n[] = { 0, 0, 0, 1, 2, 0, -1, -1, -1 };
		struct fp_knob_acc a;
		uint32_t r = 12345;
		int total, steps, k, c;

		CHECK(strcmp(fp_map_knob(&fp_map_lc584, 16), "VOLTS/DIV") == 0 &&
		    strcmp(fp_map_knob(&fp_map_lc584, 7), "TIME/DIV") == 0 && strcmp(fp_map_knob(&fp_map_lc584, 11), "MENU KNOB 1") == 0);
		memset(&a, 0, sizeof(a));
		for (i = 0; i < 9; i++)
			CHECK(fp_knob_steps(&a, 16, up[i]) == up_n[i]);		/* rounding: VOLTS/DIV */
		memset(&a, 0, sizeof(a));
		for (i = 0; i < 5; i++)
			CHECK(fp_knob_steps(&a, 7, four[i]) == four_n[i]);
		memset(&a, 0, sizeof(a));
		for (i = 0; i < 9; i++)
			CHECK(fp_knob_steps(&a, 11, menu[i]) == menu_n[i]);	/* four counts: MENU KNOB 1 */
		memset(&a, 0, sizeof(a));
		CHECK(fp_knob_steps(&a, 17, 16) == 4 && fp_knob_steps(&a, 0, -57) == -14 && fp_knob_steps(&a, 16, 16) == 4);
		CHECK(fp_knob_steps(&a, 16, 0) == 0 && fp_knob_steps(&a, 20, 8) == 0 && fp_knob_steps(&a, 255, -8) == 0);
		/* four counts make a step however the messages split them: counts = 4 steps + the rest kept */
		memset(&a, 0, sizeof(a));
		for (total = steps = 0, k = 0; k < 400; k++) {
			r = r * 1103515245u + 12345u;
			c = 1 + (int)((r >> 16) % 7);
			if ((r >> 8) & 1)
				c = -c;
			total += c;
			steps += fp_knob_steps(&a, 15, c);
			CHECK(total == 4 * steps + a.rest[15] && a.rest[15] > -4 && a.rest[15] < 4);
		}
	}
}

/* the screen core (docs/20 §3) on simulated frames: requests, trigger alignment, rendering */
static void write_ppm(const char *path, const struct ui_canvas *c)
{
	FILE *f = fopen(path, "wb");
	int x, y;
	ui_color p;

	if (f == NULL)
		return;
	fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
	for (y = 0; y < c->h; y++)
		for (x = 0; x < c->w; x++) {
			p = c->px[y * c->stride + x];
			fputc((p >> 11) << 3, f);
			fputc(((p >> 5) & 0x3f) << 2, f);
			fputc((p & 0x1f) << 3, f);
		}
	fclose(f);
}

/* roll (WAVE_REQ_ROLL) through the simulator: the request, the points shifted in from the right, a new start */
static void test_ui_roll(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];
	static int8_t before[20];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger };
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct wave_req req;
	size_t len;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	ui_apply_all(&u);
	CHECK(!ui_rolling(&u));				/* never without roll_from_s */
	u.roll_from_s = 0.1;
	while (ui_tdiv_s(&u) < 0.1)
		ui_knob(&u, "TIME/DIV", -1);
	CHECK(ui_tdiv_s(&u) == 0.1 && ui_rolling(&u) && w.sample_ns == 1e6 && w.rec == 1072);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_ROLL) && req.roll_pos == 0 && req.points == 1072);
	len = wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(h->status == (WAVE_ST_ROLL | WAVE_ST_ROLL_START) && h->points == 20 && h->roll_first == 0 &&
	    len == sizeof(struct wave_hdr) + 20u * (unsigned)__builtin_popcount(h->ch_mask));
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 20 && u.roll_next == 20 && u.roll_points == 1072);
	CHECK(fabs(ui_trace_tp(&u) - (19 - 500)) < 1e-9);	/* the newest point at the right edge */
	CHECK(memcmp(u.data[1], frame + sizeof(struct wave_hdr) + 20, 20) == 0);	/* ch2 */
	memcpy(before, u.data[1], 20);
	CHECK(ui_next_request(&u, &req) && req.roll_pos == 20);
	wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_ROLL && h->roll_first == 20 && h->points == 20);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 40 && memcmp(u.data[1], before, 20) == 0 &&
	    memcmp(u.data[1] + 20, frame + sizeof(struct wave_hdr) + 20, 20) == 0);
	/* a slow client gets the newest points only */
	for (i = 0; i < 100; i++)
		wave_sim_frame(&w, &req, 2, frame, sizeof(frame));
	CHECK(ui_next_request(&u, &req) && req.roll_pos == 40);
	wave_sim_frame(&w, &req, 3, frame, sizeof(frame));
	CHECK(h->points == 1072 && h->roll_first == w.roll_wr - 1072 && !(h->status & WAVE_ST_ROLL_START));
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 1072 && u.roll_next == w.roll_wr &&
	    memcmp(u.data[1], frame + sizeof(struct wave_hdr) + 1072, 1072) == 0);
	/* a new time base starts again; STOP holds the trace; 1 ms/div is frames again */
	ui_knob(&u, "TIME/DIV", -1);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_ROLL));
	wave_sim_frame(&w, &req, 4, frame, sizeof(frame));
	CHECK((h->status & WAVE_ST_ROLL_START) && h->points == 10);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.hdr.points == 10);
	ui_key(&u, "STOP");
	CHECK(!ui_next_request(&u, &req) && u.hdr.points == 10);
	ui_key(&u, "AUTO");
	while (ui_tdiv_s(&u) > 1e-3)
		ui_knob(&u, "TIME/DIV", 1);
	CHECK(!ui_rolling(&u) && ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_ROLL));
	wave_sim_frame(&w, &req, 5, frame, sizeof(frame));
	CHECK(!(h->status & WAVE_ST_ROLL) && !w.roll_on);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(!(u.hdr.status & WAVE_ST_ROLL) && u.hdr.points == req.points);
}

/* VAR: the key, the fine steps, the way back to 1-2-5, the 10 V range of the LC584 */
static void test_ui_var(void)
{
	static struct ui u;
	static struct wave_sim w;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger };
	struct ui_channel *c;
	float v;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	c = &u.s.ch[u.active_ch];
	/* the grid: 2 % steps from 1, 2.5 % from 2, 2 % from 5 */
	CHECK(fabsf(ui_var_step(0.5f, 1) - 0.51f) < 1e-6f && fabsf(ui_var_step(0.5f, -1) - 0.495f) < 1e-6f);
	CHECK(fabsf(ui_var_step(1.0f, 1) - 1.02f) < 1e-6f && fabsf(ui_var_step(1.0f, -1) - 0.99f) < 1e-6f);
	CHECK(fabsf(ui_var_step(2.0f, 1) - 2.05f) < 1e-6f && fabsf(ui_var_step(0.002f, 0) - 0.002f) < 1e-9f);
	for (v = 0.002f, i = 0; v < 10 && i < 1000; i++)
		v = ui_var_step(v, 1);
	CHECK(i == 110 + 3 * 160 && fabsf(v - 10) < 1e-5f);	/* 2 mV to 10 mV, then three decades */
	/* not on a model without it; the 93xx end at 5 V */
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0 && strstr(u.message, "VAR") != NULL);
	ui_knob(&u, "VOLTS/DIV", -10);
	CHECK(c->range == 10 && ui_vdiv(c) == 5.0f);
	/* the LC584: 10 V, and VAR from the range */
	u.range_max = UI_RANGES - 1;
	u.var_ok = true;
	ui_knob(&u, "VOLTS/DIV", -1);
	CHECK(c->range == 11 && ui_vdiv(c) == 10.0f && w.ch[u.active_ch].range == 11);
	ui_knob(&u, "VOLTS/DIV", 4);
	CHECK(c->range == 7 && ui_vdiv(c) == 0.5f);
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0.5f && ui_vdiv(c) == 0.5f);
	ui_knob(&u, "VOLTS/DIV", -3);					/* counter-clockwise: less sensitive */
	CHECK(fabsf(c->var_vdiv - 0.53f) < 1e-6f && c->range == 7 && fabs(ui_vdiv(&w.ch[u.active_ch]) - 0.53) < 1e-6);
	ui_knob(&u, "VOLTS/DIV", -47);
	CHECK(fabsf(c->var_vdiv - 1.0f) < 1e-6f && c->range == 8);
	ui_knob(&u, "VOLTS/DIV", -1000);
	CHECK(c->var_vdiv == 10.0f);
	ui_knob(&u, "VOLTS/DIV", 2000);
	CHECK(c->var_vdiv == 0.002f && c->range == 0);
	/* back to the nearest step: 0.7 is nearer 0.5 than 1 (on a log scale: below sqrt(0.5)) */
	c->var_vdiv = 0.7f;
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0 && c->range == 7);
	c->var_vdiv = 0.72f;
	ui_key(&u, "VAR");
	CHECK(c->var_vdiv == 0 && c->range == 8);
}

static void test_ui(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];
	static ui_color px[1024 * 768];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger };
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_canvas c;
	struct wave_req req;
	double s;
	uint32_t n;
	size_t len;
	int i, k, hits;
	bool ok;

	wave_sim_init(&w);
	ui_init(&u, &host);
	ui_apply_all(&u);
	/* 500 ns/div: 5 ns per sample, 1000 points on the screen plus the margin of 64 */
	ui_timebase(&u, &s, &n);
	CHECK(s == 5.0 && n == 1072 && w.rec == 1072 && w.sample_ns == 5.0);
	CHECK(ui_next_request(&u, &req) && req.magic == WAVE_REQ_MAGIC && req.points == 1072 && req.ch_mask == 0xf &&
	    req.trig_pct == 50 && (req.flags & WAVE_REQ_AUTO));
	/* faster than 4 ns per sample is not there: 20 ns/div keeps 4 ns */
	for (i = 0; i < 10; i++)
		ui_knob(&u, "TIME/DIV", 1);
	ui_timebase(&u, &s, &n);
	CHECK(ui_tdiv_s(&u) == 20e-9 && s == 4.0 && n == 128 && w.rec == 128);
	/* the LC584's screen goes to 1 ns/div: 20 samples of 2 GS/s and the margin */
	u.tdiv_min = 0;
	u.sample_min_ns = 0.5;
	ui_knob(&u, "TIME/DIV", 10);
	ui_timebase(&u, &s, &n);
	CHECK(ui_tdiv_s(&u) == 1e-9 && s == 0.5 && n == 96 && w.rec == 96);
	u.tdiv_min = 4;
	u.sample_min_ns = 4.0;
	ui_knob(&u, "TIME/DIV", 1);
	CHECK(ui_tdiv_s(&u) == 20e-9);
	ui_knob(&u, "TIME/DIV", -4);
	/* a simulated frame triggers on ch2 at 0.5 div, and the samples cross the level at trig_pos */
	CHECK(ui_next_request(&u, &req));
	len = wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(len == sizeof(struct wave_hdr) + 4u * req.points && (h->status & WAVE_ST_TRIGGERED) && h->ch_mask == 0xf);
	{
		const int8_t *d = (const int8_t *)(frame + sizeof(struct wave_hdr)) + h->points;	/* ch2 */
		int t = (int)floor(h->trig_pos);

		CHECK(t > 0 && t + 1 < h->points && d[t] <= 13 && d[t + 1] >= 12);
	}
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(u.have_frame && u.frames == 1);
	ui_canvas_init(&c, px, 1024, 768, 1024);
	ui_key(&u, "CHANNEL 2");
	ui_render(&u, &c);
	/* ch2 pixels on the screen */
	for (hits = 0, i = 0; i < 1024 * 768; i++)
		hits += px[i] == UI_RGB(255, 110, 200);
	CHECK(hits > 500);
	write_ppm("build/ui_test.ppm", &c);
	/* single: stops after one triggered frame */
	ui_key(&u, "SNGL");
	CHECK(ui_next_request(&u, &req));
	len = wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	CHECK(!ui_next_request(&u, &req));
	/* a level above the square: normal mode times out, auto gives a free run */
	ui_key(&u, "NORM");
	for (k = 0; k < 100; k++)
		ui_knob(&u, "LEVEL", 1);
	CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_AUTO));
	wave_sim_frame(&w, &req, 2, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_TIMEOUT);
	ui_key(&u, "AUTO");
	CHECK(ui_next_request(&u, &req));
	wave_sim_frame(&w, &req, 3, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_AUTO);
	/* volts/div clockwise: more sensitive; offset; unknown keys give a notice */
	ui_knob(&u, "VOLTS/DIV", 1);
	CHECK(u.s.ch[1].range == 6 && w.ch[1].range == 6);
	ui_knob(&u, "OFFSET", 25);
	CHECK(fabsf(w.ch[1].offset_div - 1.0f) < 1e-4f);
	ui_key(&u, "MATH SETUP");
	ok = strstr(u.message, "MATH SETUP") != NULL;
	CHECK(ok);
	ui_key(&u, "STOP");
	CHECK(!ui_next_request(&u, &req));
	/* text and clipping stay inside the canvas */
	ui_canvas_init(&c, px, 64, 32, 1024);
	ui_text(&c, &ui_font_8x16, 60, 28, "clipped", UI_RGB(255, 255, 255));
	ui_line(&c, -100, -100, 200, 200, UI_RGB(255, 255, 255));
}

int main(int argc, char **argv)
{
	verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
	test_bus_basics();
	test_block_and_trace();
	test_serial();
	test_identify();
	test_identify_lc584();
	test_lc584_buffer();
	test_lc584_init();
	test_lc584_calbnc();
	test_lc584_cal();
	test_lc584_acq();
	test_lc584_trig();
	test_lc584_var();
	test_lc584_rate();
	test_lc584_rec_read();
	test_lc584_edge();
	test_lc584_vert();
	test_init();
	test_mtb_read();
	test_overload();
	test_fe();
	test_acq();
	test_acq_read();
	test_trig();
	test_tcal();
	test_vcal();
	test_cal937();
	test_panel();
	test_panel_ready();
	test_panel_init_after_reset();
	test_panel_map();
	test_ui();
	test_ui_var();
	test_ui_roll();
	test_math(&checks, &failures);
	test_demod(&checks, &failures);
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
