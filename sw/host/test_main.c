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
#include <time.h>

#include "bus.h"
#include "clkgen.h"
#include "ds3231.h"
#include "fp.h"
#include "fp_map.h"
#include "mock9304.h"
#include "model.h"
#include "ui.h"
#include "wave_sim.h"
#include "wmeas.h"

static int failures, checks;

void test_math(int *checks, int *failures);
void test_meas(int *checks, int *failures);
void test_demod(int *checks, int *failures);
void test_pers(int *checks, int *failures);
void test_ddcci(int *checks, int *failures);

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

static void test_clkgen(void)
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
static void test_ds3231(void)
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
static void test_lc584_bustest(void)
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
static void test_lc584_init(void)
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
static void test_lc584_calbnc(void)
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
static void test_lc584_cal(void)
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
static void test_lc584_acq(void)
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
static void test_lc584_trig(void)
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
static void test_lc584_var(void)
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
static void test_lc584_cross(void)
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
static void test_lc584_use(void)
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
static void test_lc584_ext(void)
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
static void test_lc584_smart(void)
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

struct smart_sent { int type, n; double lt, gt; };
static void smart_host(void *ctx, int type, double lt, double gt)
{
	struct smart_sent *q = ctx;

	*q = (struct smart_sent){ type, q->n + 1, lt, gt };
}

/* the screen's SMART settings, and the simulator's pulses against the limits */
static void test_ui_smart(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t buf[sizeof(struct wave_hdr) + 4 * 1024];
	struct smart_sent sent = { 0, 0, 0, 0 };
	struct ui_host host = { &sent, NULL, NULL, NULL, NULL, smart_host, NULL, NULL };
	const struct wave_req req = { .points = 512, .ch_mask = 1, .trig_pct = 50, .timeout_ms = 1 };
	const struct wave_hdr *h = (const struct wave_hdr *)buf;
	struct ui_limits *q;
	double v, last;
	int i;

	ui_init(&u, &host);
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	CHECK(u.s.trig_type == UI_TRIG_EDGE && ui_limits(&u) == NULL);	/* not without smart_ok */
	u.smart_ok = true;
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	q = ui_limits(&u);
	CHECK(q == &u.s.lim[0] && sent.type == UI_TRIG_WIDTH && sent.lt == 1e-6 && sent.gt == 0);
	ui_limit_turn(&u, false, -1);
	CHECK(fabs(sent.lt - 999e-9) < 1e-15);
	ui_limit_turn(&u, false, 1);
	CHECK(fabs(sent.lt - 1e-6) < 1e-15);
	ui_limit_turn(&u, false, 1);
	CHECK(fabs(sent.lt - 1.01e-6) < 1e-15);
	ui_limit_turn(&u, false, 3);
	CHECK(fabs(sent.lt - 1.31e-6) < 1e-15);
	i = sent.n;
	ui_limit_turn(&u, true, 5);			/* off: nothing to send */
	CHECK(sent.n == i && fabs(q->gt_s - 1.5e-6) < 1e-15);
	ui_limit_press(&u, true);
	CHECK(sent.n == i + 1 && fabs(sent.gt - 1.5e-6) < 1e-15 && sent.lt > 0);
	for (i = 0, last = q->lt_s; i < 9000 && q->lt_s < 20; i++, last = v) {
		ui_limit_turn(&u, false, 1);
		v = q->lt_s;
		CHECK(v > last && v < last * 1.0101);
	}
	CHECK(q->lt_s == 20);
	for (i = 0, last = q->lt_s; i < 12000 && q->lt_s > 600.1e-12; i++, last = v) {
		ui_limit_turn(&u, false, -1);
		v = q->lt_s;
		CHECK(v < last && last - v < fmax(last * 0.0101, 10.1e-12));
	}
	CHECK(fabs(q->lt_s - 600e-12) < 1e-16);
	ui_limit_turn(&u, false, 1);
	CHECK(fabs(q->lt_s - 610e-12) < 1e-16);
	ui_trig_type_set(&u, UI_TRIG_INTERVAL);
	CHECK(sent.type == UI_TRIG_INTERVAL && sent.lt == 1e-6 && sent.gt == 0);	/* its own limits */
	ui_trig_type_set(&u, UI_TRIG_DROPOUT);
	CHECK(sent.type == UI_TRIG_DROPOUT && sent.lt == 0 && sent.gt == 1e-6);
	for (i = 0; i < 200; i++)
		ui_limit_turn(&u, true, -50);
	CHECK(fabs(sent.gt - 2e-9) < 1e-15);		/* 2 ns; a width 600 ps */
	ui_limits(&u)->gt_s = 1e-6;
	i = sent.n;
	ui_limit_press(&u, true);			/* its time is never off */
	CHECK(sent.n == i && ui_limits(&u)->gt_on);
	ui_limit_turn(&u, true, 1);
	CHECK(sent.n == i + 1 && fabs(sent.gt - 1.01e-6) < 1e-15);
	/* a runt: any width at first, the upper level stays above the lower one */
	ui_trig_type_set(&u, UI_TRIG_RUNT);
	CHECK(sent.type == UI_TRIG_RUNT && sent.lt == 0 && sent.gt == 0 && UI_SRC(u.s).upper_div == 1.5f);
	ui_limit_press(&u, true);
	CHECK(sent.gt == 1e-6 && sent.lt == 0);
	ui_limit_press(&u, true);
	ui_upper_turn(&u, 5);
	CHECK(fabsf(UI_SRC(u.s).upper_div - 1.7f) < 1e-4f);
	ui_upper_turn(&u, -500);
	CHECK(fabsf(UI_SRC(u.s).upper_div - UI_SRC(u.s).level_div - UI_RUNT_GAP) < 1e-4f);
	ui_knob(&u, "LEVEL", 10);
	CHECK(fabsf(UI_SRC(u.s).level_div - 0.9f) < 1e-4f && fabsf(UI_SRC(u.s).upper_div - 0.9f - UI_RUNT_GAP) < 1e-4f);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(UI_SRC(u.s).upper_div <= 4.801f && UI_SRC(u.s).upper_div - UI_SRC(u.s).level_div > UI_RUNT_GAP - 1e-4f);
	ui_trig_type_set(&u, UI_TRIG_SLEW);
	CHECK(sent.type == UI_TRIG_SLEW && sent.lt == 0 && sent.gt == 0 && ui_two_levels(&u));
	ui_limit_press(&u, false);
	CHECK(fabs(sent.lt - 100e-9) < 1e-15);
	for (i = 0; i < 300; i++)
		ui_limit_turn(&u, false, -50);
	CHECK(fabs(sent.lt - 600e-12) < 1e-15);
	ui_trig_type_set(&u, UI_TRIG_TYPES);
	CHECK(u.s.trig_type == UI_TRIG_SLEW);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	CHECK(sent.type == UI_TRIG_EDGE && sent.lt == 0 && sent.gt == 0);

	/* the simulator's 1 MHz sine: pulses of 460 ns at 0.1 division, 1 us periods */
	{
		static const struct { int type; double lt, gt; bool trig; } t[] = {
			{ UI_TRIG_WIDTH, 0, 300e-9, true }, { UI_TRIG_WIDTH, 0, 700e-9, false }, { UI_TRIG_WIDTH, 300e-9, 0, false },
			{ UI_TRIG_WIDTH, 700e-9, 0, true }, { UI_TRIG_WIDTH, 700e-9, 300e-9, true },
			{ UI_TRIG_WIDTH, 300e-9, 700e-9, false }, { UI_TRIG_INTERVAL, 0, 900e-9, true },
			{ UI_TRIG_INTERVAL, 900e-9, 0, false }, { UI_TRIG_INTERVAL, 1100e-9, 900e-9, true },
			{ UI_TRIG_DROPOUT, 0, 900e-9, true }, { UI_TRIG_DROPOUT, 0, 1100e-9, false },
		};

		wave_sim_init(&w);
		for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++) {
			wave_sim_trigger(&w, 0, 0, 0, 0.1f);
			wave_sim_smart(&w, t[i].type, t[i].lt, t[i].gt);
			wave_sim_frame(&w, &req, 1, buf, sizeof(buf));
			CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == t[i].trig);
		}
		/* its edges from -0.2 to 0.5 division: some 10 to 300 ns; none to a level it does not reach */
		for (i = 0; i < 8; i++) {
			const bool neg = i & 1;

			wave_sim_trigger(&w, 0, neg, 0, -0.2f);
			wave_sim_upper(&w, i >= 6 ? 7.f : 0.5f);
			wave_sim_smart(&w, UI_TRIG_SLEW, i / 2 == 1 ? 10e-9 : 0, i / 2 == 0 ? 10e-9 : i / 2 == 2 ? 300e-9 : 0);
			wave_sim_frame(&w, &req, 1, buf, sizeof(buf));
			CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == (i < 2));
		}
		/* its pulses are runts to a level they do not reach, from below and from above */
		for (i = 0; i < 6; i++) {
			const bool neg = i & 1;

			wave_sim_trigger(&w, 0, neg, 0, neg ? (i < 2 ? -7.f : -0.5f) : 0.1f);
			wave_sim_upper(&w, neg ? 0.1f : i < 2 ? 7.f : 0.5f);
			wave_sim_smart(&w, UI_TRIG_RUNT, 0, i >= 4 ? 700e-9 : 0);
			wave_sim_frame(&w, &req, 1, buf, sizeof(buf));
			CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == (i < 2));
		}
	}
}

static double ris_signal(double t)			/* t in samples of 500 ps after the trigger */
{
	return 100 * sin(t * 0.83 + 0.4) + 20 * sin(t * 2.1);
}

/* RIS: every point of the grid from a sample next to it, for any grid; and the driver's trigger place */
static void test_lc584_ris(void)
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

static void ris_tb(void *ctx, double ns, uint32_t n)
{
	((double *)ctx)[0] = ns;
	((double *)ctx)[1] = n;
}

/* RIS on the screen: the periods, the time/div it has, what it excludes, progress and SINGLE */
static void test_ui_ris(void)
{
	static struct ui u;
	static int8_t data[4096];
	double tb[2] = { 0, 0 };
	struct ui_host host = { tb, NULL, ris_tb, NULL, NULL, NULL, NULL, NULL };
	struct wave_req req;
	struct wave_hdr h;
	int i;

	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.comb_ok = u.seq_ok = true;
	u.roll_from_s = 0.1;
	u.s.chan_use = UI_USE_1;
	ui_ris_set(&u, true);
	CHECK(!u.s.ris);				/* not without ris_ok */
	u.ris_ok = true;
	u.s.tdiv = 0;
	/* a single shot: 200 ps/div at 8 GS/s, 500 ps with two inputs, 1 ns with four */
	ui_knob(&u, "TIME/DIV", 1);
	CHECK(u.s.tdiv == -1 && fabs(tb[0] - 0.125) < 1e-12 && fabs(ui_samples(&u) - 40) < 1e-6);
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == -2 && fabs(ui_tdiv_s(&u) - 200e-12) < 1e-20 && fabs(ui_samples(&u) - 16) < 1e-6);
	CHECK(tb[1] >= 16 + 32 && tb[1] < 60);	/* the interpolation's samples on both sides */
	u.s.chan_use = UI_USE_2;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(u.s.tdiv == -1 && fabs(tb[0] - 0.25) < 1e-12 && fabs(ui_samples(&u) - 20) < 1e-6);
	u.s.chan_use = UI_USE_AUTO;
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = i == 2;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == -2 && fabs(tb[0] - 0.125) < 1e-12);
	u.s.ch[0].on = u.s.ch[1].on = true;	/* by a trace key: with the next request */
	CHECK(ui_next_request(&u, &req) && u.s.tdiv == 0 && fabs(tb[0] - 0.5) < 1e-12);
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = true;
	u.s.chan_use = UI_USE_1;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	u.tdiv_min = 4;				/* a screen that does not interpolate */
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == 4);
	u.tdiv_min = 0;
	u.s.tdiv = 0;
	ui_ris_set(&u, true);
	CHECK(u.s.ris && ui_ris_bins(&u) == 25 && ui_inputs(&u) == 0xf && fabs(tb[0] - 0.02) < 1e-12);
	ui_knob(&u, "TIME/DIV", 5);
	CHECK(u.s.tdiv == UI_TDIV_RIS && fabs(ui_tdiv_s(&u) - 100e-12) < 1e-20 && fabs(ui_samples(&u) - 50) < 1e-6);
	CHECK(tb[1] >= 50 + 32 && tb[1] < 100);
	for (i = UI_TDIV_RIS; i < 25; i++) {
		u.s.tdiv = i;
		ui_changed(&u, UI_CHG_TIMEBASE, 0);
		if (ui_ris_bins(&u) != 0) {
			CHECK(ui_tdiv_s(&u) < 1.01e-6 && fabs(tb[0] * ui_ris_bins(&u) - 0.5) < 1e-9 && ui_samples(&u) < 10001);
			CHECK(tb[1] * tb[0] >= 10 * ui_tdiv_s(&u) * 1e9 && ui_points(&u) <= 4096);
		} else {
			CHECK(ui_tdiv_s(&u) > 499e-9 && tb[0] >= 0.124);	/* 10 k: 250 ps up to 200 ns/div */
		}
	}
	u.s.tdiv = -1;
	/* AUTO within a second, SINGLE until all is there */
	CHECK(ui_next_request(&u, &req) && req.flags == WAVE_REQ_AUTO && req.timeout_ms == 1000);
	ui_key(&u, "SNGL");
	CHECK(ui_next_request(&u, &req) && req.flags == 0);
	wave_hdr_init(&h, 0, 0);
	h.status = WAVE_ST_RIS | WAVE_ST_TIMEOUT;
	h.seg_done = 7;
	h.seg = 25;
	ui_frame(&u, &h, data);
	CHECK(u.ris_have == 7 && u.ris_need == 25 && !u.single_done && !u.have_frame);
	h.status = WAVE_ST_RIS | WAVE_ST_TRIGGERED;
	h.seg_done = 25;
	h.points = 300;
	h.ch_mask = 1;
	h.decim = 1;
	h.sample_ns = 0.02;
	ui_frame(&u, &h, data);
	CHECK(u.ris_have == 25 && u.single_done && u.have_frame && !ui_next_request(&u, &req));
	/* Sequence is single shot: the time/div stays where the inputs allow it, 1 ns with four */
	ui_seq_set(&u, true, 10);
	CHECK(!u.s.ris && u.s.seq && u.s.tdiv == -1 && ui_ris_bins(&u) == 0);
	ui_seq_set(&u, false, 10);
	ui_ris_set(&u, true);
	u.s.tdiv = UI_TDIV_RIS;
	ui_ris_set(&u, false);
	CHECK(!u.s.ris && u.s.tdiv == -2);
	u.s.chan_use = UI_USE_4;
	ui_seq_set(&u, true, 10);
	CHECK(u.s.seq && u.s.tdiv == 0);
	ui_ris_set(&u, true);
	CHECK(!u.s.ris);
}

