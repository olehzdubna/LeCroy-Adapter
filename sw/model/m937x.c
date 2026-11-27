/*
 * 9350/9370/9380 main board (classes 8..10) after 8.2.2's apply hub FUN_1000bfee and front-end builder FUN_1001fb38
 * (docs/19 §2.9, §2.10): enough for an acquisition with the inputs at 1 Mohm DC. The ADC trims (_TRAD) are
 * loaded from the calibration EEPROM (docs/19 §2.8); _RESET clears them.
 */
#include <errno.h>
#include <math.h>
#include <stddef.h>

#include "model.h"

#define LOG(...)	do { if (log != NULL) log(arg, __VA_ARGS__); } while (0)

/* 500 MHz PLL, FD clock = 500 MHz / (4 x 5) = 25 MHz */
#define TRIB_INIT	(TRIB_PLL500 | TRIB_DIV(5))
#define TRIB_FD_NS	40
/* 8.2.2 ROM 0x1015e0f8 row 0, as the 9304's */
static const uint8_t mst412_row0[M93_MST412_LEN] = { 0xbf, 0xff, 0xff, 0xff, 0xff, 0x00 };

#define TRIB_SETTLE_MS	500	/* the PLL relocks after a _TRIB write (measured: the first acquisition is off) */

uint32_t m937x_fe_word(int ch, int nch, int att, int g, bool dc)
{
	uint32_t w = FE937_HZ | FE937_1LZ | FE937_10LZ | FE937_1VOFF;

	if (g == 1)
		w |= FE937_G0;
	else if (g == 2)
		w |= FE937_G1;

	/* FUN_1001fb38: with more than 2 channels, channels 1/2 use S/H 2 (ENC), 3/4 S/H 1 (ENA) */
	w |= (ch < 2 && nch > 2) ? FE937_ENC : FE937_ENA;
	if (att == 10)
		w |= FE937_100HZ | FE937_10HZ;
	else if (att == 100)
		w |= FE937_10HZ;
	else
		w |= FE937_100HZ;
	if (dc)
		w |= FE937_DC;
	return w;
}

int m937x_fe_write(struct bus *bus, struct m93xx_regs *r, int ch, uint32_t word)
{
	uint8_t tx[3];

	if (ch < 0 || ch > 3)
		return -EINVAL;
	word = (word & ~FE937_ENB) | (r->tsrc937 == ch + 1 ? FE937_ENB : 0);
	r->fe24[ch] = word;
	tx[0] = (uint8_t)(word >> 16);
	tx[1] = (uint8_t)(word >> 8);
	tx[2] = (uint8_t)word;
	return bus_serial(bus, M93_SER_FE(ch), tx, NULL, 24, SER_STROBE_AFTER | SER_END);
}

static unsigned pll_mhz(uint16_t trib)
{
	switch (trib & TRIB_PLL_MASK) {
	case TRIB_PLL500:
		return 500;
	case TRIB_PLL400:
		return 400;
	default:
		return 200;
	}
}

int m937x_timebase_pick(uint32_t ns, uint16_t *trib, uint32_t *fd)
{
	/*
	 * not 200 MHz: with its 5000 ps trims no acquisition completes, with the 500 MHz ones it reads x0.8 and 6
	 * counts low (measured); 500 and 400 MHz give every 1-2-2.5-4-5 period from 4 ns
	 */
	static const uint16_t pll[2] = { TRIB_PLL500, TRIB_PLL400 };
	uint32_t clk, best = 0;
	unsigned k, n;

	if (ns == 0)
		return -EINVAL;
	for (k = 0; k < 2; k++)
		for (n = 1; n <= 16; n++)
			if (2u * n * 1000u == ns * pll_mhz(pll[k])) {
				*trib = (uint16_t)(pll[k] | TRIB_DISFD | TRIB_DIV(n));
				*fd = 0;
				return 0;
			}
	/*
	 * the fine divider, 500 MHz first (the ADC trims and the vertical calibration are for it); 500 MHz n = 3 counts
	 * a 12 ns FD clock, not 24 (measured: fd 1 24 ns, fd 2 36 ns)
	 */
	for (k = 0; k < 2 && best == 0; k++)
		for (n = 2; n <= 16; n++) {
			if ((4u * n * 1000u) % pll_mhz(pll[k]) != 0 || (pll[k] == TRIB_PLL500 && n == 3))
				continue;
			clk = 4u * n * 1000u / pll_mhz(pll[k]);
			if (ns % clk == 0 && clk > best) {
				best = clk;
				*trib = (uint16_t)(pll[k] | TRIB_DIV(n));
				*fd = ns / clk - 1;
			}
		}
	return best != 0 ? 0 : -EINVAL;
}

