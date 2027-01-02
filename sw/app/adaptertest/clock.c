/* the clock command, and the clocks at ad init */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <rtems.h>
#include <rtems/counter.h>

#include "adapter.h"
#include "app.h"
#include "clkgen.h"
#include "i2c.h"
#include "net.h"
#include "update.h"

/*
 * BCK and HBCKC from an I2C clock generator in place of X1 (board/clkgen.h, docs/12 §11.38). `ad init` starts it when it
 * answers: without BCK no bus cycle would end, not even a silent one. The settings are in RAM until `clock save` writes them to
 * the card, where the next boot finds them; without a file it is 16 MHz with both edges together, as X1 gives them.
 */
#define CLOCK_FILE	SD_MOUNT "/clock.cfg"
#define CLOCK_BCK_N	64u		/* BCK periods of a silent read (rev D: U12's Q6) */
#define CLOCK_OVER_NS	280u		/* and what comes with them: by hw/lc584gpmc_revD/sim.py, not measured yet */
#define CLOCK_REC	4096u		/* samples of the record that is transferred again and again */
#define CLOCK_REINITS	10u		/* a scan gives up after so many */

struct app_clock clk;
static struct lc584_acq_info clk_ai;		/* the test's record: what the MAMs hold, */
static uint32_t clk_sum[4], clk_regs;		/* its sums, and the registers a good pass compares */

static int clk_xfer(void *ctx, const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen)
{
	(void)ctx;
	return i2c_xfer(I2C_ADAPTER, CLKGEN_ADDR, w, wlen, r, rlen);
}

static void clk_delay(void *ctx, unsigned us)
{
	(void)ctx;
	rtems_counter_delay_nanoseconds(us * 1000u);
}

static const struct clkgen_io clk_io = { clk_xfer, clk_delay, NULL };

/*
 * BCK in MHz by the time a silent read takes, about; 0: it does not run, or something answers there. *cycle: what
 * adapter_silent_cycle() said about it first.
 */
static double clock_bck(int *cycle)
{
	const struct bus_port *p = adapter_bus_port();
	uint64_t t;
	uint16_t w;
	unsigned i;

	p->page_write(p->ctx, 0);			/* the CPU card's own memory: nothing there */
	bus.page = 0;
	*cycle = adapter_silent_cycle();
	if (*cycle < 0 || bus_read16(&bus, 0, &w) == 0)	/* a read without BCK would never end */
		return 0;
	t = rtems_clock_get_uptime_nanoseconds();
	for (i = 0; i < 64; i++)
		p->rd16(p->ctx, 0);
	t = (rtems_clock_get_uptime_nanoseconds() - t) / 64;
	bus_read16(&bus, 0, &w);			/* clears the BERR latch */
	return t > CLOCK_OVER_NS ? CLOCK_BCK_N * 1000.0 / (double)(t - CLOCK_OVER_NS) : 0;
}

/* 0 if BCK runs; the bus is not used any more if not. With X1 it may also be a BBB without its adapter, as ever. */
int clock_check(void)
{
	int cycle;

	if (clock_bck(&cycle) > 0 || (clk.rate == NULL && cycle != -ETIMEDOUT))
		return 0;
	bus_ready = lc584_ready = false;
	bus.port->busen(bus.port->ctx, false);
	if (cycle == -ENODEV)
		printf("clock: the adapter does not start a bus cycle (BUSY stays low): the bus stays off\n");
	else if (cycle != -ETIMEDOUT)
		printf("clock: a silent cycle took %d ns by hand, and a read is not silent: the bus stays off\n", cycle);
	else
		printf("clock: no BCK at the adapter: %s? The bus stays off\n", clk.rate != NULL ?
		    "is the generator's CLK1 on U18 pin 1" : "X1, or a generator on U18 pin 1 that does not answer on I2C");
	return -1;
}

/* the lock is held and nothing runs on the bus */
static int clock_set(const struct clkgen_rate *r, unsigned delay)
{
	const int rv = clkgen_set(&clk_io, r, delay);

	if (rv == 0) {
		clk.rate = r;
		clk.delay = delay;
		return bus_ready ? clock_check() : 0;
	}
	/* its outputs are off now, or nobody knows */
	bus_ready = lc584_ready = false;
	printf("clock: %s: both clocks are off, and so is the bus\n", rv == -ETIMEDOUT ? "the PLL does not lock" :
	    rv == -EILSEQ ? "a register reads back wrong" : "the chip does not answer");
	return rv;
}