static void seq_host(void *ctx, int count, double auto_s)
{
	((int *)ctx)[0] = count;
	((int *)ctx)[1] = (int)lround(auto_s * 1000);
}

/* one request and its frame; false when the screen asks for nothing */
static bool sim_turn(struct ui *u, struct wave_sim *w, struct wave_req *req, uint8_t *frame, size_t max)
{
	size_t n;

	if (!ui_next_request(u, req))
		return false;
	n = wave_sim_frame(w, req, 0, frame, max);
	CHECK(n >= sizeof(struct wave_hdr));
	ui_frame(u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
	return true;
}

/* Peak Detect on the screen: which requests ask for it, what the simulator answers, and what the core keeps of it */
static void test_ui_peak(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	struct wave_req req;
	int i, k, t, g, n = 0, bad, seen = 0;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.seq_ok = u.ris_ok = true;
	ui_apply_all(&u);
	CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_PEAK));	/* off */
	u.peak = true;
	for (t = 0; t < 31; t++)
		for (k = 0; k < 2; k++) {
			u.fine = k;
			u.s.tdiv = t;
			ui_changed(&u, UI_CHG_TIMEBASE, 0);
			CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_PEAK) == ui_rolling(&u));
			if (ui_rolling(&u))
				continue;
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
			CHECK((h->status & WAVE_ST_TRIGGERED) && !(h->status & WAVE_ST_PEAK) == (h->decim == 1));
			n = ui_peaks(&u, &g);
			if (h->decim == 1) {
				CHECK(n == 0);
				continue;
			}
			/* a pair over 4 samples or more, and pairs enough for the screen where there are the samples */
			CHECK(n == h->seg && g == h->seg_done && n <= (int)WAVE_PEAKS_MAX && g * h->decim >= 4);
			CHECK(n >= 1000 || (n >= 500 && h->decim < 4));
			CHECK((n - 1) * g < h->points && n * g >= h->points);
			for (bad = 0, i = 0; i < UI_CHANNELS * h->points; i++) {
				const int c = i / h->points, p = i % h->points;
				const int8_t *e = &u.peaks[c][2 * (p / g)];

				bad += u.data[c][p] < e[0] || u.data[c][p] > e[1];
			}
			CHECK(bad == 0);
			seen++;
		}
	CHECK(seen > 20);
	/* 1 ms/div: a point each 10 us says nothing of ch2's 1 MHz square wave of one division, its extremes do */
	u.fine = false;
	u.s.tdiv = 18;
	u.s.rec = 7;					/* 100 k: ten samples a period */
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && ui_tdiv_s(&u) == 1e-3 && h->sample_ns * h->decim > 5000);
	n = ui_peaks(&u, &g);
	for (bad = 0, i = 0; i < n; i++)
		bad += u.peaks[1][2 * i + 1] - u.peaks[1][2 * i] < 20;
	CHECK(n >= 1000 && bad == 0);
	/* a request without a trigger keeps the traces and their pairs; Sequence and RIS have none */
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_TIMEOUT) && ui_peaks(&u, &g) == n);
	ui_seq_set(&u, true, 10);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_SEQ) && !(req.flags & WAVE_REQ_PEAK));
	ui_seq_set(&u, false, 10);
	u.s.tdiv = 5;
	ui_ris_set(&u, true);
	CHECK(ui_ris_bins(&u) != 0 && ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_PEAK));
}

/* ch2, the source: a rising crossing of the level between the two points beside the trigger's place, to the simulator's 0.5 ns */
static bool trig_at(const int8_t *d, unsigned points, float at, double level)
{
	const int i = (int)floorf(at);

	return i >= 0 && i + 1 < (int)points && d[i] < level + 5 && d[i + 1] > level - 5 && d[i + 1] > d[i];
}

/* Bursts: which requests ask for one, and its sweeps as frames of their own behind everything else in the frame */
static void test_ui_burst(void)
{
	static uint8_t frame[WAVE_FRAME_MAX], small[20000];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	const int8_t *points = (const int8_t *)frame + sizeof(*h), *d = points;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	struct wave_hdr one;
	struct wave_req req;
	float at = -1;
	unsigned k, n, bad = 0, same = 0;
	int from, to;

	wave_req_init(&req);
	CHECK(wave_burst_more(&req) == 0);
	req.roll_pos = 77;					/* a roll's */
	CHECK(wave_burst_more(&req) == 0);
	wave_req_burst(&req, 255, 200);
	CHECK(req.flags == WAVE_REQ_BURST && wave_burst_more(&req) == 255 && wave_burst_ms(&req) == 200);

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.seq_ok = u.ris_ok = true;
	u.s.tdiv = 2;						/* 5 ns: 100 points */
	ui_apply_all(&u);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(req.flags & WAVE_REQ_BURST));	/* not asked for */
	CHECK(wave_sweeps(h) == 1 && wave_sweep(h, points, 0, &one) == points && memcmp(&one, h, sizeof(one)) == 0);
	u.burst = 30;
	u.burst_ms = 25;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && wave_burst_more(&req) == 30 && wave_burst_ms(&req) == 25);
	n = wave_sweeps(h);
	CHECK(n == 31 && (h->status & WAVE_ST_BURST));
	CHECK(wave_frame_size(h) == sizeof(*h) + 4u * h->points + 30 * (4 + 4u * h->points));
	for (k = 0; k < n; k++) {
		d = wave_sweep(h, points, k, &one);
		CHECK((k + 1 == n) == (d == points) && (one.status & WAVE_ST_TRIGGERED) && one.points == h->points && one.ch_mask == 0xf);
		CHECK(k + 1 == n || wave_frame_size(&one) == sizeof(*h) + 4u * h->points);
		bad += !trig_at(d + h->points, h->points, one.trig_pos, h->trig_level_div * 32);
		same += one.trig_pos == at;
		at = one.trig_pos;
	}
	CHECK(bad == 0 && same == 0 && at == h->trig_pos);
	/* the core takes each of them, and the whole frame as its last one */
	k = u.fresh;
	ui_frame(&u, &one, d);
	d = wave_sweep(h, points, 3, &one);
	ui_frame(&u, &one, d);
	CHECK(u.fresh == k + 2 && u.hdr.trig_pos == one.trig_pos && memcmp(u.data[3], d + 3 * h->points, h->points) == 0);

	/* the time and the room in the frame end it */
	u.burst = 255;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && wave_sweeps(h) > 20 && wave_sweeps(h) < 60);
	u.burst_ms = 200;
	CHECK(ui_next_request(&u, &req));
	CHECK(wave_sim_frame(&w, &req, 0, small, sizeof(small)) <= sizeof(small));
	h = (const struct wave_hdr *)small;
	CHECK(wave_sweeps(h) > 20 && wave_frame_size(h) + wave_sweep_size(h) > sizeof(small));
	h = (const struct wave_hdr *)frame;

	/* behind a histogram, crossings and edges */
	u.s.tdiv = 14;
	u.burst = 5;
	u.hist = true;
	u.hist_div[1] = 10;
	u.cross = u.edges = 2;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));	/* the adapter's version is known from the frame before */
	CHECK((h->status & WAVE_ST_EDGES) && wave_sweeps(h) == 6 && h->decim > 1);
	CHECK(ui_hist(&u, 1, &from, &to) != NULL && ui_cross(&u, 1) != NULL && ui_edges(&u, 1) != NULL);
	for (k = bad = 0; k < 6; k++) {
		d = wave_sweep(h, points, k, &one);
		bad += !trig_at(d + h->points, h->points, one.trig_pos, h->trig_level_div * 32);
		ui_frame(&u, &one, d);
		CHECK((ui_hist(&u, 1, &from, &to) != NULL) == (k == 5));
	}
	CHECK(bad == 0);

	/* pairs of extremes, SINGLE, no trigger, a roll, Sequence and RIS: none */
	u.peak = true;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_PEAK) && wave_sweeps(h) == 1);
	u.s.tdiv = 3;						/* every sample is a point */
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(h->status & WAVE_ST_PEAK) && wave_sweeps(h) == 6);
	ui_key(&u, "SNGL");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(req.flags & WAVE_REQ_BURST) && u.single_done);
	ui_key(&u, "AUTO");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && wave_sweeps(h) == 6);
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && h->status == WAVE_ST_AUTO && wave_sweeps(h) == 1);
	ui_seq_set(&u, true, 10);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_SEQ) && !(req.flags & WAVE_REQ_BURST) && req.roll_pos == 0);
	ui_seq_set(&u, false, 10);
	ui_ris_set(&u, true);
	CHECK(ui_ris_bins(&u) != 0 && ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_BURST));
	ui_ris_set(&u, false);
	u.s.tdiv = 24;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(ui_rolling(&u) && ui_next_request(&u, &req) && req.flags == WAVE_REQ_ROLL);
}

/* The histogram on the screen: its part of the record in the request, what the simulator answers and the core keeps */
static void test_ui_hist(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	static const double gates[][2] = { { 0, 10 }, { 2.5, 7.5 }, { 9.99, 0.01 }, { 3, 3.5 } };
	struct wave_req req;
	int t, i, k, from, to, seen = 0;
	uint32_t sum;

	wave_req_init(&req);
	CHECK(req.version == 1 && wave_req_size(&req) == 16);
	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.seq_ok = u.ris_ok = u.fine = u.delay_ok = true;
	u.s.rec = 7;
	u.s.tdiv = 14;
	ui_apply_all(&u);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && req.version == 1 && ui_hist(&u, 0, &from, &to) == NULL);
	u.hist = true;
	u.hist_div[1] = 10;
	/* an adapter of version 1 is not asked */
	u.hdr.version = 1;
	CHECK(ui_next_request(&u, &req) && req.version == 1);
	u.hdr.version = WAVE_VERSION;
	for (t = 0; t < 30; t++)
		for (k = 0; k < 4; k++) {
			u.s.tdiv = t;
			u.peak = k & 1;
			u.hist_div[0] = gates[k][0];
			u.hist_div[1] = gates[k][1];
			u.s.trig_pct = 20 * k;
			u.s.delay_div = k == 0 ? 3 : 0;
			w.delay_s = u.s.delay_div * ui_tdiv_s(&u);
			ui_changed(&u, UI_CHG_TIMEBASE, 0);
			if (ui_rolling(&u)) {
				CHECK(ui_next_request(&u, &req) && req.version == 1);
				continue;
			}
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(h->status & (WAVE_ST_ERROR | WAVE_ST_TIMEOUT)));
			CHECK((req.version == 2) == (h->decim > 1) && wave_frame_size(h) <= sizeof(frame));
			if (h->decim == 1) {
				CHECK(ui_hist(&u, 0, &from, &to) == NULL);
				continue;
			}
			/* the points between the two places, as the screen finds them once the trigger is known; one off at most */
			{
				const double per_div = ui_tdiv_s(&u) * 1e9 / ui_point_ns(&u), tp = ui_trace_tp(&u), td = ui_trig_div(&u);
				const double a = ceil(tp + (fmin(gates[k][0], gates[k][1]) - td) * per_div - 1e-6);
				const double b = floor(tp + (fmax(gates[k][0], gates[k][1]) - td) * per_div + 1e-6) + 1;

				for (i = 0; i < UI_CHANNELS; i++) {
					const uint32_t *n = ui_hist(&u, i, &from, &to);
					int c;

					CHECK(n != NULL && fabs(from - fmax(a, 0)) <= 1 && fabs(to - fmin(b, h->points)) <= 1);
					for (sum = 0, c = 0; n != NULL && c < 256; c++)
						sum += n[c];
					CHECK(sum == (uint32_t)(to - 1 - from) * h->decim + 1);
				}
			}
			CHECK(!(h->status & WAVE_ST_PEAK) == !(k & 1));
			seen++;
		}
	CHECK(seen > 40);
	u.s.tdiv = 14;
	ui_seq_set(&u, true, 10);
	CHECK(ui_next_request(&u, &req) && (req.flags & WAVE_REQ_SEQ) && !(req.flags & WAVE_REQ_HIST));
	ui_seq_set(&u, false, 10);
	/* no data: the held traces keep theirs */
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && ui_hist(&u, 1, &from, &to) != NULL);
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_TIMEOUT) && ui_hist(&u, 1, &from, &to) != NULL);
}

