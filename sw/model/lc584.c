/*
 * LC584 9614-3 acquisition board (docs/04, docs/06 §3.1, docs/12 §11.2). Portable.
 *
 * The set-up and the acquisition follow 9.3.0 register write for register write, in its order (docs/04 §6).
 * They ran on the instrument on 2026-12-13, for records of 64 to 100,000 samples (docs/12 §11.3). What the
 * MAM424 command codes and the SR bits mean is not known, so the writes that look redundant are kept.
 *
 * The front ends, the trims and the calibration source use 9.3.0's frames and its relay sequence, with the codes
 * that put the internal square wave into all four records on the same day (docs/12 §11.4).
 */
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "model.h"

#define LOG(...)	do { if (log != NULL) log(arg, __VA_ARGS__); } while (0)

#define MTC_POLL_US	100000u		/* 16383 samples take about 3 ms */
/* MAM MD of a chip that hands over to the next one at its end */
#define MAM_MD_CHAIN	0x7fffu
/* 9.3.0's trigger time: the phase steps of LMTB_RT and MCG_RT, and what it takes off (its 0xa32c4) */
#define PHASE_PS	2000
#define RAMP_POLL_US	1000u
/* 9.3.0 waits 5 ms and 1 ms between the frames of a clamp change; a delay can end a tick early */
#define LFE_STEP_MS	2u
/* between the oscillator bit and the first DDS frame; a load 0.4 ms after the bit was taken on the instrument */
#define CALOSC_MS	10u
/* words per bus block read in lc584_rec_read() */
#define REC_CHUNK	512u

/*
 * MCG426 FD codes of its own dividers, longest period first (docs/chips/lc584/mcg426.md §3.4): 40 down to 2 ran on
 * the instrument with ENPP 0 (docs/12 §11.11); 160 and 80 are from 9.3.0's table
 */
static const struct {
	uint8_t n, code;
} rates[] = {		/* N = 1 only with the digitizers taking turns: rate_ok() */
	{ 160, 0xf6 }, { 80, 0x74 },
	{ 40, MCG_FD_40 }, { 20, MCG_FD_20 }, { 10, 0xef }, { 8, 0x6c }, { 5, 0x6d }, { 4, 0x6a }, { 2, 0x28 },
	{ 1, MCG_FD_1 },
};
/* longer periods: the MCG426 divides by MTB_N and the MTB411 by n / MTB_N (from 2 on) after it */
#define MTB_N		100u

void lc584_window(struct bus *bus, enum lc584_window w)
{
	static const uint16_t pp[] = {
		[LC584_WIN_NONE] = 0,
		[LC584_WIN_REGS] = CTRL_PP1,
		[LC584_WIN_BUF] = CTRL_PP1 | CTRL_PP2,
	};

	bus_ctrl(bus, CTRL_PP1 | CTRL_PP2, pp[w]);
}

int lc584_buf_read(struct bus *bus, int ch, uint32_t first, uint16_t *buf, size_t n)
{
	uint32_t a;
	uint16_t stale;
	int rv;

	if (ch < 0 || ch > 3 || n == 0 || first + n > LC584_BUF_WORDS)
		return -EINVAL;
	a = LC584_BUF(ch) + 2 * first;
	lc584_window(bus, LC584_WIN_BUF);
	/* the first read returns the latch of the previous access; each later one the word read before it */
	rv = bus_read16(bus, a, &stale);
	if (rv == 0)
		rv = bus_read16_burst(bus, a + 2, buf, n);
	lc584_window(bus, LC584_WIN_REGS);
	return rv;
}

/* byte writes in order; the number that failed */
struct wr {
	uint32_t addr;
	uint8_t len;		/* bytes, most significant first */
	uint32_t val;
};

static unsigned wr_seq(struct bus *bus, const struct wr *w, unsigned n)
{
	unsigned i, failed = 0;

	for (i = 0; i < n; i++)
		if (m93xx_write_be(bus, w[i].addr, w[i].val, w[i].len) != 0)
			failed++;
	return failed;
}

#define WR_SEQ(bus, w)	wr_seq(bus, w, sizeof(w) / sizeof((w)[0]))

static uint32_t be_of(const uint8_t *b, unsigned n)
{
	uint32_t v = 0;

	while (n-- != 0)
		v = v << 8 | *b++;
	return v;
}

static int read_be16(struct bus *bus, uint32_t addr, uint16_t *val)
{
	uint8_t hi, lo;

	if (bus_read8(bus, addr, &hi) != 0 || bus_read8(bus, addr + 1, &lo) != 0)
		return -EIO;
	*val = (uint16_t)(hi << 8 | lo);
	return 0;
}

/* 9.3.0's buffer test: four words at the start of each channel */
static bool buf_test(struct bus *bus, int ch)
{
	static const uint16_t pat[4] = { 0x0000, 0x5500, 0xaa00, 0xff00 };
	uint16_t got[4];
	unsigned i;
	bool ok;

	lc584_window(bus, LC584_WIN_BUF);
	ok = bus_write16_block(bus, LC584_BUF(ch), pat, 4) == 0;
	ok = lc584_buf_read(bus, ch, 0, got, 4) == 0 && ok;	/* back in the register window */
	for (i = 0; ok && i < 4; i++)
		ok = got[i] == pat[i];
	return ok;
}

/* one more compared */
static bool bt_same(struct lc584_bustest *t, uint32_t at, uint16_t want, uint16_t got)
{
	if (want == got)
		return true;
	if (t->bad_at == 0) {
		t->bad_at = at;
		t->bad_want = want;
		t->bad_got = got;
	}
	return false;
}

/* a register of one or two bytes, written and read back under the mask */
static void bt_reg(struct bus *bus, struct lc584_bustest *t, uint32_t at, unsigned len, uint16_t val, uint16_t mask)
{
	uint16_t v = 0;
	uint8_t b = 0;

	if (m93xx_write_be(bus, at, val, len) != 0 || (len == 1 ? bus_read8(bus, at, &b) : read_be16(bus, at, &v)) != 0) {
		t->berr++;
		return;
	}
	t->regs++;
	if (!bt_same(t, at, val & mask, (len == 1 ? b : v) & mask))
		t->regs_bad++;
}

/* the word of a block, by its address as well: one that goes to another place shows */
static uint16_t bt_word(uint32_t seed, unsigned ch, uint32_t at)
{
	uint32_t h = (seed ^ (ch << 28) ^ at) * 2654435761u;

	h ^= h >> 15;
	return (uint16_t)((h * 2246822519u) >> 16 & 0xff00);
}

void lc584_bus_test(struct bus *bus, uint32_t seed, struct lc584_bustest *t)
{
	static const uint8_t pat[4] = { 0xff, 0x55, 0xaa, 0x00 };
	static uint16_t buf[LC584_BT_WORDS];
	static int8_t smp[LC584_BT_WORDS];
	const uint32_t part = LC584_BUF_WORDS / LC584_BT_BLOCKS;
	uint32_t at;
	uint64_t t0;
	unsigned ch, path, chip, k, i;

	lc584_window(bus, LC584_WIN_REGS);
	for (ch = 0; ch < 4; ch++) {
		if (bus_write8(bus, LC584_MNX(ch) + MNX_MODE, 0x80) != 0)
			t->berr++;
		for (i = 0; i < 16; i++)
			bt_reg(bus, t, LC584_MNX(ch) + MNX_FORMAT, 1, pat[i % 4], 0xff);
		if (bus_write8(bus, LC584_MNX(ch) + MNX_MODE, 0x80) != 0 || bus_write8(bus, LC584_MNX(ch) + MNX_MODE, 0x00) != 0)
			t->berr++;
	}
	for (i = 0; i < 16; i++)		/* the values 9.3.0 writes there, the last one the one it leaves */
		bt_reg(bus, t, LC584_MTC428 + MTC428_DRAM_INC, 1, i & 1 ? 0x01 : 0x0a, 0xff);
	for (ch = 0; ch < 4; ch++)
		for (path = 0; path < 4; path++)
			for (chip = 0; chip < 2; chip++) {
				const uint32_t mam = LC584_MAM(ch, path, chip);

				if (!bus_probe(bus, mam, 1))	/* not fitted, or lc584_init() has told */
					continue;
				bt_reg(bus, t, mam + MAM_SA, 2, (uint16_t)(0x555u ^ seed), 0xfff);
				bt_reg(bus, t, mam + MAM_MD, 2, (uint16_t)(0xaaau ^ seed), 0xfff);
				bt_reg(bus, t, mam + MAM_SA, 2, 0, 0xfff);
				bt_reg(bus, t, mam + MAM_MD, 2, 0, 0xfff);
			}

	/* a place in each sixteenth of a channel, another one with each seed */
#define BT_AT(k)	((k) * part + ((seed * 7919u + (k) * 4099u) % (part / LC584_BT_WORDS - 1)) * LC584_BT_WORDS)
	lc584_window(bus, LC584_WIN_BUF);
	for (ch = 0; ch < 4; ch++)
		for (k = 0; k < LC584_BT_BLOCKS; k++) {
			for (at = BT_AT(k), i = 0; i < LC584_BT_WORDS; i++)
				buf[i] = bt_word(seed, ch, at + i);
			if (bus_write16_block(bus, LC584_BUF(ch) + 2 * at, buf, LC584_BT_WORDS) != 0)
				t->berr++;
		}
	for (ch = 0; ch < 4; ch++)
		for (k = 0; k < LC584_BT_BLOCKS; k++) {
			at = BT_AT(k);
			t0 = bus->port->now_ns(bus->port->ctx);
			/* the two ways of reading in turn: words, and samples as for a trace */
			if ((k & 1 ? lc584_rec_read(bus, (int)ch, at, smp, LC584_BT_WORDS, 1, false) :
			    lc584_buf_read(bus, (int)ch, at, buf, LC584_BT_WORDS)) != 0) {
				t->berr++;
				continue;
			}
			t->read_ns += bus->port->now_ns(bus->port->ctx) - t0;
			t->words += LC584_BT_WORDS;
			for (i = 0; (k & 1) && i < LC584_BT_WORDS; i++)
				buf[i] = (uint16_t)((uint8_t)smp[i] << 8);
			for (i = 0; i < LC584_BT_WORDS; i++)
				if (!bt_same(t, LC584_BUF(ch) + 2 * (at + i), bt_word(seed, ch, at + i), buf[i]))
					t->words_bad++;
		}
#undef BT_AT
	lc584_window(bus, LC584_WIN_REGS);
}

/* MNX427 reset and 9.3.0's Format register test */
static bool mnx_reset(struct bus *bus, uint32_t mnx, bool test, m93xx_delay_fn delay, void *darg)
{
	static const uint8_t pat[4] = { 0xff, 0x55, 0xaa, 0x00 };
	unsigned i;
	uint8_t v;
	bool ok;

	ok = bus_write8(bus, mnx + MNX_MODE, 0x03) == 0;
	delay(darg, 2);			/* 9.3.0 waits 8 us; a delay of one tick can end at once */
	ok = bus_write8(bus, mnx + MNX_MODE, 0x80) == 0 && ok;
	if (!test)
		return ok;
	for (i = 0; i < 4; i++)
		ok = bus_write8(bus, mnx + MNX_FORMAT, pat[i]) == 0 && bus_read8(bus, mnx + MNX_FORMAT, &v) == 0 &&
		    v == pat[i] && ok;
	ok = bus_write8(bus, mnx + MNX_MODE, 0x80) == 0 && ok;
	return bus_write8(bus, mnx + MNX_MODE, 0x00) == 0 && ok;
}

/* 9.3.0's presence test: SA and MD keep the low 12 bits of 0xBEEF and 0xDEAD */
static bool mam_present(struct bus *bus, uint32_t mam)
{
	uint16_t sa, md;

	if (!bus_probe(bus, mam, 1))
		return false;
	if (m93xx_write_be(bus, mam + MAM_SA, 0xbeef, 2) != 0 || m93xx_write_be(bus, mam + MAM_MD, 0xdead, 2) != 0 ||
	    read_be16(bus, mam + MAM_SA, &sa) != 0 || read_be16(bus, mam + MAM_MD, &md) != 0)
		return false;
	return (sa & 0xfff) == 0xeef && (md & 0xfff) == 0xead;
}

/* SA and MD of every MAM, to see that the write-all address reached it */
static unsigned mam_differ(struct bus *bus, uint16_t want)
{
	unsigned ch, path, chip, n = 0;
	uint16_t sa, md;
	uint32_t mam;

	for (ch = 0; ch < 4; ch++)
		for (path = 0; path < 4; path++)
			for (chip = 0; chip < 2; chip++) {
				mam = LC584_MAM(ch, path, chip);
				if (read_be16(bus, mam + MAM_SA, &sa) != 0 || read_be16(bus, mam + MAM_MD, &md) != 0 ||
				    sa != want || md != want)
					n++;
			}
	return n;
}

/* a write frame: the first bit on the wire is the top bit of tx[0], and the strobe after the last one latches it */
static void ser_frame(struct bus *bus, uint32_t dev, const uint8_t *tx, unsigned nbits)
{
	bus_serial(bus, dev, tx, NULL, nbits, SER_STROBE_AFTER | SER_END);
}

static void ser_frame24(struct bus *bus, uint32_t dev, uint32_t word)
{
	const uint8_t tx[3] = { (uint8_t)(word >> 16), (uint8_t)(word >> 8), (uint8_t)word };

	ser_frame(bus, dev, tx, 24);
}

/* the outputs of front end k: its own one of four, out0 and out2 for the two inputs of a pair, both for one alone */
static uint32_t fe_outs(const struct lc584_regs *r, int k)
{
	if (r->comb < 2)
		return LFE_OUT(k);
	if (!(r->inputs & (1u << k)))
		return 0;
	return r->comb == 4 ? LFE_OUTS : r->inputs & ((1u << k) - 1) ? 0x400000u : 0x100000u;
}

int lc584_fe_set(struct bus *bus, struct lc584_regs *r, int k, uint32_t word, m93xx_delay_fn delay, void *darg)
{
	const uint32_t dev = LC584_SER_TRFE(k);
	uint32_t old;

	/* the termination only with the 1 Mohm amplifier off the path and clamped, as 9.3.0 has it */
	if (k < 0 || k > 3 || (word & ~0xffffffu) != 0 || ((word & LFE_LZ) != 0 && (word & (LFE_HZ | LFE_CLAMP)) != LFE_CLAMP))
		return -EINVAL;
	if ((word & LFE_LZ) != 0 && !r->allow_50ohm)
		return -EPERM;
	word = (word & ~LFE_TRIG) | (r->trig.on && r->trig.src == k ? LFE_TRIG : 0);
	if (r->comb > 1)
		word = (word & ~LFE_OUTS) | fe_outs(r, k);
	r->gen++;
	old = r->fe[k];
	if ((word & LFE_CLAMP) != 0 && (old & LFE_CLAMP) == 0) {
		/* the relays of the new position first, then the clamp */
		ser_frame24(bus, dev, word & ~(LFE_CLAMP | LFE_TRANSIENT));
		delay(darg, LFE_RELAY_MS);
		ser_frame24(bus, dev, (word & ~LFE_CLAMP) | LFE_TRANSIENT);
		delay(darg, LFE_STEP_MS);
	} else if ((word & LFE_CLAMP) == 0 && (old & LFE_CLAMP) != 0) {
		/* the clamp opens in the old position, with the 1 Mohm attenuator at /100 */
		old = (old & ~(LFE_CLAMP | LFE_TRANSIENT | LFE_ATT1M)) | LFE_ATT1M_100;
		ser_frame24(bus, dev, old | LFE_TRANSIENT);
		delay(darg, LFE_STEP_MS);
		ser_frame24(bus, dev, old);
		delay(darg, LFE_STEP_MS);
	}
	ser_frame24(bus, dev, word);
	r->fe[k] = word;
	return 0;
}

int lc584_dac(struct bus *bus, uint32_t dev, unsigned addr, uint16_t code)
{
	if ((dev != LC584_SER_DAC(0) && dev != LC584_SER_DAC(2) && dev != LC584_SER_DAC_E) || addr < 1 || addr > 8 ||
	    code > LDAC_CODE_MAX)
		return -EINVAL;
	ser_frame24(bus, dev, (uint32_t)addr << 14 | code);
	return 0;
}

int lc584_di_trim(struct bus *bus, int ch, const uint16_t gain[4], const uint16_t offset[4])
{
	static const uint8_t order[4] = { 0, 3, 1, 2 };		/* ADC a, d, b, c */
	uint8_t tx[DI_TRIM_BITS / 8] = { 0 };
	unsigned i, bit;
	uint16_t v;

	if (ch < 0 || ch > 3)
		return -EINVAL;
	for (i = 0; i < 8; i++) {
		v = (i & 1 ? offset : gain)[order[i / 2]];
		if (v > 0x3ff)
			return -EINVAL;
		for (bit = 10 * i; v != 0; bit++, v = (v << 1) & 0x3ff)
			if (v & 0x200)
				tx[bit / 8] |= 0x80u >> (bit % 8);
	}
	ser_frame(bus, LC584_SER_TRAD(ch), tx, DI_TRIM_BITS);
	return 0;
}

int lc584_di_delay(struct bus *bus, int ch, int adc, uint8_t val)
{
	const uint8_t tx[2] = { (uint8_t)((ch & 1) * 4 + adc), val };

	if (ch < 0 || ch > 3 || adc < 0 || adc > 3)
		return -EINVAL;
	ser_frame(bus, LC584_SER_DELAY(ch), tx, 16);
	return 0;
}

int lc584_calosc(struct bus *bus, struct lc584_regs *r, uint8_t val)
{
	if (val & CALOSC_POWERSD)
		return -EINVAL;
	if (bus_write8(bus, LC584_CALOSC, val) != 0)
		return -EIO;
	r->calosc = val;
	return 0;
}

/* r keeps its value: if the supply stays on after all, the latch's other users go on without the bit */
int lc584_power_off(struct bus *bus, const struct lc584_regs *r)
{
	return bus_write8(bus, LC584_CALOSC, (uint8_t)((r->calosc & ~CALOSC_BUZZER) | CALOSC_POWERSD)) != 0 ? -EIO : 0;
}

const uint32_t lc584_calbnc_hz[LCB_FREQS] = {
	500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000, 1000000, 2000000,
};
/* MTB411 DV for each, measured on the CAL BNC (docs/19 §2.20); DV 0 is 8 MHz */
static const uint8_t calbnc_dv[LCB_FREQS] = {
	0x3e, 0x3a, 0x38, 0x2e, 0x2a, 0x28, 0x1e, 0x1a, 0x18, 0x0e, 0x0a, 0x08,
};
const char *const lc584_calbnc_names[LCB_MODES] = { "cal", "off", "passfail", "trigout", "trigrdy", "dc" };