static void clock_print(void)
{
	printf("clock: HBCKC %.3f MHz, BCK %.3f MHz, HBCKC's edge %.2f ns after BCK's (0..%.2f)\n",
	    (double)CLKGEN_VCO_MHZ / clk.rate->hbckc_div, (double)CLKGEN_VCO_MHZ / clk.rate->bck_div, clk.delay * CLKGEN_STEP_NS,
	    (clkgen_steps(clk.rate) - 1) * CLKGEN_STEP_NS);
}

/* a line "MHz steps" on the card */
static int clock_load(const struct clkgen_rate **r, unsigned *delay)
{
	unsigned mhz = 0;
	FILE *f;
	int n;

	if (sd_mount() != 0 || (f = fopen(CLOCK_FILE, "r")) == NULL)
		return -1;
	n = fscanf(f, "%u %u", &mhz, delay);
	fclose(f);
	*r = clkgen_rate_find(mhz);
	if (n == 2 && *r != NULL && *delay < clkgen_steps(*r))
		return 0;
	printf("clock: %s is damaged\n", CLOCK_FILE);
	return -1;
}

static int clock_save(void)
{
	FILE *f;
	int rv;

	if (sd_mount() != 0)
		return -1;
	f = fopen(CLOCK_FILE, "w");
	rv = f != NULL && fprintf(f, "%u %u\n", clk.rate->mhz, clk.delay) > 0 ? 0 : -1;
	if (f != NULL && fclose(f) != 0)
		rv = -1;
	if (rv == 0 && sd_flush() != 0)
		rv = -1;
	printf("clock %s %s\n", rv == 0 ? "saved to" : "NOT saved to", CLOCK_FILE);
	return rv;
}

/*
 * For ad init, before the first bus cycle: 0 if there is a clock, from the generator or, without one, from X1. A setting
 * on the card says that U18 is wired to a generator: then there is no clock without it.
 */
int clock_start(void)
{
	const struct clkgen_rate *r = clk.rate;
	unsigned delay = clk.delay;
	int rv;

	rv = need_i2c(I2C_ADAPTER) != 0 ? -ENODEV : clkgen_probe(&clk_io);
	if (rv != 0) {
		if (rv == -ENODEV && r == NULL && clock_load(&r, &delay) != 0)
			return 0;
		bus_ready = lc584_ready = false;
		printf("clock: the generator %s, so there is no BCK: the bus stays off (X1 back in use: clock forget)\n",
		    rv == -ENODEV ? "does not answer" : "does not start");
		return -1;
	}
	if (r == NULL && clock_load(&r, &delay) != 0) {
		r = clkgen_rate_find(CLKGEN_DEF_MHZ);
		delay = r->delay;
	}
	if (clkgen_is(&clk_io, r, delay)) {
		clk.rate = r;
		clk.delay = delay;
	} else {
		bus_ready = false;		/* bus_init() comes next: no check yet */
		if (clock_set(r, delay) != 0)
			return -1;
	}
	clock_print();
	return 0;
}

/* the record in the MAMs once more through the MNX427s into the buffer memory, and its sums */
static int clock_rec(uint32_t sum[4])
{
	struct lc584_acq_info ai = clk_ai;
	int k;

	if (lc584_acq_transfer(&bus, &lregs, &ai) != 0)
		return -1;
	for (k = 0; k < 4; k++) {
		if (lc584_rec_read(&bus, k, 0, l584_src, lregs.n, 1, false) != 0)
			return -1;
		sum[k] = l584_sum(2166136261u, l584_src, lregs.n);
		sum[k] = l584_sum(l584_sum(sum[k], &ai.min[k], 1), &ai.max[k], 1);
	}
	return 0;
}

struct clock_run {
	struct lc584_bustest t;
	unsigned passes, recs_bad;
};

/* true if every pass was good: registers, buffer memory, and the record as it was */
static bool clock_run(struct clock_run *q, unsigned passes)
{
	static uint32_t seed;
	uint32_t sum[4];

	memset(q, 0, sizeof(*q));
	for (q->passes = 0; q->passes < passes; q->passes++) {
		lc584_bus_test(&bus, seed++, &q->t);
		if (clock_rec(sum) != 0 || memcmp(sum, clk_sum, sizeof(sum)) != 0)
			q->recs_bad++;
	}
	return q->t.berr == 0 && q->t.regs_bad == 0 && q->t.words_bad == 0 && q->recs_bad == 0 && q->t.regs == clk_regs * passes;
}