/* The level crossings on the screen: asked for by channel, only beside the histogram; they fit the points of the frame */
static void test_ui_cross(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, NULL, NULL, NULL };
	struct wave_req req;
	int t, i, k, from, to, seen = 0, full = 0, timed = 0;
	unsigned j;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.roll_from_s = 0.1;
	u.s.rec = 7;
	u.hist_div[0] = 1;
	u.hist_div[1] = 9;
	u.cross = u.edges = 0xf;
	ui_apply_all(&u);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	CHECK(ui_next_request(&u, &req) && !(req.flags & WAVE_REQ_CROSS));	/* no histogram, no crossings */
	u.hist = true;
	for (t = 3; t < 24; t += 2)
		for (k = 0; k < 3; k++) {
			u.s.tdiv = t;
			u.cross = k == 0 ? 0 : k == 1 ? 0x5 : 0xf;
			u.edges = k == 0 ? 0 : k == 1 ? 0x3 : 0xf;
			u.peak = k == 2;
			ui_changed(&u, UI_CHG_TIMEBASE, 0);
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(h->status & (WAVE_ST_ERROR | WAVE_ST_TIMEOUT)));
			CHECK(!(req.flags & WAVE_REQ_CROSS) == (k == 0 || h->decim == 1) && wave_frame_size(h) <= sizeof(frame));
			CHECK(!(h->status & WAVE_ST_CROSS) == !(req.flags & WAVE_REQ_CROSS));
			for (i = 0; i < UI_CHANNELS; i++) {
				const struct wave_cross *x = ui_cross(&u, i);
				const struct wave_edges *e = ui_edges(&u, i);
				const uint32_t *n = ui_hist(&u, i, &from, &to);
				double p, last = -1, base, top;
				const bool two = n != NULL && wp_levels(n, &base, &top);

				CHECK((x != NULL) == (two && ((u.cross | u.edges) & (1u << i))));
				CHECK((e != NULL) == (two && (u.edges & (1u << i))));
				for (j = 0; e != NULL && i == 1 && j < 4; j++) {	/* ch2: edges of 3 ns, straight; noise */
					const double ns = e->mean[j] * h->sample_ns, want = j < 2 ? 2.4 : 1.8;

					CHECK(e->n[j] > 0 && e->n[j] <= 100 && !(e->less & (1u << j)) == (h->sample_ns < 1));
					CHECK(h->sample_ns > 3 || fabs(ns - want) < 0.2 + 0.4 * h->sample_ns);
					timed++;
				}
				if (x == NULL)
					continue;
				full += x->n == WAVE_CROSS_MAX;
				for (j = 0; j < x->n; j++) {
					p = (double)(x->at[j] & ~WAVE_CROSS_UP) / WAVE_CROSS_FRAC / h->decim;
					CHECK(p > last && p >= from - 0.01 && p <= to);
					CHECK(j == 0 || ((x->at[j] ^ x->at[j - 1]) & WAVE_CROSS_UP));
					last = p;
				}
				seen += x->n > 2;
			}
		}
	CHECK(seen > 10 && full > 0 && timed > 20);
	u.s.tdiv = 13;
	ui_changed(&u, UI_CHG_TIMEBASE, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && ui_cross(&u, 1) != NULL);
	/* no data: the held traces keep theirs */
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 7;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (h->status & WAVE_ST_TIMEOUT) && ui_cross(&u, 1) != NULL &&
	    ui_edges(&u, 1) != NULL);
}

/* Sequence on the screen: what the memory leaves, the modes, a segment or all of them */
static void test_ui_seq(void)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	static const int counts[] = { 2, 3, 7, 10, 20, 100, 333, 1000, 2000, 3000, 4096 };
	static struct wave_sim w;
	static struct ui u;
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	int sent[2] = { -1, -1 }, i, k, t, use, n, bad = 0, c0;
	struct ui_host host = { sent, NULL, NULL, NULL, seq_host, NULL, NULL, NULL };
	struct lc584_regs r = { 0 };
	struct wave_req req;
	uint32_t rec;
	double s;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.rec_max = 2000000;
	u.comb_ok = true;
	u.roll_from_s = 0.1;
	ui_seq_set(&u, true, 10);
	CHECK(!u.s.seq && sent[0] == -1);		/* not without seq_ok */
	u.seq_ok = true;
	r.mam_st = MAM_ST_256K;
	for (use = 0; use < 3; use++) {
		u.s.chan_use = use;
		r.comb = (uint8_t)(1u << use);
		for (i = 0; i < 11; i++) {
			ui_seq_set(&u, true, counts[i]);
			CHECK(u.s.seq_count == counts[i] && sent[0] == counts[i] && sent[1] == 1000);
			for (k = 0; k < UI_RECORDS; k++)
				for (t = 0; t < 31; t++) {
					u.s.rec = k;
					u.s.tdiv = t;
					ui_timebase(&u, &s, &rec);
					bad += rec > lc584_seq_max(&r, (unsigned)counts[i]);
					bad += ui_rolling(&u);
				}
		}
		ui_seq_set(&u, true, 100000);
		CHECK(u.s.seq_count == ui_seq_max(&u) && u.s.seq_count >= 4096 && lc584_seq_max(&r, (unsigned)u.s.seq_count) > 130);
	}
	CHECK(bad == 0);
	u.s.chan_use = 0;
	ui_seq_set(&u, true, 2);
	CHECK(ui_record_max(&u) == 1000000);
	/* the knob: up and down again over the same numbers */
	for (i = 0; i < 200; i++) {
		c0 = u.s.seq_count;
		ui_seq_step(&u, 1);
		if (u.s.seq_count == c0)
			break;
		n = u.s.seq_count;
		ui_seq_step(&u, -1);
		bad += u.s.seq_count != c0 && n != ui_seq_max(&u);
		ui_seq_set(&u, true, n);
	}
	CHECK(bad == 0 && i > 60 && i < 150 && u.s.seq_count == ui_seq_max(&u));

	/* SINGLE: one sequence, then nothing more; a segment and all of them again while stopped */
	ui_init(&u, NULL);
	u.host.ctx = &w;
	u.host.vert = wave_sim_vert;
	u.host.timebase = wave_sim_timebase;
	u.host.trigger = wave_sim_trigger;
	u.host.sequence = wave_sim_sequence;
	u.seq_ok = true;
	u.rec_max = 2000000;
	u.sample_min_ns = 0.5;
	ui_apply_all(&u);
	ui_seq_set(&u, true, 20);
	ui_key(&u, "SNGL");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	CHECK((req.flags & (WAVE_REQ_SEQ | WAVE_REQ_AUTO)) == WAVE_REQ_SEQ && req.roll_pos == 0);
	CHECK(u.seq_running && u.seq_done > 0 && u.seq_done < 20 && !u.have_frame);
	for (i = 0; i < 20 && sim_turn(&u, &w, &req, frame, sizeof(frame)); i++)
		;
	CHECK(i < 10 && u.single_done && u.seq_have && u.seq_done == 20 && u.hdr.seg == 0 && u.hdr.points == 20 * 204);
	/* 5 periods of ch2 in each of the 20 segments, to its end */
	for (i = 1, k = 0; i < 20 * 204; i++)
		k += i % 204 != 0 && u.data[1][i - 1] <= 6 && u.data[1][i] > 6;
	CHECK(k >= 20 * 5 && k <= 20 * 6);
	/* all over the 10 divisions, from the left edge */
	CHECK(fabs(u.hdr.roll_first * ui_point_ns(&u) * 1e-9 - 10 * ui_tdiv_s(&u)) < 1e-15);
	CHECK(fabs(ui_trace_tp(&u) * ui_point_ns(&u) * 1e-9 / ui_tdiv_s(&u) - ui_trig_div(&u)) < 1e-9);
	ui_seq_show(&u, 7);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && req.roll_pos == 7 && u.hdr.seg == 7);
	CHECK(u.hdr.seg_time > 0.005f && fabs(ui_trace_tp(&u) - u.hdr.trig_pos) < 1e-6);
	CHECK(!sim_turn(&u, &w, &req, frame, sizeof(frame)));
	ui_seq_show(&u, 0);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && req.roll_pos == WAVE_SEQ_ALL && u.hdr.seg == 0);
	ui_seq_show(&u, 99);
	CHECK(u.seq_view == 20);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && u.hdr.seg == 20 && !sim_turn(&u, &w, &req, frame, sizeof(frame)));
	/* NORMAL: one after the other, each time that segment */
	ui_key(&u, "NORM");
	CHECK(u.s.trig_mode == UI_TRIG_NORM);
	for (i = k = n = 0; i < 60; i++) {
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
		k += req.roll_pos == 0 && (h->status & WAVE_ST_TRIGGERED);
		n += req.roll_pos == 20;
		bad += u.hdr.seg != 20;
	}
	CHECK(bad == 0 && k >= 5 && (n == k || n == k - 1));
	/* STOP in the middle: the segments so far */
	ui_seq_show(&u, 0);
	while (!(u.seq_running && u.seq_done > 0 && u.seq_done < 20))
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	n = u.seq_done;
	ui_key(&u, "STOP");
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (req.flags & WAVE_REQ_FORCE));
	CHECK(u.hdr.seg == 0 && u.hdr.seg_done == n && u.hdr.points == n * 204 && u.hdr.roll_first == 20 * 204);
	CHECK(!sim_turn(&u, &w, &req, frame, sizeof(frame)));
	/* a new time base: the old one is gone */
	ui_knob(&u, "TIME/DIV", 1);
	ui_seq_show(&u, 3);
	CHECK(!u.seq_have && !sim_turn(&u, &w, &req, frame, sizeof(frame)));
	/* every number of segments: the shares fit, nothing of a segment is left out, not too much is read */
	for (n = 2; n <= UI_SEQ_MAX; n++)
		for (i = 100; i <= WAVE_POINTS_MAX; i += 333) {
			unsigned group, step, per = wave_seq_share((unsigned)n, (unsigned)i, &group, &step), m = (unsigned)i / step;

			bad += ((unsigned)n + group - 1) / group * per > WAVE_POINTS_MAX || per > (unsigned)i;
			bad += per > 2 && (m < per || (m != per && per % 2 != 0) || (unsigned)i - m * step > (unsigned)i / 50 ||
			    m > WAVE_SEQ_READ * per);
		}
	CHECK(bad == 0);
	/* a spike of one point and its order stay */
	{
		static int8_t in[1024], out[408];

		in[700] = 50;
		in[701] = -60;
		in[1023] = 7;
		wave_extremes(out, 408, in, 1024);
		for (i = k = 0; i < 408; i++)
			k += out[i] == 50 || out[i] == -60;
		CHECK(k == 2 && (out[406] == 7 || out[407] == 7));
		for (i = 0; out[i] != 50; i++)
			;
		CHECK(out[i + 1] == -60 || out[i + 2] == -60);
	}
	/* a segment's part on the screen moves with its trigger, but not out of the segment */
	{
		struct wave_req r;
		unsigned from = 9;

		wave_req_init(&r);
		r.hist_from = 16;
		r.hist_to = 32;
		CHECK(wave_seq_part(&r, 49, 1, &from) == 49 && from == 0);		/* version 1 */
		r.version = 2;
		CHECK(wave_seq_part(&r, 49, 0, &from) == 16 && from == 16);
		CHECK(wave_seq_part(&r, 49, 2.6, &from) == 16 && from == 19);
		CHECK(wave_seq_part(&r, 49, -1.4, &from) == 16 && from == 15);
		CHECK(wave_seq_part(&r, 49, -40, &from) == 16 && from == 0);
		CHECK(wave_seq_part(&r, 49, 40, &from) == 16 && from == 33);
		CHECK(wave_seq_part(&r, 49, NAN, &from) == 16 && from == 0);
		CHECK(wave_seq_part(&r, 31, 0, &from) == 31 && from == 0);		/* another frame's */
		r.hist_to = 17;
		CHECK(wave_seq_part(&r, 49, 0, &from) == 49 && from == 0);
	}
	/* all segments: of each only what its own frame has on the grid */
	{
		static const int tdivs[] = { -2, -1, 0, 3, 7, 12 }, counts[] = { 2, 10, 60, 300, 3000 };
		static int8_t all[WAVE_POINTS_MAX];
		unsigned t, c, per, m, x0, j;

		u.tdiv_min = 0;
		u.comb_ok = true;
		for (t = 0; t < 6; t++)
			for (c = 0; c < 5; c++) {
				u.s.chan_use = t == 0 ? UI_USE_1 : t == 1 ? UI_USE_2 : UI_USE_4;
				u.s.trig_mode = UI_TRIG_NORM;
				ui_seq_set(&u, true, counts[c]);
				u.s.tdiv = tdivs[t];
				ui_changed(&u, UI_CHG_TIMEBASE, 0);
				ui_key(&u, "SNGL");
				for (i = 0; i < 20 && sim_turn(&u, &w, &req, frame, sizeof(frame)); i++)
					;
				CHECK(u.single_done && u.hdr.seg == 0 && u.hdr.seg_done == counts[c] && u.s.tdiv == tdivs[t]);
				m = (unsigned)(req.hist_to - req.hist_from);
				CHECK(req.version == 2 && fabs(m * u.hdr.sample_ns * u.hdr.decim - ui_tdiv_s(&u) * 1e10) <=
				    0.5001 * u.hdr.sample_ns * u.hdr.decim);
				CHECK(fabs(req.hist_from + ui_trig_div(&u) * m / 10 - req.points * req.trig_pct / 100) < 1);
				per = u.hdr.roll_first / (unsigned)counts[c];
				CHECK(u.hdr.points == u.hdr.roll_first && (t != 0 || c != 1 || (m == 16 && per == 16)));
				memcpy(all, u.data[1], u.hdr.points);
				bad = 0;
				for (k = 1; k <= counts[c] && per > 2; k += counts[c] / 7 + 1) {
					int lo = 127, hi = -128, alo = 127, ahi = -128;

					ui_seq_show(&u, k);
					CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && u.hdr.seg == k);
					wave_seq_part(&req, req.points, (double)u.hdr.trig_pos - req.points * req.trig_pct / 100, &x0);
					for (j = 0; j < m; j++) {
						lo = u.data[1][x0 + j] < lo ? u.data[1][x0 + j] : lo;
						hi = u.data[1][x0 + j] > hi ? u.data[1][x0 + j] : hi;
						/* its noise is new in each frame */
						bad += per == m && abs(all[((unsigned)k - 1) * per + j] - u.data[1][x0 + j]) > 1;
					}
					for (j = 0; j < per; j++) {
						alo = all[((unsigned)k - 1) * per + j] < alo ? all[((unsigned)k - 1) * per + j] : alo;
						ahi = all[((unsigned)k - 1) * per + j] > ahi ? all[((unsigned)k - 1) * per + j] : ahi;
					}
					bad += abs(alo - lo) > 2 || abs(ahi - hi) > 2;
				}
				CHECK(bad == 0);
			}
		ui_seq_set(&u, false, 20);
		u.s.chan_use = UI_USE_4;
		u.s.tdiv = 8;
		u.s.trig_mode = UI_TRIG_NORM;
		ui_changed(&u, UI_CHG_TIMEBASE, 0);
	}
	/* thousands: minimum and maximum; and off again */
	ui_seq_set(&u, true, 3000);
	ui_key(&u, "SNGL");
	for (i = 0; i < 20 && sim_turn(&u, &w, &req, frame, sizeof(frame)); i++)
		;
	CHECK(u.single_done && u.hdr.points == 3000 && u.hdr.roll_first == 3000);
	for (i = 0, k = 0; i < 3000; i += 2)
		k += u.data[1][i] < u.data[1][i + 1];
	CHECK(k == 1500);
	ui_seq_set(&u, false, u.s.seq_count);
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && !(req.flags & WAVE_REQ_SEQ) && !(u.hdr.status & WAVE_ST_SEQ));
}