int lc584_calbnc(struct bus *bus, struct lc584_regs *r, int mode, bool pulse, uint32_t hz, unsigned mv)
{
	static const uint8_t sel[LCB_MODES] = {
		CALOSC_BNC(0), CALOSC_BNC(3), CALOSC_BNC(3), CALOSC_BNC(2), CALOSC_BNC(6), CALOSC_BNC(4),
	};
	unsigned f;
	uint8_t latch;

	for (f = 0; f < LCB_FREQS && lc584_calbnc_hz[f] != hz; f++)
		;
	if (mode < 0 || mode >= LCB_MODES || f == LCB_FREQS || mv < LCB_MV_MIN || mv > LCB_MV_MAX)
		return -EINVAL;
	latch = sel[mode];
	if (mode == LCB_CAL && pulse)
		latch = CALOSC_BNC(1);
	/* the level and the rate first, so that a new signal starts with them */
	lc584_dac(bus, LC584_SER_DAC_E, LDAC_E_CALBNC,
	    (uint16_t)(LCB_CODE_ZERO + mv * (LDAC_CODE_MAX - LCB_CODE_ZERO) / 1000.0 + 0.5));
	if (bus_write8(bus, LC584_MTB + LMTB_DV, calbnc_dv[f]) != 0 ||
	    lc584_calosc(bus, r, (uint8_t)((r->calosc & ~CALOSC_BNC_MASK) | latch)) != 0)
		return -EIO;
	r->calbnc.mode = (uint8_t)mode;
	r->calbnc.pulse = pulse;
	r->calbnc.hz = hz;
	r->calbnc.mv = (uint16_t)mv;
	return 0;
}

uint32_t lc584_nco_word(uint32_t hz)
{
	return (uint32_t)((uint64_t)0xffffffffu * hz / NCO_CLK_HZ);
}

void lc584_nco_load(struct bus *bus, uint32_t word)
{
	/* sent from the end: tuning word bit 0 first, the control byte (0) last */
	const uint8_t tx[5] = { 0, (uint8_t)(word >> 24), (uint8_t)(word >> 16), (uint8_t)(word >> 8), (uint8_t)word };
	const uint8_t zero = 0;

	/*
	 * 9.3.0's two frames in front, every time: one clock between two strobes, then a zero byte with a strobe.
	 * They look like the AD9850's change to serial mode and a clear control byte (not powered down).
	 */
	bus_serial(bus, LC584_SER_NCO, &zero, NULL, 1, SER_STROBE_BEFORE | SER_STROBE_AFTER);
	bus_serial(bus, LC584_SER_NCO, &zero, NULL, 8, SER_STROBE_AFTER);
	bus_serial(bus, LC584_SER_NCO, tx, NULL, 40, SER_LSB_FIRST | SER_STROBE_AFTER | SER_END);
}

int lc584_cal(struct bus *bus, struct lc584_regs *r, uint32_t hz, m93xx_delay_fn delay, void *darg)
{
	if (hz > NCO_HZ_MAX)
		return -EINVAL;
	if (hz == 0)
		return lc584_calosc(bus, r, r->calosc & (uint8_t)~CALOSC_OSC);
	/*
	 * The oscillator bit first. With the bit clear for 0.3 s or longer the DDS has lost its word, and a word
	 * loaded then is lost as well: the signal is only its DC level when the bit is set afterwards.
	 */
	if (!(r->calosc & CALOSC_OSC)) {
		if (lc584_calosc(bus, r, r->calosc | CALOSC_OSC) != 0)
			return -EIO;
		delay(darg, CALOSC_MS);
	}
	lc584_nco_load(bus, lc584_nco_word(hz));
	return 0;
}

static int mtc_drain(struct bus *bus);

int lc584_init(struct bus *bus, struct model_info *mi, struct lc584_regs *r, m93xx_delay_fn delay, void *darg,
    model_log_fn log, void *arg)
{
	const struct wr mtc[] = {
		{ LC584_MTC428 + MTC428_RST, 1, 0x0f },
		{ LC584_MTC428 + MTC428_RST, 1, 0x00 },
		{ LC584_MTC428 + MTC428_DRAM_INC, 1, 0x01 },
	};
	const struct wr mam_zero[] = {
		{ LC584_MAM_ALL(0) + MAM_SA, 2, 0 }, { LC584_MAM_ALL(0) + MAM_MD, 2, 0 },
		{ LC584_MAM_ALL(1) + MAM_SA, 2, 0 }, { LC584_MAM_ALL(1) + MAM_MD, 2, 0 },
	};
	const struct wr mam_idle[] = {
		{ LC584_MAM_ALL(0) + MAM_SR, 1, 0x04 }, { LC584_MAM_ALL(0) + MAM_SR, 1, 0x04 },
		{ LC584_MAM_ALL(0) + MAM_TC, 1, 0x08 },
		{ LC584_MAM_ALL(1) + MAM_SR, 1, 0x04 }, { LC584_MAM_ALL(1) + MAM_SR, 1, 0x04 },
		{ LC584_MAM_ALL(1) + MAM_TC, 1, 0x08 },
	};
	const struct wr mtb_idle[] = {
		{ LC584_MTB + LMTB_SS, 1, 0 },
		{ LC584_MTB + LMTB_PE, 2, 0 }, { LC584_MTB + LMTB_MD, 2, 0 }, { LC584_MTB + LMTB_MA, 2, 0 },
		{ LC584_MTB + LMTB_PO, 4, 0 }, { LC584_MTB + LMTB_T1, 4, 0 }, { LC584_MTB + LMTB_T2, 4, 0 },
	};
	const struct wr mtb_a[] = {
		{ LC584_MTB + LMTB_T3, 4, 0 }, { LC584_MTB + LMTB_T4, 4, 0 },
	};
	const struct wr mtb_clear[] = {
		{ LC584_MTB + LMTB_FD, 4, 0 }, { LC584_MTB + LMTB_DV, 1, 0 },
		{ LC584_MTB + LMTB_CLR, 1, 0 }, { LC584_MCG + MCG_MC, 1, 0 },
	};
	const uint8_t hsy[4] = { HSY_4CH >> 24, (HSY_4CH >> 16) & 0xff, (HSY_4CH >> 8) & 0xff, HSY_4CH & 0xff };
	const uint8_t insel = INSEL_4CH;
	const uint16_t mid[4] = { DI_TRIM_MID, DI_TRIM_MID, DI_TRIM_MID, DI_TRIM_MID };
	unsigned ch, path, chip, n, failed = 0;
	uint8_t v, rx[2];
	int rv;

	LOG("1. identification\n");
	rv = model_detect(bus, mi, log, arg);
	if (rv != 0 || mi->family != FAMILY_LC584) {
		LOG("   no LC584 acquisition board (%d)\n", rv);
		return rv != 0 ? rv : -ENODEV;
	}

	LOG("2. MTC428 reset\n");
	failed += WR_SEQ(bus, mtc) != 0;
	if ((rv = mtc_drain(bus)) != 0) {
		LOG("   a scan count does not end (%d)\n", rv);
		failed++;
	}

	LOG("3. buffer memory\n");
	for (ch = 0; ch < 4; ch++) {
		mi->mem_points[ch] = buf_test(bus, (int)ch) ? LC584_BUF_WORDS : 0;
		if (mi->mem_points[ch] == 0) {
			LOG("   ch%u: pattern test failed\n", ch + 1);
			failed++;
		}
	}

	LOG("4. MNX427 reset and register test\n");
	for (ch = 0; ch < 4; ch++)
		if (!mnx_reset(bus, LC584_MNX(ch), true, delay, darg)) {
			LOG("   ch%u: failed\n", ch + 1);
			failed++;
		}
	failed += !mnx_reset(bus, LC584_MNX_ALL, false, delay, darg);

	LOG("5. MAM424\n");
	if (bus_read8(bus, LC584_MAM(3, 3, 0) + MAM_SR, &r->mam_st) != 0)
		r->mam_st = 0;
	for (n = 0, ch = 0; ch < 4; ch++)
		for (path = 0; path < 4; path++)
			for (chip = 0; chip < 2; chip++) {
				if (mam_present(bus, LC584_MAM(ch, path, chip)))
					continue;
				LOG("   ch%u path %c chip %c: no answer\n", ch + 1, 'a' + path, 'a' + chip);
				n++;
			}
	failed += n != 0;
	/* every MAM holds the test words now: clearing them through the write-all address shows that it works */
	failed += WR_SEQ(bus, mam_zero) != 0;
	n = mam_differ(bus, 0);
	if (n != 0) {
		LOG("   %u MAMs did not follow the write-all address\n", n);
		failed++;
	}
	failed += WR_SEQ(bus, mam_idle) != 0;
	LOG("   status %02x as found\n", r->mam_st);

	LOG("6. MCG426 and MTB411 idle\n");
	/* a slow divider before the interleave goes off: it can have been N = 1 */
	failed += bus_write8(bus, LC584_MCG + MCG_FD, MCG_FD_FIRST) != 0;
	failed += bus_write8(bus, LC584_MCG + MCG_FD, MCG_FD_40) != 0;
	failed += bus_write8(bus, LC584_MCG + MCG_CS, MCG_CS_ENPHDET) != 0;
	v = 0;
	if (bus_write8(bus, LC584_MTB + LMTB_CD, 0x80) != 0 || bus_read8(bus, LC584_MTB + LMTB_CD, &v) != 0)
		failed++;
	r->mtb_a = (v & 0x80) != 0;
	failed += bus_write8(bus, LC584_MTB + LMTB_CD, r->mtb_a ? 0x88 : 0x00) != 0;
	failed += WR_SEQ(bus, mtb_idle) != 0;
	if (r->mtb_a)
		failed += WR_SEQ(bus, mtb_a) != 0;
	failed += WR_SEQ(bus, mtb_clear) != 0;
	v = 0;
	failed += bus_read8(bus, LC584_MCG + MCG_ST, &v) != 0;
	r->s2edge = (v & MCG_ST_S2EDGE) != 0;
	LOG("   MTB411%s, MCG426 status %02x: base period %u ps\n", r->mtb_a ? "A" : "", v, r->s2edge ? 250 : 500);

	/*
	 * 9.3.0 writes the HSY word only if SDROV bit 7 is set at power-on. The low byte of SDROV is no status, though:
	 * it shows what the frame before it left behind. This board has the HSY, and both registers are always written.
	 */
	LOG("7. digitizer inputs: 4 channels\n");
	bus_serial(bus, LC584_SER_SDROV, NULL, rx, 16, SER_STROBE_BEFORE | SER_END);
	r->sdrov = (uint16_t)(rx[0] << 8 | rx[1]);
	bus_serial(bus, LC584_SER_HSY, hsy, NULL, 32, SER_STROBE_AFTER | SER_END);
	bus_serial(bus, LC584_SER_INSEL, &insel, NULL, 8, SER_STROBE_AFTER | SER_END);
	LOG("   SDROV %04x\n", r->sdrov);

	/* in the order they were first written on the instrument: trims, DACs, and the relays last */
	LOG("8. digitizer trims mid-scale; front ends 1 Mohm DC, 10 div/V nominal; calibrator off; CAL BNC 1 kHz 1 V\n");
	r->calosc = 0;
	r->inputs = 0xf;
	r->comb = 1;
	r->over8 = false;
	r->trims_known = false;
	lc584_ilv_default(r);
	failed += lc584_calosc(bus, r, 0) != 0;
	for (ch = 0; ch < 4; ch++) {
		lc584_di_trim(bus, (int)ch, mid, mid);
		for (n = 0; n < 4; n++)
			lc584_di_delay(bus, (int)ch, (int)n, DI_DELAY_NOM);
		lc584_dac(bus, LC584_SER_DAC(ch), LDAC_GAIN(ch), LDAC_GAIN_NOM);
		lc584_dac(bus, LC584_SER_DAC(ch), LDAC_OFFSET(ch), LDAC_OFFSET_NOM);
		r->fe[ch] = LFE_NORMAL(ch);
		ser_frame24(bus, LC584_SER_TRFE(ch), r->fe[ch]);
		r->range[ch] = 0;
		r->vdiv[ch] = 0;
		r->cpl[ch] = CPL_DC1M;
		r->offset_div[ch] = 0;
		r->gain[ch] = LDAC_GAIN_NOM;
		r->offset[ch] = LDAC_OFFSET_NOM;
	}

	r->overload = 0;
	r->ext.ohm50 = false;			/* after _RESET */

	failed += lc584_calbnc(bus, r, LCB_CAL, false, LCB_HZ_DEFAULT, LCB_MV_DEFAULT) != 0;

	r->n = 0;
	r->div_n = 0;
	r->gen++;
	memset(&r->trig, 0, sizeof(r->trig));	/* the frames above have no pick-off */
	r->trig_skew_ps = LC584_TRIG_SKEW_PS;
	if (failed != 0)
		LOG("%u step(s) failed\n", failed);
	return failed != 0 ? -EIO : 0;
}

static uint32_t div_n(const struct lc584_regs *r)
{
	return r->div_n != 0 ? r->div_n : r->s2edge ? 40u : 20u;
}

static uint64_t t0_ps(const struct lc584_regs *r)
{
	return r->s2edge ? 250u : 500u;
}

/* the MCG426 FD code of divider n (MCG_FD_MTB: through the MTB411), or false */
static bool rate_code(uint32_t n, uint8_t *code)
{
	unsigned i;

	for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
		if (rates[i].n == n) {
			*code = rates[i].code;
			return true;
		}
	*code = MCG_FD_MTB;
	return n >= 2 * MTB_N && n % MTB_N == 0;
}

static unsigned comb_of(const struct lc584_regs *r)
{
	return r->comb > 1 ? r->comb : 1;
}

/* the undivided clock only when a digitizer takes no more than every second of its 250 ps */
static bool rate_ok(const struct lc584_regs *r, uint32_t n)
{
	return n != 1 || (r->s2edge && comb_of(r) > 1);
}

int lc584_rate_set(struct lc584_regs *r, uint32_t n)
{
	uint8_t code;

	if (!rate_code(n, &code) || !rate_ok(r, n))
		return -EINVAL;
	r->gen++;
	r->div_n = n;
	r->over8 = false;
	return 0;
}

int lc584_period_set(struct lc584_regs *r, uint64_t ps)
{
	const uint64_t t0 = t0_ps(r);

	if (ps == 125 && r->s2edge && comb_of(r) == 4) {
		r->gen++;
		r->div_n = 1;
		r->over8 = true;
		return 0;
	}
	return ps % t0 != 0 || ps / t0 > UINT32_MAX ? -EINVAL : lc584_rate_set(r, (uint32_t)(ps / t0));
}

/* 9.3.0's path words and digitizerInSel (hsy425_inputsel.md §2.1, §2.2), by the inputs */
static const struct {
	uint8_t inputs, insel;
	uint32_t hsy;
} uses[] = {
	{ 0x1, 0xaa, 0xffffe6e6u }, { 0x2, 0xaa, 0xffffe5e5u }, { 0x4, 0x55, 0xe6e6ffffu }, { 0x8, 0x55, 0xe5e5ffffu },
	{ 0x3, 0xaa, 0xffffe5e6u }, { 0x5, 0x5a, 0xe6ffffe6u }, { 0x9, 0x5a, 0xe5ffffe6u }, { 0x6, 0x5a, 0xe6ffffe5u },
	{ 0xa, 0x5a, 0xe5ffffe5u }, { 0xc, 0x55, 0xe5e6ffffu }, { 0xf, INSEL_4CH, HSY_4CH },
};

