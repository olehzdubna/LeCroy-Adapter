/*
 * 9350/9370/9380 vertical calibration at 1 Mohm DC (docs/19 §2.15), the 937x counterpart of m93xx_vcal_run(): the
 * offset DAC is injected before the gain stage and the EEPROM's VOFF1 high table gives its volts per code, so offset
 * steps measure the counts per volt of the whole chain without an outside source. The ADC zero is measured with
 * the BNC cut off, all with the 25 MHz limiter on. 8.2.2 does the same through its calibration-curve objects (FUN_1001ef80, FUN_1001a972).
 */
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "model.h"

#define LOG(...)	do { if (log != NULL) log(larg, __VA_ARGS__); } while (0)

#define VC_STEP_COUNTS	80.0	/* offset step either side, in expected ADC counts */
#define VC_CLIP		120.0
#define VC_CENTERED	15.0
#define VC_RECENTER	8
#define VC_GAIN_TOL	0.007	/* counts per division, relative */
#define VC_ITER		8
#define VC_SETTLE_MS	5
#define VC_RELAY_MS	50	/* 8.2.2 waits 44 ms after a relay change (FUN_1000cf88) */
#define VC_VERT_RELAY_MS	100	/* m937x_vert_set(), measured: 0.2 s settles */
#define VC_CURVE_MIN	9.0	/* usable part of the gain-DAC curve, relative gain */
#define VC_CURVE_MAX	100.0
#define VC_VOFF3_RATIO	1.42	/* VOFF3 high over VOFF1 high, counts per code (measured, ch4) */
#define VC_FD		74	/* 3 us per sample at the 40 ns FD clock of init9374 */
#define VC_QUIET_VDIV	0.02
#define VC_FD_QUIET	(100000000u / M93_REC_POINTS / 40u - 1u)	/* 128 samples over 100 ms at 40 ns */

/* 8.2.2 ROM 0x1015f014: gain-DAC code to relative gain, nominal (FE n GAIN) */
static const struct { uint16_t code; float gain; } curve[] = {
	{ 0xffff, 8.40f }, { 0xefff, 8.45f }, { 0xdfff, 8.55f }, { 0xcfff, 8.80f }, { 0xbfff, 10.0f },
	{ 0xafff, 13.331f }, { 0x9fff, 18.449f }, { 0x8fff, 25.531f }, { 0x8000, 35.33f }, { 0x7000, 48.893f },
	{ 0x6000, 67.664f }, { 0x5000, 93.641f }, { 0x4000, 110.0f }, { 0x3000, 117.0f }, { 0x2000, 117.5f },
	{ 0x1000, 117.8f }, { 0x0000, 118.0f },
};
#define NCURVE	(sizeof(curve) / sizeof(curve[0]))

/* G1G0 code to gain factor (ROM 0x1015f160/164) */
static const float g_factor[3] = { 1.0f, 2.0f, 5.0f };

static float curve_gain(uint16_t code)
{
	unsigned i;

	for (i = 1; i < NCURVE; i++)
		if (code >= curve[i].code)
			return curve[i].gain + (curve[i - 1].gain - curve[i].gain) *
			    (float)(code - curve[i].code) / (float)(curve[i - 1].code - curve[i].code);
	return curve[NCURVE - 1].gain;
}

static uint16_t curve_code(float gain)
{
	unsigned i;

	if (gain <= curve[0].gain)
		return curve[0].code;
	for (i = 1; i < NCURVE; i++)
		if (gain <= curve[i].gain)
			return (uint16_t)(curve[i - 1].code - (curve[i - 1].code - curve[i].code) *
			    (gain - curve[i - 1].gain) / (curve[i].gain - curve[i - 1].gain));
	return curve[NCURVE - 1].code;
}

static int range_att(int range)
{
	double v = m93xx_range_vdiv(range);

	return v < 0.09 ? 1 : v < 0.9 ? 10 : 100;
}

static void wait_ms(m93xx_delay_fn delay, void *arg, unsigned ms)
{
	if (delay != NULL)
		delay(arg, ms);
}

/* mean ADC counts with the offset DAC at code */
static int mean_at(struct bus *bus, struct m93xx_regs *r, int ch, long code, m93xx_delay_fn delay, void *arg,
    float *mean)
{
	if (code < 0 || code > 0xffff)
		return -ERANGE;
	if (bus_write16(bus, M93_DAC_OFFSET(ch), (uint16_t)code) != 0)
		return -EIO;
	r->offset[ch] = (uint16_t)code;
	wait_ms(delay, arg, VC_SETTLE_MS);
	return m93xx_acq_mean(bus, r, ch, delay, arg, mean);
}

