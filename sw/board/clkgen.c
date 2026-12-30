/*
 * Si5351A clock generator for BCK and HBCKC: see clkgen.h.
 */
#include <errno.h>
#include <string.h>

#include "clkgen.h"

#define R_STATUS	0
#define   ST_SYS_INIT	0x80
#define   ST_LOL_A	0x20
#define   ST_LOS_XTAL	0x08
#define R_INT_MASK	2
#define R_OE		3		/* a 1 turns an output off */
#define   OE_ON		(0xffu & ~(3u << CLKGEN_BCK_OUT))
#define R_OEB_MASK	9
#define R_PLL_SRC	15
#define R_CLK0		16
#define   CLK_PDN	0x80
#define   CLK_INT	0x40		/* on CLK6: PLL A's feedback divider is an even integer */
#define   CLK_INV	0x10
#define   CLK_MS	0x0c		/* the output's own divider */
#define   CLK_8MA	0x03
#define R_DIS_STATE	24
#define R_MSNA		26
#define R_MS0		42		/* the outputs' own dividers, 8 registers each */
#define R_SSC		149
#define R_PHOFF		165
#define   PHOFF_MAX	127u
#define R_PLL_RST	177
#define   PLL_RST	0xac		/* both, as the data sheet has it */
#define R_XTAL_CL	183
#define   XTAL_10PF	0xd2

#define XTAL_MHZ	25u
#define GATE_STEPS	16u		/* a 74AHCT04 gate, 5 ns */
#define LOCK_POLLS	50		/* of a millisecond; the data sheet has 10 ms at most */

/*
 * BCK 16 MHz with HBCKC 16 (as X1 gives them) or 32 (as the original), and both faster together: BCK up to 20 MHz, where
 * the PCD8584 gets 10 MHz of the 12 it can take. Never slower: 64 BCK have to end a silent access before the GPMC's own
 * time-out of 5.11 us does.
 *
 * The delays are from `clock scan` on the LC584 (docs/12 §11.38): 16, 32 and 40 MHz measured; the others have those of
 * their neighbours in ns, 20 MHz 11 ns before BCK as 16. Not 0 at 16 MHz: that is a single good place between bad ones.
 */
static const struct clkgen_rate rates[] = {
	{ 16, 50, 50, 164 }, { 20, 40, 40, 124 },
	{ 32, 25, 50, 10 }, { 33, 24, 48, 10 }, { 36, 22, 44, 10 }, { 38, 21, 42, 10 }, { 40, 20, 40, 12 },
};

#define NRATES	(sizeof(rates) / sizeof(rates[0]))

const struct clkgen_rate *clkgen_rate(unsigned i)
{
	return i < NRATES ? &rates[i] : NULL;
}

const struct clkgen_rate *clkgen_rate_find(unsigned mhz)
{
	unsigned i;

	for (i = 0; i < NRATES; i++)
		if (rates[i].mhz == mhz)
			return &rates[i];
	return NULL;
}

unsigned clkgen_steps(const struct clkgen_rate *r)
{
	return 4u * r->hbckc_div;
}

/* what a setting needs in the registers from `reg` on; what the chip is written and compared with */
struct part {
	uint8_t reg, len;
	uint8_t val[16];
};

#define NPARTS	4

/* a divider of a, a whole number: P1 = 128 a - 512, P2 = 0, P3 = 1 */
static void divider(uint8_t *p, unsigned a)
{
	const uint32_t p1 = 128u * a - 512u;

	memset(p, 0, 8);
	p[1] = 1;
	p[2] = (uint8_t)(p1 >> 16);
	p[3] = (uint8_t)(p1 >> 8);
	p[4] = (uint8_t)p1;
}

static void parts(struct part *q, const struct clkgen_rate *r, unsigned delay)
{
	const unsigned period = clkgen_steps(r);
	/* HBCKC has one gate less than BCK, and is upside down: its rising edge is the falling one of its output */
	unsigned x = (delay + GATE_STEPS) % period;
	const bool inv = x <= PHOFF_MAX;

	/* so that is inverted in the chip as well, or half a period away where the offset does not reach */
	if (!inv)
		x -= period / 2;
	q[0] = (struct part){ R_MSNA, 8, { 0 } };
	divider(q[0].val, CLKGEN_VCO_MHZ / XTAL_MHZ);
	q[1] = (struct part){ R_MS0 + 8 * CLKGEN_BCK_OUT, 16, { 0 } };
	divider(q[1].val, r->bck_div);
	divider(q[1].val + 8, r->hbckc_div);
	q[2] = (struct part){ R_PHOFF + CLKGEN_BCK_OUT, 2, { 0, (uint8_t)x } };
	/* the offsets work with the dividers in fractional mode only: no CLK_INT for these two */
	q[3] = (struct part){ R_CLK0, 8, { CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN | CLK_INT, CLK_PDN } };
	q[3].val[CLKGEN_BCK_OUT] = CLK_MS | CLK_8MA;
	q[3].val[CLKGEN_BCK_OUT + 1] = (uint8_t)(CLK_MS | CLK_8MA | (inv ? CLK_INV : 0));
}