/* Sequence: the segments' places, each with its own trigger, time stamp and samples; read in any order, more than once */
static void test_lc584_seq(void)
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
static void test_lc584_rate(void)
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
static void test_lc584_rec_read(void)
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

/* 50 ohm, Grounded, the overload watch, the ADC0858 and the probe codes */
static void test_lc584_coupling(void)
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

static void test_probus(void)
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

static void test_lc584_zero(void)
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

static void test_lc584_zero_plan(void)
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
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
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

/* COUPLING: 50 ohm's V/div, Grounded, the probe's attenuation, ECL and TTL, what the adapter says of the inputs */
/* AUTO SETUP to its end; the frames it took, or -1 */
static int auto_run(struct ui *u, struct wave_sim *w)
{
	static uint8_t frame[WAVE_FRAME_MAX];
	struct wave_req req;
	int n;

	ui_key(u, "AUTO SETUP");
	CHECK(ui_auto_running(u) && strcmp(u->message, "AUTO SETUP ...") == 0);
	for (n = 0; ui_auto_running(u) && n < 100; n++)
		if (!sim_turn(u, w, &req, frame, sizeof(frame)))
			return -1;
	return ui_auto_running(u) ? -1 : n;
}

/* what is wrong with the settings for the simulator's own signal on channel ch, the source; NULL: nothing */
static const char *auto_wrong(const struct ui *u, const struct wave_sim *w, int ch, bool source)
{
	const struct wave_sim_own *o = &w->own[ch];
	const struct ui_channel *c = &u->s.ch[ch];
	const double v = ui_vdiv_bnc(c), height = (o->hi - o->lo) / v, mid = (o->hi + o->lo) / 2 / v + c->offset_div;
	const double pulse = (o->duty > 0.5 ? 1 - o->duty : o->duty) / o->hz, t = ui_tdiv_s(u);
	/* a pulse alone from 1:100 on; near it the measured width decides */
	const bool lone = o->kind == WAVE_SIM_PULSE && (pulse * o->hz < 0.007 || (pulse * o->hz < 0.014 && 10 * t * o->hz < 1));

	/* 6 divisions at most, but for 4 counts, and no less than the next V/div has no room for, with the noise; not with 2 mV or a
	   far offset */
	if (height > 6 + 4 / w->cpd + 0.01 || (height < 2.0 && c->range > 0 && fabs(o->hi + o->lo) / 2 < 9.9 * ui_ranges[c->range - 1]))
		return "V/div";
	if (fabs(mid) > 0.45 || fabs(mid) + height / 2 > 3.6)
		return "offset";
	if (!source)
		return NULL;
	if (u->s.trig_src != ch || u->s.trig_mode != UI_TRIG_AUTO || u->s.trig_type != UI_TRIG_EDGE || u->s.trig_pct != 50 || u->s.delay_div != 0)
		return "trigger";
	if (fabs(UI_SRC(u->s).level_div - mid) > 0.1 * height + 0.05)
		return "level";
	if (UI_SRC(u->s).slope != (lone && o->duty > 0.5))
		return "slope";
	if (lone)
		return pulse / t > 3.3 || (pulse / t < 1.15 && u->s.tdiv > ui_tdiv_low(u)) ? "time/div for a pulse" : NULL;
	/* 2.5 periods or more, and fewer than at the next time/div; 1 ns/div is the fastest */
	if (10 * t * o->hz < 2.45 || (10 * t * o->hz > 6.4 && u->s.tdiv > ui_tdiv_low(u)))
		return "time/div";
	return NULL;
}

/* AUTO SETUP: signals up to the manual's limits and beyond, on both kinds of adapter, and everything it must leave alone */
static void test_ui_auto(void)
{
	static const struct wave_sim_own sigs[] = {
		{ WAVE_SIM_PULSE, 1e3, 0.5, 0, 1, 14e-3 },		/* the CAL signal: 5 divisions, with the noise of 500 mV/div */
		{ WAVE_SIM_PULSE, 1e6, 0.5, -0.5, 0.5, 1e-3 },
		{ WAVE_SIM_SINE, 5e3, 0, -2.5, 2.5, 0.01 },
		{ WAVE_SIM_SINE, 50, 0, -20, 20, 0.05 },		/* 40 V, 50 Hz */
		{ WAVE_SIM_SINE, 12, 0, -1, 1, 0 },
		{ WAVE_SIM_SINE, 1e6, 0, -3e-3, 3e-3, 0.17e-3 },	/* 6 mV with the LC584's noise */
		{ WAVE_SIM_SINE, 100e6, 0, -0.1, 0.1, 1e-3 },
		{ WAVE_SIM_SINE, 333e6, 0, -0.1, 0.1, 1e-3 },
		{ WAVE_SIM_PULSE, 60, 0.001, 0, 5, 0.01 },		/* 0.1 % at its slowest and fastest */
		{ WAVE_SIM_PULSE, 1e3, 0.001, 0, 5, 0.01 },
		{ WAVE_SIM_PULSE, 1e3, 0.999, 0, 5, 0.01 },
		{ WAVE_SIM_PULSE, 7.3e4, 0.0013, 0, 0.8, 1e-3 },
		{ WAVE_SIM_PULSE, 5e5, 0.002, -1, 0, 1e-3 },
		{ WAVE_SIM_PULSE, 1e4, 0.03, 0, 3.3, 0.01 },
		{ WAVE_SIM_PULSE, 1e4, 0.9, 0, 3.3, 0.01 },
		{ WAVE_SIM_SINE, 1e4, 0, 0.7, 0.9, 1e-3 },		/* a ripple as far off as the offset goes */
		{ WAVE_SIM_PULSE, 1e5, 0.5, 0, 30, 0.05 },		/* beyond the screen at 2 V/div */
		{ WAVE_SIM_PULSE, 1e5, 0.5, -24, -12, 0.05 },
		{ WAVE_SIM_PULSE, 1e5, 0.5, 20, 60, 0.05 },		/* and beyond it at 10 V/div */
	};
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, wave_sim_smart, wave_sim_holdoff, NULL };
	struct wave_req req;
	const char *why;
	unsigned i, bad = 0, k;
	int n, most = 0, ch;

	srand(584);
	for (i = 0; i < sizeof(sigs) / sizeof(sigs[0]) + 60; i++) {
		wave_sim_init(&w);
		ui_init(&u, &host);
		u.tdiv_min = 0;
		u.sample_min_ns = 0.5;
		u.range_max = UI_RANGES - 1;
		u.rec_max = 2000000;
		u.roll_from_s = 0.1;
		u.comb_ok = u.ris_ok = u.seq_ok = u.smart_ok = u.delay_ok = u.var_ok = true;
		u.fine = i & 1;
		w.cpd = 32;
		ch = (int)i % 4;
		w.rng = i + 1;
		for (k = 0; k < 4; k++)
			u.s.ch[k].on = (int)k == ch;
		if (i < sizeof(sigs) / sizeof(sigs[0])) {
			w.own[ch] = sigs[i];
		} else {
			/* 20 Hz to 200 MHz, 10 mV to 30 V, an offset up to twice the height; pulses of 1 ns or more */
			const double hz = 20 * pow(1e7, rand() / (double)RAND_MAX), pp = 0.01 * pow(3000, rand() / (double)RAND_MAX);
			const double lo = (rand() / (double)RAND_MAX * 4 - 2.5) * pp;

			w.own[ch] = (struct wave_sim_own){ i % 3 == 0 ? WAVE_SIM_SINE : WAVE_SIM_PULSE, hz,
			    fmin(fmax(rand() / (double)RAND_MAX, 1e-9 * hz), 1 - 1e-9 * hz), lo, lo + pp, 0.01 * pp };
			if (w.own[ch].kind == WAVE_SIM_PULSE && i % 3 == 1)
				w.own[ch].duty = fmax(0.001 + 0.01 * w.own[ch].duty, 1e-9 * hz);
		}
		ui_apply_all(&u);
		/* settings that hide it */
		u.s.trig_pct = 10;
		u.s.delay_div = 100;
		u.s.tdiv = (int)i % 20;
		u.s.trig_type = UI_TRIG_WIDTH;
		u.s.trig_mode = i % 4;
		u.s.seq = i & 1;
		u.s.ch[ch].offset_div = 5;
		ui_apply_all(&u);
		n = auto_run(&u, &w);
		most = n > most ? n : most;
		why = n < 0 ? "no end" : auto_wrong(&u, &w, ch, true);
		if (why != NULL) {
			const struct wave_sim_own *o = &w.own[ch];

			printf("auto setup, signal %u: %s: kind %d %g Hz duty %g, %g to %g V: %g V/div %+.2f, %g s/div level %.2f, %s\n", i, why,
			    o->kind, o->hz, o->duty, o->lo, o->hi, ui_vdiv_bnc(&u.s.ch[ch]), u.s.ch[ch].offset_div, ui_tdiv_s(&u),
			    UI_SRC(u.s).level_div, u.message);
			bad++;
		}
		CHECK(!u.s.seq && u.s.rec == 4 && strstr(u.message, "about") != NULL);
		CHECK(i != 0 || ui_vdiv_bnc(&u.s.ch[ch]) == (double)0.2f);
		for (k = 0; k < 4; k++)
			CHECK(u.s.ch[k].on == ((int)k == ch));
		/* and what it set is what the next frame shows: triggered, nothing clipped */
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && (u.hdr.status & WAVE_ST_TRIGGERED));
		for (n = 0, k = 0; k < u.hdr.points; k++)
			n += u.data[ch][k] >= 127 || u.data[ch][k] <= -127;
		CHECK(n == 0);
	}
	CHECK(bad == 0);
	CHECK(most <= 30);
}

/* the trigger coupling: one for each source, HF as the manual has it, and what the simulator's comparator makes of it */
static void test_ui_trig_cpl(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, wave_sim_smart, wave_sim_holdoff, NULL };
	struct wave_req req;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.smart_ok = true;
	CHECK(ui_trig_cpl(&u) == UI_TCPL_DC && ui_trig_cpls(&u) == 5);
	ui_trig_cpl_next(&u);
	CHECK(ui_trig_cpl(&u) == UI_TCPL_AC && w.trig_cpl == UI_TCPL_AC);
	u.s.trig_src = 3;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(ui_trig_cpl(&u) == UI_TCPL_DC && w.trig_cpl == UI_TCPL_DC && w.trig_src == 3);
	UI_SRC(u.s).slope = 1;
	for (i = 0; i < 3; i++)
		ui_trig_cpl_next(&u);
	CHECK(w.trig_cpl == UI_TCPL_HFREJ && w.trig_slope == 1);
	/* HF: rising edges alone, and AC with a SMART trigger, whose couplings end before it */
	ui_trig_cpl_next(&u);
	CHECK(w.trig_cpl == UI_TCPL_HF && w.trig_slope == 0 && UI_SRC(u.s).slope == 0);
	UI_SRC(u.s).slope = 1;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(w.trig_slope == 0 && UI_SRC(u.s).slope == 0);
	ui_trig_type_set(&u, UI_TRIG_INTERVAL);
	CHECK(w.trig_cpl == UI_TCPL_AC && ui_trig_cpl(&u) == UI_TCPL_AC && ui_trig_cpls(&u) == 4);
	ui_trig_cpl_next(&u);
	ui_trig_cpl_next(&u);
	ui_trig_cpl_next(&u);
	CHECK(w.trig_cpl == UI_TCPL_DC);
	/* a source left with HF, taken again by a SMART trigger */
	u.s.trig_in[0].cpl = UI_TCPL_HF;
	u.s.trig_src = 0;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(w.trig_cpl == UI_TCPL_AC && ui_trig_cpl(&u) == UI_TCPL_AC);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	u.s.trig_src = 1;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(ui_trig_cpl(&u) == UI_TCPL_AC);

	/* 1 to 2 V at 0.5 V/div, half a division down: 1.5 to 3.5 divisions. 0 of AC is its middle, whatever the offset */
	wave_sim_init(&w);
	ui_init(&u, &host);
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_SINE, 1e3, 0, 1, 2, 0 };
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).level_div = 0;
	u.s.ch[1].offset_div = -0.5f;
	u.s.tdiv = 18;				/* 1 ms/div */
	ui_apply_all(&u);
	for (i = 0; i < 5; i++) {
		static const bool fires[] = { false, true, true, false, true };
		const int8_t *d = (const int8_t *)(h + 1);
		int k;

		CHECK(ui_trig_cpl(&u) == i && sim_turn(&u, &w, &req, frame, sizeof(frame)));
		CHECK(((h->status & WAVE_ST_TRIGGERED) != 0) == fires[i]);
		d += (h->ch_mask & 1) != 0 ? h->points : 0;		/* channel 2's points */
		k = (int)lroundf(h->trig_pos);
		CHECK(!fires[i] || (k > 0 && k < h->points && abs(d[k] - (int)lround(2.5 * w.cpd)) <= 4));
		ui_trig_cpl_next(&u);
	}
	CHECK(ui_trig_cpl(&u) == UI_TCPL_DC);
}