/*
 * Offset steps of about VC_STEP_COUNTS either side of *center: s = ADC counts per offset-DAC code (positive: a
 * higher code reads higher), and *center moves to the code for 0 counts. expect = counts per volt expected.
 */
static int slope(struct bus *bus, struct m93xx_regs *r, int ch, double expect, long *center, m93xx_delay_fn delay,
    void *arg, double *s)
{
	const struct m937x_eeprom *e = &r->ee937[ch];
	long step = lround(VC_STEP_COUNTS / fabs(expect * (double)e->voff_v));
	float lo, hi;
	int rv;

	double s_exp = -expect * (double)e->voff_v;	/* counts per code expected */
	float m;
	int i;

	if (step < 16)
		step = 16;
	/* recentre first: at a higher gain the old zero can be far off scale */
	for (i = 0; i < VC_RECENTER; i++) {
		if ((rv = mean_at(bus, r, ch, *center, delay, arg, &m)) != 0)
			return rv;
		if (fabsf(m) < VC_CENTERED)
			break;
		/* clipped: the reading says only the direction */
		*center -= fabsf(m) > VC_CLIP ? (m > 0 ? 1 : -1) * lround(VC_CLIP / s_exp) : lround((double)m / s_exp);
		if (*center < step || *center > 0xffff - step)
			return -ERANGE;
	}
	if ((rv = mean_at(bus, r, ch, *center - step, delay, arg, &lo)) != 0 ||
	    (rv = mean_at(bus, r, ch, *center + step, delay, arg, &hi)) != 0)
		return rv;
	if (fabsf(lo) > VC_CLIP || fabsf(hi) > VC_CLIP)
		return -ERANGE;
	*s = (double)(hi - lo) / (2.0 * (double)step);
	if (*s == 0)
		return -ERANGE;
	*center = lround((double)*center - (double)(hi + lo) / 2.0 / *s);
	return 0;
}

/* the calibration word: 1 Mohm DC with the 25 MHz limiter, so high-gain means are quieter */
static uint32_t cal_word(int ch, int att, int g)
{
	return m937x_fe_word(ch, 4, att, g, true) | FE937_BWL25;
}

/* the channel's front end with the BNC cut off ("HiZ, cal 50 ohm"), with or without VOFF3 */
static int cut_write(struct bus *bus, struct m93xx_regs *r, int ch, bool voff3)
{
	uint32_t fe = (r->fe24[ch] & ~(FE937_RELAY_MASK | FE937_VOFF3)) | FE937_RELAY_CUT;

	return m937x_fe_write(bus, r, ch, voff3 ? fe | FE937_VOFF3 : fe);
}