static int put(const struct clkgen_io *io, uint8_t reg, const uint8_t *val, size_t n)
{
	uint8_t w[1 + 16];

	w[0] = reg;
	memcpy(w + 1, val, n);
	return io->xfer(io->ctx, w, n + 1, NULL, 0);
}

static int put1(const struct clkgen_io *io, uint8_t reg, uint8_t val)
{
	return put(io, reg, &val, 1);
}

static int get(const struct clkgen_io *io, uint8_t reg, uint8_t *val, size_t n)
{
	return io->xfer(io->ctx, &reg, 1, val, n);
}

int clkgen_probe(const struct clkgen_io *io)
{
	uint8_t st;
	int i;

	for (i = 0; i < LOCK_POLLS; i++) {
		if (get(io, R_STATUS, &st, 1) != 0)
			return -ENODEV;
		if (!(st & ST_SYS_INIT))
			return 0;
		io->delay_us(io->ctx, 1000);
	}
	return -ETIMEDOUT;
}

/* 0 if the registers hold the setting, 1 if not, or -EIO */
static int compare(const struct clkgen_io *io, const struct part *q)
{
	uint8_t got[16];
	unsigned i;

	for (i = 0; i < NPARTS; i++) {
		if (get(io, q[i].reg, got, q[i].len) != 0)
			return -EIO;
		if (memcmp(got, q[i].val, q[i].len) != 0)
			return 1;
	}
	return 0;
}

static int wait_lock(const struct clkgen_io *io)
{
	uint8_t st;
	int i, good = 0;

	for (i = 0; i < LOCK_POLLS; i++) {
		io->delay_us(io->ctx, 1000);
		if (get(io, R_STATUS, &st, 1) != 0)
			return -EIO;
		/* the status can lag behind the reset: three in a row */
		good = st & (ST_SYS_INIT | ST_LOL_A | ST_LOS_XTAL) ? 0 : good + 1;
		if (good == 3)
			return 0;
	}
	return -ETIMEDOUT;
}

int clkgen_set(const struct clkgen_io *io, const struct clkgen_rate *r, unsigned delay)
{
	static const uint8_t off[8] = { CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN, CLK_PDN };
	static const uint8_t low[2] = { 0, 0 };
	struct part q[NPARTS];
	unsigned i;
	int rv;

	if (r == NULL || delay >= clkgen_steps(r))
		return -EINVAL;
	parts(q, r, delay);
	if (put1(io, R_OE, 0xff) != 0)
		return -EIO;
	io->delay_us(io->ctx, 10);		/* the cycles under way end */
	if (put(io, R_CLK0, off, sizeof(off)) != 0 || put1(io, R_INT_MASK, 0xf8) != 0 || put1(io, R_OEB_MASK, 0xff) != 0 ||
	    put1(io, R_PLL_SRC, 0) != 0 || put(io, R_DIS_STATE, low, sizeof(low)) != 0 || put1(io, R_SSC, 0) != 0 ||
	    put1(io, R_XTAL_CL, XTAL_10PF) != 0)
		return -EIO;
	for (i = 0; i < NPARTS; i++)
		if (put(io, q[i].reg, q[i].val, q[i].len) != 0)
			return -EIO;
	/* the reset starts the dividers together, each at its offset */
	if (put1(io, R_PLL_RST, PLL_RST) != 0)
		return -EIO;
	if ((rv = wait_lock(io)) != 0)
		return rv;
	if ((rv = compare(io, q)) != 0)
		return rv < 0 ? rv : -EILSEQ;
	return put1(io, R_OE, OE_ON) != 0 ? -EIO : 0;
}

bool clkgen_is(const struct clkgen_io *io, const struct clkgen_rate *r, unsigned delay)
{
	struct part q[NPARTS];
	uint8_t st, oe;

	if (r == NULL || delay >= clkgen_steps(r) || get(io, R_STATUS, &st, 1) != 0 || get(io, R_OE, &oe, 1) != 0)
		return false;
	parts(q, r, delay);
	return !(st & (ST_SYS_INIT | ST_LOL_A | ST_LOS_XTAL)) && oe == OE_ON && compare(io, q) == 0;
}

unsigned clkgen_window(const bool *good, unsigned n, unsigned *mid)
{
	unsigned i, len = 0, best = 0;

	*mid = 0;
	/* twice round, for the run over the end */
	for (i = 0; i < 2 * n; i++) {
		len = good[i % n] ? len + 1 : 0;
		if (len > best) {
			best = len;
			*mid = (i - (len - 1) / 2) % n;
		}
	}
	if (best >= n) {
		*mid = 0;
		return n;
	}
	return best;
}