int m937x_timebase(struct bus *bus, struct m93xx_regs *r, uint32_t ns, m93xx_delay_fn delay, void *arg)
{
	uint16_t trib;
	uint32_t fd;
	int rv;

	if ((rv = m937x_timebase_pick(ns, &trib, &fd)) != 0)
		return rv;
	if (trib != r->trib) {
		/* the ADC trims are per clock: the EEPROM's 2000 / 2500 ps entries */
		if ((trib & TRIB_PLL_MASK) != (r->trib & TRIB_PLL_MASK) &&
		    (rv = m937x_trims_load(bus, 1000000u / pll_mhz(trib), NULL, NULL)) != 0)
			return rv;
		if (m937x_trib_write(bus, r, trib) != 0)
			return -EIO;
		if (delay != NULL)
			delay(arg, TRIB_SETTLE_MS);
	}
	return m93xx_timebase(bus, r, fd) != 0 ? -EIO : 0;
}

/*
 * Trigger to record (docs/19 §2.26, measured on ch2 at 4 ns .. 200 ns per sample): 8.97 samples of pipeline plus
 * a delay in ns. The trigger coupling's bandwidth limit (TBWL, codes 8/a/c, chosen when the source's front end has
 * a limit) adds 11 ns; with the 25 MHz front-end limit 0.9 ns more.
 */
#define TRIG937_LAT		8.97
#define TRIG937_DELAY_NS	19.5
#define TRIG937_DELAY_200_NS	30.6
#define TRIG937_DELAY_25_NS	31.5
#define TRIG937_TBWL		0x40	/* coupling byte: code bit 3 */
/* 8.2.2 FUN_1000c474, classes 8..10: interpolator IT 300 .. 500 spans one base period (measured 208 counts) */
#define IT937_ZERO		300
#define IT937_PER_BASE		200.0

int m937x_acq_info(struct bus *bus, struct m93xx_acq_info *ai)
{
	uint8_t v;

	if (m93xx_acq_info(bus, ai) != 0 || bus_read8(bus, M93_SWREG, &v) != 0)
		return -EIO;
	ai->drt = v & 0x0f;
	return 0;
}

double m937x_acq_trig_pos(const struct m93xx_regs *r, const struct m93xx_acq_info *ai, unsigned n, uint32_t post)
{
	double s = (double)m93xx_sample_ns(r), base = 1000.0 / pll_mhz(r->trib), t, delay = TRIG937_DELAY_NS;
	int src = r->tsrc937 - 1;

	/* 8.2.2 FUN_1000c7fc / FUN_1000c602: base periods from the trigger to the end of its block */
	t = 16.0 * ai->rt + ai->drt;
	if (t > 0)
		t -= 1;
	if (ai->it != 0)
		t += (ai->it - IT937_ZERO) / IT937_PER_BASE;
	if (src >= 0 && src <= 3 && (r->tcpl937[src] & TRIG937_TBWL))
		delay = r->fe24[src] & FE937_BWL25 ? TRIG937_DELAY_25_NS : TRIG937_DELAY_200_NS;
	return (double)n - TRIG937_LAT - delay / s - 16.0 * post - t * base / s;
}

