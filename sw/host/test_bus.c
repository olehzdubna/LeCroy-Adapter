/*
 * Host tests: the bus, the model detection, the clock generator and the clock chip against simulated hardware.
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "clkgen.h"
#include "ds3231.h"
#include "model.h"
#include "test.h"

void test_bus_basics(void)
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

void test_block_and_trace(void)
{
	struct mock9304 m;
	struct bus_port port;
	struct bus_trace_entry e;
	uint16_t out[300], in[300];
	unsigned i, k, n, bad;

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
	CHECK(m.multi == 0);
	/* the same several words at a time, from every start in 32 bytes, short and across the page */
	for (k = 0; k < 16; k++)
		for (n = 1; n <= 300 - k; n += n < 40 ? 1 : 37) {
			memset(in, 0xee, sizeof(in));
			CHECK(bus_read16_burst(&bus, 0x0201ff00 + 2 * k, in, n) == 0);
			for (i = 0, bad = 0; i < n; i++)
				bad += (in[i] & 0xff00) != out[k + i];
			CHECK(bad == 0 && (n == 300 || in[n] == 0xeeee));
		}
	m.multi = 0;
	CHECK(bus_read16_burst(&bus, 0x0201ff02, in, 299) == 0 && m.multi == 298);	/* 1, 2, 4, 8, 17 times 16, 8, 4: one alone */
	CHECK(bus_read16_burst(&bus, 0x0201ff01, in, 2) == -EINVAL);
	port.rd16_words = NULL;
	m.multi = 0;
	CHECK(bus_read16_burst(&bus, 0x0201ff00, in, 300) == 0 && m.multi == 0 && (in[299] & 0xff00) == out[299]);
	CHECK(m.violations == 0);
	mock9304_free(&m);
}

void test_serial(void)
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

void test_identify(void)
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
void test_identify_lc584(void)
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

/* a Si5351A: registers with auto-increment, and what must not happen to its outputs */
struct si5351 {
	uint8_t reg[256];
	bool absent, no_lock;
	int stuck;			/* a register that does not take a write, -1 = none */
	unsigned lag;			/* status reads until the PLL has locked after its reset */
	bool reset;			/* since the outputs went off */
	unsigned violations;
	unsigned us;
};

static int si_xfer(void *ctx, const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen)
{
	struct si5351 *s = ctx;
	uint8_t at = w[0];
	size_t i;

	if (s->absent)
		return -EIO;
	for (i = 1; i < wlen; i++, at++) {
		const bool off = s->reg[3] == 0xff;

		if (at == 3 && w[i] != 0xff && (s->lag != 0 || s->no_lock || !s->reset))
			s->violations++;		/* on without a lock */
		if (((at >= 15 && at <= 92) || (at >= 149 && at <= 170) || at == 177) && !off)
			s->violations++;		/* changed under running outputs */
		if (at == 3 && w[i] == 0xff)
			s->reset = false;
		if (at == 177) {
			s->reset = true;
			s->lag = 2;
			continue;			/* clears itself */
		}
		if (at != s->stuck)
			s->reg[at] = w[i];
	}
	for (i = 0; i < rlen; i++, at++) {
		r[i] = s->reg[at];
		if (at == 0) {
			r[i] = s->lag != 0 || s->no_lock ? 0x21 : 0x01;
			if (s->lag != 0)
				s->lag--;
		}
	}
	return 0;
}

static void si_delay(void *ctx, unsigned us)
{
	((struct si5351 *)ctx)->us += us;
}

/* a divider as AN619 has it: (P1 + 512 + P2 / P3) / 128 */
static double si_div(const uint8_t *p)
{
	const uint32_t p1 = (p[2] & 3u) << 16 | p[3] << 8 | p[4];
	const uint32_t p2 = (p[5] & 0xfu) << 16 | p[6] << 8 | p[7], p3 = (p[5] >> 4) << 16 | p[0] << 8 | p[1];

	return (p1 + 512 + (double)p2 / p3) / 128;
}

