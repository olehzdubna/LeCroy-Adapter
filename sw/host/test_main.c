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
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