static void clock_run_print(const struct clock_run *q, bool ok)
{
	const struct lc584_bustest *t = &q->t;

	printf("%s, a read %.0f ns", ok ? "good" : "BAD", t->words != 0 ? (double)t->read_ns / t->words : 0);
	if (!ok) {
		printf("; wrong: %u of %u registers, %u of %u words, %u of %u records; %u bus errors", (unsigned)t->regs_bad,
		    (unsigned)t->regs, (unsigned)t->words_bad, (unsigned)t->words, q->recs_bad, q->passes, (unsigned)t->berr);
		if (t->bad_at != 0)
			printf("; first at %08x: %04x, not %04x", (unsigned)t->bad_at, t->bad_got, t->bad_want);
	}
	printf("\n");
}

/* a new record for the test, at the clock there is, and what a good pass looks like */
static bool clock_ref(struct clock_run *q)
{
	struct lc584_bustest t = { 0 };

	l584_bg_stop();
	memset(q, 0, sizeof(*q));
	if (lc584_acq(&bus, &lregs, CLOCK_REC, L584_WAIT_MS, l584_delay, NULL, &clk_ai) != 0 || clock_rec(clk_sum) != 0)
		return false;
	lc584_bus_test(&bus, 0, &t);
	clk_regs = t.regs;
	return clock_run(q, 2);
}

/*
 * After a bad clock: back to the good one. A state machine that has lost its way comes back with lc584 init, and if not, with
 * _RESET before it.
 */
static bool clock_recover(const struct clkgen_rate *r, unsigned delay, unsigned *reinits)
{
	struct clock_run q;
	unsigned i;

	if (clock_set(r, delay) != 0)
		return false;
	if (clock_run(&q, 1))
		return true;
	for (i = 0; i < 2 && ++*reinits <= CLOCK_REINITS; i++) {
		if (i == 1) {
			bus_acq_reset(&bus, true);
			delay_ms(NULL, 10);
			bus_acq_reset(&bus, false);
			delay_ms(NULL, 50);
		}
		if (l584_init(NULL) == 0 && clock_ref(&q))
			return true;
	}
	return false;
}

/* every step-th delay of a rate; then the one in the middle of the widest good run, and a longer test there */
static int clock_scan(const struct clkgen_rate *r, unsigned step)
{
	static bool good[4 * 50];
	const struct clkgen_rate *const r0 = clk.rate;
	const unsigned d0 = clk.delay, n = clkgen_steps(r) / step;
	unsigned i, mid, len, reinits = 0;
	struct clock_run q;
	bool ok;

	ok = clock_ref(&q);
	printf("as it is, HBCKC %u MHz, %.2f ns: ", r0->mhz, d0 * CLKGEN_STEP_NS);
	clock_run_print(&q, ok);
	if (!ok) {
		printf("clock scan: the bus has to be good to begin with\n");
		return 1;
	}
	for (i = 0; i < n; i++) {
		if (clock_set(r, i * step) != 0)
			return 1;
		good[i] = clock_run(&q, 2);
		printf("%2u MHz %6.2f ns: ", r->mhz, i * step * CLKGEN_STEP_NS);
		clock_run_print(&q, good[i]);
		if (!good[i] && !clock_recover(r0, d0, &reinits)) {
			printf("clock scan: the board does not come back; ad reset 1, ad reset 0, lc584 init\n");
			return 1;
		}
	}
	len = clkgen_window(good, n, &mid);
	printf("clock scan: %u of %u delays in a row are good", len, n);
	if (reinits != 0)
		printf(", %u times lc584 init", reinits);
	printf("\n");
	if (len >= 2) {
		if (clock_set(r, mid * step) != 0)
			return 1;
		ok = clock_run(&q, 20);
		printf("%2u MHz %6.2f ns, 20 passes: ", r->mhz, mid * step * CLKGEN_STEP_NS);
		clock_run_print(&q, ok);
		if (ok) {
			printf("set; clock save keeps it for the next start\n");
			return 0;
		}
	}
	ok = clock_recover(r0, d0, &reinits);
	printf("clock scan: back at %u MHz, %.2f ns%s\n", r0->mhz, d0 * CLKGEN_STEP_NS, ok ? "" : ", and the bus fails there now");
	return 1;
}