struct hold_sent { double s; int events, n; };

static void hold_host(void *ctx, double s, int events)
{
	struct hold_sent *h = ctx;

	*h = (struct hold_sent){ s, events, h->n + 1 };
}

/* the hold-off's menu, and level and slope of each source for itself; the simulator's sequence keeps the hold-off */
struct window_sent {
	int slope, cpl, n;
	float level, window;
	struct ui *u;
};

static void window_host(void *ctx, int src, int slope, int cpl, float level_div)
{
	struct window_sent *s = ctx;

	(void)src;
	*s = (struct window_sent){ slope, cpl, s->n + 1, level_div, UI_SRC(s->u->s).window_div, s->u };
}

struct src_sent { int src, slope, cpl, type, n, ext50; float level; };

static void src_host(void *ctx, int src, int slope, int cpl, float level_div)
{
	struct src_sent *s = ctx;

	s->src = src;
	s->slope = slope;
	s->cpl = cpl;
	s->level = level_div;
	s->n++;
}

static void src_smart(void *ctx, int type, double lt_s, double gt_s)
{
	(void)lt_s;
	(void)gt_s;
	((struct src_sent *)ctx)->type = type;
}

static void src_ext50(void *ctx, bool on)
{
	((struct src_sent *)ctx)->ext50 = on;
}

/* the sources Ext, Ext5 and Line: what there is to set for each, in volts, and what the simulator makes of them */
static void test_ui_sources(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct wave_hdr *h = (struct wave_hdr *)frame;
	struct src_sent sent = { .ext50 = -1 };
	struct ui_host host = { .ctx = &sent, .trigger = src_host, .smart = src_smart, .ext50 = src_ext50 };
	struct wave_req req = { .points = 500, .ch_mask = 2, .trig_pct = 50, .timeout_ms = 1 };
	/* level, V, of a sine of +-1 V at the external input */
	static const struct { int src; float volts; bool trig; } ext[] = {
		{ UI_SRC_EXT, 0, true }, { UI_SRC_EXT, 0.9f, true }, { UI_SRC_EXT, -1.1f, false }, { UI_SRC_EXT5, 0.9f, true }, { UI_SRC_EXT5, 1.1f, false },
	};
	float first = 0;
	int i, k, n, moved;

	ui_init(&u, &host);
	u.smart_ok = u.window_ok = true;
	for (i = 0; i < 4; i++)
		ui_trig_src_next(&u);
	CHECK(ui_trig_srcs(&u) == 4 && u.s.trig_src == 1 && sent.src == 1);	/* not without ext_ok */
	ui_apply_all(&u);
	CHECK(sent.ext50 == -1);
	u.ext_ok = true;
	ui_apply_all(&u);
	CHECK(sent.ext50 == 0 && ui_trig_srcs(&u) == 7);
	for (i = 2; i < 9; i++) {
		ui_trig_src_next(&u);
		CHECK(u.s.trig_src == i % 7 && sent.src == i % 7 && ui_src_shown(&u) == (i % 7 < 4));
	}
	/* Ext: 5 mV a click to 1.2 V, all slopes and couplings; from 0 V */
	u.s.trig_src = UI_SRC_EXT;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sent.level == 0 && ui_level_volts(&u, sent.level) == 0 && ui_slopes(&u) == 3 && ui_trig_cpls(&u) == 5);
	ui_knob(&u, "LEVEL", 1);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 0.005) < 1e-6);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 1.2) < 1e-6);
	ui_knob(&u, "LEVEL", -1200);
	CHECK(fabs(ui_level_volts(&u, sent.level) + 1.2) < 1e-6);
	UI_SRC(u.s).slope = UI_SLOPE_WINDOW;
	ui_window_turn(&u, -1000);
	CHECK(ui_window(&u) && fabs((double)UI_SRC(u.s).window_div * ui_src_vdiv(&u) - 0.1) < 1e-6);
	ui_window_turn(&u, 1);						/* at the end there is no room for more */
	CHECK(fabs((double)UI_SRC(u.s).window_div * ui_src_vdiv(&u) - 0.1) < 1e-6 && fabs(ui_level_volts(&u, sent.level) + 1.1) < 1e-6);
	ui_knob(&u, "LEVEL", 1);
	ui_window_turn(&u, 1);
	CHECK(fabs((double)UI_SRC(u.s).window_div * ui_src_vdiv(&u) - 0.105) < 1e-6 && fabs(ui_level_volts(&u, sent.level) + 1.095) < 1e-6);
	/* behind the divider, with settings of its own */
	ui_trig_src_next(&u);
	CHECK(sent.src == UI_SRC_EXT5 && sent.level == 0 && sent.slope == 0);
	ui_knob(&u, "LEVEL", 2);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 0.05) < 1e-6);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(fabs(ui_level_volts(&u, sent.level) - 6) < 1e-6 && ui_level_pos(&u, 1) == 1);
	/* the mains: a slope, and nothing else */
	ui_trig_src_next(&u);
	n = sent.n;
	ui_knob(&u, "LEVEL", 10);
	CHECK(sent.src == UI_SRC_LINE && sent.n == n && sent.level == 0 && ui_slopes(&u) == 2 && ui_trig_cpls(&u) == 1 && u.message[0] != 0);
	ui_trig_cpl_next(&u);
	CHECK(sent.cpl == UI_TCPL_DC && ui_level_volts(&u, 3) == 0);
	ui_slope_next(&u);
	CHECK(sent.slope == 1);
	/* a SMART trigger has no use for it */
	u.active_ch = 2;
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	CHECK(sent.src == 2 && sent.type == UI_TRIG_WIDTH && ui_trig_srcs(&u) == 6);
	for (i = 0; i < 4; i++)
		ui_trig_src_next(&u);
	CHECK(sent.src == 0);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	/* 50 ohm, and the adapter's word that it was too much; not from a frame of before */
	ui_ext50_set(&u, true);
	CHECK(sent.ext50 == 1 && u.s.ext50);
	memset(h, 0, sizeof(*h));
	for (i = 0; i < 4; i++)
		h->ch[i].counts_per_div = 32;
	CHECK(ui_front_end(&u, h, true) == 0 && u.s.ext50);
	h->ch[1].flags = WAVE_CH_EXT_OVERLOAD;
	CHECK(ui_front_end(&u, h, true) == 0);
	h->ch[1].flags = 0;
	h->ch[0].flags = WAVE_CH_EXT_OVERLOAD;
	CHECK(ui_front_end(&u, h, false) == 0 && u.s.ext50);
	CHECK(ui_front_end(&u, h, true) == 1u << UI_SRC_EXT && !u.s.ext50 && ui_front_end(&u, h, true) == 0);

	wave_sim_init(&w);
	wave_sim_vert(&w, 1, &u.s.ch[1]);
	wave_sim_timebase(&w, 4, 500);
	wave_sim_trigger(&w, UI_SRC_EXT, 0, UI_TCPL_DC, 0);
	wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(h->status == WAVE_ST_TIMEOUT && h->trig_src == 5 && isnan(h->trig_level_div));	/* nothing there */
	w.ext = (struct wave_sim_own){ WAVE_SIM_SINE, 1003, 0, -1, 1, 0 };
	for (k = 0; k < (int)(sizeof(ext) / sizeof(ext[0])); k++) {
		wave_sim_trigger(&w, ext[k].src, k % 2, UI_TCPL_DC, ext[k].volts / (float)(ext[k].src == UI_SRC_EXT ? UI_EXT_VDIV : UI_EXT5_VDIV));
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
		CHECK(h->status == (ext[k].trig ? WAVE_ST_TRIGGERED : WAVE_ST_TIMEOUT) && h->trig_src == 5);
		CHECK(!ext[k].trig || fabs(sin(2 * M_PI * (w.tc[0] * 1003 + 0.7)) - (double)ext[k].volts) < 1e-3);
	}
	/* the mains triggers, and channel 2 is somewhere else each time; a sequence has its periods */
	wave_sim_trigger(&w, UI_SRC_LINE, 0, UI_TCPL_DC, 0);
	for (i = moved = 0; i < 20; i++) {
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
		CHECK(h->status == WAVE_ST_TRIGGERED && h->trig_src == 6);
		const float now = ((const int8_t *)(h + 1))[250];

		moved += i > 0 && fabsf(now - first) > 5;
		first = now;
	}
	CHECK(moved >= 3);
	wave_sim_sequence(&w, 50, 1);
	req.flags = WAVE_REQ_SEQ;
	for (i = 0; i < 100 && w.seq_done < 50; i++)
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(w.seq_done == 50);
	for (i = 1, k = 0; i < 50; i++)
		k += fabs(remainder((w.seq_t[i] - w.seq_t[i - 1]) * 59.98, 1)) > 1e-6 || w.seq_t[i] <= w.seq_t[i - 1];
	CHECK(k == 0);
}

/* the slope Window: where it is offered, its size and its level; and the simulator's triggers, both ways out of it */
static void test_ui_window(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	const int8_t *d = (const int8_t *)(h + 1);
	struct window_sent sent = { .u = &u };
	struct ui_host host = { .ctx = &sent, .trigger = window_host, NULL };
	struct wave_req req = { .points = 500, .ch_mask = 2, .trig_pct = 50, .timeout_ms = 1 };
	/* level, size; the ways out a sine of 2 divisions either way takes */
	static const struct { float level, size; bool up, down; } way[] = {
		{ 0, 1, true, true }, { 0.5f, 1, true, true }, { 1.5f, 1, false, true }, { -1.5f, 1, true, false }, { 0, 2.5f, false, false },
		{ 3.5f, 1, false, false }, { -1, 0.5f, true, true },
	};
	int i, k, up, down, bad;

	ui_init(&u, &host);
	u.smart_ok = true;
	CHECK(ui_slopes(&u) == 2);				/* not without window_ok */
	ui_slope_next(&u);
	CHECK(sent.slope == 1);
	ui_slope_next(&u);
	CHECK(sent.slope == 0 && !ui_window(&u));
	u.window_ok = true;
	CHECK(ui_slopes(&u) == 3);
	ui_slope_next(&u);
	ui_slope_next(&u);
	CHECK(sent.slope == UI_SLOPE_WINDOW && ui_window(&u) && sent.level == 0.5f && sent.window == 1);
	ui_window_turn(&u, 5);
	CHECK(fabsf(sent.window - 1.2f) < 1e-4f && sent.level == 0.5f);
	ui_window_turn(&u, -1000);
	CHECK(sent.window == UI_WINDOW_MIN);
	ui_window_turn(&u, 1000);
	CHECK(fabsf(sent.window - 4.3f) < 1e-4f);
	ui_knob(&u, "LEVEL", 10);				/* no room left: it stays where it is */
	CHECK(fabsf(sent.level - 0.5f) < 1e-4f && fabsf(sent.window - 4.3f) < 1e-4f);
	ui_window_turn(&u, -1000);
	ui_knob(&u, "LEVEL", 1000);
	CHECK(fabsf(sent.level - 4.4f) < 1e-4f && sent.window == UI_WINDOW_MIN);
	ui_knob(&u, "LEVEL", -1000);
	CHECK(fabsf(sent.level + 4.4f) < 1e-4f);
	/* each source its own; HF has the rising slope alone, a SMART trigger two */
	u.s.trig_src = 3;
	ui_changed(&u, UI_CHG_TRIGGER, 0);
	CHECK(sent.slope == 0 && !ui_window(&u) && UI_SRC(u.s).window_div == 1);
	UI_SRC(u.s).slope = UI_SLOPE_WINDOW;
	for (i = 0; i < 3; i++)
		ui_trig_cpl_next(&u);
	CHECK(sent.cpl == UI_TCPL_HFREJ && sent.slope == UI_SLOPE_WINDOW);
	ui_trig_cpl_next(&u);
	CHECK(sent.cpl == UI_TCPL_HF && sent.slope == 0 && ui_slopes(&u) == 1);
	ui_slope_next(&u);
	CHECK(sent.slope == 0);
	ui_trig_cpl_next(&u);
	UI_SRC(u.s).slope = UI_SLOPE_WINDOW;
	ui_trig_type_set(&u, UI_TRIG_RUNT);
	CHECK(sent.slope == 0 && ui_slopes(&u) == 2 && !ui_window(&u));

	wave_sim_init(&w);
	wave_sim_vert(&w, 1, &u.s.ch[1]);
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_SINE, 1e4, 0, -1, 1, 0 };	/* 500 mV/div */
	wave_sim_timebase(&w, 100, 500);
	for (k = 0; k < (int)(sizeof(way) / sizeof(way[0])); k++) {
		wave_sim_window(&w, way[k].size);
		wave_sim_trigger(&w, 1, UI_SLOPE_WINDOW, UI_TCPL_DC, way[k].level);
		for (i = up = down = bad = 0; i < 40; i++) {
			wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
			if (!(h->status & WAVE_ST_TRIGGERED))
				continue;
			const int p = (int)h->trig_pos;
			const bool rises = d[p + 20] > d[p - 20];	/* a quarter of a count a point */
			const float at = (d[p] + (h->trig_pos - p) * (d[p + 1] - d[p])) / h->ch[1].counts_per_div;

			up += rises;
			down += !rises;
			bad += h->trig_slope != WAVE_SLOPE_WINDOW || fabsf(at - way[k].level - (rises ? way[k].size : -way[k].size)) > 0.1f;
		}
		CHECK((up > 5) == way[k].up && (down > 5) == way[k].down && bad == 0 && up + down == (way[k].up || way[k].down ? 40 : 0));
	}
	wave_sim_window(&w, 1);
	wave_sim_trigger(&w, 1, UI_SLOPE_WINDOW, UI_TCPL_DC, 0);
	wave_sim_sequence(&w, 50, 1);
	req.flags = WAVE_REQ_SEQ;
	for (i = 0; i < 100 && w.seq_done < 50; i++)
		wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
	CHECK(w.seq_done == 50);
	for (i = 1, bad = 0; i < 50; i++)
		bad += w.seq_t[i] <= w.seq_t[i - 1];
	CHECK(bad == 0);
}