int m937x_vcal_run(struct bus *bus, struct m93xx_regs *r, int ch, int range, m93xx_delay_fn delay, void *arg,
    model_log_fn log, void *larg)
{
	const struct m937x_eeprom *e;
	struct m93xx_vcal *v;
	double vdiv = m93xx_range_vdiv(range), target, cpv, k, s = 0, s3 = 0, base;
	long center, cut;
	int att = range_att(range), ai = att == 1 ? 0 : att == 10 ? 1 : 2, g, it, rv;
	uint32_t fe;
	uint16_t code, code_prev = 0;
	double cpv_prev = 0, next;
	float need, mean;

	if (ch < 0 || ch > 3 || vdiv <= 0)
		return -EINVAL;
	e = &r->ee937[ch];
	v = &r->vcal[ch][range - M93_RANGE_MIN];
	if (!e->valid)
		return -ENODATA;
	v->valid = false;
	/*
	 * counts per offset-table volt for M93_COUNTS_PER_DIV at the BNC: the VOFF1 table's volts are referred to the
	 * BNC through the /1 path, so the attenuator counts relative to /1 (measured: /10 ranges read 1.0455 = the /1
	 * ratio higher than /1 ranges with the absolute ratios, docs/19 §2.20)
	 */
	target = M93_COUNTS_PER_DIV * (double)(e->att[ai] / e->att[0]) / vdiv;

	/* at and below VC_QUIET_VDIV the means wander with mains hum: spread the record over 5..6 mains periods */
	if (m93xx_record(bus, r, M93_REC_POINTS) != 0 ||
	    m93xx_timebase(bus, r, vdiv <= VC_QUIET_VDIV ? VC_FD_QUIET : VC_FD) != 0)
		return -EIO;
	center = e->voff_zero;

	/* the chain's gain constant, at G x2.5 (code 0) with the gain DAC at mid-scale */
	fe = cal_word(ch, att, 0);
	if ((rv = m937x_fe_write(bus, r, ch, fe)) != 0)
		return rv;
	wait_ms(delay, arg, VC_RELAY_MS);
	if (bus_write16(bus, M93_DAC_GAIN(ch), DAC_MID) != 0)
		return -EIO;
	r->gain[ch] = DAC_MID;
	if ((rv = slope(bus, r, ch, 1000.0, &center, delay, arg, &s)) != 0)
		return rv;
	cpv = fabs(s / (double)e->voff_v);
	k = cpv / (double)curve_gain(DAC_MID);
	LOG("  ch%d %g V/div: /%d, target %.0f counts/V, %.0f counts/V at G x2.5 and %04x\n", ch + 1, vdiv, att,
	    target, cpv, DAC_MID);

	/* the smallest G whose gain-DAC setting stays on the usable part of the curve */
	for (g = 0; g < 3; g++) {
		need = (float)(target / (k * g_factor[g]));
		if (need <= VC_CURVE_MAX)
			break;
	}
	if (g == 3 || need < VC_CURVE_MIN) {
		LOG("  ch%d %g V/div: out of reach (relative gain %.1f)\n", ch + 1, vdiv, (double)need);
		return -ERANGE;
	}
	code = curve_code(need);
	if ((rv = m937x_fe_write(bus, r, ch, cal_word(ch, att, g))) != 0)
		return rv;
	wait_ms(delay, arg, VC_RELAY_MS);

	/* the gain DAC: the curve is nominal, so measure and correct */
	for (it = 0; it < VC_ITER; it++) {
		if (bus_write16(bus, M93_DAC_GAIN(ch), code) != 0)
			return -EIO;
		r->gain[ch] = code;
		if ((rv = slope(bus, r, ch, target, &center, delay, arg, &s)) != 0)
			return rv;
		cpv = fabs(s / (double)e->voff_v);
		LOG("    G %d gain %04x: %.1f counts/V (%.2f%%)\n", g, code, cpv, (cpv / target - 1.0) * 100.0);
		if (fabs(cpv / target - 1.0) < VC_GAIN_TOL)
			break;
		/*
		 * the first step along the nominal curve; then a secant in log(counts/V) through the last two
		 * measurements, since a channel's curve can be steeper than the nominal one (ch3: -10, +5, -3, +1.4 %)
		 */
		if (it == 0 || cpv == cpv_prev) {
			next = (double)curve_code(curve_gain(code) * (float)(target / cpv));
		} else {
			next = (double)code + ((double)code - (double)code_prev) * log10(target / cpv) / log10(cpv / cpv_prev);
			next = next < 0 ? 0 : next > 0xffff ? 0xffff : next;
		}
		code_prev = code;
		cpv_prev = cpv;
		code = (uint16_t)lround(next);
	}
	if (it == VC_ITER)
		return -ERANGE;

	/*
	 * zero: with the BNC cut off ("HiZ, cal 50 ohm") and VOFF3 the offset DAC still reaches the amplifier, on the
	 * VOFF3 scale. Measured from the EEPROM's VOFF3 null (the factory bias code), the zero-count code there gives
	 * the chain's reading at 0 V in, even off scale; the VOFF1 0 V code minus that over the slope is the code for
	 * 0 counts.
	 */
	if ((rv = m937x_fe_write(bus, r, ch, cal_word(ch, att, g))) != 0 || (rv = cut_write(bus, r, ch, true)) != 0)
		return rv;
	wait_ms(delay, arg, VC_RELAY_MS);
	cut = e->voff3_null;
	if ((rv = slope(bus, r, ch, target * VC_VOFF3_RATIO, &cut, delay, arg, &s3)) != 0)
		return rv;
	base = s3 * ((double)e->voff3_null - (double)cut);
	v->zero = (uint16_t)lround((double)e->voff_zero - base / s);
	LOG("    baseline %.2f counts at 0 V with the input cut off: zero %04x\n", base, v->zero);
	if ((rv = m937x_fe_write(bus, r, ch, cal_word(ch, att, g))) != 0)
		return rv;
	wait_ms(delay, arg, VC_RELAY_MS);
	if ((rv = mean_at(bus, r, ch, v->zero, delay, arg, &mean)) != 0)
		return rv;
	LOG("    BNC at the zero: %.2f counts (0 with the input at 0 V)\n", (double)mean);

	v->gain = code;
	v->per_div = (float)(M93_COUNTS_PER_DIV / s);	/* codes per division: + moves the trace up */
	v->valid = true;
	r->vcal_g937[ch][range - M93_RANGE_MIN] = (uint8_t)g;
	/* the range at full bandwidth */
	return m937x_fe_write(bus, r, ch, m937x_fe_word(ch, 4, att, g, true));
}