static void clock_bck_print(void)
{
	int cycle;
	const double mhz = clock_bck(&cycle);

	printf("BCK measured: %.2f MHz (a silent cycle by hand: %d ns)\n", mhz, cycle);
}

/*
 * clock			what is set, and BCK measured
 * clock <MHz> [<ns>]		HBCKC, and its edge after BCK's (the rate's own); also before ad init, to look at both with a probe
 * clock scan [<MHz> [<ns>]]	every so many ns of HBCKC's period tried (32 MHz, 1.25 ns); ends at the best one
 * clock test [<passes>]	registers, buffer memory and transfers at the clock there is, X1's too
 * clock save			for the next start
 * clock forget			the saved setting deleted: X1 is back in use, or the default (32 MHz) at the next start
 */
int cmd_clock(int argc, char **argv)
{
	const struct clkgen_rate *r;
	struct clock_run q;
	unsigned i, step, passes;
	bool ok;

	if (argc >= 2 && strcmp(argv[1], "test") == 0) {
		passes = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 20;
		if (!lc584_ready || passes == 0 || passes > 1000) {
			printf("clock test [<passes, 1..1000>], after lc584 init\n");
			return 1;
		}
		ok = clock_ref(&q) && clock_run(&q, passes);
		printf("clock test, %u passes: ", q.passes);
		clock_run_print(&q, ok);
		return !ok;
	}
	if (argc == 2 && strcmp(argv[1], "forget") == 0) {
		clk.rate = NULL;
		if (sd_mount() != 0 || (unlink(CLOCK_FILE) != 0 && errno != ENOENT) || sd_flush() != 0) {
			printf("clock forget: %s NOT deleted\n", CLOCK_FILE);
			return 1;
		}
		printf("clock forget: done\n");
		return 0;
	}
	if (need_i2c(I2C_ADAPTER) != 0)
		return 1;
	if (clkgen_probe(&clk_io) != 0) {
		printf("clock: no generator at 0x%02x on the adapter's I2C: BCK and HBCKC 16 MHz from X1\n", CLKGEN_ADDR);
		if (argc == 1 && bus_ready && clk.rate == NULL)
			clock_bck_print();
		return argc != 1;
	}
	if (argc == 1) {
		if (clk.rate == NULL) {
			printf("clock: a generator, not set yet: clock <MHz>, or ad init\n");
			return 0;
		}
		clock_print();
		ok = clkgen_is(&clk_io, clk.rate, clk.delay);
		printf("the chip: %s\n", ok ? "locked, set like that" : "NOT set like that, or not locked");
		if (bus_ready && ok)
			clock_bck_print();
		return !ok;
	}
	if (strcmp(argv[1], "save") == 0) {
		if (clk.rate == NULL) {
			printf("clock save: nothing is set\n");
			return 1;
		}
		return clock_save() != 0;
	}
	if (strcmp(argv[1], "scan") == 0) {
		r = clkgen_rate_find(argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 32);
		step = (unsigned)lround((argc > 3 ? strtod(argv[3], NULL) : 1.25) / CLKGEN_STEP_NS);
		if (lc584_ready && clk.rate != NULL && r != NULL && step >= 1 && step <= clkgen_steps(r) / 4)
			return clock_scan(r, step);
	} else if ((r = clkgen_rate_find((unsigned)strtoul(argv[1], NULL, 10))) != NULL) {
		const double ns = argc > 2 ? strtod(argv[2], NULL) : r->delay * CLKGEN_STEP_NS;

		if (ns >= 0 && ns < clkgen_steps(r) * CLKGEN_STEP_NS) {
			if (bus_ready && lc584_ready)
				l584_bg_stop();
			if (clock_set(r, (unsigned)lround(ns / CLKGEN_STEP_NS) % clkgen_steps(r)) != 0)
				return 1;
			clock_print();
			return 0;
		}
	}
	printf("usage: clock [<MHz> [<ns after BCK>] | scan [<MHz> [<step ns>]] | test [<passes>] | save | forget]\n"
	    "  scan: after ad init and lc584 init. MHz:");
	for (i = 0; (r = clkgen_rate(i)) != NULL; i++)
		printf(" %u", r->mhz);
	printf("\n");
	return 1;
}
