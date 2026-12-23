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
/* pipeline latency in samples that 9.3.0 allows for at 4 channels, no interleaving (its table at 0xa3214) */
#define LATENCY		22u
/* 9.3.0's trigger-time constant for a forced stop, in ps: below one sample period, so it adds nothing */
#define FORCED_PS	990u
/* and for a real one: the phase steps of LMTB_RT and MCG_RT, and what it takes off (its 0xa32c4) */
#define PHASE_PS	2000
#define RAMP_POLL_US	1000u
/* 9.3.0 waits 5 ms and 1 ms between the frames of a clamp change; a delay can end a tick early */
#define LFE_RELAY_MS	6u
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
} rates[] = {
	{ 160, 0xf6 }, { 80, 0x74 },
	{ 40, MCG_FD_40 }, { 20, MCG_FD_20 }, { 10, 0xef }, { 8, 0x6c }, { 5, 0x6d }, { 4, 0x6a }, { 2, 0x28 },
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
		rv = bus_read16_block(bus, a + 2, buf, n);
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

static int read_be16(struct bus *bus, uint32_t addr, uint16_t *val)
{
	uint8_t hi, lo;

	if (bus_read8(bus, addr, &hi) != 0 || bus_read8(bus, addr + 1, &lo) != 0)
		return -EIO;
	*val = (uint16_t)(hi << 8 | lo);
	return 0;
}

static int read_be32(struct bus *bus, uint32_t addr, uint32_t *val)
{
	uint16_t hi, lo;

	if (read_be16(bus, addr, &hi) != 0 || read_be16(bus, addr + 2, &lo) != 0)
		return -EIO;
	*val = (uint32_t)hi << 16 | lo;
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

int lc584_fe_set(struct bus *bus, struct lc584_regs *r, int k, uint32_t word, m93xx_delay_fn delay, void *darg)
{
	const uint32_t dev = LC584_SER_TRFE(k);
	uint32_t old;

	if (k < 0 || k > 3 || (word & (LFE_LZ | ~0xffffffu)) != 0)
		return -EINVAL;
	word = (word & ~LFE_TRIG) | (r->trig.on && r->trig.src == k ? LFE_TRIG : 0);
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
		r->ac[ch] = false;
		r->offset_div[ch] = 0;
		r->gain[ch] = LDAC_GAIN_NOM;
		r->offset[ch] = LDAC_OFFSET_NOM;
	}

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

int lc584_rate_set(struct lc584_regs *r, uint32_t n)
{
	uint8_t code;

	if (!rate_code(n, &code))
		return -EINVAL;
	r->gen++;
	r->div_n = n;
	return 0;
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
		if (rates[i].n * t0 <= max_ps && ps % (rates[i].n * t0) == 0)
			return rates[i].n;
	return 0;
}

uint64_t lc584_period_ps(const struct lc584_regs *r)
{
	return div_n(r) * t0_ps(r);
}

/* d: samples from the start of the record to the trigger point; room: blocks in the ring besides the record's */
static int acq_arm(struct bus *bus, struct lc584_regs *r, uint32_t n, uint32_t d, unsigned room)
{
	const uint32_t a = LC584_MAM_ALL(0), b = LC584_MAM_ALL(1), dn = div_n(r);
	uint8_t code, cs;

	if (n < LC584_ACQ_MIN || n > LC584_ACQ_MAX || !rate_code(dn, &code))
		return -EINVAL;
	/* 9.3.0's order (docs/04 §3.3): FD, then CS.ENMTB (ENPP and the rest as they are), then the MTB411's FD */
	if (bus_read8(bus, LC584_MCG + MCG_CS, &cs) != 0)
		return -EIO;
	cs = (uint8_t)((cs & ~MCG_CS_ENMTB) | (code == MCG_FD_MTB ? MCG_CS_ENMTB : 0));
	{
		const struct wr tb[] = {
			{ LC584_MCG + MCG_FD, 1, MCG_FD_FIRST },
			{ LC584_MCG + MCG_FD, 1, code },
			{ LC584_MCG + MCG_CS, 1, cs },
			{ LC584_MTB + LMTB_FD, 4, dn / MTB_N - 1 },
		};

		if (wr_seq(bus, tb, code == MCG_FD_MTB ? 4 : 3) != 0)
			return -EIO;
	}
	/* keep the readout's skip count (lc584_acq_transfer) off 0: what the MTC428 does with it is not known */
	if ((d + LC584_MAM_BLOCK - (LATENCY - 1)) % LC584_MAM_BLOCK == 0)
		d++;
	r->gen++;
	r->n = n;
	r->delay = d;
	r->seglen = (uint16_t)((n + LC584_MAM_BLOCK - 1) / LC584_MAM_BLOCK + room);
	r->pre = (uint16_t)((d + LC584_MAM_BLOCK - 1) / LC584_MAM_BLOCK);
	r->post = (uint16_t)((n - (d < n ? d : n) + LC584_MAM_BLOCK - 1) / LC584_MAM_BLOCK + 1);
	r->pre = r->pre < 1 ? 1 : r->pre;
	r->post = r->post < 2 ? 2 : r->post;
	{
		const struct wr arm[] = {
			{ LC584_MTB + LMTB_PE, 2, r->pre - 1u },
			{ LC584_MTB + LMTB_PO, 4, r->post - 2u },
			{ LC584_MTB + LMTB_CTS, 1, 0 },
			/* every MAM chip a records into blocks 0..seglen - 1, round and round */
			{ a + MAM_CS, 1, 0x3d }, { a + MAM_OA, 1, 0 },
			{ a + MAM_SA, 2, 0 }, { a + MAM_MD, 2, r->seglen },
			{ a + MAM_CS, 1, 0x06 },
			{ a + MAM_SR, 1, 0x05 }, { a + MAM_CS, 1, 0x10 },
			{ b + MAM_SR, 1, 0x04 }, { b + MAM_CS, 1, 0x10 },
			/* start */
			{ LC584_MTB + LMTB_CLR, 1, 0 }, { LC584_MCG + MCG_MC, 1, 0 },
			{ LC584_MTB + LMTB_SS, 1, 0x01 }, { LC584_MCG + MCG_SS, 1, 0x01 },
		};

		return WR_SEQ(bus, arm) != 0 ? -EIO : 0;
	}
}

int lc584_acq_arm(struct bus *bus, struct lc584_regs *r, uint32_t n)
{
	return acq_arm(bus, r, n, n / 2, 3);
}

/* two blocks more than for a forced stop: the stop comes up to a block later, and the skip can be a whole block */
int lc584_acq_arm_trig(struct bus *bus, struct lc584_regs *r, uint32_t n, uint32_t delay)
{
	if (delay > n || !r->trig.on)
		return -EINVAL;
	return acq_arm(bus, r, n, delay, 5);
}

uint16_t lc584_trig_code(float level_div)
{
	const float code = LC584_TRIG_CODE_ZERO + LC584_TRIG_CODE_DIV * level_div;

	/* 0x3fff is the code of a comparator that is not used */
	return (uint16_t)(code < 0 ? 0 : code > (float)(LDAC_CODE_MAX - 1) ? LDAC_CODE_MAX - 1 : code + 0.5f);
}

/* comparators, thresholds and the edge program of the MST429, in 9.3.0's order; src -1 = no source */
static int trig_write(struct bus *bus, int src, bool falling, int cpl, uint16_t code)
{
	uint8_t tc[10];
	unsigned u;
	int k, rv = 0;

	for (k = 0; k < 5; k++) {
		const uint16_t w = (uint16_t)(LTC_O2ON | LTC_O1ON |
		    (k == src ? (falling ? LTC_O2NEG | LTC_O1NEG : 0) | (unsigned)cpl : LTC_DC));

		tc[2 * k] = (uint8_t)(w >> 8);
		tc[2 * k + 1] = (uint8_t)w;
	}
	ser_frame(bus, LC584_SER_TRCTL, tc, 80);
	for (k = 0; k < 5; k++) {
		const uint32_t dev = k < 4 ? LC584_SER_DAC(k) : LC584_SER_DAC_E;

		lc584_dac(bus, dev, LDAC_TRIG(k), k == src ? code : LDAC_CODE_MAX);
		lc584_dac(bus, dev, LDAC_VALI(k), LDAC_CODE_MAX);
	}
	{
		const uint8_t tv = LTV_NONE;

		ser_frame(bus, LC584_SER_TRTV, &tv, 8);
	}
	for (u = 4; u-- > 0; ) {
		const uint32_t a = LC584_MST + LMST_UNIT(u);
		const struct wr unit[] = {
			{ a + LMST_PAT_H, 1, 0 },
			{ a + LMST_PAT_L, 1, u == 3 && src >= 0 ? 1u << (2 * src) : 0 },
			{ a + LMST_LAT, 1, u == 3 ? 0x2f : 0x29 },
			{ a + LMST_TIME, 1, 0x20 },
			{ a + LMST_COND, 1, u == 3 ? 0x1e : 0xa7 },
		};

		rv |= WR_SEQ(bus, unit) != 0 ? -EIO : 0;
	}
	{
		const struct wr common[] = {
			{ LC584_MST + LMST_VALCASC, 1, 0x41 }, { LC584_MST + LMST_TRIGCASC, 1, 0x20 },
			{ LC584_MST + LMST_SYNC, 1, 0xc0 }, { LC584_MST + LMST_MCLR, 1, 0xff },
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
	int rv;

	if (src < 0 || src > 3 || code >= LDAC_CODE_MAX ||
	    (cpl != LTC_LFREJ && cpl != LTC_AC && cpl != LTC_DC && cpl != LTC_HFREJ))
		return -EINVAL;
	r->gen++;
	r->trig = (struct lc584_trig){ .on = true, .src = (uint8_t)src, .falling = falling, .cpl = (uint8_t)cpl,
	    .code = code };
	rv = trig_pickoff(bus, r, delay, darg);
	return trig_write(bus, src, falling, cpl, code) != 0 ? -EIO : rv;
}

int lc584_trig_off(struct bus *bus, struct lc584_regs *r, m93xx_delay_fn delay, void *darg)
{
	int rv;

	r->gen++;
	r->trig.on = false;
	rv = trig_pickoff(bus, r, delay, darg);
	return trig_write(bus, -1, false, LTC_DC, 0) != 0 ? -EIO : rv;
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

/* 9.3.0 reads the stop from channel D, path d */
#define STOP_MAM	LC584_MAM(3, 3, 0)
static const struct wr acq_clear[] = {
	{ LC584_MTB + LMTB_CLR, 1, 0 }, { LC584_MCG + MCG_MC, 1, 0 },
};

/* 9.3.0's order: the stop block, the trigger time once the ramp is over, then the stop */
int lc584_acq_take(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai)
{
	bool ok;

	ai->trig = true;
	ok = bus_read8(bus, LC584_MTB + LMTB_SS, &ai->mtb_st) == 0;
	ok = read_be16(bus, STOP_MAM + MAM_EA, &ai->stop) == 0 && ok;
	ok = bus_poll8(bus, LC584_MCG + MCG_ST, MCG_ST_RAMPSP, 0x00, RAMP_POLL_US, NULL) == 0 && ok;
	ok = read_be16(bus, LC584_MTB + LMTB_IT, &ai->it) == 0 && ok;
	ok = read_be32(bus, LC584_MTB + LMTB_RT, &ai->rt) == 0 && ok;
	ok = bus_read8(bus, LC584_MCG + MCG_RT, &ai->mrt) == 0 && ok;
	ok = bus_write8(bus, LC584_MCG + MCG_SS, 0x00) == 0 && ok;
	ok = WR_SEQ(bus, acq_clear) == 0 && ok;
	if (!ok)
		return -EIO;
	return ai->stop < r->seglen ? 0 : -ERANGE;
}

int lc584_acq_stop(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai)
{
	const uint32_t mam = STOP_MAM;
	uint16_t sa;
	bool ok;

	ai->trig = false;
	ok = bus_read8(bus, LC584_MTB + LMTB_SS, &ai->mtb_st) == 0;
	ok = bus_write8(bus, LC584_MCG + MCG_SS, 0x00) == 0 && ok;
	ok = read_be16(bus, mam + MAM_EA, &ai->stop) == 0 && read_be16(bus, mam + MAM_SA, &sa) == 0 && ok;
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

int lc584_acq_transfer(struct bus *bus, struct lc584_regs *r, struct lc584_acq_info *ai)
{
	const uint32_t a = LC584_MAM_ALL(0), b = LC584_MAM_ALL(1);
	const struct wr mnx[] = {
		{ LC584_MTC428 + MTC428_MODE, 1, 0x00 },
		{ LC584_MNX_ALL + MNX_MODE, 1, 0x80 }, { LC584_MNX_ALL + MNX_MODE, 1, 0x08 },
		{ LC584_MNX_ALL + MNX_COMPUTE, 1, 0x61 },
		{ LC584_MNX_ALL + MNX_MNMX, 1, 0x01 },
	};
	uint32_t back, q, left, k;
	uint16_t w;
	unsigned ch;
	uint8_t v;
	int rv, rs;

	if (r->n == 0 || ai->stop >= r->seglen)
		return -EINVAL;
	/*
	 * 9.3.0 places the record as for a real trigger: it starts `back` samples before the stop block, and the
	 * readout starts on the block boundary before that. Samples are counted in whole sample periods here.
	 */
	if (ai->trig) {
		const int64_t ts = (int64_t)lc584_period_ps(r);
		const int64_t t = (int64_t)ai->it * LC584_IT_PS - PHASE_PS +
		    ((int64_t)ai->rt * 8 - (ai->mrt >> 5)) * PHASE_PS - r->trig_skew_ps +
		    ((int64_t)r->post * LC584_MAM_BLOCK + r->delay - LATENCY) * ts;

		if (t < 0 || t / ts + 1 > (int64_t)r->seglen * LC584_MAM_BLOCK)
			return -ERANGE;
		back = (uint32_t)(t / ts) + 1;
		ai->pos = r->delay + (back - (double)t / (double)ts);
	} else {
		back = (FORCED_PS + ((uint64_t)r->post * LC584_MAM_BLOCK + r->delay - LATENCY) * LC584_SAMPLE_PS) /
		    LC584_SAMPLE_PS + 1;
	}
	/* with the trigger any skip count can come up: a whole block instead of 0 (see acq_arm) */
	q = back / LC584_MAM_BLOCK + 1;
	for (rs = (int)ai->stop - (int)q; rs < 0; rs += r->seglen)
		;
	ai->rs = (uint16_t)rs;
	ai->skip = (uint16_t)(q * LC584_MAM_BLOCK - back);

	if (WR_SEQ(bus, mnx) != 0)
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
		const struct wr mam[] = {
			/* chip a reads from block rs to the end of the ring, then round the whole ring again */
			{ a + MAM_CS, 1, 0x3d }, { a + MAM_OA, 1, 0 },
			{ a + MAM_SA, 2, ai->rs }, { a + MAM_MD, 2, (uint32_t)r->seglen - ai->rs },
			{ a + MAM_CS, 1, 0x06 },
			{ a + MAM_SR, 1, 0x05 }, { a + MAM_CS, 1, 0x10 }, { a + MAM_SR, 1, 0x05 },
			{ b + MAM_CS, 1, 0x3d }, { b + MAM_OA, 1, 0 },
			{ b + MAM_SA, 2, 0 }, { b + MAM_MD, 2, 0x7fff },
			{ b + MAM_CS, 1, 0x06 },
			{ b + MAM_SR, 1, 0x04 }, { b + MAM_CS, 1, 0x10 }, { b + MAM_SR, 1, 0x04 },
			{ a + MAM_SA, 2, 0 }, { a + MAM_MD, 2, r->seglen },
			/* the samples in front of the record go by with the MNX427 gates closed */
			{ LC584_MNX_ALL + MNX_COMPUTE, 1, 0x41 },
			{ LC584_MTC428 + MTC428_HMM, 1, 0xf0 },
		};

		if (WR_SEQ(bus, mam) != 0)
			return -EIO;
	}
	rv = mtc_mode(bus, 0x10);
	if (rv == 0)
		rv = mtc_scan(bus, ai->skip);
	if (rv == 0 && bus_write8(bus, LC584_MNX_ALL + MNX_COMPUTE, 0x61) != 0)
		rv = -EIO;
	if (rv == 0)
		rv = mtc_mode(bus, 0x30);
	for (left = r->n; rv == 0 && left != 0; left -= k) {
		k = left < MTC428_SCAN_MAX ? left : MTC428_SCAN_MAX;
		rv = mtc_scan(bus, k);
	}
	if (rv != 0)
		return rv;
	for (ch = 0; ch < 4; ch++) {
		if (bus_read8(bus, LC584_MNX(ch) + MNX_MIN, &v) != 0)
			rv = -EIO;
		ai->min[ch] = (int8_t)v;
		if (bus_read8(bus, LC584_MNX(ch) + MNX_MAX, &v) != 0)
			rv = -EIO;
		ai->max[ch] = (int8_t)v;
	}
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
	fill_ps = (uint64_t)r->seglen * LC584_MAM_BLOCK * lc584_period_ps(r);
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
	int rv;

	if (ch < 0 || ch > 3 || decim == 0 || points == 0 ||
	    (uint64_t)first + (uint64_t)(points - 1) * decim >= LC584_BUF_WORDS)
		return -EINVAL;
	if (stride && (uint64_t)first + (uint64_t)points * decim < LC584_BUF_WORDS) {
		/* each read returns the word of the read before it: one past the last point ends it */
		a = LC584_BUF(ch) + 2 * first;
		lc584_window(bus, LC584_WIN_BUF);
		rv = bus_read16(bus, a, &stale);
		for (; rv == 0 && i < points; i += cnt) {
			cnt = points - i < REC_CHUNK ? (uint32_t)(points - i) : REC_CHUNK;
			rv = bus_read16_stride(bus, a + 2 * decim * (uint32_t)(i + 1), 2 * decim, buf, cnt);
			for (k = 0; rv == 0 && k < cnt; k++)
				out[i + k] = (int8_t)(buf[k] >> 8);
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

uint32_t lc584_fe_word(int k, int range, bool ac, uint32_t bwl)
{
	int i = range - M93_RANGE_MIN;		/* 0 = 2 mV/div */
	uint32_t w = LFE_OUT(k) | LFE_ATT50_NONE | LFE_HZ | (ac ? 0 : LFE_DC) | (bwl & (LFE_BWL_200M | LFE_BWL_25M));

	w |= i < 5 ? LFE_ATT1M_1 : i < 8 ? LFE_ATT1M_10 : LFE_ATT1M_100;	/* 100 mV and 1 V switch it */
	w |= i == 0 ? LFE_GAIN_X5 : i == 1 ? LFE_GAIN_X2 : 0;
	return w;
}

/* the front end of input k to path range (lc584_fe_word) with the entry v: the V/div vdiv */
static int vert_apply(struct bus *bus, struct lc584_regs *r, int k, int range, const struct lc584_vcal *v, double vdiv,
    bool ac, float offset_div, uint32_t bwl, m93xx_delay_fn delay, void *darg)
{
	uint32_t w;
	uint16_t off;
	float code;
	int rv;

	w = lc584_fe_word(k, range, ac, bwl);
	if (w != (r->fe[k] & ~LFE_TRIG) && (rv = lc584_fe_set(bus, r, k, w, delay, darg)) != 0)
		return rv;
	code = (float)v->zero + offset_div * v->per_div;
	off = (uint16_t)(code < 0 ? 0 : code > (float)LDAC_CODE_MAX ? LDAC_CODE_MAX : code + 0.5f);
	if ((rv = lc584_dac(bus, LC584_SER_DAC(k), LDAC_GAIN(k), v->gain)) != 0 ||
	    (rv = lc584_dac(bus, LC584_SER_DAC(k), LDAC_OFFSET(k), off)) != 0)
		return rv;
	r->range[k] = (uint8_t)(range <= M93_RANGE_MAX ? range : M93_RANGE_MAX);
	r->vdiv[k] = (float)vdiv;
	r->ac[k] = ac;
	r->gain[k] = v->gain;
	r->offset[k] = off;
	r->offset_div[k] = v->per_div != 0 ? ((float)off - (float)v->zero) / v->per_div : 0;
	return 0;
}

int lc584_vert_set(struct bus *bus, struct lc584_regs *r, int k, int range, bool ac, float offset_div, uint32_t bwl,
    m93xx_delay_fn delay, void *darg)
{
	if (k < 0 || k > 3 || range < M93_RANGE_MIN || range > M93_RANGE_MAX ||
	    (bwl & ~(LFE_BWL_200M | LFE_BWL_25M)) != 0)
		return -EINVAL;
	if (!r->vcal[k][range - M93_RANGE_MIN].valid)
		return -ENODATA;
	return vert_apply(bus, r, k, range, &r->vcal[k][range - M93_RANGE_MIN], m93xx_range_vdiv(range), ac, offset_div,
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

int lc584_var_point(const struct lc584_regs *r, int k, double vdiv, int *range, struct lc584_vcal *out)
{
	const struct lc584_var *v;
	const struct lc584_var_knot *kn;
	double ln_s, lo, hi, mid, t, zero, kappa, att;
	unsigned n, i;
	int j, step;

	if (k < 0 || k > 3 || !(vdiv >= LC584_VDIV_MIN * 0.9999 && vdiv <= LC584_VDIV_MAX * 1.0001))
		return -EINVAL;
	/* the table's setting at or below: its path; a value of the table its entry */
	for (j = 0; j + 1 <= LC584_RANGES && vdiv_of(j + 1) <= vdiv * 1.0001; j++)
		;
	*range = M93_RANGE_MIN + j;
	if (fabs(vdiv / vdiv_of(j) - 1) < 1e-4 && j < LC584_RANGES) {
		if (!r->vcal[k][j].valid)
			return -ENODATA;
		*out = r->vcal[k][j];
		return 0;
	}
	v = &r->var[k];
	step = j == 0 ? 2 : j == 1 ? 1 : 0;			/* x5, x2, x1: lc584_fe_word */
	att = j < 5 ? 1 : j < 8 ? v->att[0] : v->att[1];	/* /1 below 100 mV, /10 below 1 V */
	n = v->n[step];
	kn = v->k[step];
	if (n < 2 || !(att > 0))
		return -ENODATA;
	ln_s = log(LC584_COUNTS_PER_DIV * att / vdiv);
	if (ln_s < kn[0].ln_s || ln_s > kn[n - 1].ln_s)
		return -ENODATA;
	for (i = 0; i + 2 < n && kn[i + 1].ln_s < ln_s; i++)
		;
	/* the code of that sensitivity between knots i and i + 1: the cubic rises there, so by halves */
	lo = kn[i].code;
	hi = kn[i + 1].code;
	for (j = 0; j < 40; j++) {
		mid = (lo + hi) / 2;
		if (var_ln_s(kn, n, i, mid) < ln_s)
			lo = mid;
		else
			hi = mid;
	}
	mid = (lo + hi) / 2;
	t = (mid - kn[i].code) / (kn[i + 1].code - kn[i].code);
	zero = kn[i].zero + t * (kn[i + 1].zero - kn[i].zero);
	kappa = kn[i].kappa + t * (kn[i + 1].kappa - kn[i].kappa);
	out->gain = (uint16_t)lround(mid);
	out->zero = (uint16_t)lround(zero);
	out->per_div = (float)(LC584_COUNTS_PER_DIV / (kappa * exp(ln_s)));
	out->valid = true;
	return 0;
}

int lc584_vert_var(struct bus *bus, struct lc584_regs *r, int k, double vdiv, bool ac, float offset_div, uint32_t bwl,
    m93xx_delay_fn delay, void *darg)
{
	struct lc584_vcal v;
	int range, rv;

	if ((bwl & ~(LFE_BWL_200M | LFE_BWL_25M)) != 0)
		return -EINVAL;
	rv = lc584_var_point(r, k, vdiv, &range, &v);
	if (rv != 0)
		return rv;
	return vert_apply(bus, r, k, range, &v, vdiv, ac, offset_div, bwl, delay, darg);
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
	unsigned n = CAL_HEAD + sizeof(r->vcal) + sizeof(r->trim) + sizeof(r->var);
	uint32_t s;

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
	s = cal_sum(buf, n);
	buf[n] = (uint8_t)(s >> 24);
	buf[n + 1] = (uint8_t)(s >> 16);
	buf[n + 2] = (uint8_t)(s >> 8);
	buf[n + 3] = (uint8_t)s;
	return (int)(n + 4);
}

int lc584_cal_unpack(struct lc584_regs *r, const uint8_t *buf, unsigned len)
{
	/* version 1 the table alone (the ADC trims stay mid-scale), 2 and the trims, 3 and VAR */
	const unsigned ver = len >= 5 ? buf[4] : 0;
	unsigned n = CAL_HEAD + sizeof(r->vcal) + (ver >= 2 ? sizeof(r->trim) : 0) + (ver >= 3 ? sizeof(r->var) : 0);
	uint32_t s;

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
	return 0;
}

int lc584_trims_apply(struct bus *bus, const struct lc584_regs *r)
{
	int ch, e, rv = 0;

	for (ch = 0; ch < 4; ch++)
		if (r->trim[ch].valid && (e = lc584_di_trim(bus, ch, r->trim[ch].gain, r->trim[ch].offset)) != 0)
			rv = e;
	return rv;
}