int lc584_use(struct bus *bus, struct lc584_regs *r, unsigned inputs, m93xx_delay_fn delay, void *darg)
{
	unsigned i, n = 0;
	int k, rv = 0;

	for (i = 0; i < sizeof(uses) / sizeof(uses[0]) && uses[i].inputs != inputs; i++)
		;
	if (i == sizeof(uses) / sizeof(uses[0]))
		return -EINVAL;
	if (inputs == r->inputs)
		return 0;
	{
		const uint32_t w = uses[i].hsy;
		const uint8_t hsy[4] = { (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w };

		bus_serial(bus, LC584_SER_HSY, hsy, NULL, 32, SER_STROBE_AFTER | SER_END);
		bus_serial(bus, LC584_SER_INSEL, &uses[i].insel, NULL, 8, SER_STROBE_AFTER | SER_END);
	}
	for (k = 0; k < 4; k++)
		n += inputs >> k & 1;
	r->gen++;
	r->inputs = (uint8_t)inputs;
	r->comb = n == 4 ? 1 : n == 2 ? 2 : 4;
	for (k = 0; k < 4; k++)
		rv |= lc584_fe_set(bus, r, k, (r->fe[k] & ~LFE_OUTS) | fe_outs(r, k), delay, darg);
	if ((r->over8 && r->comb != 4) || !rate_ok(r, r->div_n))
		rv |= lc584_rate_set(r, 2);
	return rv != 0 ? -EIO : 0;
}

unsigned lc584_in_recs(const struct lc584_regs *r, int k, uint8_t rec[4])
{
	/* the clock reaches digitizers 2, 4, 1, 3 in turn (mcg426.md §3.3); a pair has 1 and 2 or 3 and 4 */
	static const uint8_t one[4] = { 1, 3, 0, 2 };
	const unsigned c = comb_of(r);

	if (k < 0 || k > 3)
		return 0;
	if (c == 1) {
		rec[0] = LC584_FE_REC(k);
		return 1;
	}
	if (!(r->inputs & (1u << k)))
		return 0;
	if (c == 4) {
		memcpy(rec, one, 4);
	} else {
		const uint8_t hi = r->inputs & ((1u << k) - 1) ? 2 : 0;

		rec[0] = hi + 1;
		rec[1] = hi;
	}
	return c;
}

uint32_t lc584_rate_best(const struct lc584_regs *r, uint64_t ps, uint64_t max_ps)
{
	const uint64_t t0 = t0_ps(r), top = (max_ps < ps ? max_ps : ps) / (MTB_N * t0);
	uint64_t m;
	unsigned i;

	if (ps == 0)
		return 0;
	/* the MTB411's periods are the longer ones: the largest M up to max_ps whose period divides ps */
	for (m = top < UINT32_MAX / MTB_N ? top : UINT32_MAX / MTB_N; m >= 2; m--)
		if (ps % (m * MTB_N * t0) == 0)
			return (uint32_t)(m * MTB_N);
	for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
		if (rate_ok(r, rates[i].n) && rates[i].n * t0 <= max_ps && ps % (rates[i].n * t0) == 0)
			return rates[i].n;
	return 0;
}

uint64_t lc584_period_ps(const struct lc584_regs *r)
{
	return div_n(r) * t0_ps(r) / (r->over8 ? 2 : 1);
}

/* of one digitizer */
static uint64_t dig_ps(const struct lc584_regs *r)
{
	return lc584_period_ps(r) * comb_of(r);
}

/* the interleave set of the channel use and rate; LC584_ILVS: the trims alone */
static unsigned ilv_set(const struct lc584_regs *r)
{
	const unsigned c = comb_of(r);

	if (c == 1)
		return dig_ps(r) <= 500 ? LC584_ILV_4F : LC584_ILVS;
	if (c == 2)
		return div_n(r) == 1 ? LC584_ILV_2F : LC584_ILV_2;
	return r->over8 ? LC584_ILV_1FF : div_n(r) == 1 ? LC584_ILV_1F : LC584_ILV_1;
}

/*
 * The pipeline latency 9.3.0 allows for, in samples of the input: its table at 0xa3214 for 1, 2 and 4 digitizers an
 * input, and twice the row of two at 8 GS/s, which runs with the clock of two
 */
static unsigned latency(const struct lc584_regs *r)
{
	return r->over8 ? 60 : comb_of(r) == 4 ? 46 : comb_of(r) == 2 ? 30 : 22;
}

uint32_t lc584_acq_max(const struct lc584_regs *r)
{
	const unsigned c = comb_of(r);

	/* a digitizer takes one sample more than its share: n need not be a multiple */
	return (r->mam_st & MAM_ST_256K ? LC584_ACQ_MAX : LC584_ACQ_MAX_32K) * c - (c > 1 ? c : 0);
}

/*
 * d: samples from the start of the record to the trigger point, negative when the record starts after it; room: blocks
 * in the ring besides the record's
 */
/*
 * The MAMs' ring, blocks base .. base + seglen - 1, and the start (9.3.0's a001c). A ring that fits stays on its chip;
 * one that does not starts on chip a at 0 and goes through its end on into chip b, whose count takes it back.
 */
static const struct wr acq_clear[] = {
	{ LC584_MTB + LMTB_CLR, 1, 0 }, { LC584_MCG + MCG_MC, 1, 0 },
};

/* the MAM424s to the ring at r->base, and off; the time base has just been cleared, or is now */
static int ring_start(struct bus *bus, const struct lc584_regs *r, bool cleared)
{
	const bool two = r->seglen > LC584_MAM_CHIP;
	const unsigned c = r->base / LC584_MAM_CHIP;
	const uint32_t first = LC584_MAM_ALL(c), other = LC584_MAM_ALL(c ^ 1u);
	const struct wr set[] = {
		{ first + MAM_CS, 1, 0x3d }, { first + MAM_OA, 1, 0 },
		{ first + MAM_SA, 2, r->base % LC584_MAM_CHIP }, { first + MAM_MD, 2, two ? MAM_MD_CHAIN : r->seglen },
		{ first + MAM_CS, 1, 0x06 },
		/* the other chip is set up only when the ring reaches it */
		{ other + MAM_CS, 1, 0x3d }, { other + MAM_OA, 1, 0 },
		{ other + MAM_SA, 2, 0 }, { other + MAM_MD, 2, two ? r->seglen - LC584_MAM_CHIP : 0 },
		{ other + MAM_CS, 1, 0x06 },
	};
	const struct wr arm[] = {
		{ LC584_MAM_ALL(0) + MAM_SR, 1, c == 0 ? 0x05 : 0x04 }, { LC584_MAM_ALL(0) + MAM_CS, 1, 0x10 },
		{ LC584_MAM_ALL(1) + MAM_SR, 1, c == 1 ? 0x05 : 0x04 }, { LC584_MAM_ALL(1) + MAM_CS, 1, 0x10 },
	};
	static const struct wr start[] = { { LC584_MTB + LMTB_SS, 1, 0x01 }, { LC584_MCG + MCG_SS, 1, 0x01 } };

	return wr_seq(bus, set, two ? 10 : 5) != 0 || WR_SEQ(bus, arm) != 0 || (!cleared && WR_SEQ(bus, acq_clear) != 0) ||
	    WR_SEQ(bus, start) != 0 ? -EIO : 0;
}

static int acq_arm(struct bus *bus, struct lc584_regs *r, uint32_t n, int64_t d, unsigned room)
{
	const uint32_t dn = div_n(r);
	const int c = (int)comb_of(r), lat = (int)latency(r) / c;
	uint8_t code, cs;
	int rv;

	if (n < LC584_ACQ_MIN || n > lc584_acq_max(r) || !rate_code(dn, &code) || !rate_ok(r, dn))
		return -EINVAL;
	rv = lc584_trims_apply(bus, r);		/* only when the set changed */
	if (rv != 0)
		return rv;
	/* from here on in samples of a digitizer: its share of the record, and the trigger point rounded down */
	if (c > 1) {
		n = (n + (unsigned)c - 1) / (unsigned)c + 1;
		n = n < LC584_ACQ_MIN ? LC584_ACQ_MIN : n;
		d = d >= 0 ? d / c : -((-d + c - 1) / c);
	}
	/* 9.3.0's order (docs/04 §3.3): FD, then CS.ENMTB then the MTB411's FD */
	if (bus_read8(bus, LC584_MCG + MCG_CS, &cs) != 0)
		return -EIO;
	cs = (uint8_t)((cs & ~(MCG_CS_ENMTB | MCG_CS_ENPP_MASK)) | (code == MCG_FD_MTB ? MCG_CS_ENMTB : 0) |
	    MCG_CS_ENPP(c == 1 ? 0 : c == 2 || r->over8 ? 1 : 2));
	{
		const struct wr first = { LC584_MCG + MCG_CS, 1, cs };
		const struct wr tb[] = {
			{ LC584_MCG + MCG_FD, 1, MCG_FD_FIRST },
			{ LC584_MCG + MCG_FD, 1, code },
			{ LC584_MCG + MCG_CS, 1, cs },
			{ LC584_MTB + LMTB_FD, 4, dn / MTB_N - 1 },
		};

		/* the undivided clock never runs without the interleave: CS first on the way to it */
		if ((dn == 1 && wr_seq(bus, &first, 1) != 0) || wr_seq(bus, tb, code == MCG_FD_MTB ? 4 : 3) != 0)
			return -EIO;
	}
	/* keep the readout's skip count (lc584_acq_transfer) off 0: what the MTC428 does with it is not known */
	if ((d + (int32_t)LC584_MAM_BLOCK - (lat - 1)) % (int32_t)LC584_MAM_BLOCK == 0)
		d++;
	r->gen++;
	r->n = n;
	r->delay = d;
	r->seglen = (uint16_t)((n + LC584_MAM_BLOCK - 1) / LC584_MAM_BLOCK + room);
	r->pre = (uint16_t)(d > 0 ? ((uint64_t)d + LC584_MAM_BLOCK - 1) / LC584_MAM_BLOCK : 0);
	r->post = (uint32_t)(((int64_t)n - (d < (int64_t)n ? d : (int64_t)n) + LC584_MAM_BLOCK - 1) / LC584_MAM_BLOCK + 1);
	r->pre = r->pre < 1 ? 1 : r->pre;
	r->post = r->post < 2 ? 2 : r->post;
	r->base = 0;
	{
		const struct wr set[] = {
			{ LC584_MTB + LMTB_PE, 2, r->pre - 1u },
			{ LC584_MTB + LMTB_PO, 4, r->post - 2u },
			{ LC584_MTB + LMTB_CTS, 1, 0 },
		};

		return WR_SEQ(bus, set) != 0 ? -EIO : ring_start(bus, r, false);
	}
}

/* blocks of a ring beside the record's, for lc584_acq_arm_trig */
#define TRIG_ROOM	5

int lc584_acq_arm(struct bus *bus, struct lc584_regs *r, uint32_t n)
{
	return acq_arm(bus, r, n, n / 2, 3);
}

/* two blocks more than for a forced stop: the stop comes up to a block later, and the skip can be a whole block */
int lc584_acq_arm_trig(struct bus *bus, struct lc584_regs *r, uint32_t n, int64_t delay)
{
	if (delay > (int64_t)n || delay < -LC584_POST_MAX || !r->trig.on)
		return -EINVAL;
	return acq_arm(bus, r, n, delay, TRIG_ROOM);
}

/* segments on one chip */
static unsigned seq_per_chip(const struct lc584_regs *r, unsigned count)
{
	return r->mam_st & MAM_ST_256K ? (count + 1) / 2 : count;
}

uint32_t lc584_seq_max(const struct lc584_regs *r, unsigned count)
{
	const unsigned c = comb_of(r), chip = r->mam_st & MAM_ST_256K ? LC584_MAM_CHIP : LC584_ACQ_MAX_32K / LC584_MAM_BLOCK + TRIG_ROOM;
	unsigned blocks;
	uint32_t n;

	if (count < 1 || count > LC584_SEQ_MAX)
		return 0;
	blocks = chip / seq_per_chip(r, count);
	if (blocks <= TRIG_ROOM)
		return 0;
	/* one sample more than its share with several digitizers, as in lc584_acq_max() */
	n = (blocks - TRIG_ROOM) * LC584_MAM_BLOCK * c - (c > 1 ? c : 0);
	return n < LC584_ACQ_MIN ? 0 : n;
}

void lc584_seq_select(struct lc584_regs *r, unsigned k)
{
	const unsigned per = LC584_MAM_CHIP / r->seglen;

	/* chip a first, as many as fit; a lone chip a holds them all (lc584_seq_max) */
	r->base = (uint16_t)(k / per * LC584_MAM_CHIP + k % per * r->seglen);
}

int lc584_seq_arm(struct bus *bus, struct lc584_regs *r, uint32_t n, int64_t delay, unsigned count)
{
	if (n > lc584_seq_max(r, count))
		return -EINVAL;
	return lc584_acq_arm_trig(bus, r, n, delay);
}

static int acq_take(struct bus *bus, const struct lc584_regs *r, struct lc584_acq_info *ai);

int lc584_seq_next(struct bus *bus, struct lc584_regs *r, unsigned k, unsigned count, struct lc584_acq_info *ai)
{
	int rv;

	/* the scope is blind meanwhile: one look for a BERR at the end, and one clear, as 9.3.0's fast handler does it */
	bus_hold(bus);
	ai->mtb_st = 0;
	rv = acq_take(bus, r, ai);
	if (rv != -EIO && k + 1 < count) {
		lc584_seq_select(r, k + 1);
		if (ring_start(bus, r, true) != 0)
			rv = -EIO;
	}
	return bus_release(bus) != 0 ? -EIO : rv;
}

static bool level_ok(const struct lc584_level *l)
{
	return l->scale >= 0.8f && l->scale <= 1.25f && l->centre >= -1 && l->centre <= 1 &&	/* false for a NaN too */
	    l->hyst >= 0 && l->hyst <= 1;
}

/* the front end's own values, NULL without good ones */
static const struct lc584_level *level_of(const struct lc584_regs *r, int src)
{
	return src >= 0 && src <= 3 && level_ok(&r->level[src]) ? &r->level[src] : NULL;
}

/* the external input's, of the trigger or the validate comparator */
static struct lc584_level ext_level(const struct lc584_regs *r, bool vali)
{
	return r->ext.valid ? r->ext.th[vali] : (struct lc584_level){ LC584_EXT_SCALE, 0, LC584_EXT_HYST_V };
}

static float ext_atten(const struct lc584_regs *r)
{
	return !r->ext.div5 ? 1 : r->ext.valid ? r->ext.atten : LC584_EXT_ATTEN;
}

int lc584_level_set(struct lc584_regs *r, int src, float scale, float centre, float hyst)
{
	const struct lc584_level l = { scale, centre, hyst };

	if (src < 0 || src > 3 || !level_ok(&l))
		return -EINVAL;
	r->level[src] = l;
	return 0;
}

int lc584_late_set(struct lc584_regs *r, int src, unsigned set, int ps)
{
	if (src < 0 || src > 3 || set > LC584_ILVS || ps < -LC584_LATE_MAX_PS || ps > LC584_LATE_MAX_PS)
		return -EINVAL;
	r->late[src][set] = (int16_t)ps;
	return 0;
}

float lc584_level_hyst(const struct lc584_regs *r, int src)
{
	const struct lc584_level *l = level_of(r, src);

	if (src == LC584_SRC_EXT)
		return ext_level(r, false).hyst * ext_atten(r);
	return l != NULL ? l->hyst : LC584_HYST_DIV;
}

static uint16_t level_code(struct lc584_level l, float level)
{
	const float code = LC584_TRIG_CODE_ZERO + LC584_TRIG_CODE_DIV * ((level - l.centre) / l.scale);

	/* 0x3fff is the code of a comparator that is not used */
	return (uint16_t)(code < 0 ? 0 : code > (float)(LDAC_CODE_MAX - 1) ? LDAC_CODE_MAX - 1 : code + 0.5f);
}

uint16_t lc584_second_code(const struct lc584_regs *r, int src, float level_div)
{
	const struct lc584_level *l = level_of(r, src);

	if (src == LC584_SRC_EXT)
		return level_code(ext_level(r, true), level_div / ext_atten(r));
	/* lc584_trig_code() takes the trigger comparator's centre off */
	return lc584_trig_code(r, src, level_div + (l != NULL ? l->centre : 0));
}

uint16_t lc584_two_levels(struct lc584_regs *r, int src, bool falling, int cpl, float lower_div, float upper_div)
{
	/* the trigger comparator has a runt's first level but a slew's last one: from above for a negative runt */
	const bool upper = r->smart.type == LSM_SLEW ? !falling : r->smart.type == LSM_RUNT && falling;

	if (r->smart.type == LSM_EDGE && cpl != LTC_HF) {
		upper_div -= lc584_level_hyst(r, src);
		lower_div += falling || (cpl & LTC_WINDOW) ? lc584_level_hyst(r, src) : -lc584_level_hyst(r, src);
	}
	r->second = lc584_second_code(r, src, upper ? lower_div : upper_div);
	return lc584_trig_code(r, src, upper ? upper_div : lower_div);
}

uint16_t lc584_trig_code(const struct lc584_regs *r, int src, float level_div)
{
	const struct lc584_level *l = level_of(r, src), nominal = { 1, 0, 0 };

	if (src == LC584_SRC_EXT)
		return level_code(ext_level(r, false), level_div / ext_atten(r));
	return level_code(l != NULL ? *l : nominal, level_div);
}

int lc584_smart_set(struct lc584_regs *r, int type, uint64_t lt, uint64_t gt)
{
	struct lc584_smart q = { .type = (uint8_t)type };
	const uint64_t min = type == LSM_INTERVAL || type == LSM_DROPOUT ? LC584_SMART_MIN_PS : LC584_WIDTH_MIN_PS;

	if (type < LSM_EDGE || type > LSM_SLEW || (type == LSM_DROPOUT && (lt != 0 || gt == 0)) ||
	    (lt != 0 && (lt < min || lt > LC584_SMART_MAX_PS)) || (gt != 0 && (gt < min || gt > LC584_SMART_MAX_PS)))
		return -EINVAL;
	if (type != LSM_EDGE && !r->std_valid && ((lt != 0 && lt < LC584_LINE_PS) || (gt != 0 && gt < LC584_LINE_PS)))
		return -ENOENT;
	if (type >= LSM_RUNT && lt == 0 && gt == 0) {
		q.test = LSL_NONE;
	} else if (type == LSM_EDGE || (lt == 0 && gt == 0)) {
		q.type = LSM_EDGE;
	} else if (lt == 0 || gt == 0) {
		q.test = lt != 0 ? LSL_LT : LSL_GT;
		q.ps[0] = lt + gt;
	} else {
		q.test = lt > gt ? LSL_IN : LSL_OUT;
		q.ps[0] = lt > gt ? gt : lt;
		q.ps[1] = lt > gt ? lt : gt;
	}
	r->smart = q;
	return 0;
}

uint8_t lc584_smart_time(uint64_t ps, uint32_t *timer)
{
	/* 9.3.0: 13 ns are the delays, the rest counts at 500 MHz, 4 bits in the MST429 and the rest in the MTB411 */
	const uint64_t n = ps >= LC584_LINE_PS ? (ps - 13000u) / 2000u - 1 : 0;

	*timer = 0;
	if (ps < LC584_LINE_PS)
		return ps < 10000 ? 0xe0 : 0xa0;	/* the delay line alone: its short range, its long one */
	*timer = (uint32_t)(n / 16 * 2 - 1);
	return (uint8_t)(0x40 | (n & 15));
}

int lc584_hold_set(struct lc584_regs *r, uint64_t ps, uint32_t events)
{
	if ((ps != 0 && (events != 0 || ps < LC584_SMART_MIN_PS || ps > LC584_SMART_MAX_PS)) || events > LC584_HOLD_EVENTS_MAX)
		return -EINVAL;
	if (ps != 0 && ps < LC584_LINE_PS && !r->std_valid)
		return -ENOENT;
	r->hold = (struct lc584_hold){ ps, events };
	return 0;
}

uint8_t lc584_hold_events(uint32_t events, uint32_t *timer)
{
	const uint32_t n = events - 1;

	*timer = n < 16 ? 0 : n / 16 * 2 - 1;
	return (uint8_t)((n < 16 ? 0x30 : 0x10) | (n & 15));
}

/* the delay line's code for a limit: the 10 ns the timers count with, or the limit itself on the range it takes */
static uint16_t std_code(const struct lc584_regs *r, unsigned unit, bool interval, uint64_t ps, bool below)
{
	const bool lng = ps >= 10000 && ps < LC584_LINE_PS;
	/* 9.3.0 takes this off where the test is "not longer than" */
	const double off = !below || ps >= LC584_LINE_PS ? 0 : lng ? 0.9e-9 : 0.12e-9;
	const double want = ps >= LC584_LINE_PS ? 10e-9 : (double)ps * 1e-12 - off;
	double c, a, b;
	unsigned i;

	if (!r->std_valid)
		return 0x1000;		/* both limits hold from 0x800 to 0x1800, not at 0x2000 [measured 2026-12-24] */
	/* the pair around it, else the nearest end's */
	for (i = 0; i < 4 && (r->std[unit][interval][lng][i].s - want) * (r->std[unit][interval][lng][i + 1].s - want) > 0; i++)
		;
	if (i == 4 && fabs(r->std[unit][interval][lng][0].s - want) < fabs(r->std[unit][interval][lng][5].s - want))
		i = 0;
	a = r->std[unit][interval][lng][i].s;
	b = r->std[unit][interval][lng][i + 1].s;
	c = r->std[unit][interval][lng][i].code +
	    (want - a) / (b - a) * ((double)r->std[unit][interval][lng][i + 1].code - r->std[unit][interval][lng][i].code);
	return (uint16_t)(c < 0 ? 0 : c > LDAC_CODE_MAX ? LDAC_CODE_MAX : c + 0.5);
}

/*
 * The whole 24LC16 in one read. On the scope the word address is not taken and the slave's own address comes first
 * [measured 2026-12-24], so the read starts anywhere in the ring of 2048 bytes: the overlap at its end shows where the
 * data begins, and the header ("9614", the first record's tag 0x14 bytes on) where the EEPROM does.
 */
int lc584_ee_read(struct bus *bus, uint8_t ee[LC584_EE_SIZE], void (*delay_us)(unsigned), model_log_fn log, void *arg)
{
	enum { OVER = 16 };
	static const char hdr[] = "9614961?-3 ";
	static const uint8_t at[] = { 0, 1, 2, 3, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a };
	static uint8_t raw[LC584_EE_SIZE + OVER];
	uint8_t step = 0, s1 = 0;
	unsigned s, o, k;
	int rv = 0, try;

	for (try = 0; try < 4; try++) {
		rv = pcd8584_init(bus, LC584_IIC_EEPROM);
		if (rv != 0) {
			LOG("   the I2C controller does not answer\n");
			return rv;
		}
		if (delay_us != NULL)
			delay_us(10000);
		rv = pcd8584_read_stop(bus, LC584_IIC_EEPROM, 0x50, 0, raw, sizeof(raw), delay_us, &step, &s1);
		if (rv != 0) {
			LOG("   EEPROM: step %u, status %02x\n", step, s1);
			continue;
		}
		for (s = 0; s < 2 && memcmp(raw + s, raw + s + LC584_EE_SIZE, OVER - 1) != 0; s++)
			;
		for (o = 0; s < 2 && o < LC584_EE_SIZE; o++) {
			for (k = 0; k < 11 && (hdr[k] == '?' || raw[s + (o + at[k]) % LC584_EE_SIZE] == (uint8_t)hdr[k]); k++)
				;
			if (k < 11)
				continue;
			for (k = 0; k < LC584_EE_SIZE; k++)
				ee[k] = raw[s + (o + k) % LC584_EE_SIZE];
			return 0;
		}
		LOG("   EEPROM: %s\n", s < 2 ? "no header" : "the end does not repeat the start");
		rv = -EIO;
	}
	return rv;
}

static float le_float(const uint8_t *p)
{
	const union { uint32_t u; float f; } v = { (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 };

	return v.f;
}

/*
 * The external input's record: its path, s, the divider, then for each comparator the threshold at which it turns on a rising
 * and on a falling edge, two points of code and volts each. Without a good one the nominal values stay.
 */
static void ext_parse(struct lc584_regs *r, const uint8_t *p, model_log_fn log, void *arg)
{
	struct lc584_ext e = { .div5 = r->ext.div5, .ohm50 = r->ext.ohm50, .valid = true, .atten = le_float(p + 8) };
	const float path = le_float(p) * 1e12f;
	float k[2], zero[2];
	unsigned c, d;

	for (c = 0; c < 2; c++) {
		for (d = 0; d < 2; d++) {
			const uint8_t *q = p + 12 + 32 * c + 16 * d;
			const float c0 = (float)(q[0] | q[1] << 8), c1 = (float)(q[8] | q[9] << 8), v0 = le_float(q + 4), v1 = le_float(q + 12);

			k[d] = (c1 - c0) / (v1 - v0);
			zero[d] = c0 - k[d] * v0;
			e.valid = e.valid && k[d] >= 2500 && k[d] <= 4000 && zero[d] >= 7000 && zero[d] <= 9400;	/* false for a NaN too */
		}
		k[0] = (k[0] + k[1]) / 2;
		e.th[c] = (struct lc584_level){ LC584_TRIG_CODE_DIV / k[0], (LC584_TRIG_CODE_ZERO - (zero[0] + zero[1]) / 2) / k[0],
		    (zero[1] - zero[0]) / 2 / k[0] };
		e.valid = e.valid && e.th[c].hyst >= 0;
	}
	if (!(e.valid && e.atten >= 4 && e.atten <= 7)) {
		LOG("   the external input's record is implausible\n");
		return;
	}
	e.path_ps = path > 1000 && path < 30000 ? (int32_t)(path + 0.5f) : LC584_PATH_PS;
	r->ext = e;
	LOG("   external input: %.1f codes a volt, 0 V = %.0f +- %.0f, / %.3f, path %ld ps\n", (double)(LC584_TRIG_CODE_DIV / e.th[0].scale),
	    (double)(LC584_TRIG_CODE_ZERO - LC584_TRIG_CODE_DIV * e.th[0].centre / e.th[0].scale),
	    (double)(LC584_TRIG_CODE_DIV * e.th[0].hyst / e.th[0].scale), (double)e.atten, (long)e.path_ps);
}

/* the 24 points of an STd record's payload into unit u's curves */
static int std_parse(struct lc584_regs *r, unsigned u, const uint8_t *p, model_log_fn log, void *arg)
{
	unsigned k;

	for (k = 0; k < 24; k++, p += 8) {
		const float s = le_float(p + 4);
		const unsigned g = k / 6, n = k % 6;

		if ((p[2] | p[3]) != 0 || p[1] > 0x3f || !(s > -200e-9f && s < 200e-9f) ||
		    (n != 0 && s == r->std[u][g / 2][g % 2][n - 1].s)) {
			LOG("   STd%u: point %u implausible\n", u + 1, k);
			return -ERANGE;
		}
		r->std[u][g / 2][g % 2][n].code = (uint16_t)(p[0] | p[1] << 8);
		r->std[u][g / 2][g % 2][n].s = s;
		LOG("%s%04x %7.3f ns%s", n == 0 ? (g / 2 ? "   interval:" : "   width:   ") : ",", (unsigned)(p[0] | p[1] << 8),
		    (double)s * 1e9, n == 5 ? "\n" : "");
	}
	return 0;
}

int lc584_std_parse(struct lc584_regs *r, const uint8_t ee[LC584_EE_SIZE], model_log_fn log, void *arg)
{
	/* the records follow one another in any order, up to the first unknown tag (pcd8584_eeprom.md §4.2) */
	static const struct { const char *tag; uint16_t size; } recs[] = {
		{ "9614-3 A", 192 }, { "9614-3 B", 192 }, { "9614-3 C", 192 }, { "9614-3 D", 192 }, { "9614-3 E", 88 },
		{ "9614-3 STd1", 204 }, { "9614-3 STd2", 204 }, { "9614-3 STd3", 204 }, { "9614-3 STd4", 204 },
		{ "9615-3 OvlA", 20 }, { "9615-3 OvlB", 20 }, { "9615-3 OvlC", 20 }, { "9615-3 OvlD", 20 }, { "9615-3 OvlE", 20 },
		{ "9615-3 S23D", 16 }, { "9616-3 FU_A", 204 }, { "9616-3 FU_B", 204 }, { "9616-3 FU_C", 204 },
		{ "9616-3 FU_D", 204 }, { "9616-3 FU_E", 96 }, { "9616-3 F_EX", 36 },
	};
	const unsigned nrec = sizeof(recs) / sizeof(recs[0]);
	unsigned off, i, u, have = 0;

	r->std_valid = false;
	for (off = 0x14; off + 12 <= LC584_EE_SIZE; off += recs[i].size) {
		for (i = 0; i < nrec && strncmp((const char *)ee + off, recs[i].tag, 12) != 0; i++)
			;
		if (i == nrec || off + recs[i].size > LC584_EE_SIZE)
			break;
		LOG("   0x%03x %s\n", off, recs[i].tag);
		if (i == 4)
			ext_parse(r, ee + off + 12, log, arg);
		if (i != 5 && i != 6)
			continue;
		if (std_parse(r, i - 5, ee + off + 12, log, arg) != 0)
			return -ERANGE;
		have |= 1u << (i - 5);
	}
	if (have != 3) {
		LOG("   no STd1 and STd2; the records end at 0x%03x\n", off);
		return -ENOENT;
	}
	r->std_valid = true;
	for (u = 0; u < 2; u++)
		LOG("   unit %u: 10 ns = code %04x (width), %04x (interval)\n", 3 - u, std_code(r, u, false, LC584_LINE_PS, false),
		    std_code(r, u, true, LC584_LINE_PS, false));
	return 0;
}

static void ext_frame(struct bus *bus, struct lc584_regs *r)
{
	const uint8_t tv = (uint8_t)(LTV_IDLE | (r->ext.div5 ? 0 : LTV_DIVDIS) | (r->ext.ohm50 ? LTV_T50 : 0));

	ser_frame(bus, LC584_SER_TRTV, &tv, 8);
	r->ext_moved = r->ext_moved || tv != r->trtv;
	r->trtv = tv;
}

int lc584_ext_set(struct bus *bus, struct lc584_regs *r, bool div5, bool ohm50)
{
	if (ohm50 && !r->allow_50ohm)
		return -EPERM;
	r->overload &= (uint8_t)~LC584_OVL_EXT;
	r->ext.div5 = div5;
	r->ext.ohm50 = ohm50;
	ext_frame(bus, r);
	return 0;
}

/*
 * The MST429's pattern for a source: two bits an input, the lower one takes it in, the upper one turns it over. The external one is
 * its input 4 and the mains its input 6, which 9.3.0 turns over for the positive slope.
 */
static unsigned trig_pattern(int src, bool falling)
{
	return src < 0 ? 0 : src == LC584_SRC_LINE ? (falling ? 1u : 3u) << 12 : 1u << (2 * src);
}

/* comparators, thresholds and the program of the MST429, in 9.3.0's order; src -1 = no source */
static int trig_write(struct bus *bus, struct lc584_regs *r, int src, bool falling, int cpl, uint16_t code)
{
	/* 9.3.0's modes PULS_ and INTV_GT, LT, W_IN, W_OUT: the condition of the unit that decides; TOUT_RE is 0x0e.
	 * RUNT_ and SLEW_ have those of PULS_, but always both units on the source */
	static const uint8_t cond[2][4] = { { 0x02, 0x03, 0x00, 0x01 }, { 0x0a, 0x0b, 0x08, 0x09 } };
	const struct lc584_smart *q = &r->smart;
	const bool smart = src >= 0 && src != LC584_SRC_LINE && q->type != LSM_EDGE;
	const bool runt = smart && q->type == LSM_RUNT, slew = smart && q->type == LSM_SLEW, both = runt || slew;
	const bool width = q->type == LSM_WIDTH || runt, dropout = smart && q->type == LSM_DROPOUT;
	const bool interval = q->type == LSM_INTERVAL || dropout;	/* the delay lines' other curve */
	const bool two = smart && (q->test == LSL_IN || q->test == LSL_OUT);
	/* 9.3.0's EDGE_H_TIME, a timer from the last trigger, and EDGE_D_EVTS, a counter */
	const bool htime = src >= 0 && !smart && r->hold.ps != 0, hevents = src >= 0 && !smart && r->hold.events != 0;
	const bool hold = htime || hevents;
	/* a width is that of the low pulse at the comparator [measured 2026-12-24]: positive pulses inverted */
	const bool neg = falling != (smart && width) || (src >= 0 && (cpl & LTC_WINDOW));	/* a window's outputs are inverted, too */
	const bool second = both || (cpl & LTC_WINDOW);
	const unsigned pat = trig_pattern(src, falling);
	uint32_t timer[2] = { 0, 0 };
	uint8_t tc[10];
	unsigned u;
	int k, rv = 0;

	for (k = 0; k < 5; k++) {
		const uint16_t w = (uint16_t)(LTC_O2ON | LTC_O1ON |
		    (k == src ? (neg ? LTC_O2NEG | LTC_O1NEG : 0) | (unsigned)cpl : LTC_DC));

		tc[2 * k] = (uint8_t)(w >> 8);
		tc[2 * k + 1] = (uint8_t)w;
	}
	ser_frame(bus, LC584_SER_TRCTL, tc, 80);
	for (k = 0; k < 5; k++) {
		const uint32_t dev = k < 4 ? LC584_SER_DAC(k) : LC584_SER_DAC_E;

		lc584_dac(bus, dev, LDAC_TRIG(k), k == src ? code : LDAC_CODE_MAX);
		lc584_dac(bus, dev, LDAC_VALI(k), k == src && second ? r->second : LDAC_CODE_MAX);
	}
	ext_frame(bus, r);
	if (hold)	/* 9.3.0 leaves the line at 0 for a counter */
		lc584_dac(bus, LC584_SER_DAC_E, LDAC_E_MST(3), std_code(r, 0, htime, r->hold.ps, false));
	/* unit 3 first; with two limits it has the lower one and the condition, and unit 2 the upper one */
	for (u = 4; u-- > 0; ) {
		const uint32_t a = LC584_MST + LMST_UNIT(u);
		const unsigned k = 3 - u;
		const bool used = smart && k <= (two || both);
		const bool timed = used && q->test != LSL_NONE && k <= two;
		const unsigned in = u == 3 || (used && both) ? pat : 0;
		const struct wr unit[] = {
			{ a + LMST_PAT_H, 1, (used && (k == 0 || runt) && width ? 0x80u : 0) | in >> 8 },
			{ a + LMST_PAT_L, 1, in & 0xff },
			{ a + LMST_LAT, 1, used ? (runt ? 0x39 : slew ? 0x38 : width ? 0x29 : 0x27) :
			    u != 3 ? 0x29 : hold ? 0x2b : 0x2f },
			{ a + LMST_TIME, 1, timed ? lc584_smart_time(q->ps[k], &timer[k]) :
			    u != 3 || !hold ? 0x20 : htime ? lc584_smart_time(r->hold.ps, &timer[0]) : lc584_hold_events(r->hold.events, &timer[0]) },
			{ a + LMST_COND, 1, !used ? (u != 3 ? 0xa7 : htime ? 0x02 : hevents ? 0x06 : 0x1e) : k == 1 ? 0x9f : dropout ? 0x0e : !timed ? 0x06 :
			    cond[interval][q->test] },
		};

		rv |= WR_SEQ(bus, unit) != 0 ? -EIO : 0;
		if (timed)
			lc584_dac(bus, LC584_SER_DAC_E, LDAC_E_MST(u), std_code(r, k, interval, q->ps[k],
			    k == 1 ? q->test == LSL_IN : q->test == LSL_LT || q->test == LSL_OUT));
	}
	{
		const struct wr common[] = {
			{ LC584_MTB + LMTB_T1, 4, timer[0] }, { LC584_MTB + LMTB_T2, 4, timer[1] },
			{ LC584_MST + LMST_VALCASC, 1, two || both ? 0x51 : 0x41 },
			{ LC584_MST + LMST_TRIGCASC, 1, runt ? 0xa0 : slew ? 0x48 : 0x20 },
			{ LC584_MST + LMST_SYNC, 1, dropout ? 0xc2 : slew ? 0xc1 : smart && width ? 0xc4 : htime ? 0x80 : hevents ? 0x82 :
			    0xc0 }, { LC584_MST + LMST_MCLR, 1, 0xff },
		};

		rv |= WR_SEQ(bus, common) != 0 ? -EIO : 0;
	}
	return rv;
}

/* the pick-offs follow r->trig: lc584_fe_set() puts the bit into the frames */
static int trig_pickoff(struct bus *bus, struct lc584_regs *r, m93xx_delay_fn delay, void *darg)
{
	int k, rv = 0;

	for (k = 0; k < 4; k++)
		if (((r->fe[k] & LFE_TRIG) != 0) != (r->trig.on && r->trig.src == k))
			rv |= lc584_fe_set(bus, r, k, r->fe[k], delay, darg);
	return rv != 0 ? -EIO : 0;
}

int lc584_trig_set(struct bus *bus, struct lc584_regs *r, int src, bool falling, int cpl, uint16_t code,
    m93xx_delay_fn delay, void *darg)
{
	const int c = cpl & ~LTC_WINDOW;
	int rv;

	if (src < 0 || src > LC584_SRC_LINE || code >= LDAC_CODE_MAX ||
	    (src == LC584_SRC_LINE && cpl != LTC_DC) ||
	    (c != LTC_LFREJ && c != LTC_AC && c != LTC_DC && c != LTC_HFREJ && cpl != LTC_HF) ||
	    ((cpl == LTC_HF || cpl != c) && (falling || r->smart.type != LSM_EDGE)))
		return -EINVAL;
	r->gen++;
	r->trig = (struct lc584_trig){ .on = true, .src = (uint8_t)src, .falling = falling, .cpl = (uint8_t)cpl,
	    .code = code };
	rv = trig_pickoff(bus, r, delay, darg);
	if (trig_write(bus, r, src, falling, cpl, code) != 0)
		return -EIO;
	if (src == LC584_SRC_EXT && r->ext_moved) {	/* the first trigger could be anywhere */
		delay(darg, LC584_EXT_RELAY_MS);
		r->ext_moved = false;
	}
	return rv;
}

int lc584_trig_off(struct bus *bus, struct lc584_regs *r, m93xx_delay_fn delay, void *darg)
{
	int rv;

	r->gen++;
	r->trig.on = false;
	rv = trig_pickoff(bus, r, delay, darg);
	return trig_write(bus, r, -1, false, LTC_DC, 0) != 0 ? -EIO : rv;
}

int lc584_acq_poll(struct bus *bus, uint8_t *st)
{
	return bus_read8(bus, LC584_MTB + LMTB_SS, st) != 0 ? -EIO : 0;
}

/* chips a and b as lc584_acq_arm sets them (SR 0x05, 0x04), with the roll bit */
static int roll_sr(struct bus *bus, bool on)
{
	const uint8_t roll = on ? MAM_SR_ROLL : 0;
	unsigned k;
	uint8_t st;

	if (bus_write8(bus, LC584_MAM_ALL(0) + MAM_SR, 0x05 | roll) != 0 ||
	    bus_write8(bus, LC584_MAM_ALL(1) + MAM_SR, 0x04 | roll) != 0)
		return -EIO;
	for (k = 0; k < 2; k++) {
		const uint32_t ref = LC584_MAM(3, 3, k);

		if (bus_read8(bus, ref + MAM_SR, &st) != 0 ||
		    bus_write8(bus, ref + MAM_SR, on ? (uint8_t)(st | MAM_SR_ROLL_FLAG) :
		    (uint8_t)(st & ~MAM_SR_ROLL_FLAG & ~MAM_SR_ROLL)) != 0)
			return -EIO;
	}
	return 0;
}

int lc584_roll_on(struct bus *bus)
{
	return roll_sr(bus, true);
}

int lc584_roll_off(struct bus *bus)
{
	return roll_sr(bus, false);
}

int lc584_roll_st(struct bus *bus, unsigned chip, uint8_t *st)
{
	return chip > 1 ? -EINVAL : bus_read8(bus, LC584_MAM(3, 3, chip) + MAM_SR, st) != 0 ? -EIO : 0;
}

/* 9.3.0: CS 0x01 to the letter when the status's bit 0 is set, else to the reference chip with SR bit 0 around it */
int lc584_roll_ack(struct bus *bus, unsigned chip, uint8_t st)
{
	const uint32_t ref = LC584_MAM(3, 3, chip);

	if (chip > 1)
		return -EINVAL;
	if (st & 0x01)
		return bus_write8(bus, LC584_MAM_ALL(chip) + MAM_CS, 0x01) != 0 ? -EIO : 0;
	if (bus_write8(bus, ref + MAM_SR, (uint8_t)(st | 0x01)) != 0 || bus_write8(bus, ref + MAM_CS, 0x01) != 0 ||
	    bus_write8(bus, ref + MAM_SR, (uint8_t)(st & ~0x01)) != 0)
		return -EIO;
	return 0;
}

int lc584_roll_read(struct bus *bus, int ch, uint16_t *buf, unsigned n, bool bytes)
{
	unsigned i;
	uint8_t hi, lo;

	if (ch < 0 || ch > 3)
		return -EINVAL;
	for (i = 0; i < n; i++) {
		const uint32_t a = LC584_MAM_DATA(ch, i % 4);

		if (bytes) {
			if (bus_read8(bus, a, &hi) != 0 || bus_read8(bus, a + 1, &lo) != 0)
				return -EIO;
			buf[i] = (uint16_t)(hi << 8 | lo);
		} else if (bus_read16(bus, a, &buf[i]) != 0) {
			return -EIO;
		}
	}
	return 0;
}

/*
 * The block the MAMs stopped in, from channel D, path d as 9.3.0 reads it (its a0688): the chip letter that records
 * (ST) and its counter. A counter on its start address belongs to the next letter.
 */
static int stop_block(struct bus *bus, const struct lc584_regs *r, uint16_t *stop)
{
	unsigned k = 0;
	uint16_t ea, sa;
	uint8_t st;

	if (r->seglen <= LC584_MAM_CHIP) {
		if (read_be16(bus, LC584_MAM(3, 3, r->base / LC584_MAM_CHIP) + MAM_EA, stop) != 0)
			return -EIO;
		*stop -= r->base % LC584_MAM_CHIP;	/* before the ring: out of any, as below */
		return 0;
	}
	for (k = 0; k < 2; k++) {
		if (bus_read8(bus, LC584_MAM(3, 3, k) + MAM_SR, &st) != 0)
			return -EIO;
		if (st & MAM_ST_ACTIVE)
			break;
	}
	if (k == 2) {
		*stop = 0xffff;			/* no letter: out of any ring, -ERANGE from the caller */
		return 0;
	}
	if (read_be16(bus, LC584_MAM(3, 3, k) + MAM_EA, &ea) != 0 || read_be16(bus, LC584_MAM(3, 3, k) + MAM_SA, &sa) != 0)
		return -EIO;
	if (ea == sa) {
		k ^= 1;
		if (read_be16(bus, LC584_MAM(3, 3, k) + MAM_EA, &ea) != 0)
			return -EIO;
	}
	*stop = (uint16_t)(ea + k * LC584_MAM_CHIP);
	return 0;
}

/* in 9.3.0's order: the stop block, the trigger time once the ramp is over, then the stop and the clear */
static int acq_take(struct bus *bus, const struct lc584_regs *r, struct lc584_acq_info *ai)
{
	/* IT, RT, TSH, TSL: they stand still by now, so all odd bytes first, as changing between odd and even costs a cycle */
	static const uint8_t at[] = { 0x0d, 0x15, 0x17, 0x1b, 0x1d, 0x1f, 0x0c, 0x14, 0x16, 0x1a, 0x1c, 0x1e };
	uint8_t b[0x20] = { 0 };
	unsigned i;
	bool ok;

	ai->trig = true;
	ok = stop_block(bus, r, &ai->stop) == 0;
	ok = bus_poll8(bus, LC584_MCG + MCG_ST, MCG_ST_RAMPSP, 0x00, RAMP_POLL_US, NULL) == 0 && ok;
	ok = bus_read8(bus, LC584_MCG + MCG_RT, &ai->mrt) == 0 && ok;
	for (i = 0; i < sizeof(at); i++)
		ok = bus_read8(bus, LC584_MTB + at[i], &b[at[i]]) == 0 && ok;
	ai->it = (uint16_t)be_of(b + LMTB_IT, 2);
	ai->rt = be_of(b + LMTB_RT, 4);
	ai->ts = (uint64_t)be_of(b + LMTB_TSH, 2) << 32 | be_of(b + LMTB_TSL, 4);
	ok = bus_write8(bus, LC584_MCG + MCG_SS, 0x00) == 0 && ok;
	ok = WR_SEQ(bus, acq_clear) == 0 && ok;
	if (!ok)
		return -EIO;
	return ai->stop < r->seglen ? 0 : -ERANGE;
}

int lc584_acq_take(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai)
{
	const int st = bus_read8(bus, LC584_MTB + LMTB_SS, &ai->mtb_st), rv = acq_take(bus, r, ai);

	return st != 0 ? -EIO : rv;
}

int lc584_acq_stop(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai)
{
	bool ok;

	ai->trig = false;
	ok = bus_read8(bus, LC584_MTB + LMTB_SS, &ai->mtb_st) == 0;
	ok = bus_write8(bus, LC584_MCG + MCG_SS, 0x00) == 0 && ok;
	ok = stop_block(bus, r, &ai->stop) == 0 && ok;
	ok = WR_SEQ(bus, acq_clear) == 0 && ok;
	if (!ok)
		return -EIO;
	return ai->stop < r->seglen ? 0 : -ERANGE;
}

static int mtc_idle(struct bus *bus)
{
	return bus_poll8(bus, LC584_MTC428 + MTC428_SCAN, 0x80, 0x00, MTC_POLL_US, NULL);
}

/* count samples through the MTC428 */
static int mtc_scan(struct bus *bus, uint32_t count)
{
	if (m93xx_write_be(bus, LC584_MTC428 + MTC428_SCAN, count, 2) != 0)
		return -EIO;
	return mtc_idle(bus);
}

static int mtc_mode(struct bus *bus, uint8_t mode)
{
	if (bus_write8(bus, LC584_MTC428 + MTC428_MODE, mode) != 0)
		return -EIO;
	return mtc_idle(bus);
}

/*
 * The samples still to go of the count, at least 1 until it has run out: a list that fills up with the last of them leaves
 * a count of 0 with bit 6 set, and the buffer memory still answers with BERR. *busy false with some left: it stands, or has not
 * gone on yet.
 */
static int mtc_left(struct bus *bus, uint32_t *left, bool *busy)
{
	uint8_t v[2];

	if (bus_read8(bus, LC584_MTC428 + MTC428_SCAN, &v[0]) != 0 || bus_read8(bus, LC584_MTC428 + MTC428_SCAN + 1, &v[1]) != 0)
		return -EIO;
	*left = (v[0] & 0x3fu) << 8 | v[1];
	if (*left == 0 && (v[0] & MTC428_SCAN_ON))
		*left = 1;
	*busy = v[0] & 0x80;
	return 0;
}

/* ps from the trigger to the block clock that took it in */
static int64_t to_block(const struct lc584_acq_info *ai)
{
	return (int64_t)ai->it * LC584_IT_PS - PHASE_PS + ((int64_t)ai->rt * 8 - (ai->mrt >> 5)) * PHASE_PS;
}

/* ps from the start of the record to the end of the stop block, not rounded to samples */
static int64_t to_start(const struct lc584_regs *r, const struct lc584_acq_info *ai)
{
	const int32_t skew = r->trig_skew_ps + (r->smart.type == LSM_SLEW ? LC584_SLEW_SKEW_PS : 0) +
	    (r->smart.type == LSM_EDGE && r->hold.events != 0 ? LC584_EVENTS_SKEW_PS : 0) +
	    (r->trig.src < 4 ? r->late[r->trig.src][ilv_set(r)] : r->trig.src == LC584_SRC_LINE ? LC584_PATH_PS :
	    LC584_EXT_SKEW_PS + LC584_PATH_PS - (r->ext.valid ? r->ext.path_ps : LC584_PATH_PS));	/* a shorter path: less late */

	return to_block(ai) - skew + ((int64_t)r->post * LC584_MAM_BLOCK + r->delay) * (int64_t)dig_ps(r) -
	    (int64_t)(latency(r) * lc584_period_ps(r));
}

double lc584_trig_pos(const struct lc584_regs *r, const struct lc584_acq_info *ai)
{
	const int64_t ts = (int64_t)dig_ps(r), t = to_start(r, ai);

	/* the record starts on the sample at or before t */
	return ((double)r->delay + ((double)(t / ts + 1) - (double)t / (double)ts)) * comb_of(r);
}

int lc584_ris_init(struct lc584_ris *q, unsigned bins, unsigned points, unsigned decim, int64_t q0)
{
	unsigned j, c;

	if (bins < 1 || bins > LC584_RIS_BINS || points == 0 || decim == 0)
		return -EINVAL;
	q->bins = bins;
	q->points = points;
	q->decim = decim;
	q->q0 = q0;
	q->need = q->have = 0;
	for (c = 0; c < LC584_RIS_BINS; c++)
		q->err[c] = -1;
	for (j = 0; j < points && j < bins; j++) {
		c = (unsigned)(((q0 + (int64_t)j * decim) % bins + bins) % bins);
		q->need += q->err[c] < 0;
		q->err[c] = 1;
	}
	return 0;
}

static int64_t floor_div(int64_t a, int64_t b)
{
	return a / b - (a % b < 0);
}

uint32_t lc584_ris_rec(const struct lc584_ris *q, int64_t *delay)
{
	/* the trigger comes within a sample of its place; one more on each side */
	const int64_t first = floor_div(q->q0, q->bins) - 2;
	const int64_t last = floor_div(q->q0 + (int64_t)(q->points - 1) * q->decim, q->bins) + 3;

	*delay = -first;
	return last - first + 1 < (int64_t)LC584_ACQ_MIN ? LC584_ACQ_MIN : (uint32_t)(last - first + 1);
}

/* the grid step nearest to the record's sample 0 */
static int64_t ris_step(const struct lc584_ris *q, double pos)
{
	return (int64_t)floor(-pos * q->bins + 0.5);
}

unsigned lc584_ris_class(const struct lc584_ris *q, double pos, float *err)
{
	const int64_t s = ris_step(q, pos);

	*err = (float)fabs(-pos * q->bins - (double)s);
	return (unsigned)(s - floor_div(s, q->bins) * q->bins);
}

unsigned lc584_ris_points(const struct lc584_ris *q, double pos, unsigned *j, unsigned *jstep, uint32_t *i, unsigned *istep)
{
	const int64_t s = ris_step(q, pos);
	unsigned turn = 1;

	while (turn * q->decim % q->bins != 0)		/* after so many points the class comes again */
		turn++;
	for (*j = 0; *j < turn && *j < q->points; ++*j) {
		const int64_t d = q->q0 + (int64_t)*j * q->decim - s;

		if (d % (int64_t)q->bins != 0)
			continue;
		if (d < 0)
			return 0;			/* a record that starts too late: not one of lc584_ris_rec's */
		*i = (uint32_t)(d / q->bins);
		*jstep = turn;
		*istep = turn * q->decim / q->bins;
		return (q->points - *j + turn - 1) / turn;
	}
	return 0;
}

/* the time stamp's unit: 64 periods of the divided clock, whatever ENPP makes of it for the digitizers */
static int64_t stamp_ps(const struct lc584_regs *r)
{
	return (int64_t)div_n(r) * t0_ps(r) * LC584_MAM_BLOCK;
}

int64_t lc584_trig_time(const struct lc584_regs *r, const struct lc584_acq_info *ai)
{
	return (int64_t)ai->ts * stamp_ps(r) - to_block(ai);
}

bool lc584_acq_complete(const struct lc584_regs *r, uint8_t st, bool itmb, uint64_t ns, uint64_t *end_ns)
{
	const uint64_t blocks = r->pre + r->post > 4 ? r->pre + r->post - 1 : 3;
	const uint64_t block = LC584_MAM_BLOCK * dig_ps(r);

	/* no record ends before the blocks it has to take */
	if (!lc584_acq_ended(st) || ns * 1000u < blocks * block) {
		*end_ns = 0;
		return false;
	}
	if (itmb)
		return true;
	if (*end_ns == 0)
		*end_ns = ns;
	return (ns - *end_ns) * 1000u > 2 * block;
}

uint32_t lc584_dig_at(const struct lc584_regs *r, uint32_t s)
{
	return s / comb_of(r) < r->n ? s / comb_of(r) : r->n;
}

/* the lowest and highest codes of the four records */
struct ext {
	int8_t lo[4], hi[4];
};

static void ext_none(struct ext *e)
{
	memset(e->lo, INT8_MAX, sizeof(e->lo));
	memset(e->hi, INT8_MIN, sizeof(e->hi));
}

/* the extremes of the records in the mask recs since they were read last, into each of to[] that is not NULL */
static int mnx_extremes(struct bus *bus, unsigned recs, struct ext *const to[3])
{
	unsigned ch, i;
	uint8_t lo, hi;

	for (ch = 0; ch < 4; ch++) {
		if (!(recs & (1u << ch)))
			continue;
		/* the minimum first: its read ends the search, the maximum is still there */
		if (bus_read8(bus, LC584_MNX(ch) + MNX_MIN, &lo) != 0 || bus_read8(bus, LC584_MNX(ch) + MNX_MAX, &hi) != 0)
			return -EIO;
		for (i = 0; i < 3; i++) {
			if (to[i] == NULL)
				continue;
			to[i]->lo[ch] = (int8_t)lo < to[i]->lo[ch] ? (int8_t)lo : to[i]->lo[ch];
			to[i]->hi[ch] = (int8_t)hi > to[i]->hi[ch] ? (int8_t)hi : to[i]->hi[ch];
		}
	}
	return 0;
}

/* the MNX427s pass the samples on and look for their extremes; Mode bit 7 clears the other registers */
static int mnx_plain(struct bus *bus)
{
	static const struct wr set[] = {
		{ LC584_MNX_ALL + MNX_MODE, 1, 0x80 }, { LC584_MNX_ALL + MNX_MODE, 1, 0x08 },
		{ LC584_MNX_ALL + MNX_COMPUTE, 1, 0x61 },
		{ LC584_MNX_ALL + MNX_MNMX, 1, 0x01 },
	};

	return WR_SEQ(bus, set) == 0 ? 0 : -EIO;
}

/* clear their memories: the counters and the lists of level crossings (mnx427.md §4.1) */
static int mnx_clear(struct bus *bus)
{
	const uint64_t t0 = bus->port->now_ns(bus->port->ctx);
	uint8_t v;

	if (bus_write8(bus, LC584_MNX_ALL + MNX_MODE, 0x03) != 0)
		return -EIO;
	do {
		if (bus_read8(bus, LC584_MTC428 + MTC428_SCAN, &v) != 0)
			return -EIO;
	} while (bus->port->now_ns(bus->port->ctx) - t0 < MNX_CLEAR_NS);
	return 0;
}

/*
 * A full list has stopped the MTC428 (mnx427.md §5.2), and until the rest of its count has gone by, the buffer memory answers
 * the CPU with BERR: every later transfer would fail. It goes on when no list is full, which is an address at 255 and not a
 * mode: so they are cleared, and the MNX427s let the rest pass. The busy bit does not tell the end, it comes late after the
 * command. No reset of the MTC428 here: the MAMs do not count after it until lc584_init() has set them up.
 */
static int mtc_drain(struct bus *bus)
{
	const uint64_t t0 = bus->port->now_ns(bus->port->ctx);
	uint32_t left;
	bool busy;
	int rv;

	if ((rv = mtc_left(bus, &left, &busy)) != 0 || (left == 0 && !busy))
		return rv;
	if ((rv = mnx_clear(bus)) != 0 || (rv = mnx_plain(bus)) != 0 || (rv = mtc_mode(bus, 0x20)) != 0)
		return rv;
	while ((rv = mtc_left(bus, &left, &busy)) == 0 && (left != 0 || busy))
		if (bus->port->now_ns(bus->port->ctx) - t0 > MTC_POLL_US * 1000ull) {
			rv = -ETIMEDOUT;
			break;
		}
	/* the command goes in any case: under it the CPU does not get at the MAMs */
	return mtc_mode(bus, 0x00) != 0 && rv == 0 ? -EIO : rv;
}

/* as mnx_plain(), and they count each code from 0 (mnx427.md §4.2) */
static int mnx_count(struct bus *bus)
{
	static const struct wr set[] = {
		{ LC584_MNX_ALL + MNX_MODE, 1, 0x80 }, { LC584_MNX_ALL + MNX_MODE, 1, 0x0c },
		{ LC584_MNX_ALL + MNX_COMPUTE, 1, 0x73 },
		{ LC584_MNX_ALL + MNX_MNMX, 1, 0x01 },
	};

	return mnx_clear(bus) != 0 || WR_SEQ(bus, set) != 0 ? -EIO : 0;
}

/* a record's counters for the codes lo to hi, added to n[code + 128] */
static int mnx_counts(struct bus *bus, unsigned ch, int lo, int hi, uint32_t *n)
{
	uint16_t h, l;
	int c;

	if (bus_write8(bus, LC584_MNX(ch) + MNX_FORMAT, 0x0b) != 0 ||
	    bus_write8(bus, LC584_MNX(ch) + MNX_MEM_ADR, (uint8_t)lo) != 0)
		return -EIO;
	for (c = lo; c <= hi; c++) {
		if (bus_read16(bus, LC584_MNX(ch) + MNX_MEM, &h) != 0 || bus_read16(bus, LC584_MNX(ch) + MNX_MEM + 2, &l) != 0)
			return -EIO;
		n[c + 128] += (uint32_t)h << 16 | l;
	}
	/* not at 255, where a list of level crossings is full and stops the MTC428 */
	return bus_write8(bus, LC584_MNX(ch) + MNX_MEM_ADR, 0) != 0 ? -EIO : 0;
}

/* count samples into the buffer memory */
static int mtc_store(struct bus *bus, uint32_t count)
{
	uint32_t k;
	int rv = 0;

	for (; rv == 0 && count != 0; count -= k) {
		k = count < MTC428_SCAN_MAX ? count : MTC428_SCAN_MAX;
		rv = mtc_scan(bus, k);
	}
	return rv;
}

/* which records the acquired ones of `inputs` have, input by input */
struct in_recs {
	unsigned n, all;		/* inputs, the mask of their records */
	struct { uint8_t rec[4]; unsigned c; } in[4];
};

static void find_recs(const struct lc584_regs *r, uint8_t inputs, struct in_recs *q)
{
	unsigned k, i;

	q->n = q->all = 0;
	for (k = 0; k < 4; k++) {
		if (!(inputs & (1u << k)) || (q->in[q->n].c = lc584_in_recs(r, (int)k, q->in[q->n].rec)) == 0)
			continue;
		for (i = 0; i < q->in[q->n].c; i++)
			q->all |= 1u << q->in[q->n].rec[i];
		q->n++;
	}
}

/*
 * The record into the buffer memory, in scan counts that end with each column of p and at both ends of h's part. There
 * the MTC428 stands still, and the MNX427s are read and set up for what follows.
 */
static int store_find(struct bus *bus, const struct lc584_regs *r, struct lc584_acq_info *ai, const struct lc584_peaks *p,
    const struct lc584_hist *h)
{
	const uint32_t h0 = h != NULL ? lc584_dig_at(r, h->first) : r->n, h1 = h != NULL ? lc584_dig_at(r, h->first + h->n) : r->n;
	const unsigned count = p != NULL ? p->count : 0;
	struct in_recs pr = { 0 }, hr = { 0 };
	struct ext all, col, part;
	uint32_t at, end;
	unsigned j = 0, k, i;
	int rv = 0;

	if (p != NULL)
		find_recs(r, p->inputs, &pr);
	if (h != NULL) {
		find_recs(r, h->inputs, &hr);
		memset(h->out, 0, hr.n * 256 * sizeof(h->out[0]));
	}
	ext_none(&all);
	ext_none(&col);
	ext_none(&part);
	for (at = 0; rv == 0 && at < r->n; at = end) {
		const bool counting = at >= h0 && at < h1;
		uint32_t column = r->n + 1;

		if (counting && at == h0)
			rv = mnx_count(bus);
		end = counting ? h1 : at < h0 ? h0 : r->n;
		if (j < count) {
			column = lc584_dig_at(r, (j + 1) * p->width);
			end = column < end ? column : end;
		}
		if (rv == 0)
			rv = mtc_store(bus, end - at);
		/* between columns only those that need it; the set-up at an end of the part forgets them all */
		if (rv == 0)
			rv = mnx_extremes(bus, end == h0 || end == h1 || end == r->n ? 0xf : pr.all,
			    (struct ext *[3]){ &all, &col, counting ? &part : NULL });
		if (end == column) {
			for (k = 0; k < pr.n; k++) {
				int8_t *const out = p->out + 2 * (k * count + j);

				out[0] = INT8_MAX;
				out[1] = INT8_MIN;
				for (i = 0; i < pr.in[k].c; i++) {
					out[0] = col.lo[pr.in[k].rec[i]] < out[0] ? col.lo[pr.in[k].rec[i]] : out[0];
					out[1] = col.hi[pr.in[k].rec[i]] > out[1] ? col.hi[pr.in[k].rec[i]] : out[1];
				}
			}
			ext_none(&col);
			j++;
		}
		if (counting && end == h1) {
			for (k = 0; k < hr.n; k++)
				for (i = 0; rv == 0 && i < hr.in[k].c; i++)
					rv = mnx_counts(bus, hr.in[k].rec[i], part.lo[hr.in[k].rec[i]], part.hi[hr.in[k].rec[i]],
					    h->out + 256 * k);
			if (rv == 0)
				rv = mnx_plain(bus);
		}
	}
	memcpy(ai->min, all.lo, sizeof(ai->min));
	memcpy(ai->max, all.hi, sizeof(ai->max));
	return rv;
}

int lc584_acq_transfer(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai)
{
	return lc584_acq_transfer_find(bus, r, ai, NULL, NULL);
}

int lc584_acq_transfer_find(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai, const struct lc584_peaks *p,
    const struct lc584_hist *h)
{
	const uint32_t a = LC584_MAM_ALL(0), b = LC584_MAM_ALL(1);
	uint32_t back, q, k;
	uint16_t w;
	int rv, rs;

	if (r->n == 0 || ai->stop >= r->seglen ||
	    (p != NULL && p->count != 0 && (p->width < comb_of(r) || lc584_dig_at(r, (p->count - 1) * p->width) >= r->n)) ||
	    (h != NULL && lc584_dig_at(r, h->first) >= lc584_dig_at(r, h->first + h->n)))
		return -EINVAL;
	/*
	 * 9.3.0 places the record as for a real trigger: it starts `back` samples before the stop block, and the
	 * readout starts on the block boundary before that. Samples are counted in whole sample periods here.
	 */
	if (ai->trig) {
		const int64_t ts = (int64_t)dig_ps(r);
		const int64_t t = to_start(r, ai);

		if (t < 0 || t / ts + 1 > (int64_t)r->seglen * LC584_MAM_BLOCK)
			return -ERANGE;
		back = (uint32_t)(t / ts) + 1;
		ai->pos = lc584_trig_pos(r, ai);
	} else {
		back = (uint32_t)((int64_t)r->post * LC584_MAM_BLOCK + r->delay - latency(r) / comb_of(r) + 1);
	}
	/* with the trigger any skip count can come up: a whole block instead of 0 (see acq_arm) */
	q = back / LC584_MAM_BLOCK + 1;
	for (rs = (int)ai->stop - (int)q; rs < 0; rs += r->seglen)
		;
	ai->rs = (uint16_t)rs;
	ai->skip = (uint16_t)(q * LC584_MAM_BLOCK - back);

	if (bus_write8(bus, LC584_MTC428 + MTC428_MODE, 0x00) != 0 || mnx_plain(bus) != 0)
		return -EIO;
	/* the MTC428 stores from the buffer address of the last buffer write: channel A, word 0 */
	lc584_window(bus, LC584_WIN_BUF);
	rv = bus_read16(bus, LC584_BUF(0), &w);
	if (rv == 0)
		rv = bus_write16(bus, LC584_BUF(0), w);
	lc584_window(bus, LC584_WIN_REGS);
	if (rv != 0)
		return -EIO;
	{
		/*
		 * The chip of block rs reads from there, the rest of the ring follows as it was recorded (9.3.0's a0264):
		 * the chips take their places first, then the first letter's mark and the start and count of the whole ring
		 * for the next time round
		 */
		const uint32_t start = r->base + ai->rs, sa0 = r->base % LC584_MAM_CHIP;
		const unsigned first = r->base / LC584_MAM_CHIP, last = (r->base + r->seglen - 1u) / LC584_MAM_CHIP;
		const unsigned from = start / LC584_MAM_CHIP;
		const uint32_t end = (r->base + r->seglen - 1u) % LC584_MAM_CHIP + 1;	/* where it ends on the last chip */
		const uint32_t reg[2] = { a, b };

		for (k = 0; k < 2; k++) {
			const uint32_t sa = k == from ? start % LC584_MAM_CHIP : k == first ? sa0 : 0;
			const struct wr chip[] = {
				{ reg[k] + MAM_CS, 1, 0x3d }, { reg[k] + MAM_OA, 1, 0 },
				{ reg[k] + MAM_SA, 2, sa }, { reg[k] + MAM_MD, 2, k == last ? end - sa : MAM_MD_CHAIN },
				{ reg[k] + MAM_CS, 1, 0x06 },
				{ reg[k] + MAM_SR, 1, k == from ? 0x05 : 0x04 }, { reg[k] + MAM_CS, 1, 0x10 },
				{ reg[k] + MAM_SR, 1, k == first ? 0x05 : 0x04 },
			};

			if (WR_SEQ(bus, chip) != 0)
				return -EIO;
		}
		{
			const struct wr ring[] = {
				{ reg[from] + MAM_SA, 2, 0 }, { reg[first] + MAM_SA, 2, sa0 },
				{ reg[last] + MAM_MD, 2, last == first ? end - sa0 : end },
				/* the samples in front of the record go by with the MNX427 gates closed */
				{ LC584_MNX_ALL + MNX_COMPUTE, 1, 0x41 },
				{ LC584_MTC428 + MTC428_HMM, 1, 0xf0 },
			};

			if (WR_SEQ(bus, ring) != 0)
				return -EIO;
		}
	}
	rv = mtc_mode(bus, 0x10);
	if (rv == 0)
		rv = mtc_scan(bus, ai->skip);
	if (rv == 0 && bus_write8(bus, LC584_MNX_ALL + MNX_COMPUTE, 0x61) != 0)
		rv = -EIO;
	if (rv == 0)
		rv = mtc_mode(bus, 0x30);
	if (rv == 0)
		rv = store_find(bus, r, ai, p, h);
	if (rv != 0)
		return rv;
	if (bus_write8(bus, LC584_MNX_ALL + MNX_MODE, 0x88) != 0)
		rv = -EIO;
	return rv;
}

int lc584_acq(struct bus *bus, struct lc584_regs *r, uint32_t n, unsigned wait_ms, m93xx_delay_fn delay, void *darg,
    struct lc584_acq_info *ai)
{
	uint64_t fill_ps;
	int rv;

	rv = lc584_acq_arm(bus, r, n);
	if (rv != 0)
		return rv;
	fill_ps = (uint64_t)r->seglen * LC584_MAM_BLOCK * dig_ps(r);
	delay(darg, (wait_ms != 0 ? wait_ms : LC584_ACQ_WAIT_MS) + (unsigned)((fill_ps + 999999999u) / 1000000000u));
	rv = lc584_acq_stop(bus, r, ai);
	if (rv != 0)
		return rv;
	return lc584_acq_transfer(bus, r, ai);
}

int lc584_rec_read(struct bus *bus, int ch, uint32_t first, int8_t *out, size_t points, unsigned decim, bool stride)
{
	static uint16_t buf[REC_CHUNK];
	uint32_t at, end, k, cnt, a;
	uint16_t stale;
	size_t i = 0;
	int rv, tries;

	if (ch < 0 || ch > 3 || decim == 0 || points == 0 ||
	    (uint64_t)first + (uint64_t)(points - 1) * decim >= LC584_BUF_WORDS)
		return -EINVAL;
	if ((stride || decim == 1) && (uint64_t)first + (uint64_t)points * decim < LC584_BUF_WORDS) {
		/* each read returns the word of the read before it: one past the last point ends it */
		a = LC584_BUF(ch) + 2 * first;
		lc584_window(bus, LC584_WIN_BUF);
		for (tries = 0, rv = -EAGAIN; rv == -EAGAIN && tries < 2; tries++) {
			rv = bus_read16(bus, a, &stale);
			if (rv == 0)
				rv = bus_read_high(bus, a + 2 * decim, 2 * decim, (uint8_t *)out, points);
		}
		lc584_window(bus, LC584_WIN_REGS);
		return rv;
	}
	end = first + (uint32_t)(points - 1) * decim + 1;
	/* whole blocks: a word costs two bus cycles on its own (the read latch), one in a block */
	for (at = first; at < end; at += cnt) {
		cnt = end - at < REC_CHUNK ? end - at : REC_CHUNK;
		if ((rv = lc584_buf_read(bus, ch, at, buf, cnt)) != 0)
			return rv;
		for (k = (decim - (at - first) % decim) % decim; k < cnt; k += decim)
			out[i++] = (int8_t)(buf[k] >> 8);
	}
	return 0;
}

int lc584_in_read(struct bus *bus, const struct lc584_regs *r, int k, uint32_t first, int8_t *out, size_t points,
    unsigned decim, bool stride)
{
	static int8_t part[REC_CHUNK];
	uint8_t rec[4];
	const unsigned c = lc584_in_recs(r, k, rec);
	unsigned turns, j;
	size_t i, n, m;
	int rv;

	if (c == 0 || decim == 0 || points == 0)
		return -EINVAL;
	if (c == 1)
		return lc584_rec_read(bus, rec[0], first, out, points, decim, stride);
	/* point i is sample s = first + i x decim, in record rec[s % c] at s / c: every turns-th point is in the same one */
	for (turns = 1; turns * decim % c != 0; turns *= 2)
		;
	for (j = 0; j < turns && j < points; j++) {
		const uint32_t s = first + j * decim, step = decim * turns / c;

		n = (points - j + turns - 1) / turns;
		if (turns == 1) {
			rv = lc584_rec_read(bus, rec[s % c], s / c, out, points, step, stride && step > 1);
			if (rv != 0)
				return rv;
			break;
		}
		for (i = 0; i < n; i += m) {
			size_t q;

			m = n - i < REC_CHUNK ? n - i : REC_CHUNK;
			rv = lc584_rec_read(bus, rec[s % c], s / c + (uint32_t)i * step, part, m, step, stride && step > 1);
			if (rv != 0)
				return rv;
			for (q = 0; q < m; q++)
				out[j + (i + q) * turns] = part[q];
		}
	}
	return 0;
}

/* a level as the MNX427 takes it: from `up` on above the band, above `mid` above the level, below `down` below the band */
struct xlevel {
	float level;
	int up, mid, down;
};

/* the MNX427s of the records in the mask recs list the crossings of their levels from here on, the others look on */
static int cross_setup(struct bus *bus, unsigned recs, const struct xlevel lv[4])
{
	unsigned ch, n;
	int rv = mtc_mode(bus, 0x00);

	if (rv != 0 || (rv = mnx_clear(bus)) != 0 || (rv = mnx_plain(bus)) != 0)
		return rv;
	for (ch = 0; ch < 4; ch++) {
		const uint32_t a = LC584_MNX(ch);

		if (!(recs & (1u << ch)))
			continue;
		if (bus_write8(bus, a + MNX_MODE, 0x06) != 0)
			return -EIO;
		/* the first of three levels; no code is above 127, so the others are never crossed */
		for (n = 1; n <= 3; n++) {
			const int up = n == 1 ? lv[ch].up : 127, mid = n == 1 ? lv[ch].mid : 127, down = n == 1 ? lv[ch].down : 127;

			if (bus_write8(bus, a + MNX_MNMX, (uint8_t)n) != 0 ||
			    bus_write16(bus, a + MNX_MIN, (uint16_t)((uint8_t)up << 8)) != 0 ||
			    bus_write16(bus, a + MNX_MAX, (uint16_t)((uint8_t)mid << 8)) != 0 ||
			    bus_write8(bus, a + MNX_MNMX, (uint8_t)(n | 4)) != 0 ||
			    bus_write16(bus, a + MNX_MIN, (uint16_t)((uint8_t)down << 8)) != 0 ||
			    bus_write16(bus, a + MNX_MAX, (uint16_t)((uint8_t)mid << 8)) != 0)
				return -EIO;
		}
		if (bus_write8(bus, a + MNX_TRANS, 0x03) != 0 || bus_write8(bus, a + MNX_FORMAT, 0x03) != 0 ||
		    bus_write8(bus, a + MNX_COMPUTE, 0x61) != 0)
			return -EIO;
	}
	return 0;
}

/*
 * The words from `at` on to the MNX427s, count of them. A scan starts at the word written last and leaves out the last
 * one of its count, so each has one more. *full: the list of a record in the mask recs is, and the scan stands before its end.
 */
static int cross_scan(struct bus *bus, uint32_t at, uint32_t count, unsigned recs, bool *full, unsigned *ends)
{
	const uint64_t t0 = bus->port->now_ns(bus->port->ctx);
	uint32_t left;
	uint16_t w;
	unsigned ch;
	uint8_t len;
	bool busy;
	int rv;

	*full = false;

	if ((rv = mtc_mode(bus, 0x00)) != 0 || (rv = lc584_buf_read(bus, 0, at, &w, 1)) != 0)
		return rv;
	lc584_window(bus, LC584_WIN_BUF);
	rv = bus_write16(bus, LC584_BUF(0) + 2 * at, w);
	lc584_window(bus, LC584_WIN_REGS);
	if (rv != 0 || (rv = mtc_mode(bus, 0x20)) != 0 || (rv = mtc_scan(bus, count + 1)) != 0)
		return rv;
	while ((rv = mtc_left(bus, &left, &busy)) == 0 && (left != 0 || busy)) {
		for (ch = 0; ch < 4 && !busy; ch++) {
			if (!(recs & (1u << ch)))
				continue;
			if (bus_read8(bus, LC584_MNX(ch) + MNX_MEM_ADR, &len) != 0)
				return -EIO;
			*full |= len == MNX_LIST;
		}
		if (*full) {
			*ends += left == 1;
			return 0;
		}
		if (bus->port->now_ns(bus->port->ctx) - t0 > MTC_POLL_US * 1000ull)
			return -ETIMEDOUT;
	}
	return rv;
}

/* a channel's list, n entries so far; its address goes back to 0, as at 255 it is full and stops the MTC428 */
static int cross_list(struct bus *bus, unsigned ch, uint32_t *e, unsigned n)
{
	uint16_t h, l;

	if (bus_write8(bus, LC584_MNX(ch) + MNX_MEM_ADR, 0) != 0)
		return -EIO;
	for (; n != 0; n--) {
		if (bus_read16(bus, LC584_MNX(ch) + MNX_MEM, &h) != 0 || bus_read16(bus, LC584_MNX(ch) + MNX_MEM + 2, &l) != 0)
			return -EIO;
		*e++ = (uint32_t)h << 16 | l;
	}
	return bus_write8(bus, LC584_MNX(ch) + MNX_MEM_ADR, 0) != 0 ? -EIO : 0;
}

/*
 * The side on which a record leaves the band first: 1 above, -1 below, 0 not at all. The MNX427 takes the start as below,
 * so its first crossing upwards is none if it is 1. Mostly the first sample tells; a slow signal gets longer and longer steps.
 */
static int cross_side(struct bus *bus, int ch, uint32_t at, uint32_t end, const struct xlevel *lv, int *side)
{
	uint32_t step;
	uint16_t w;
	unsigned i;

	for (step = 1; at < end; step *= 16)
		for (i = 0; i < 64 && at < end; i++, at += step) {
			if (lc584_buf_read(bus, ch, at, &w, 1) != 0)
				return -EIO;
			*side = (int8_t)(w >> 8) >= lv->up ? 1 : (int8_t)(w >> 8) < lv->down ? -1 : 0;
			if (*side != 0)
				return 0;
		}
	*side = 0;
	return 0;
}

/*
 * Where an input crosses its level between sample p - 1 and p of its first digitizer: 1 and the place, 0 if it does not in
 * this direction, or an error.
 */
static int cross_place(struct bus *bus, const uint8_t *rec, unsigned c, uint32_t p, float level, bool up, uint32_t *at)
{
	uint16_t w[2];
	float y[5];
	unsigned j;

	for (j = 0; j < c; j++) {
		if (lc584_buf_read(bus, rec[j], p - 1, w, j == 0 ? 2 : 1) != 0)
			return -EIO;
		y[j] = (int8_t)(w[0] >> 8);
		if (j == 0)
			y[c] = (int8_t)(w[1] >> 8);
	}
	for (j = c; j > 0; j--)
		if ((y[j] >= level) == up && (y[j - 1] >= level) != up) {
			const float f = (level - y[j - 1]) / (y[j] - y[j - 1]);

			*at = (((p - 1) * c + j - 1) * LC584_CROSS_FRAC + (uint32_t)(f * LC584_CROSS_FRAC + 0.5f)) |
			    (up ? LC584_CROSS_UP : 0);
			return 1;
		}
	return 0;
}

int lc584_crossings(struct bus *bus, const struct lc584_regs *r, struct lc584_cross *x)
{
	static const struct wr off[] = {
		{ LC584_MNX_ALL + MNX_TRANS, 1, 0x00 }, { LC584_MNX_ALL + MNX_FORMAT, 1, 0x00 },
		{ LC584_MNX_ALL + MNX_MODE, 1, 0x88 },
	};
	static uint32_t list[4][MNX_LIST];		/* by input */
	const uint32_t h0 = lc584_dig_at(r, x->first), h1 = lc584_dig_at(r, x->first + x->n);
	const unsigned want = x->max + 2;		/* the first one or two may be none */
	struct xlevel lv[4];				/* by record */
	uint8_t rec[4][4], in[4] = { 0 }, len;
	unsigned c[4], n[4] = { 0 }, active = 0, all, ch, k, i, most;
	uint32_t at, count;
	bool full;
	int rv = 0, side;

	x->scans = x->again = x->ends = x->odd = 0;
	memset(x->count, 0, sizeof(x->count));
	if (h1 < h0 + 2 || x->max == 0 || x->max > LC584_CROSS_MAX)
		return -EINVAL;
	for (k = 0; k < 4; k++) {
		const float half = x->hyst[k] / 2;
		struct xlevel v = { x->level[k], 0, 0, 0 };

		if (!(x->inputs & (1u << k)) || (c[k] = lc584_in_recs(r, (int)k, rec[k])) == 0 || !(half >= 0) ||
		    !(v.level > -128 && v.level + half <= 127))
			continue;			/* never crossed */
		v.up = (int)ceilf(v.level + half);
		v.mid = (int)ceilf(v.level) - 1;
		v.up = v.up > v.mid ? v.up : v.mid + 1;
		v.down = v.level - half > -128 ? (int)ceilf(v.level - half) : -128;
		lv[rec[k][0]] = v;
		in[rec[k][0]] = (uint8_t)k;
		active |= 1u << rec[k][0];
	}
	all = active;
	while (rv == 0 && active != 0) {
		if ((rv = cross_setup(bus, active, lv)) != 0)
			break;
		for (at = h0, count = 256; rv == 0 && active != 0; ) {
			count = count < h1 - at ? count : h1 - at;
			count = count < MTC428_SCAN_MAX ? count : MTC428_SCAN_MAX - 1;
			if ((rv = cross_scan(bus, at, count, active, &full, &x->ends)) != 0)
				break;
			x->scans++;
			at += count;
			if (full && (rv = mtc_mode(bus, 0x00)) != 0)
				break;
			/* a list that has enough, or is full, or all there is */
			for (most = ch = 0; rv == 0 && ch < 4; ch++) {
				if (!(active & (1u << ch)))
					continue;
				if (bus_read8(bus, LC584_MNX(ch) + MNX_MEM_ADR, &len) != 0) {
					rv = -EIO;
				} else if (len == MNX_LIST || (!full && (len >= want || at >= h1))) {
					n[ch] = len;
					rv = cross_list(bus, ch, list[in[ch]], len);
					active &= ~(1u << ch);
					/* it need not stop the others */
					if (rv == 0 && (bus_write8(bus, LC584_MNX(ch) + MNX_MODE, 0x80) != 0 ||
					    bus_write8(bus, LC584_MNX(ch) + MNX_MODE, 0x08) != 0 ||
					    bus_write8(bus, LC584_MNX(ch) + MNX_COMPUTE, 0x61) != 0 ||
					    bus_write8(bus, LC584_MNX(ch) + MNX_MNMX, 0x01) != 0))
						rv = -EIO;
				} else if (len > most) {
					most = len;
				}
			}
			if (rv == 0 && full) {
				rv = mtc_drain(bus);	/* and the others start again */
				x->again += active != 0;
				break;
			}
			/* half of what fills the fullest list, as things went so far */
			count = most == 0 ? 4 * count : (uint32_t)((uint64_t)(at - h0) * (MNX_LIST - most) / (2 * most)) + 16;
		}
	}
	/* whatever has happened, the next transfer finds them as ever */
	side = mtc_drain(bus);
	rv = rv != 0 ? rv : side;
	side = mtc_mode(bus, 0x00);
	rv = rv != 0 ? rv : side;
	side = mnx_plain(bus) != 0 || WR_SEQ(bus, off) != 0 ? -EIO : 0;
	rv = rv != 0 ? rv : side;
	if (rv != 0)
		return rv;
	for (ch = 0; ch < 4; ch++) {
		if (!(all & (1u << ch)))
			continue;
		k = in[ch];
		if ((rv = cross_side(bus, (int)ch, h0, h1, &lv[ch], &side)) != 0)
			return rv;
		for (i = 0; i < n[ch] && x->count[k] < x->max; i++) {
			const uint32_t e = list[k][i], s = e & 0x03ffffffu;
			const bool up = e >> 31;

			if (s == 0 || ((e >> 29) & 3) == ((e >> 27) & 3))
				continue;		/* an empty one that can come first */
			if (side > 0) {
				side = 0;		/* the start, not a crossing */
				continue;
			}
			/* s counts from 1; sample 1 is the first of the part, and nothing is known before it */
			rv = s == 1 ? 0 : cross_place(bus, rec[k], c[k], h0 + s - 1, lv[ch].level, up, &x->at[k][x->count[k]]);
			if (rv < 0)
				return rv;
			if (rv == 0)
				x->odd++;
			else
				x->count[k]++;
		}
	}
	return 0;
}

bool lc584_edge(const int8_t *s, uint32_t from, uint32_t to, float level, float hyst, bool falling, double *pos)
{
	/* a falling edge is a rising one of the negated trace */
	const float sign = falling ? -1.0f : 1.0f, lvl = sign * level;
	bool armed = false;
	float v, prev = 0;
	uint32_t i;

	for (i = 0; i < to; i++, prev = v) {
		v = sign * s[i];
		if (v <= lvl - hyst) {
			armed = true;
		} else if (armed && v >= lvl) {
			armed = false;
			if (i != 0 && i - 1 >= from) {	/* the crossing is between i - 1 and i, prev < lvl */
				*pos = (double)(i - 1) + (double)((lvl - prev) / (v - prev));
				return true;
			}
		}
	}
	return false;
}

uint32_t lc584_fe_word(int k, int range, enum m93xx_coupling cpl, uint32_t bwl)
{
	int i = range - M93_RANGE_MIN;		/* 0 = 2 mV/div */
	uint32_t w = LFE_OUT(k) | (cpl == CPL_AC1M ? 0 : LFE_DC) | (bwl & (LFE_BWL_200M | LFE_BWL_25M));

	if (cpl == CPL_DC1M || cpl == CPL_AC1M)		/* 100 mV and 1 V switch the attenuator */
		w |= LFE_ATT50_NONE | LFE_HZ | (i < 5 ? LFE_ATT1M_1 : i < 8 ? LFE_ATT1M_10 : LFE_ATT1M_100);
	else
		w |= LFE_CLAMP | LFE_ATT1M_100 | (cpl == CPL_GND ? LFE_ATT50_NONE : LFE_LZ | (i < 5 ? LFE_ATT50_1 : LFE_ATT50_10));
	w |= i == 0 ? LFE_GAIN_X5 : i == 1 ? LFE_GAIN_X2 : 0;
	return w;
}

/* the front end of input k to path range (lc584_fe_word) with the entry v: the V/div vdiv */
static int vert_apply(struct bus *bus, struct lc584_regs *r, int k, int range, const struct lc584_vcal *v, double vdiv,
    enum m93xx_coupling cpl, float offset_div, uint32_t bwl, m93xx_delay_fn delay, void *darg)
{
	uint32_t w;
	uint16_t off;
	float code;
	int rv;

	w = lc584_fe_word(k, range, cpl, bwl);
	if (((w ^ r->fe[k]) & ~(LFE_TRIG | LFE_OUTS)) != 0 && (rv = lc584_fe_set(bus, r, k, w, delay, darg)) != 0)
		return rv;
	code = (float)v->zero + offset_div * v->per_div;
	off = (uint16_t)(code < 0 ? 0 : code > (float)LDAC_CODE_MAX ? LDAC_CODE_MAX : code + 0.5f);
	if ((rv = lc584_dac(bus, LC584_SER_DAC(k), LDAC_GAIN(k), v->gain)) != 0 ||
	    (rv = lc584_dac(bus, LC584_SER_DAC(k), LDAC_OFFSET(k), off)) != 0)
		return rv;
	r->range[k] = (uint8_t)(range <= M93_RANGE_MAX ? range : M93_RANGE_MAX);
	r->vdiv[k] = (float)vdiv;
	r->cpl[k] = (uint8_t)cpl;
	r->overload &= (uint8_t)~(1u << k);
	r->gain[k] = v->gain;
	r->offset[k] = off;
	r->offset_div[k] = v->per_div != 0 ? ((float)off - (float)v->zero) / v->per_div : 0;
	return 0;
}

int lc584_vert_set(struct bus *bus, struct lc584_regs *r, int k, int range, enum m93xx_coupling cpl, float offset_div,
    uint32_t bwl, m93xx_delay_fn delay, void *darg)
{
	if (k < 0 || k > 3 || range < M93_RANGE_MIN || range > M93_RANGE_MAX || (cpl != CPL_DC1M && cpl != CPL_AC1M) ||
	    (bwl & ~(LFE_BWL_200M | LFE_BWL_25M)) != 0)
		return -EINVAL;
	if (!r->vcal[k][range - M93_RANGE_MIN].valid)
		return -ENODATA;
	return vert_apply(bus, r, k, range, &r->vcal[k][range - M93_RANGE_MIN], m93xx_range_vdiv(range), cpl, offset_div,
	    bwl, delay, darg);
}

/* the 1-2-5 values from 2 mV, and 10 V after the table's 5 V */
static double vdiv_of(int i)
{
	static const double v[] = { 1, 2, 5 };
	int e = (i + 1) / 3 - 3;	/* 2 mV = 2e-3 */
	double p = 1;

	for (; e < 0; e++)
		p /= 10;
	for (; e > 0; e--)
		p *= 10;
	return v[(i + 1) % 3] * p;
}

/* the monotone cubic (Fritsch and Carlson) through n knots: the slope at knot i */
static double var_slope(const struct lc584_var_knot *k, unsigned n, unsigned i)
{
	double d0, d1, h0, h1, w0, w1;

	if (n < 2)
		return 0;
	if (i == 0)
		return (k[1].ln_s - k[0].ln_s) / (k[1].code - k[0].code);
	if (i == n - 1)
		return (k[n - 1].ln_s - k[n - 2].ln_s) / (k[n - 1].code - k[n - 2].code);
	h0 = k[i].code - k[i - 1].code;
	h1 = k[i + 1].code - k[i].code;
	d0 = (k[i].ln_s - k[i - 1].ln_s) / h0;
	d1 = (k[i + 1].ln_s - k[i].ln_s) / h1;
	if (d0 <= 0 || d1 <= 0)
		return 0;
	w0 = 2 * h1 + h0;
	w1 = h1 + 2 * h0;
	return (w0 + w1) / (w0 / d0 + w1 / d1);
}

/* ln s at code c between knots i and i + 1 */
static double var_ln_s(const struct lc584_var_knot *k, unsigned n, unsigned i, double c)
{
	const double h = k[i + 1].code - k[i].code, t = (c - k[i].code) / h, t2 = t * t, t3 = t2 * t;

	return (2 * t3 - 3 * t2 + 1) * k[i].ln_s + (t3 - 2 * t2 + t) * h * var_slope(k, n, i) +
	    (3 * t2 - 2 * t3) * k[i + 1].ln_s + (t3 - t2) * h * var_slope(k, n, i + 1);
}

/* the 1 Mohm path's offset DAC for 0 V at a gain code: straight lines between the knots, and on beyond them */
static double var_zero(const struct lc584_var_knot *k, unsigned n, double code)
{
	unsigned i;

	for (i = 0; i + 2 < n && k[i + 1].code < code; i++)
		;
	return k[i].zero + (code - k[i].code) / (k[i + 1].code - k[i].code) * (k[i + 1].zero - k[i].zero);
}

static uint16_t zero_code(double zero)
{
	return (uint16_t)lround(zero < 0 ? 0 : zero > LDAC_CODE_MAX ? LDAC_CODE_MAX : zero);
}

/* the 1 Mohm path's entry v, at /1, for the 50 ohm path: shift 0 = /1, else lz->shift[shift - 1] */
static int lz_point(const struct lc584_regs *r, int k, int step, double zero, int shift, struct lc584_vcal *v)
{
	const struct lc584_lz *lz = &r->lz[k];

	zero = lz->zero[step] + lz->slope[step] * zero + (shift != 0 ? lz->shift[shift - 1] : 0) +
	    (r->zset[k][1] ? r->zshift[k][1] : 0);
	if (!(zero >= 0 && zero <= LDAC_CODE_MAX))
		return -ENODATA;
	v->zero = (uint16_t)lround(zero);
	v->per_div /= lz->kappa;
	return 0;
}

int lc584_var_point(const struct lc584_regs *r, int k, double vdiv, enum m93xx_coupling cpl, int *range,
    struct lc584_vcal *out)
{
	const struct lc584_var *v;
	const struct lc584_lz *lz;
	const struct lc584_var_knot *kn;
	const bool lowz = cpl == CPL_DC50;
	double ln_s, lo, hi, mid, t, zero, kappa, att;
	unsigned n, i;
	int j, step;

	if (k < 0 || k > 3 || !(vdiv >= LC584_VDIV_MIN * 0.9999 && vdiv <= (lowz ? LC584_VDIV_MAX_50 : LC584_VDIV_MAX) * 1.0001))
		return -EINVAL;
	/* the table's setting at or below: its path; a value of the table its entry */
	for (j = 0; j + 1 <= LC584_RANGES && vdiv_of(j + 1) <= vdiv * 1.0001; j++)
		;
	*range = M93_RANGE_MIN + j;
	v = &r->var[k];
	lz = &r->lz[k];
	step = j == 0 ? 2 : j == 1 ? 1 : 0;			/* x5, x2, x1: lc584_fe_word */
	n = v->n[step];
	kn = v->k[step];
	if ((lowz || cpl == CPL_GND) && (!(lz->att[0] > 0) || n < 2))
		return -ENODATA;
	if (!lowz && fabs(vdiv / vdiv_of(j) - 1) < 1e-4 && j < LC584_RANGES) {
		if (!r->vcal[k][j].valid)
			return -ENODATA;
		*out = r->vcal[k][j];
		if (cpl == CPL_GND)
			return lz_point(r, k, step, var_zero(kn, n, out->gain), 2, out);
		if (r->zset[k][0] && n >= 2)		/* the shift is from the knots' zeros, not from this table's */
			out->zero = zero_code(var_zero(kn, n, out->gain) + r->zshift[k][0]);
		return 0;
	}
	/* /1 below 100 mV, /10 below 1 V; at 50 ohm to the end */
	att = lowz ? lz->att[j >= 5] : j < 5 ? 1 : j < 8 ? v->att[0] : v->att[1];
	if (n < 2 || !(att > 0))
		return -ENODATA;
	ln_s = log(LC584_COUNTS_PER_DIV * att / vdiv);
	if (ln_s < kn[0].ln_s || ln_s > kn[n - 1].ln_s) {
		/* the 50 ohm path is some % off the 1 Mohm one, whose table's ends may be the last knots: straight on from them */
		const unsigned e = ln_s < kn[0].ln_s ? 0 : n - 1;

		mid = kn[e].code + (ln_s - kn[e].ln_s) / var_slope(kn, n, e);
		if (!lowz || !(fabs(ln_s - kn[e].ln_s) < 0.1 && mid >= 0 && mid <= LDAC_CODE_MAX))
			return -ENODATA;
		i = e == 0 ? 0 : n - 2;
	} else {
		for (i = 0; i + 2 < n && kn[i + 1].ln_s < ln_s; i++)
			;
		/* the code of that sensitivity between knots i and i + 1: the cubic rises there, so by halves */
		lo = kn[i].code;
		hi = kn[i + 1].code;
		for (int b = 0; b < 40; b++) {
			mid = (lo + hi) / 2;
			if (var_ln_s(kn, n, i, mid) < ln_s)
				lo = mid;
			else
				hi = mid;
		}
		mid = (lo + hi) / 2;
	}
	t = (mid - kn[i].code) / (kn[i + 1].code - kn[i].code);
	zero = var_zero(kn, n, mid);
	kappa = kn[i].kappa + t * (kn[i + 1].kappa - kn[i].kappa);
	out->gain = (uint16_t)lround(mid);
	out->zero = zero_code(zero + (r->zset[k][0] ? r->zshift[k][0] : 0));
	out->per_div = (float)(LC584_COUNTS_PER_DIV / (kappa * exp(ln_s)));
	out->valid = true;
	return lowz || cpl == CPL_GND ? lz_point(r, k, step, zero, !lowz ? 2 : j >= 5, out) : 0;
}

int lc584_lz_set(struct lc584_regs *r, int k, const struct lc584_lz *lz)
{
	unsigned i;

	if (k < 0 || k > 3 || !(lz->att[0] > 0.8f && lz->att[0] < 1.25f && lz->att[1] > 8 && lz->att[1] < 12.5f) ||
	    !(lz->kappa < -0.5f && lz->kappa > -2))
		return -EINVAL;
	for (i = 0; i < 3; i++)
		if (!(fabsf(lz->zero[i]) <= 40000 && fabsf(lz->slope[i]) <= 2))
			return -EINVAL;
	if (!(fabsf(lz->shift[0]) <= 4000 && fabsf(lz->shift[1]) <= 4000))
		return -EINVAL;
	r->lz[k] = *lz;
	r->zset[k][1] = false;
	return 0;
}

unsigned lc584_overload_poll(struct bus *bus, const struct lc584_regs *r)
{
	unsigned k, on = 0;
	uint8_t st[2];

	for (k = 0; k < 4; k++)
		on |= r->fe[k] & LFE_LZ ? 1u << k : 0;
	on |= r->ext.ohm50 ? LC584_OVL_EXT : 0;
	if (on == 0)
		return 0;
	bus_serial(bus, LC584_SER_SDROV, NULL, st, 16, SER_STROBE_BEFORE | SER_END);
	return st[0] & on;
}

int lc584_overload_ground(struct bus *bus, struct lc584_regs *r, unsigned inputs, m93xx_delay_fn delay, void *darg)
{
	int k, rv = 0, e;

	for (k = 0; k < 4; k++) {
		if (!(inputs & (1u << k)))
			continue;
		e = r->vdiv[k] > 0 ? lc584_vert_var(bus, r, k, (double)r->vdiv[k], CPL_GND, r->offset_div[k],
		    r->fe[k] & (LFE_BWL_200M | LFE_BWL_25M), delay, darg) : -ENODATA;
		if (e != 0 && (r->fe[k] & LFE_LZ) != 0) {
			/* set by hand, without calibration: the word alone */
			lc584_fe_set(bus, r, k, (r->fe[k] & ~(LFE_LZ | LFE_ATT50_NONE)) | LFE_ATT50_NONE, delay, darg);
			r->cpl[k] = CPL_GND;
		}
		r->overload |= (uint8_t)(1u << k);
		rv = rv != 0 ? rv : e;
	}
	if (inputs & LC584_OVL_EXT) {
		lc584_ext_set(bus, r, r->ext.div5, false);
		r->overload |= LC584_OVL_EXT;
	}
	return rv;
}

#define ZERO_SAMPLES	512u
#define ZERO_PASSES	40		/* some 4 ms each */
#define ZERO_NEAR	16		/* counts off the middle that need no other DAC code */

/* the inputs' mean levels, counts */
static int zero_means(struct bus *bus, struct lc584_regs *r, unsigned inputs, double mean[4], m93xx_delay_fn delay, void *darg)
{
	static int8_t s[ZERO_SAMPLES];
	struct lc584_acq_info ai;
	unsigned i;
	int k, sum, rv;

	if ((rv = lc584_acq(bus, r, ZERO_SAMPLES, 1, delay, darg, &ai)) != 0)
		return rv;
	for (k = 0; k < 4; k++) {
		if (!(inputs & (1u << k)))
			continue;
		if ((rv = lc584_in_read(bus, r, k, 0, s, ZERO_SAMPLES, 1, false)) != 0)
			return rv;
		for (i = 0, sum = 0; i < ZERO_SAMPLES; i++)
			sum += s[i];
		mean[k] = (double)sum / ZERO_SAMPLES;
	}
	return 0;
}

void lc584_zero_clear(struct lc584_regs *r)
{
	memset(r->zset, 0, sizeof(r->zset));
}

int lc584_zero_run(struct bus *bus, struct lc584_regs *r, unsigned inputs, m93xx_delay_fn delay, void *darg, unsigned *done)
{
	static const uint16_t gains[] = { 0x2000, 0x2c00, 0x3000 };	/* the first one finds it, the others count */
	const uint32_t div_n = r->div_n;
	const bool over8 = r->over8;
	const uint8_t overload = r->overload;
	double table[4], shift[4] = { 0 }, sum[4] = { 0 }, per[4], mean[4], next;
	uint32_t old[4], w;
	unsigned g, pass, far, miss = 0;
	uint16_t off[4];
	uint8_t recs[4];
	int k, path[4], rv = 0, e;

	*done = 0;
	for (k = 0; k < 4; k++) {
		path[k] = r->fe[k] & LFE_HZ ? 0 : 1;
		if (!(r->vdiv[k] > 0) || r->var[k].n[2] < 2 || (path[k] == 1 && !(r->lz[k].att[0] > 0)) ||
		    lc584_in_recs(r, k, recs) == 0)
			inputs &= ~(1u << k);
	}
	inputs &= 0xf;
	if (inputs == 0)
		return -ENODATA;
	if (lc584_period_ps(r) > LC584_SAMPLE_PS)
		lc584_period_set(r, LC584_SAMPLE_PS);
	memcpy(old, r->fe, sizeof(old));
	for (k = 0; k < 4 && rv == 0; k++) {
		if (!(inputs & (1u << k)))
			continue;
		/* on the 1 Mohm path only the clamp's relay moves: the coupling capacitor keeps its charge */
		w = (old[k] & ~(LFE_GAIN_X5 | LFE_GAIN_X2)) | LFE_GAIN_X5 | LFE_CLAMP;
		if (path[k] == 1)
			w = (w & ~(LFE_LZ | LFE_ATT50_NONE)) | LFE_ATT50_NONE;
		rv = lc584_fe_set(bus, r, k, w, delay, darg);
	}
	delay(darg, LFE_RELAY_MS);
	for (g = 0; g < sizeof(gains) / sizeof(gains[0]) && rv == 0; g++) {
		for (k = 0; k < 4 && rv == 0; k++) {
			const struct lc584_var_knot *kn = r->var[k].k[2];
			const struct lc584_lz *lz = &r->lz[k];
			const unsigned n = r->var[k].n[2];
			unsigned i;

			if (!(inputs & (1u << k)))
				continue;
			for (i = 0; i + 2 < n && kn[i + 1].code < gains[g]; i++)
				;
			table[k] = var_zero(kn, n, gains[g]);
			per[k] = (double)kn[i].kappa * exp(var_ln_s(kn, n, i, gains[g]));
			if (path[k] == 1) {
				table[k] = lz->zero[2] + lz->slope[2] * table[k] + lz->shift[1];
				per[k] *= lz->kappa;
			}
			off[k] = zero_code(table[k] + shift[k]);
			rv = lc584_dac(bus, LC584_SER_DAC(k), LDAC_GAIN(k), gains[g]);
		}
		/*
		 * Until every input has been near the middle twice running with the same result, and has not left it since: the relays and
		 * sample-and-holds need their time. Each by itself: noise of a code keeps four from doing it in the same pass.
		 */
		for (pass = 0, far = inputs; far != 0 && pass < ZERO_PASSES && rv == 0; pass++) {
			for (k = 0; k < 4 && rv == 0; k++)
				if (inputs & (1u << k))
					rv = lc584_dac(bus, LC584_SER_DAC(k), LDAC_OFFSET(k), off[k]);
			delay(darg, 1);
			if (rv != 0 || (rv = zero_means(bus, r, inputs, mean, delay, darg)) != 0)
				break;
			for (k = 0; k < 4; k++) {
				if (!(inputs & (1u << k)))
					continue;
				/* off the screen the level is not known: further */
				next = off[k] - (fabs(mean[k]) > 100 ? 1.5 : 1) * mean[k] / per[k] - table[k];
				if (fabs(mean[k]) > ZERO_NEAR) {
					far |= 1u << k;
					off[k] = zero_code(table[k] + next);
				} else if (pass != 0 && fabs(next - shift[k]) <= 1) {
					far &= ~(1u << k);
				}
				shift[k] = next;
			}
		}
		miss |= far;
		for (k = 0; k < 4; k++)
			sum[k] += g != 0 ? shift[k] : 0;
	}
	for (k = 0; k < 4 && rv == 0; k++) {
		if (!(inputs & (1u << k)))
			continue;
		sum[k] /= sizeof(gains) / sizeof(gains[0]) - 1;
		if ((miss & (1u << k)) || !(fabs(sum[k]) <= LC584_ZSHIFT_MAX)) {
			miss |= 1u << k;
			continue;
		}
		r->zshift[k][path[k]] = (float)sum[k];
		r->zset[k][path[k]] = true;
		*done |= 1u << k;
	}
	r->div_n = div_n;
	r->over8 = over8;
	for (k = 0; k < 4; k++) {
		if (!(inputs & (1u << k)))
			continue;
		e = lc584_vert_var(bus, r, k, (double)r->vdiv[k], r->cpl[k], r->offset_div[k],
		    old[k] & (LFE_BWL_200M | LFE_BWL_25M), delay, darg);
		if (e != 0) {
			lc584_fe_set(bus, r, k, old[k], delay, darg);
			lc584_dac(bus, LC584_SER_DAC(k), LDAC_GAIN(k), r->gain[k]);
			lc584_dac(bus, LC584_SER_DAC(k), LDAC_OFFSET(k), r->offset[k]);
			rv = rv != 0 ? rv : e;
		}
	}
	r->overload = overload;
	delay(darg, LFE_RELAY_MS);
	return rv != 0 ? rv : miss != 0 ? -ERANGE : 0;
}

double lc584_zero_wait(const struct lc584_zero_plan *z, float per_div)
{
	const double left = LC584_ZERO_LIMIT * fabs((double)per_div);
	double w = fmin(2 * (double)z->gap_s, LC584_ZERO_MAX_S);

	if (!z->set || z->miss)
		return z->tried ? LC584_ZERO_MIN_S : 0;
	if (left > 0 && (double)z->rate * w > left)
		w = left / (double)z->rate;
	return fmax(w, LC584_ZERO_MIN_S);
}

bool lc584_zero_due(const struct lc584_zero_plan *z, double now_s, float temp, float per_div)
{
	const double age = now_s - z->try_s;

	if (z->tried && age < LC584_ZERO_MIN_S)
		return false;
	return age >= lc584_zero_wait(z, per_div) || !z->tried || fabs((double)temp - (double)z->temp) >= LC584_ZERO_TEMP;
}

void lc584_zero_took(struct lc584_zero_plan *z, double now_s, float temp, bool found, float shift)
{
	const double dt = now_s - z->ref_s, moved = fabs((double)shift - (double)z->ref);

	z->tried = true;
	z->try_s = now_s;
	z->miss = !found;
	if (!found)
		return;
	z->temp = temp;
	if (!z->set) {
		z->set = true;
		z->rate = 0;
		z->gap_s = LC584_ZERO_MIN_S / 2;		/* the second one a minute later */
	} else if (dt < LC584_ZERO_MIN_S || (dt < (double)z->gap_s / 2 && moved < 2)) {
		return;			/* so soon it is only the runs' noise, some 0.7 codes: the drift counts on from the one before */
	} else {
		z->rate = (float)(moved / dt);
		z->gap_s = (float)dt;
	}
	z->ref = shift;
	z->ref_s = now_s;
}

enum lc584_probe lc584_probe_code(uint8_t v)
{
	/* the lower ends of the windows; where two overlap 9.3.0 takes the first */
	static const uint8_t from[LPR_CODES] = { 242, 204, 173, 140, 118, 99, 87, 70, 57, 45, 39, 30, 26, 15, 6, 0 };
	int c;

	for (c = 0; v < from[c]; c++)
		;
	return (enum lc584_probe)c;
}

int lc584_vert_var(struct bus *bus, struct lc584_regs *r, int k, double vdiv, enum m93xx_coupling cpl, float offset_div,
    uint32_t bwl, m93xx_delay_fn delay, void *darg)
{
	struct lc584_vcal v;
	int range, rv;

	if ((bwl & ~(LFE_BWL_200M | LFE_BWL_25M)) != 0)
		return -EINVAL;
	rv = lc584_var_point(r, k, vdiv, cpl, &range, &v);
	if (rv != 0)
		return rv;
	return vert_apply(bus, r, k, range, &v, vdiv, cpl, offset_div, bwl, delay, darg);
}

int lc584_var_att(struct lc584_regs *r, int k, double a10, double a100)
{
	if (k < 0 || k > 3 || !(a10 > 1 && a100 > a10))
		return -EINVAL;
	memset(&r->var[k], 0, sizeof(r->var[k]));
	r->var[k].att[0] = (float)a10;
	r->var[k].att[1] = (float)a100;
	return 0;
}

int lc584_var_add(struct lc584_regs *r, int k, int step, unsigned code, double s, double zero, double kappa)
{
	const int i = step == 1 ? 0 : step == 2 ? 1 : step == 5 ? 2 : -1;
	struct lc584_var *v;
	struct lc584_var_knot *last;

	if (k < 0 || k > 3 || i < 0 || code > LDAC_CODE_MAX || !(s > 0) || !(zero >= 0 && zero <= LDAC_CODE_MAX) ||
	    !(kappa < 0))
		return -EINVAL;
	v = &r->var[k];
	if (v->n[i] >= LC584_VAR_KNOTS)
		return -ENOSPC;
	last = v->n[i] ? &v->k[i][v->n[i] - 1] : NULL;
	if (last != NULL && (code <= last->code || log(s) <= last->ln_s))
		return -EINVAL;
	v->k[i][v->n[i]++] = (struct lc584_var_knot){ (uint16_t)code, (float)log(s), (float)zero, (float)kappa };
	return 0;
}

#define CAL_HEAD	8u

static uint32_t cal_sum(const uint8_t *b, unsigned n)
{
	uint32_t s = 0;

	while (n-- != 0)
		s += *b++;
	return s;
}

int lc584_cal_pack(const struct lc584_regs *r, uint8_t *buf, unsigned len)
{
	unsigned n = CAL_HEAD + sizeof(r->vcal) + sizeof(r->trim) + sizeof(r->var), at = n;
	uint32_t s;

	n += sizeof(r->ilv) + sizeof(r->ref_gain) + sizeof(r->ref_offset) + sizeof(r->level) + sizeof(r->lz) + sizeof(r->late);
	if (len < n + 4)
		return -ENOSPC;
	memcpy(buf, "L584", 4);
	buf[4] = LC584_CAL_VERSION;
	buf[5] = 0;
	buf[6] = (uint8_t)((n - CAL_HEAD) >> 8);
	buf[7] = (uint8_t)(n - CAL_HEAD);
	memcpy(buf + CAL_HEAD, r->vcal, sizeof(r->vcal));
	memcpy(buf + CAL_HEAD + sizeof(r->vcal), r->trim, sizeof(r->trim));
	memcpy(buf + CAL_HEAD + sizeof(r->vcal) + sizeof(r->trim), r->var, sizeof(r->var));
	memcpy(buf + at, r->ilv, sizeof(r->ilv));
	memcpy(buf + at + sizeof(r->ilv), r->ref_gain, sizeof(r->ref_gain));
	memcpy(buf + at + sizeof(r->ilv) + sizeof(r->ref_gain), r->ref_offset, sizeof(r->ref_offset));
	memcpy(buf + n - sizeof(r->late) - sizeof(r->lz) - sizeof(r->level), r->level, sizeof(r->level));
	memcpy(buf + n - sizeof(r->late) - sizeof(r->lz), r->lz, sizeof(r->lz));
	memcpy(buf + n - sizeof(r->late), r->late, sizeof(r->late));
	s = cal_sum(buf, n);
	buf[n] = (uint8_t)(s >> 24);
	buf[n + 1] = (uint8_t)(s >> 16);
	buf[n + 2] = (uint8_t)(s >> 8);
	buf[n + 3] = (uint8_t)s;
	return (int)(n + 4);
}

int lc584_cal_unpack(struct lc584_regs *r, const uint8_t *buf, unsigned len)
{
	/*
	 * version 1 the table alone (the ADC trims stay mid-scale), 2 and the trims, 3 VAR, 4 the interleave, 5 the levels
	 * (scale and centre), 6 with the hysteresis, 7 the 50 ohm path, 8 the trigger's place
	 */
	const unsigned ver = len >= 5 ? buf[4] : 0;
	unsigned n = CAL_HEAD + sizeof(r->vcal) + (ver >= 2 ? sizeof(r->trim) : 0) + (ver >= 3 ? sizeof(r->var) : 0);
	const unsigned at = n, level = ver >= 6 ? sizeof(r->level[0]) : ver == 5 ? 2 * sizeof(float) : 0;
	unsigned k;
	uint32_t s;

	n += ver >= 4 ? sizeof(r->ilv) + sizeof(r->ref_gain) + sizeof(r->ref_offset) : 0;
	n += 4 * level + (ver >= 7 ? sizeof(r->lz) : 0) + (ver >= 8 ? sizeof(r->late) : 0);
	if (ver < 1 || ver > LC584_CAL_VERSION || len != n + 4 || memcmp(buf, "L584", 4) != 0 ||
	    (unsigned)(buf[6] << 8 | buf[7]) != n - CAL_HEAD)
		return -EINVAL;
	s = (uint32_t)buf[n] << 24 | (uint32_t)buf[n + 1] << 16 | (uint32_t)buf[n + 2] << 8 | buf[n + 3];
	if (s != cal_sum(buf, n))
		return -EINVAL;
	memcpy(r->vcal, buf + CAL_HEAD, sizeof(r->vcal));
	if (ver >= 2)
		memcpy(r->trim, buf + CAL_HEAD + sizeof(r->vcal), sizeof(r->trim));
	else
		memset(r->trim, 0, sizeof(r->trim));
	if (ver >= 3)
		memcpy(r->var, buf + CAL_HEAD + sizeof(r->vcal) + sizeof(r->trim), sizeof(r->var));
	else
		memset(r->var, 0, sizeof(r->var));
	if (ver >= 4) {
		memcpy(r->ilv, buf + at, sizeof(r->ilv));
		memcpy(r->ref_gain, buf + at + sizeof(r->ilv), sizeof(r->ref_gain));
		memcpy(r->ref_offset, buf + at + sizeof(r->ilv) + sizeof(r->ref_gain), sizeof(r->ref_offset));
	} else {
		lc584_ilv_default(r);
	}
	memset(r->late, 0, sizeof(r->late));
	if (ver >= 8) {
		n -= sizeof(r->late);
		memcpy(r->late, buf + n, sizeof(r->late));
	}
	memset(r->lz, 0, sizeof(r->lz));
	lc584_zero_clear(r);
	if (ver >= 7) {
		n -= sizeof(r->lz);
		memcpy(r->lz, buf + n, sizeof(r->lz));
	}
	memset(r->level, 0, sizeof(r->level));
	for (k = 0; k < 4; k++) {
		r->level[k].hyst = LC584_HYST_DIV;
		memcpy(&r->level[k], buf + n - (4 - k) * level, level);
	}
	r->trims_known = false;
	return 0;
}

const char *const lc584_ilv_names[LC584_ILVS + 1] = { "4f", "2", "2f", "1", "1f", "1ff", "4" };

void lc584_ilv_default(struct lc584_regs *r)
{
	/* measured: the last pass at 4 and at 8 GS/s on one input */
	static const uint8_t d1f[4][4] = { { 93, 75, 92, 74 }, { 103, 78, 104, 75 }, { 103, 81, 105, 85 }, { 93, 80, 91, 81 } };
	static const uint8_t d1ff[4][4] = { { 62, 49, 61, 45 }, { 77, 56, 74, 49 }, { 104, 85, 103, 87 }, { 126, 101, 122, 102 } };
	/*
	 * Two inputs at 4 GS/s have the clock of 8 GS/s, where digitizers 1 and 2 are 250 ps apart, 3 and 4 too, and the
	 * second pair 125 ps late: here the first pair as late, from the DACs' mean curve (measured: 4 ps rms off).
	 */
	static const uint8_t d2f[4][4] = { { 117, 110, 116, 108 }, { 131, 113, 128, 110 }, { 104, 85, 103, 87 }, { 126, 101, 122, 102 } };

	memset(r->ilv, 0, sizeof(r->ilv));
	memset(r->ref_gain, 0, sizeof(r->ref_gain));
	memset(r->ref_offset, 0, sizeof(r->ref_offset));
	memset(r->ilv[LC584_ILV_4F].delay, DI_DELAY_NOM, 16);
	memset(r->ilv[LC584_ILV_2].delay, DI_DELAY_NOM, 16);
	memset(r->ilv[LC584_ILV_1].delay, DI_DELAY_NOM, 16);
	memcpy(r->ilv[LC584_ILV_2F].delay, d2f, 16);
	memcpy(r->ilv[LC584_ILV_1F].delay, d1f, 16);
	memcpy(r->ilv[LC584_ILV_1FF].delay, d1ff, 16);
	r->trims_known = false;
}

static uint16_t trim_code(int v)
{
	return (uint16_t)(v < 0 ? 0 : v > 0x3ff ? 0x3ff : v);
}

int lc584_trims_apply(struct bus *bus, struct lc584_regs *r)
{
	const unsigned set = ilv_set(r), in = comb_of(r) > 1 ? r->inputs : 0xf;
	int ch, i, k, e, rv = 0;

	if (r->trims_known && r->trims_set == set && r->trims_in == in)
		return 0;
	for (ch = 0; ch < 4; ch++) {
		const struct lc584_trim *t = &r->trim[ch];
		uint16_t gain[4], offset[4];
		int g = 0, o = 0;
		uint8_t rec[4];
		unsigned n, j;

		/* the input on this digitizer, and the digitizer its V/div table belongs to */
		for (k = 0; k < 4 && comb_of(r) > 1; k++)
			for (n = lc584_in_recs(r, k, rec), j = 0; j < n; j++)
				if (rec[j] == ch) {
					g = r->ref_gain[LC584_FE_REC(k)];
					o = r->ref_offset[LC584_FE_REC(k)];
				}
		for (i = 0; i < 4; i++) {
			gain[i] = t->valid ? t->gain[i] : DI_TRIM_MID;
			offset[i] = t->valid ? t->offset[i] : DI_TRIM_MID;
			if (set < LC584_ILVS && gain[i] <= 0x3ff && offset[i] <= 0x3ff) {
				gain[i] = trim_code(gain[i] + r->ilv[set].gain[ch][i] + g);
				offset[i] = trim_code(offset[i] + r->ilv[set].offset[ch][i] + o);
			}
		}
		if ((e = lc584_di_trim(bus, ch, gain, offset)) != 0)
			rv = e;
		for (i = 0; i < 4; i++)
			lc584_di_delay(bus, ch, i, set < LC584_ILVS ? r->ilv[set].delay[ch][i] : DI_DELAY_NOM);
	}
	r->trims_set = (uint8_t)set;
	r->trims_in = (uint8_t)in;
	r->trims_known = rv == 0;
	return rv;
}