void test_clkgen(void)
{
	static const double bck[] = { 16, 20, 16, 800 / 48.0, 800 / 44.0, 800 / 42.0, 20 };
	struct si5351 s = { .stuck = -1 };
	const struct clkgen_io io = { si_xfer, si_delay, &s };
	const struct clkgen_rate *r;
	unsigned i, d, bad;
	bool good[100];
	unsigned mid;

	CHECK(clkgen_probe(&io) == 0);
	s.absent = true;
	CHECK(clkgen_probe(&io) == -ENODEV && clkgen_set(&io, clkgen_rate(0), 0) == -EIO && !clkgen_is(&io, clkgen_rate(0), 0));
	s.absent = false;
	CHECK(clkgen_rate_find(32) != NULL && clkgen_rate_find(24) == NULL && clkgen_rate_find(0) == NULL);

	for (i = 0; (r = clkgen_rate(i)) != NULL; i++) {
		CHECK(clkgen_rate_find(r->mhz) == r);
		for (bad = 0, d = 0; d < clkgen_steps(r); d++) {
			double vco, fb, fh, th, clk2_fall, delay;

			if (clkgen_set(&io, r, d) != 0 || !clkgen_is(&io, r, d) || clkgen_is(&io, r, (d + 1) % clkgen_steps(r))) {
				bad++;
				continue;
			}
			vco = 25 * si_div(s.reg + 26);
			fb = vco / si_div(s.reg + 50);
			fh = vco / si_div(s.reg + 58);
			th = 1000 / fh;
			/* CLK2's falling edge after CLK1's rising one, then the gates: two for BCK, one for HBCKC */
			clk2_fall = s.reg[167] * 1000 / (4 * vco) + (s.reg[18] & 0x10 ? 0 : th / 2);
			delay = fmod(clk2_fall + 5 - 10 - d * CLKGEN_STEP_NS + 2 * th, th);
			if (fabs(vco - 800) > 1e-9 || fabs(fb - bck[i]) > 1e-9 || floor(fh) != r->mhz ||
			    (delay > 1e-6 && delay < th - 1e-6) || s.reg[166] != 0 || s.reg[167] > 127 ||
			    !(s.reg[16] & 0x80) || (s.reg[17] & 0xec) != 0x0c || (s.reg[18] & 0xec) != 0x0c || !(s.reg[19] & 0x80) ||
			    s.reg[3] != 0xf9 || s.reg[15] != 0 || (s.reg[149] & 0x80) || s.reg[183] != 0xd2)
				bad++;
		}
		CHECK(bad == 0);
		CHECK(clkgen_set(&io, r, clkgen_steps(r)) == -EINVAL && r->delay < clkgen_steps(r));
		CHECK(r->bck_div == r->hbckc_div || r->bck_div == 2 * r->hbckc_div);
		/* 64 BCK and what comes with them before the GPMC's own time-out, and the PCD8584's 12 MHz */
		CHECK(bck[i] >= 16 && bck[i] / 2 <= 12);
	}
	CHECK(i == 7);
	CHECK(s.violations == 0);
	/* the start without a saved setting: 32 and 16 MHz, 3.1 ns, the middle of what is good on the scope (docs/12 §11.38) */
	r = clkgen_rate_find(CLKGEN_DEF_MHZ);
	CHECK(r != NULL && r->hbckc_div == 25 && r->bck_div == 50 && r->delay == 10);
	CHECK(clkgen_rate_find(16)->delay * CLKGEN_STEP_NS == 51.25 && clkgen_rate_find(40)->delay * CLKGEN_STEP_NS == 3.75);

	/* no lock, or a register that does not hold: the outputs stay off */
	s.no_lock = true;
	CHECK(!clkgen_is(&io, clkgen_rate(6), clkgen_steps(clkgen_rate(6)) - 1));
	CHECK(clkgen_set(&io, clkgen_rate(2), 40) == -ETIMEDOUT && s.reg[3] == 0xff);
	s.no_lock = false;
	s.stuck = 167;
	CHECK(clkgen_set(&io, clkgen_rate(2), 41) == -EILSEQ && s.reg[3] == 0xff && !clkgen_is(&io, clkgen_rate(2), 41));
	s.stuck = -1;
	CHECK(clkgen_set(&io, clkgen_rate(2), 40) == 0 && clkgen_is(&io, clkgen_rate(2), 40));
	memset(s.reg, 0, sizeof(s.reg));		/* its supply went */
	CHECK(!clkgen_is(&io, clkgen_rate(2), 40));
	CHECK(s.violations == 0);

	/* the middle of the widest good run, also over the end of the circle */
	memset(good, 0, sizeof(good));
	CHECK(clkgen_window(good, 100, &mid) == 0);
	good[7] = true;
	CHECK(clkgen_window(good, 100, &mid) == 1 && mid == 7);
	memset(good + 20, 1, 5);
	CHECK(clkgen_window(good, 100, &mid) == 5 && mid == 22);
	memset(good + 94, 1, 6);
	memset(good, 1, 3);
	CHECK(clkgen_window(good, 100, &mid) == 9 && mid == 98);
	memset(good, 1, sizeof(good));
	CHECK(clkgen_window(good, 100, &mid) == 100 && mid == 0);
	good[50] = false;
	CHECK(clkgen_window(good, 100, &mid) == 99 && mid == 0);
}