double m937x_trig_window(const struct m93xx_regs *r)
{
	(void)r;
	/* the TDC position is within 0.4 samples of the crossing; the rest is for the delay calibration */
	return 1.5;
}

int m937x_trig_level(const struct m93xx_regs *r, double *counts, bool *falling)
{
	const struct m93xx_tcal *c;
	int src = r->tsrc937 - 1, g;

	if (src < 0 || src > 3 || r->range[src] < M93_RANGE_MIN || r->range[src] > M93_RANGE_MAX)
		return -ENODATA;
	g = r->vcal_g937[src][r->range[src] - M93_RANGE_MIN];
	if (g > 2 || !r->tcal937[src][g].valid)
		return -ENODATA;
	c = &r->tcal937[src][g];
	*falling = (r->tcpl937[src] & 3) == TRIG937_FALL;
	*counts = ((double)r->thr937[src] - (*falling ? c->fall : c->rise)) / c->slope;
	return 0;
}

int m937x_trig_refine(const uint16_t *buf, unsigned n, double pos, double level, bool falling, double window,
    double *out)
{
	double a, b, x, best = -1, d = window;
	unsigned i;

	for (i = 1; i < n; i++) {
		a = (int8_t)(buf[i - 1] >> 8);
		b = (int8_t)(buf[i] >> 8);
		if (falling ? !(a > level && b <= level) : !(a < level && b >= level))
			continue;
		x = (double)(i - 1) + (level - a) / (b - a);
		if (fabs(x - pos) <= d) {
			d = fabs(x - pos);
			best = x;
		}
	}
	if (best < 0)
		return -ENOENT;
	*out = best;
	return 0;
}

int m937x_trib_write(struct bus *bus, struct m93xx_regs *r, uint16_t trib)
{
	uint8_t tx[2] = { (uint8_t)(trib >> 8), (uint8_t)trib };
	unsigned n = 16u - (trib & 0x0fu);

	r->trib = trib;
	/* FD clock = 4n / f_PLL, n = 16 - DIV; with DISFD (or n = 1) the sample period is 2n / f_PLL (measured) */
	r->fd_clk_ns = (uint16_t)(((trib & TRIB_DISFD) || n == 1 ? 2u : 4u) * n * 1000u / pll_mhz(trib));
	return bus_serial(bus, M93_SER_TRIB, tx, NULL, 16, SER_STROBE_AFTER | SER_END);
}

int m937x_trims_load(struct bus *bus, unsigned rate_ps, model_log_fn log, void *arg)
{
	uint8_t e[12], tx[3];
	unsigned ch, k, off;
	int rv;

	rv = m93xx_iic_init(bus);
	if (rv != 0) {
		LOG("   PCD8584 not answering (%d)\n", rv);
		return rv;
	}
	for (ch = 0; ch < 4; ch++) {
		/* the channel block ends with 3 x (rate in ps, LE short; type 0 byte; type 1 byte) */
		off = CAL937_RATES + CAL937_CH_STRIDE * ch;
		rv = m93xx_iic_read(bus, M93_IIC_EEPROM_BUS, (uint8_t)(M93_IIC_EEPROM + (off >> 8)), (uint8_t)off, e, 12);
		if (rv != 0)
			return rv;
		for (k = 0; k < 3 && (unsigned)(e[4 * k] | e[4 * k + 1] << 8) != rate_ps; k++)
			;
		if (k == 3) {
			LOG("   ch%u: no %u ps entry in the calibration EEPROM\n", ch + 1, rate_ps);
			return -ENOENT;
		}
		/*
		 * FUN_10020d9e: [DAC8800 address][value][pair byte], 24 bits. 8.2.2 starts the C/D pair byte at 0xd1, but
		 * its bit 7 stops channel C's MDX416, which clocks the time base: no acquisition ends (measured)
		 */
		tx[2] = TRAD_PAIR_INIT;
		tx[0] = (uint8_t)((ch & 1) * 2);
		tx[1] = e[4 * k + 2];
		rv = bus_serial(bus, ch < 2 ? M93_SER_TRAD_AB : M93_SER_TRAD_CD, tx, NULL, 24, SER_STROBE_AFTER | SER_END);
		tx[0] = (uint8_t)(tx[0] + 4);
		tx[1] = e[4 * k + 3];
		rv |= bus_serial(bus, ch < 2 ? M93_SER_TRAD_AB : M93_SER_TRAD_CD, tx, NULL, 24, SER_STROBE_AFTER | SER_END);
		LOG("   ch%u: trims %02x %02x (%u ps)\n", ch + 1, e[4 * k + 2], e[4 * k + 3], rate_ps);
		if (rv != 0)
			return -EIO;
	}
	return 0;
}