int m937x_vert_set(struct bus *bus, struct m93xx_regs *r, int ch, int range, bool dc, double offset_div,
    m93xx_delay_fn delay, void *arg)
{
	const struct m93xx_vcal *v;
	double code;
	uint32_t fe, old;
	int rv;

	if (ch < 0 || ch > 3 || range < M93_RANGE_MIN || range > M93_RANGE_MAX)
		return -EINVAL;
	v = &r->vcal[ch][range - M93_RANGE_MIN];
	if (!v->valid)
		return -ENODATA;
	code = (double)v->zero + offset_div * (double)v->per_div;
	if (code < 0 || code > 0xffff)
		return -ERANGE;
	old = r->fe24[ch];
	/* the bandwidth limit stays as bwl9374 / m937x_bwl_set() left it (the trigger coupling row follows it) */
	fe = m937x_fe_word(ch, 4, range_att(range), r->vcal_g937[ch][range - M93_RANGE_MIN], dc) |
	    (old & (FE937_BWL25 | FE937_BWL200));
	if ((rv = m937x_fe_write(bus, r, ch, fe)) != 0)
		return rv;
	if (bus_write16(bus, M93_DAC_GAIN(ch), v->gain) != 0 || bus_write16(bus, M93_DAC_OFFSET(ch), (uint16_t)lround(code)) != 0)
		return -EIO;
	/* a relay change takes tens of ms (2 mV -> 1 V/div read -19.5 counts at once, -0.2 after 0.2 s) */
	wait_ms(delay, arg, ((old ^ fe) & FE937_RELAY_MASK) != 0 ? VC_VERT_RELAY_MS : VC_SETTLE_MS);
	r->gain[ch] = v->gain;
	r->offset[ch] = (uint16_t)lround(code);
	r->range[ch] = (uint8_t)range;
	r->cpl[ch] = dc ? CPL_DC1M : CPL_AC1M;
	return 0;
}

#define CAL937_HEAD	8	/* magic, version, payload size */

static uint32_t sum(const uint8_t *p, unsigned n)
{
	uint32_t s = 0;

	while (n-- > 0)
		s += *p++;
	return s;
}

int m937x_cal_pack(const struct m93xx_regs *r, uint8_t *buf, unsigned len)
{
	unsigned n = CAL937_HEAD + sizeof(r->vcal) + sizeof(r->vcal_g937) + sizeof(r->tcal937);
	uint32_t s;

	if (len < n + 4)
		return -ENOSPC;
	memcpy(buf, "C937", 4);
	buf[4] = M937X_CAL_VERSION;
	buf[5] = 0;
	buf[6] = (uint8_t)((n - CAL937_HEAD) >> 8);
	buf[7] = (uint8_t)(n - CAL937_HEAD);
	memcpy(buf + CAL937_HEAD, r->vcal, sizeof(r->vcal));
	memcpy(buf + CAL937_HEAD + sizeof(r->vcal), r->vcal_g937, sizeof(r->vcal_g937));
	memcpy(buf + CAL937_HEAD + sizeof(r->vcal) + sizeof(r->vcal_g937), r->tcal937, sizeof(r->tcal937));
	s = sum(buf, n);
	buf[n] = (uint8_t)(s >> 24);
	buf[n + 1] = (uint8_t)(s >> 16);
	buf[n + 2] = (uint8_t)(s >> 8);
	buf[n + 3] = (uint8_t)s;
	return (int)(n + 4);
}

int m937x_cal_unpack(struct m93xx_regs *r, const uint8_t *buf, unsigned len)
{
	unsigned n1 = CAL937_HEAD + sizeof(r->vcal) + sizeof(r->vcal_g937), n;
	uint32_t s;

	/* version 1: no threshold lines */
	if (len < 8 || memcmp(buf, "C937", 4) != 0 || (buf[4] != 1 && buf[4] != M937X_CAL_VERSION))
		return -EINVAL;
	n = buf[4] == 1 ? n1 : n1 + sizeof(r->tcal937);
	if (len != n + 4 || (unsigned)(buf[6] << 8 | buf[7]) != n - CAL937_HEAD)
		return -EINVAL;
	s = (uint32_t)buf[n] << 24 | (uint32_t)buf[n + 1] << 16 | (uint32_t)buf[n + 2] << 8 | buf[n + 3];
	if (s != sum(buf, n))
		return -EINVAL;
	memcpy(r->vcal, buf + CAL937_HEAD, sizeof(r->vcal));
	memcpy(r->vcal_g937, buf + CAL937_HEAD + sizeof(r->vcal), sizeof(r->vcal_g937));
	if (n > n1)
		memcpy(r->tcal937, buf + n1, sizeof(r->tcal937));
	return 0;
}