/* every day of 2000-2099 against the C library's calendar */
void test_ds3231(void)
{
	static const uint8_t noon[7] = { 0x59, 0x30, 0x72, 3, 0x30, 0x92, 0x26 };	/* 12 h: 12:30:59 PM, 30 Dec 2026 */
	static const char *const none[] = { "", "26123001470", "2612300147000", "26123O014700", "261301000000", "260001000000",
		"270229000000", "260431000000", "260400000000", "261230240000", "261230006000", "261230000060" };
	uint8_t r[7], q[7];
	unsigned bad = 0;
	char s[16];

	for (int64_t day = 0; day < 36525; day++) {
		const time_t t = (time_t)(946684800 + day * 86400 + day * 7919 % 86400);
		struct tm tm;

		gmtime_r(&t, &tm);
		strftime(s, sizeof(s), "%y%m%d%H%M%S", &tm);
		ds3231_registers(t, r);
		bad += ds3231_seconds(r) != t || ds3231_parse(s) != t || r[3] != (tm.tm_wday + 6) % 7 + 1;
		snprintf(s, sizeof(s), "%02x%02x%02x%02x%02x%02x", r[6], r[5] & 0x7f, r[4], r[2], r[1], r[0]);
		bad += ds3231_parse(s) != t;
	}
	CHECK(bad == 0);

	CHECK(ds3231_seconds(noon) == ds3231_parse("261230123059"));
	memcpy(q, noon, 7);
	q[2] = 0x52;		/* 12 AM */
	CHECK(ds3231_seconds(q) == ds3231_parse("261230003059"));
	q[2] = 0x53;		/* 13 AM */
	CHECK(ds3231_seconds(q) == -1);
	memcpy(q, noon, 7);
	q[5] = 0x12;		/* 1926: as the chip starts without a battery, 1 Jan 1900 */
	CHECK(ds3231_seconds(q) == -1);
	memcpy(q, noon, 7);
	q[0] = 0x5a;
	CHECK(ds3231_seconds(q) == -1);
	memset(q, 0xff, 7);	/* nobody on the bus */
	CHECK(ds3231_seconds(q) == -1);
	for (unsigned i = 0; i < sizeof(none) / sizeof(none[0]); i++)
		CHECK(ds3231_parse(none[i]) == -1);
}