/* 8.2.2 ROM 0x1015e4ac: coupling code by TCPL_*, second row with the bandwidth limit (TBWL) */
static const uint8_t trig_coupling[2][TCPL_HF + 1] = {
	{ 0x01, 0x03, 0x05, 0x04, 0x03 },
	{ 0x08, 0x0a, 0x0c, 0x04, 0x03 },
};

int m937x_trig_words(struct m93xx_regs *r, int src, bool falling, int coupling)
{
	uint8_t b;
	int i;

	if (src < 0 || src > 3 || coupling < TCPL_DC || coupling > TCPL_HF)
		return -EINVAL;
	b = (uint8_t)(trig_coupling[(r->fe24[src] & (FE937_BWL25 | FE937_BWL200)) != 0][coupling] << 3);
	if (coupling == TCPL_HF)
		b |= TRIG937_RISE | TRIG937_FALL;
	else
		b |= falling ? TRIG937_FALL : TRIG937_RISE;
	/* the other sources off; EXT byte bit 7 (_EXT/10) and byte B bit 7 (TEXT50) stay 0: 1 Mohm */
	for (i = 0; i < 5; i++)
		r->tcpl937[i] = i == src ? b : 0;
	r->tribt937 = TRIBT937_CH(src);
	return 0;
}

int m937x_bwl_set(struct bus *bus, struct m93xx_regs *r, int ch, uint32_t bwl)
{
	uint8_t *b, code;
	int row, c, rv;

	if (ch < 0 || ch > 3 || (bwl & ~(FE937_BWL25 | FE937_BWL200)) != 0)
		return -EINVAL;
	b = &r->tcpl937[ch];
	code = (uint8_t)(*b >> 3);
	if ((rv = m937x_fe_write(bus, r, ch, (r->fe24[ch] & ~(FE937_BWL25 | FE937_BWL200)) | bwl)) != 0 ||
	    r->tsrc937 != ch + 1)
		return rv;
	/* the trigger source: its coupling code to the row of the new limit, as m937x_trig_words() would pick it */
	row = (code & 8) != 0;
	for (c = TCPL_DC; c <= TCPL_HF && trig_coupling[row][c] != code; c++)
		;
	if (c > TCPL_HF)
		return 0;
	if (c == TCPL_AC && (*b & (TRIG937_RISE | TRIG937_FALL)) == (TRIG937_RISE | TRIG937_FALL))
		c = TCPL_HF;
	*b = (uint8_t)(trig_coupling[bwl != 0][c] << 3 | (*b & 7));
	return m937x_trig_apply(bus, r);
}

int m937x_trig_apply(struct bus *bus, struct m93xx_regs *r)
{
	uint8_t tx[4];
	int ch, src = r->tsrc937 - 1, rv;

	for (ch = 0; ch < 4; ch++)
		if ((r->fe24[ch] & FE937_ENB) != (ch == src ? FE937_ENB : 0) && (rv = m937x_fe_write(bus, r, ch, r->fe24[ch])) != 0)
			return rv;
	rv = bus_serial(bus, M93_SER_TRIG, r->tcpl937, NULL, 40, SER_STROBE_AFTER | SER_END);
	tx[0] = (uint8_t)(TRIG937_TVOFF >> 8);
	tx[1] = (uint8_t)TRIG937_TVOFF;
	rv |= bus_serial(bus, M93_SER_TVEXT, tx, NULL, 16, SER_STROBE_AFTER | SER_END);
	tx[0] = (uint8_t)(r->tribt937 >> 24);
	tx[1] = (uint8_t)(r->tribt937 >> 16);
	tx[2] = (uint8_t)(r->tribt937 >> 8);
	tx[3] = (uint8_t)r->tribt937;
	rv |= bus_serial(bus, M93_SER_TRIBT, tx, NULL, 32, SER_STROBE_AFTER | SER_END);
	if (rv != 0)
		return -EIO;
	return src >= 0 && bus_write16(bus, M937_THR(src), r->thr937[src]) != 0 ? -EIO : 0;
}