static void test_ui_hold(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct hold_sent sent = { -1, -1, 0 };
	struct ui_host host = { .ctx = &sent, .holdoff = hold_host, NULL };
	struct wave_req req = { .points = 500, .ch_mask = 2, .trig_pct = 50, .timeout_ms = 1, .flags = WAVE_REQ_SEQ };
	double period, t;
	int i, k, bad = 0;

	ui_init(&u, &host);
	ui_apply_all(&u);
	CHECK(sent.n == 0 && ui_hold(&u) == UI_HOLD_OFF);	/* not without hold_ok */
	u.hold_ok = u.smart_ok = true;
	ui_apply_all(&u);
	CHECK(sent.n > 0 && sent.s == 0 && sent.events == 0);
	k = sent.n;
	ui_hold_turn(&u, 5);
	CHECK(sent.n == k);				/* Off has no value */
	ui_hold_next(&u);
	CHECK(ui_hold(&u) == UI_HOLD_TIME && sent.s == 1e-6 && sent.events == 0);
	ui_hold_turn(&u, -1);
	CHECK(fabs(sent.s - 999e-9) < 1e-15);
	ui_hold_turn(&u, 1);
	ui_hold_turn(&u, 1);
	CHECK(fabs(sent.s - 1.01e-6) < 1e-15);
	for (i = 0; i < 3000; i++)
		ui_hold_turn(&u, -1);
	CHECK(fabs(sent.s - 2e-9) < 1e-15);
	for (i = 0; i < 2000; i++)
		ui_hold_turn(&u, 4);
	CHECK(sent.s == 20);
	ui_hold_next(&u);
	CHECK(ui_hold(&u) == UI_HOLD_EVENTS && sent.s == 0 && sent.events == 1);
	ui_hold_turn(&u, -3);
	CHECK(sent.events == 1);
	for (i = 1; i < 1100; i++) {			/* every number up to 1000, then the third digit */
		k = sent.events;
		ui_hold_turn(&u, 1);
		bad += sent.events != k + (k < 1000 ? 1 : 10);
	}
	CHECK(bad == 0 && sent.events == 2000);
	for (i = 0; i < 2000; i++)
		ui_hold_turn(&u, 4);
	CHECK(sent.events == UI_HOLD_EVENTS_MAX);
	/* a SMART trigger has none, and the edge its own again */
	ui_trig_type_set(&u, UI_TRIG_WIDTH);
	CHECK(ui_hold(&u) == UI_HOLD_OFF && sent.s == 0 && sent.events == 0);
	ui_trig_type_set(&u, UI_TRIG_EDGE);
	CHECK(sent.events == UI_HOLD_EVENTS_MAX);
	ui_hold_next(&u);
	CHECK(ui_hold(&u) == UI_HOLD_OFF && sent.events == 0 && u.s.hold_n == UI_HOLD_EVENTS_MAX);

	/* level and slope */
	u.s.trig_src = 0;
	ui_knob(&u, "LEVEL", 5);
	UI_SRC(u.s).slope = 1;
	t = UI_SRC(u.s).level_div;
	u.s.trig_src = 2;
	CHECK(UI_SRC(u.s).level_div == 0.5f && UI_SRC(u.s).slope == 0 && t > 0.6);
	ui_knob(&u, "LEVEL", -5);
	CHECK(u.s.trig_in[0].level_div == (float)t && u.s.trig_in[0].slope == 1 && u.s.trig_in[2].level_div < 0.4f);

	/* the triggers of a sequence: n + 1 periods apart or a multiple; or no closer than the time */
	for (k = 0; k < 2; k++) {
		wave_sim_init(&w);
		wave_sim_vert(&w, 1, &u.s.ch[1]);
		w.own[1] = (struct wave_sim_own){ WAVE_SIM_SINE, 1e4, 0, -1, 1, 0 };
		wave_sim_trigger(&w, 1, 0, UI_TCPL_DC, 0);
		wave_sim_holdoff(&w, k == 0 ? 0 : 3.35e-3, k == 0 ? 36 : 0);
		wave_sim_timebase(&w, 100, 500);
		wave_sim_sequence(&w, 50, 1);
		for (i = 0; i < 50 && w.seq_done < 50; i++)
			wave_sim_frame(&w, &req, 1, frame, sizeof(frame));
		CHECK(w.seq_done == 50);
		for (i = 1, bad = 0; i < 50; i++) {
			period = (w.seq_t[i] - w.seq_t[i - 1]) * 1e4;
			bad += fabs(period - round(period)) > 1e-3 || (k == 0 ? (int)round(period) % 37 != 0 : period < 33.5) || period < 0.5;
		}
		CHECK(bad == 0);
	}
}

static void test_ui_auto_rest(void)
{
	static struct wave_sim w;
	static struct ui u;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, wave_sim_sequence, wave_sim_smart, wave_sim_holdoff, NULL };
	struct ui_settings was;
	struct wave_req req, old;
	uint32_t fresh;
	size_t n;
	int i, k, turns;

	/* the 93xx: no records to choose, 25 counts a division, 5 V/div, no extremes from the adapter to be sure of */
	wave_sim_init(&w);
	ui_init(&u, &host);
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_PULSE, 1e3, 0.5, 0, 1, 1e-3 };
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = i == 1;
	ui_apply_all(&u);
	CHECK(auto_run(&u, &w) > 0 && auto_wrong(&u, &w, 1, true) == NULL);

	/* all four: the lowest one with a signal is the source; one with DC shows its level, one with nothing stays */
	wave_sim_init(&w);
	ui_init(&u, &host);
	u.tdiv_min = 0;
	u.sample_min_ns = 0.5;
	u.range_max = UI_RANGES - 1;
	u.rec_max = 2000000;
	u.comb_ok = u.ris_ok = u.seq_ok = u.smart_ok = u.var_ok = true;
	w.cpd = 32;
	w.own[0] = (struct wave_sim_own){ WAVE_SIM_PULSE, 1, 1, 5, 5, 1e-3 };		/* 5 V */
	w.own[1] = (struct wave_sim_own){ WAVE_SIM_PULSE, 1, 1, 0, 0, 0.17e-3 };	/* nothing */
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_SINE, 2e4, 0, -0.3, 0.3, 1e-3 };
	w.own[3] = (struct wave_sim_own){ WAVE_SIM_PULSE, 3e6, 0.4, 0, 3.3, 1e-2 };
	u.s.ch[1].range = 3;
	u.s.ch[1].offset_div = 1.2f;
	u.s.ch[1].var_vdiv = 0.03f;
	u.s.ris = true;
	u.s.trig_in[1].cpl = UI_TCPL_LFREJ;
	u.s.trig_in[2].cpl = UI_TCPL_HFREJ;
	u.s.chan_use = UI_USE_1;				/* channel 2 alone: the others would have no trace */
	ui_apply_all(&u);
	CHECK(auto_run(&u, &w) > 0);
	CHECK(auto_wrong(&u, &w, 2, true) == NULL && auto_wrong(&u, &w, 3, false) == NULL);
	CHECK(u.s.trig_in[2].cpl == UI_TCPL_DC && w.trig_cpl == UI_TCPL_DC && u.s.trig_in[1].cpl == UI_TCPL_LFREJ);
	CHECK(ui_vdiv_bnc(&u.s.ch[0]) == 2.0 && u.s.ch[0].offset_div == 0);
	CHECK(u.s.ch[1].range == 3 && u.s.ch[1].offset_div == 1.2f && u.s.ch[1].var_vdiv == 0.03f && w.ch[1].var_vdiv == 0.03f);
	CHECK(u.s.ris && u.s.chan_use == UI_USE_AUTO && strstr(u.message, "channel 3, about 20 kHz") != NULL);

	/* none is on: all of them */
	for (i = 0; i < 4; i++)
		u.s.ch[i].on = false;
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[0].on && u.s.ch[1].on && u.s.ch[2].on && u.s.ch[3].on && u.s.trig_src == 2);

	/* from the external input and the mains: the channel found is the source, and without a signal all is as it was */
	for (i = UI_SRC_EXT; i < UI_SOURCES; i++) {
		u.ext_ok = true;
		u.s.trig_src = i;
		ui_changed(&u, UI_CHG_TRIGGER, 0);
		CHECK(w.trig_src == i && auto_run(&u, &w) > 0 && u.s.trig_src == 2 && w.trig_src == 2 && auto_wrong(&u, &w, 2, true) == NULL);
		u.s.trig_src = i;
		ui_changed(&u, UI_CHG_TRIGGER, 0);
		for (k = 0; k < 4; k++)
			u.s.ch[k].on = k == 1;
		CHECK(auto_run(&u, &w) > 0 && u.s.trig_src == i && w.trig_src == i && strstr(u.message, "no signal found") != NULL);
		for (k = 0; k < 4; k++)
			u.s.ch[k].on = true;
	}
	u.s.trig_src = 2;
	ui_changed(&u, UI_CHG_TRIGGER, 0);

	/* only those that are on: a DC level is shown, the rest is as it was */
	u.s.ch[2].on = u.s.ch[3].on = false;
	u.s.tdiv = 14;
	u.s.trig_pct = 30;
	u.s.trig_mode = UI_TRIG_NORM;
	UI_SRC(u.s).slope = 1;
	u.s.ch[0].range = 0;
	was = u.s;
	CHECK(auto_run(&u, &w) > 0 && strstr(u.message, "DC") != NULL && ui_vdiv_bnc(&u.s.ch[0]) == 2.0);
	was.ch[0] = u.s.ch[0];
	CHECK(memcmp(&u.s, &was, sizeof(was)) == 0);

	/* nothing at all: everything as it was, also a stopped trace */
	u.s.ch[0].on = false;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	for (k = 0; k < 2; k++) {
		u.s.trig_mode = k ? UI_TRIG_STOP : UI_TRIG_SINGLE;
		u.single_done = k == 0;
		was = u.s;
		fresh = u.fresh;
		CHECK(!ui_next_request(&u, &req) && auto_run(&u, &w) > 0);
		CHECK(strstr(u.message, "no signal found") != NULL && memcmp(&u.s, &was, sizeof(was)) == 0);
		CHECK(!ui_next_request(&u, &req) && u.fresh == fresh);
	}

	/* a key or a knob stops it at any moment, with the settings from before; the frame on its way is not shown */
	u.s.ch[2].on = true;
	u.s.trig_mode = UI_TRIG_STOP;
	was = u.s;
	for (turns = 0; turns < 40; turns++) {
		ui_key(&u, "AUTO SETUP");
		for (i = 0; i < turns && ui_auto_running(&u); i++)
			CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
		if (!ui_auto_running(&u))
			break;
		CHECK(ui_next_request(&u, &req));
		fresh = u.fresh;
		if (turns & 1)
			ui_knob(&u, "MENU KNOB 1", 1);
		else
			ui_key(&u, "RETURN");
		CHECK(!ui_auto_running(&u) && memcmp(&u.s, &was, sizeof(was)) == 0);
		CHECK(w.ch[2].range == was.ch[2].range && w.ch[2].offset_div == was.ch[2].offset_div);
		n = wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
		CHECK(n > sizeof(struct wave_hdr));
		ui_frame(&u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
		CHECK(u.fresh == fresh && !ui_next_request(&u, &req));
	}
	CHECK(turns >= 8 && turns < 30);

	/* a frame from before it counts for nothing, and it waits for settings on their way; its own key does not stop it */
	u.s = was;
	u.s.trig_mode = UI_TRIG_AUTO;
	ui_apply_all(&u);
	CHECK(ui_next_request(&u, &old));
	n = wave_sim_frame(&w, &old, 0, frame, sizeof(frame));
	fresh = u.fresh;
	ui_key(&u, "AUTO SETUP");
	ui_frame(&u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
	CHECK(u.as.step == 0 && u.fresh == fresh);
	u.busy = true;
	CHECK(!ui_next_request(&u, &req));
	u.busy = false;
	CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)) && u.as.step == 1);
	ui_key(&u, "AUTO SETUP");
	CHECK(ui_auto_running(&u) && u.as.step == 1);
	/* the adapter without a record, for good: it gives up */
	((struct wave_hdr *)frame)->status = WAVE_ST_ERROR;
	for (i = 0; ui_auto_running(&u) && i < 100; i++) {
		CHECK(ui_next_request(&u, &req));
		ui_frame(&u, (const struct wave_hdr *)frame, (const int8_t *)frame + sizeof(struct wave_hdr));
	}
	CHECK(i < 100 && strstr(u.message, "stopped") != NULL && u.s.tdiv == was.tdiv);

	/* the signal goes away before its period is known: V/div as found, the time base from before */
	ui_key(&u, "AUTO SETUP");
	while (u.as.phase == UI_AUTO_LEVELS)
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	w.own[2] = w.own[1];
	w.tc_stale = true;
	for (i = 0; ui_auto_running(&u) && i < 10; i++)
		CHECK(sim_turn(&u, &w, &req, frame, sizeof(frame)));
	CHECK(!ui_auto_running(&u) && strstr(u.message, "no trigger") != NULL && u.s.tdiv == was.tdiv && u.s.trig_src == 2);

	/* pulses too short for the samples of a record with two of them: shown, without a wrong frequency; and a slow signal */
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_PULSE, 500, 25e-9 * 500, 0, 5, 1e-3 };
	u.s.trig_src = 2;
	UI_SRC(u.s).level_div = 0.5f;
	u.s.trig_mode = UI_TRIG_AUTO;
	CHECK(auto_run(&u, &w) > 0 && strstr(u.message, "channel 3, single pulses") != NULL && fabs(ui_tdiv_s(&u) - 10e-9) < 1e-12);
	CHECK(ui_vdiv_bnc(&u.s.ch[2]) == 1.0 && UI_SRC(u.s).slope == 0);
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_SINE, 1.5, 0, -2, 2, 1e-3 };
	i = auto_run(&u, &w);
	CHECK(i > 0 && strstr(u.message, "channel 3, slow signal") != NULL && ui_tdiv_s(&u) == 50e-3);

	/* 50 ohm stays and has 1 V/div at most, a grounded input opens, a FET probe has its own ranges */
	w.own[2] = (struct wave_sim_own){ WAVE_SIM_SINE, 2e4, 0, -3.9, 3.9, 1e-3 };
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[2].coupling == WAVE_CPL_DC50 && u.s.ch[2].range == UI_RANGE_50);
	w.own[2].lo = -0.2;
	w.own[2].hi = 0.2;
	ui_coupling_set(&u, 2, WAVE_CPL_GND);
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[2].coupling == WAVE_CPL_DC1M && auto_wrong(&u, &w, 2, true) == NULL);
	ui_fet_set(&u, 2, &(struct ui_fet){ true, true, 10, 0.5f, 2.0f });
	w.own[2].lo += 1.7;				/* at the BNC: within the probe's 2 V of offset */
	w.own[2].hi += 1.7;
	CHECK(auto_run(&u, &w) > 0 && u.s.ch[2].range == 5 && fabsf(u.s.ch[2].offset_div + 17) < 0.03f && u.s.ch[2].probe == 10);
}