int m937x_trig_edge(struct bus *bus, struct m93xx_regs *r, int src, bool falling, int coupling, uint16_t level)
{
	int rv;

	if ((rv = m937x_trig_words(r, src, falling, coupling)) != 0)
		return rv;
	r->tsrc937 = (uint8_t)(src + 1);
	r->thr937[src] = level;
	return m937x_trig_apply(bus, r);
}

static float le_float(const uint8_t *p)
{
	union { uint32_t u; float f; } v = { (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 };

	return v.f;
}

static int ee_read(struct bus *bus, unsigned off, uint8_t *buf, unsigned n)
{
	return m93xx_iic_read(bus, M93_IIC_EEPROM_BUS, (uint8_t)(M93_IIC_EEPROM + (off >> 8)), (uint8_t)off, buf, n);
}

/* code where the least-squares line through 5 (u32 code, float volts) points crosses 0 V */
static double line_zero(const uint8_t *t)
{
	double sx = 0, sy = 0, sxx = 0, sxy = 0, x, y, m;
	unsigned k;

	for (k = 0; k < 5; k++) {
		x = (double)(t[8 * k] | t[8 * k + 1] << 8);
		y = le_float(t + 8 * k + 4);
		sx += x;
		sy += y;
		sxx += x * x;
		sxy += x * y;
	}
	m = (5 * sxy - sx * sy) / (5 * sxx - sx * sx);
	return (sx - sy / m) / 5;
}

int m937x_eeprom_load(struct bus *bus, struct m93xx_regs *r, model_log_fn log, void *arg)
{
	uint8_t a[12], t[40], b3[4];
	unsigned ch, k, base;
	double sx, sy, sxx, sxy, x, y;
	int rv;

	for (ch = 0; ch < 4; ch++) {
		struct m937x_eeprom *e = &r->ee937[ch];

		base = CAL937_RATES + CAL937_CH_STRIDE * ch;
		e->valid = false;
		/* the blocks are 0x120 apart and these fields do not cross a 256-byte EEPROM block */
		if ((rv = ee_read(bus, base + CAL937_ATT, a, sizeof(a))) != 0 ||
		    (rv = ee_read(bus, base + CAL937_VOFF1_HIGH, t, sizeof(t))) != 0 ||
		    (rv = ee_read(bus, base + CAL937_VOFF3_BIAS, b3, sizeof(b3))) != 0)
			return rv;
		e->voff3_null = (uint16_t)(b3[0] | b3[1] << 8);
		for (k = 0; k < 3; k++)
			e->att[k] = le_float(a + 4 * k);
		/* least-squares volts per code over the 5 (u32 code, float volts) points */
		sx = sy = sxx = sxy = 0;
		for (k = 0; k < 5; k++) {
			x = (double)(t[8 * k] | t[8 * k + 1] << 8);
			y = le_float(t + 8 * k + 4);
			sx += x;
			sy += y;
			sxx += x * x;
			sxy += x * y;
		}
		e->voff_v = (float)((5 * sxy - sx * sy) / (5 * sxx - sx * sx));
		/* where the fitted line crosses 0 V: the middle point is about -2 mV, not 0 (docs/19 §2.17) */
		e->voff_zero = (uint16_t)lround(line_zero(t));
		e->valid = e->voff_v < 0 && e->att[0] > 0.5f && e->att[2] > 50.0f;
		LOG("   ch%u: /1 %.4f /10 %.3f /100 %.2f, offset %.2f uV/code, 0 V at %04x, VOFF3 null %04x%s\n",
		    ch + 1, (double)e->att[0], (double)e->att[1], (double)e->att[2], (double)e->voff_v * 1e6,
		    e->voff_zero, e->voff3_null, e->valid ? "" : " (implausible)");
	}
	return 0;
}

int m937x_init(struct bus *bus, struct model_info *mi, struct m93xx_regs *regs, m93xx_delay_fn delay, void *darg,
    model_log_fn log, void *arg)
{
	int ch, rv, failed = 0;

	LOG("1. identification\n");
	rv = model_detect(bus, mi, log, arg);
	if (rv != 0 || mi->family != FAMILY_93XX || mi->cls < 8 || mi->cls > 10) {
		LOG("   no 935x/937x/938x main board (%d)\n", rv);
		return rv != 0 ? rv : -ENODEV;
	}
	LOG("2. time base stopped, _SWREG 0x%02x, ADC-BUF 0x%02x (set by identification)\n", SWREG_NORMAL, SVCON_NORMAL);
	failed += m93xx_acq_stop(bus, regs) != 0;
	regs->swreg = SWREG_NORMAL;
	failed += bus_write8(bus, M93_SWREG, regs->swreg) != 0;
	LOG("2a. _TRCAL 0x%02x (calibration signal off the channels)\n", TRCAL_NORMAL);
	{
		uint8_t trcal = TRCAL_NORMAL;

		failed += bus_serial(bus, M93_SER_TRCAL, &trcal, NULL, 8, SER_STROBE_AFTER | SER_END) != 0;
	}
	/* with MTB411 +0x00 = 0 (as _RESET leaves it) nothing triggers; 8.2.2 writes the mode | 8 (docs/19 §2.22) */
	LOG("2b. MTB411 mode 0x08, MST412 pass-through, no trigger source\n");
	failed += m93xx_write_be(bus, M93_MTB + MTB_MODE, 0x08, 1) != 0;
	for (ch = 0; ch < M93_MST412_LEN; ch++) {
		regs->mst[ch] = mst412_row0[ch];
		failed += bus_write8(bus, M93_MST412 + (unsigned)ch, mst412_row0[ch]) != 0;
	}
	regs->tsrc937 = 0;
	LOG("3. MDX416 bytes 0x%02x (8-sample rows)\n", MDX_SIZING);
	for (ch = 0; ch < 4; ch++)
		failed += bus_write8(bus, M93_ACQCTL(ch), MDX_SIZING) != 0;
	LOG("4. _TRIB 0x%04x: FD clock %u ns\n", TRIB_INIT, TRIB_FD_NS);
	failed += m937x_trib_write(bus, regs, TRIB_INIT) != 0;
	LOG("5. gain and offset DACs mid-scale, front ends 1 Mohm DC /100\n");
	for (ch = 0; ch < 4; ch++) {
		regs->offset[ch] = DAC_MID;
		failed += bus_write16(bus, M93_DAC_OFFSET(ch), DAC_MID) != 0;
		regs->gain[ch] = DAC_MID;
		failed += bus_write16(bus, M93_DAC_GAIN(ch), DAC_MID) != 0;
		failed += m937x_fe_write(bus, regs, ch, m937x_fe_word(ch, 4, 100, 0, true)) != 0;
	}
	LOG("6. ADC trims from the calibration EEPROM (500 MHz entry)\n");
	failed += m937x_trims_load(bus, 2000, log, arg) != 0;
	LOG("7. attenuator ratios and offset tables from the calibration EEPROM\n");
	failed += m937x_eeprom_load(bus, regs, log, arg) != 0;
	if (delay != NULL)
		delay(darg, TRIB_SETTLE_MS);
	LOG("   %d failed steps\n", failed);
	return failed != 0 ? -EIO : 0;
}