static void test_ui_coupling(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[WAVE_FRAME_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
	struct wave_hdr *h = (struct wave_hdr *)frame;
	const int8_t *d;
	struct wave_req req;
	struct ui_channel *c, was;
	unsigned bad;
	int i;

	wave_sim_init(&w);
	ui_init(&u, &host);
	u.range_max = UI_RANGES - 1;
	u.var_ok = true;
	ui_apply_all(&u);
	u.active_ch = 2;
	c = &u.s.ch[2];
	/* 50 ohm: 1 V at the BNC at most, by the range, VAR and the knob */
	ui_knob(&u, "VOLTS/DIV", -100);
	CHECK(c->range == 11);
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(c->range == UI_RANGE_50 && ui_vdiv_bnc(c) == 1.0 && w.ch[2].coupling == WAVE_CPL_DC50 && w.ch[2].range == UI_RANGE_50);
	ui_knob(&u, "VOLTS/DIV", -3);
	CHECK(c->range == UI_RANGE_50);
	ui_key(&u, "VAR");
	ui_knob(&u, "VOLTS/DIV", -100);
	CHECK(c->var_vdiv == 1.0f);
	ui_knob(&u, "VOLTS/DIV", 10);
	was = *c;
	ui_coupling_set(&u, 2, WAVE_CPL_GND);
	CHECK(c->var_vdiv == was.var_vdiv && c->range == was.range);
	ui_knob(&u, "VOLTS/DIV", -200);
	CHECK(c->var_vdiv == 10.0f);
	ui_key(&u, "VAR");
	CHECK(c->range == 11);
	/* Grounded: a line at the offset */
	c->offset_div = 1.5f;
	ui_coupling_set(&u, 2, WAVE_CPL_GND);
	wave_req_init(&req);
	req.flags = WAVE_REQ_FORCE;
	req.points = 100;
	req.ch_mask = 4;
	CHECK(wave_sim_frame(&w, &req, 0, frame, sizeof(frame)) > 0 && h->ch_mask == 4 && h->ch[2].coupling == WAVE_CPL_GND);
	d = (const int8_t *)(frame + sizeof(*h));
	for (bad = 0, i = 0; i < 100; i++)
		bad += fabs(d[i] - 1.5 * (double)h->ch[2].counts_per_div) > 3;
	CHECK(bad == 0);

	/* the attenuation: at the tip only; the BNC and the adapter stay as they are */
	c->range = 4;
	c->var_vdiv = 0;
	CHECK(ui_atten(c) == 1);
	ui_atten_step(&u, 2, -1);
	CHECK(ui_atten(c) == 1);
	ui_atten_step(&u, 2, 3);
	CHECK(ui_atten(c) == 10 && ui_vdiv(c) == 10 * ui_vdiv_bnc(c) && fabs(ui_vdiv_bnc(c) - 0.05) < 1e-6);
	ui_atten_step(&u, 2, 100);
	CHECK(ui_atten(c) == 10000);
	ui_atten_step(&u, 2, -9);
	CHECK(ui_atten(c) == 10);
	ui_changed(&u, UI_CHG_VERT, 2);
	CHECK(ui_vdiv_bnc(&w.ch[2]) == ui_vdiv_bnc(c));
	wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(h->ch[2].volts_per_div == 0.05f);
	/* a ring goes before what is chosen, and gives it back */
	for (i = 0; i < 4; i++)
		h->ch[i].counts_per_div = 32;
	h->ch[2].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_X100 << 4;
	h->ch[1].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_X10 << 4;
	h->ch[0].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_NONE << 4;
	h->ch[3].flags = WAVE_CH_SET | WAVE_CH_PROBE | (unsigned)WAVE_PR_SHORT << 4;
	CHECK(ui_front_end(&u, h, true) == 0);
	CHECK(ui_atten(c) == 100 && ui_atten(&u.s.ch[1]) == 10 && u.s.ch[0].probe == 0 && u.s.ch[3].probe == 0);
	ui_atten_step(&u, 2, 1);
	CHECK(c->atten == 10 && ui_atten(c) == 100);
	h->ch[2].counts_per_div = 0;		/* an answer without the channels: nothing new */
	h->ch[2].flags = 0;
	h->ch[1].flags = WAVE_CH_SET;
	CHECK(ui_front_end(&u, h, true) == 0 && ui_atten(c) == 100 && u.s.ch[1].probe == 0);
	h->ch[2].counts_per_div = 32;
	CHECK(ui_front_end(&u, h, true) == 0 && c->probe == 0 && ui_atten(c) == 10);

	/* a FET probe: its ring, then what it is; its V/div limit, its couplings; and its end */
	{
		static const struct ui_fet ap = { true, true, 10, 0.1f, 2 }, dc = { true, false, 10, 0, 0 };

		h->ch[2].flags = WAVE_CH_SET | WAVE_CH_PROBE | WAVE_PR_BUS << 4;
		CHECK(ui_front_end(&u, h, true) == 0 && c->probe == 0 && ui_atten(c) == 10);
		c->range = 9;
		c->atten = 0;
		ui_coupling_set(&u, 2, WAVE_CPL_DC50);
		ui_fet_set(&u, 2, &ap);
		CHECK(ui_atten(c) == 10 && c->coupling == WAVE_CPL_DC1M && c->range == 5 && fabs(ui_vdiv(c) - 1) < 1e-6);
		CHECK(w.ch[2].coupling == WAVE_CPL_DC1M && w.ch[2].range == 5);
		ui_knob(&u, "VOLTS/DIV", -3);
		CHECK(c->range == 5);
		/* its offset: -5 V at 1 V/div, kept in volts down to 20 mV/div, by VAR too, and its limit of 20 V */
		c->offset_div = -5;
		ui_knob(&u, "VOLTS/DIV", 100);
		CHECK(c->range == 0 && fabsf(c->offset_div + 250) < 1e-3f && w.ch[2].offset_div == c->offset_div);
		ui_knob(&u, "OFFSET", 25);
		CHECK(fabsf(c->offset_div + 249) < 1e-3f);
		ui_key(&u, "VAR");
		ui_knob(&u, "VOLTS/DIV", -40);
		CHECK(c->var_vdiv > 0.003f && fabs(c->offset_div * ui_vdiv(c) + 4.98) < 1e-4);
		ui_key(&u, "VAR");
		CHECK(c->var_vdiv == 0 && fabs(c->offset_div * ui_vdiv(c) + 4.98) < 1e-4);
		ui_knob(&u, "OFFSET", -1000000);
		CHECK(fabs(c->offset_div * ui_vdiv(c) + 20) < 1e-3);
		ui_knob(&u, "VOLTS/DIV", -100);
		CHECK(c->range == 5 && fabsf(c->offset_div + 20) < 1e-3f);
		/* a trigger level is the source's voltage, unless the coupling takes the offset away */
		i = u.s.trig_src;
		u.s.trig_src = 2;
		c->offset_div = -5;
		CHECK(fabs(ui_level_volts(&u, 0.5f) - 5.5) < 1e-6);
		CHECK(ui_level_pos(&u, 0.5f) == 0.5f);
		u.s.trig_in[2].cpl = UI_TCPL_AC;
		CHECK(fabs(ui_level_volts(&u, 0.5f) - 0.5) < 1e-6 && ui_level_pos(&u, 0.5f) == -4.5f);
		u.s.trig_in[2].cpl = UI_TCPL_DC;
		u.s.trig_src = i;
		c->offset_div = -20;
		ui_coupling_set(&u, 2, WAVE_CPL_AC1M);
		CHECK(c->coupling == WAVE_CPL_AC1M);
		CHECK(ui_front_end(&u, h, true) == 0 && ui_atten(c) == 10 && u.fet[2].on);
		h->ch[2].flags |= WAVE_CH_OVERLOAD;
		CHECK(ui_front_end(&u, h, false) == 0 && ui_front_end(&u, h, true) == 4 && c->coupling == WAVE_CPL_GND);
		CHECK(ui_front_end(&u, h, true) == 0);
		h->ch[2].flags &= (uint8_t)~WAVE_CH_OVERLOAD;
		ui_fet_set(&u, 2, &dc);
		ui_coupling_set(&u, 2, WAVE_CPL_AC1M);
		CHECK(c->coupling == WAVE_CPL_DC1M);
		ui_knob(&u, "VOLTS/DIV", -100);
		CHECK(c->range == UI_RANGE_50);
		h->ch[2].flags = WAVE_CH_SET | WAVE_CH_PROBE;
		c->offset_div = -15;		/* more than the input alone can: its limit, and the adapter hears of it */
		CHECK(ui_front_end(&u, h, true) == 0 && !u.fet[2].on && c->probe == 0 && ui_atten(c) == 1);
		CHECK(c->offset_div == -10 && w.ch[2].offset_div == -10);
		c->offset_div = 2;		/* without a probe the divisions stay */
		ui_knob(&u, "VOLTS/DIV", 1);
		CHECK(c->offset_div == 2);
		ui_knob(&u, "VOLTS/DIV", -100);
		CHECK(c->range == 11);
		u.overload = 0;
		c->atten = 10;
	}

	/* ECL, TTL, and back; through the x10 probe */
	c->range = 5;
	c->var_vdiv = 0;
	c->offset_div = -0.5f;
	c->coupling = WAVE_CPL_AC1M;
	was = *c;
	CHECK(ui_preset(&u, 2) == UI_PRESET_NORMAL);
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_ECL && fabs(ui_vdiv(c) - 0.2) < 1e-6 && c->var_vdiv == 0 && c->range == 3 &&
	    fabsf(c->offset_div - 6.25f) < 1e-4f && c->coupling == WAVE_CPL_DC1M && w.ch[2].range == 3);
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_TTL && fabs(ui_vdiv(c) - 1) < 1e-6 && c->range == 5 && fabsf(c->offset_div + 3) < 1e-4f);
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_NORMAL && memcmp(c, &was, sizeof(was)) == 0);
	ui_preset_next(&u, 2);
	ui_knob(&u, "OFFSET", 5);		/* by hand: NORMAL again, and the next press is ECL */
	CHECK(ui_preset(&u, 2) == UI_PRESET_NORMAL);
	was = *c;
	ui_preset_next(&u, 2);
	CHECK(ui_preset(&u, 2) == UI_PRESET_ECL && fabsf(c->offset_div - 6.25f) < 1e-4f);
	ui_preset_next(&u, 2);
	ui_preset_next(&u, 2);
	CHECK(memcmp(c, &was, sizeof(was)) == 0);
	c->atten = 5;				/* 40 mV at the BNC: VAR */
	ui_preset_next(&u, 2);
	CHECK(fabs(ui_vdiv(c) - 0.2) < 1e-6 && fabsf(c->var_vdiv - 0.04f) < 1e-7f && c->range == 3);
	c->atten = 1000;			/* 0.2 mV: the most sensitive range */
	ui_preset_next(&u, 2);
	ui_preset_next(&u, 2);
	ui_preset_next(&u, 2);
	CHECK(c->range == 0 && c->var_vdiv == 0 && fabsf(c->offset_div - 1.25f / 2) < 1e-4f);

	/* an overload: only of 50 ohm, and only from a frame of the settings of now */
	c->atten = 0;
	h->ch[2].flags = WAVE_CH_SET | WAVE_CH_OVERLOAD;
	ui_coupling_set(&u, 2, WAVE_CPL_DC1M);
	CHECK(ui_front_end(&u, h, true) == 0 && c->coupling == WAVE_CPL_DC1M && u.overload == 0);
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(ui_front_end(&u, h, false) == 0 && c->coupling == WAVE_CPL_DC50);
	CHECK(ui_front_end(&u, h, true) == 4 && c->coupling == WAVE_CPL_GND && u.overload == 4);
	CHECK(ui_front_end(&u, h, true) == 0 && u.overload == 4);
	ui_coupling_set(&u, 1, WAVE_CPL_AC1M);
	CHECK(u.overload == 4);
	ui_coupling_set(&u, 2, WAVE_CPL_DC50);
	CHECK(u.overload == 0);
}

/* VAR: the key, the fine steps, the way back to 1-2-5, the 10 V range of the LC584 */
static void test_ui_var(void)
{
	static struct ui u;
	static struct wave_sim w;
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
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
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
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

/* "record up to" and the delay (the LC584's screen) */
static void test_ui_record(void)
{
	static struct ui u;
	static struct wave_sim w;
	static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];
	struct ui_host host = { &w, wave_sim_vert, wave_sim_timebase, wave_sim_trigger, NULL, NULL, NULL, NULL };
	const struct wave_hdr *h = (const struct wave_hdr *)frame;
	struct lc584_regs r = { 0 };
	struct wave_req req;
	uint32_t rec;
	double s, div;
	int t, k, i;

	memset(&r, 0, sizeof(r));
	r.s2edge = true;
	wave_sim_init(&w);
	ui_init(&u, &host);
	ui_record_step(&u, 3);
	CHECK(u.s.rec == 4);				/* not without rec_max */
	ui_knob(&u, "DELAY", -60);
	CHECK(u.s.trig_pct == 0 && u.s.delay_div == 0);	/* nor a post-trigger delay without delay_ok */
	u.rec_max = 2000000;
	u.sample_min_ns = 0.5;
	u.tdiv_min = 0;
	u.roll_from_s = 0.1;
	u.delay_ok = true;
	for (t = 0; t < 2 * 31; t++) {
		u.s.tdiv = t / 2;
		u.fine = t & 1;				/* parameters are measured: more points */
		for (k = 0; k < UI_RECORDS; k++) {
			const uint32_t own = ui_records[k] < u.rec_max ? ui_records[k] : u.rec_max;
			const uint32_t max = own < UI_ROLL_REC || !ui_rolling(&u) ? own : UI_ROLL_REC;
			const uint64_t ps = (u.s.rec = k, ui_timebase(&u, &s, &rec), (uint64_t)(s * 1000 + 0.5));
			const int p = ui_points(&u);

			/* a period the instrument has, no more samples than chosen, and no needlessly slow rate */
			CHECK(lc584_rate_best(&r, ps, ps) * 250ull == ps);
			CHECK(ui_samples(&u) <= max * 1.000001 && (s == 0.5 || ui_samples(&u) > max * 0.39));
			CHECK(p >= 16 && p <= WAVE_POINTS_MAX && rec % (uint32_t)p == 0 && rec <= LC584_ACQ_MAX - 1024);
			/* the frame covers the screen with its margin, at 50 to 200 points a division or every sample */
			CHECK(rec >= ui_samples(&u) * 1.019 && (rec == (uint32_t)p || p >= (u.fine ? 2000 : 1000)));
		}
	}
	u.fine = false;
	/* 10 us/div: 10 k = 100 MS/s as before, 100 k = 1 GS/s, 1 M = 2 GS/s; 5 ms/div 1 M = 20 MS/s */
	for (u.s.tdiv = 0; ui_tdiv_s(&u) < 9.9e-6; u.s.tdiv++)
		;
	u.s.rec = 4;
	ui_timebase(&u, &s, &rec);
	CHECK(s == 10 && fabs(ui_samples(&u) - 10000) < 1e-6 && rec == 10240 && ui_points(&u) == 1024);
	ui_record_step(&u, 3);
	CHECK(w.sample_ns == 1 && w.rec == 102400);
	ui_record_step(&u, 9);
	CHECK(ui_records[u.s.rec] == 2000000 && w.sample_ns == 0.5);	/* not the 4 and 8 M of fewer inputs */
	u.rec_max = 100000;				/* a plain A: no further than its memory */
	ui_record_step(&u, 1);
	CHECK(ui_records[u.s.rec] == 100000 && w.sample_ns == 1);
	/* Channel Use: 2 = channels 2 and 3, 1 = channel 2, Automatic by what is shown or needed; twice, four times as much */
	{
		static const struct { uint8_t on, need, in; } a[] = {
			{ 0xf, 0, 0xf }, { 0x7, 0, 0xf }, { 0x3, 0, 0x3 }, { 0x1, 0, 0x1 }, { 0x1, 0x8, 0x9 }, { 0x3, 0x4, 0xf },
			{ 0, 0, 0xf }, { 0, 0x4, 0x4 }, { 0x8, 0x8, 0x8 },
		};
		const int td = u.s.tdiv, rc = u.s.rec;
		unsigned j;

		u.rec_max = 2000000;
		u.s.chan_use = UI_USE_1;
		CHECK(ui_inputs(&u) == 0xf);			/* not without comb_ok */
		u.comb_ok = true;
		CHECK(ui_inputs(&u) == 0x2 && ui_record_max(&u) == 8000000);
		u.s.chan_use = UI_USE_2;
		CHECK(ui_inputs(&u) == 0x6 && ui_record_max(&u) == 4000000);
		u.s.chan_use = UI_USE_4;
		CHECK(ui_inputs(&u) == 0xf);
		u.s.chan_use = UI_USE_AUTO;
		for (j = 0; j < sizeof(a) / sizeof(a[0]); j++) {
			for (i = 0; i < 4; i++)
				u.s.ch[i].on = a[j].on >> i & 1;
			u.need_mask = a[j].need;
			u.s.tdiv = 0;				/* roll has all four */
			CHECK(ui_inputs(&u) == a[j].in);
			r.inputs = a[j].in;
			r.comb = a[j].in == 0xf ? 1 : (a[j].in & (a[j].in - 1)) ? 2 : 4;
			for (t = 0; t < 31; t++) {
				u.s.tdiv = t;
				for (k = 0; k < UI_RECORDS; k++) {
					const unsigned c = ui_rolling(&u) ? 1 : r.comb;
					uint32_t max = ui_records[k] < 2000000 * c ? ui_records[k] : 2000000 * c;

					max = ui_rolling(&u) && max > UI_ROLL_REC ? UI_ROLL_REC : max;
					u.s.rec = k;
					ui_timebase(&u, &s, &rec);
					r.div_n = 0;
					r.comb = (uint8_t)c;
					CHECK(lc584_period_set(&r, (uint64_t)(s * 1000 + 0.5)) == 0);
					CHECK(ui_samples(&u) <= max * 1.000001 && (s == 0.5 / c || ui_samples(&u) > max * 0.39));
					CHECK(rec % (uint32_t)ui_points(&u) == 0 && rec >= ui_samples(&u) * 1.019);
					r.mam_st = MAM_ST_256K;
					CHECK(rec <= lc584_acq_max(&r) - 1024 - 4);
					CHECK(ui_points(&u) >= 16 && ui_points(&u) <= WAVE_POINTS_MAX);
				}
				r.comb = a[j].in == 0xf ? 1 : (a[j].in & (a[j].in - 1)) ? 2 : 4;
			}
		}
		/* a channel switched on goes to the host with the next request, once */
		u.s.tdiv = 0;
		u.need_mask = 0;
		CHECK(ui_next_request(&u, &req) && w.sample_ns == 0.125);
		u.s.ch[0].on = true;
		CHECK(ui_next_request(&u, &req) && w.sample_ns == 0.25 && u.inputs_set == 0x9);
		for (i = 0; i < 4; i++)
			u.s.ch[i].on = true;
		u.comb_ok = false;
		u.s.chan_use = UI_USE_4;
		u.s.tdiv = td;
		u.s.rec = rc;
		ui_apply_all(&u);
	}
	/* DELAY: 1 % steps to the left edge, then post-trigger, slowly first; back the same way; the ends */
	u.s.trig_pct = 2;
	ui_knob(&u, "DELAY", -5);
	CHECK(u.s.trig_pct == 0 && fabs(u.s.delay_div - 0.3) < 1e-9 && fabs(ui_trig_div(&u) + 0.3) < 1e-9);
	ui_knob(&u, "DELAY", -97);
	CHECK(fabs(u.s.delay_div - 10) < 1e-9);
	ui_knob(&u, "DELAY", -5);
	CHECK(fabs(u.s.delay_div - 15) < 1e-9);
	ui_knob(&u, "DELAY", 5 + 100 + 7);
	CHECK(u.s.delay_div == 0 && u.s.trig_pct == 7);
	ui_knob(&u, "DELAY", -1000);
	CHECK(u.s.delay_div == UI_DELAY_MAX && u.s.trig_pct == 0);
	ui_key(&u, "ZERO DELAY");
	CHECK(u.s.delay_div == 0 && ui_trig_div(&u) == 0);
	/* a delayed frame: the trigger lies delay_div before the left edge, and the trace fills the screen */
	ui_apply_all(&u);
	ui_knob(&u, "DELAY", -25);
	w.delay_s = u.s.delay_div * ui_tdiv_s(&u);
	CHECK(ui_next_request(&u, &req));
	wave_sim_frame(&w, &req, 0, frame, sizeof(frame));
	CHECK(h->status & WAVE_ST_TRIGGERED);
	ui_frame(&u, h, (const int8_t *)(frame + sizeof(struct wave_hdr)));
	div = ui_tdiv_s(&u) * 1e9 / (h->sample_ns * h->decim);	/* points a division */
	CHECK(fabs(ui_trace_tp(&u) + 2.5 * div) <= 1.01);
	i = h->points;
	CHECK((i - 1 - ui_trace_tp(&u)) / div + ui_trig_div(&u) >= 10);
}

static void all_math(void)
{
	test_math(&checks, &failures);
}

static void all_meas(void)
{
	test_meas(&checks, &failures);
}

static void all_demod(void)
{
	test_demod(&checks, &failures);
}

static void all_pers(void)
{
	test_pers(&checks, &failures);
}

static void all_ddcci(void)
{
	test_ddcci(&checks, &failures);
}

static void (*const tests[])(void) = {
	test_bus_basics, test_block_and_trace, test_serial, test_identify, test_identify_lc584,
	test_clkgen, test_ds3231, test_lc584_bustest, test_lc584_buffer, test_lc584_init, test_lc584_calbnc, test_lc584_cal, test_lc584_acq, test_lc584_trig, test_lc584_ext,
	test_lc584_coupling, test_probus, test_lc584_zero, test_lc584_zero_plan, test_lc584_var, test_lc584_rate, test_lc584_use, test_lc584_cross, test_lc584_seq, test_ui_seq, test_ui_peak, test_ui_burst, test_ui_hist, test_ui_cross, test_lc584_ris, test_ui_ris, test_lc584_smart, test_ui_smart, test_lc584_rec_read, test_lc584_edge, test_lc584_vert, test_init,
	test_mtb_read, test_overload, test_fe, test_acq, test_acq_read, test_trig, test_tcal, test_vcal,
	test_cal937, test_panel, test_panel_ready, test_panel_init_after_reset, test_panel_map, test_ui,
	test_ui_var, test_ui_trig_cpl, test_ui_window, test_ui_sources, test_ui_hold, test_ui_auto, test_ui_auto_rest, test_ui_coupling, test_ui_record, test_ui_roll,
	all_math, all_meas, all_demod, all_pers, all_ddcci,
};

/* tests [-v] [part parts]: all tests, or every parts-th one from `part` on, so that parts can run side by side */
int main(int argc, char **argv)
{
	unsigned i, part = 0, parts = 1;

	if (argc > 1 && strcmp(argv[1], "-v") == 0) {
		verbose = true;
		argc--;
		argv++;
	}
	if (argc == 3) {
		part = (unsigned)atoi(argv[1]);
		parts = (unsigned)atoi(argv[2]);
	}
	if ((argc != 1 && argc != 3) || part >= parts) {
		fprintf(stderr, "tests [-v] [part parts]\n");
		return 2;
	}
	for (i = part; i < sizeof(tests) / sizeof(tests[0]); i += parts)
		tests[i]();
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
