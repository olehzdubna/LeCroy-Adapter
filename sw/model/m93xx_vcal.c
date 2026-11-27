/*
 * 9304 vertical calibration (docs/18 part 8), after 6.7.0's a9e54: per channel and range, the gain DAC for
 * M93_COUNTS_PER_DIV and the offset DAC for 0 counts at 0 V, measured with VCAL, the CAL DAC at the amplifier input
 * at ground coupling (see m93xx_vcal_run() in model.h).
 */
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "model.h"

#define VCAL_DIV		1.5	/* stimulus, divisions either side */
#define VCAL_MAX_MV		2400.0	/* the 1/4 tap: 0x7FFF -+ 31457 codes */
#define VCAL_TAP40_MV		225.0	/* 6.7.0 a91d4: the 1/40 tap below this */
#define VCAL_CPD_TOL		0.05	/* counts per division */
#define VCAL_ZERO_TOL		0.1	/* counts */
#define VCAL_STEPS		8
#define VCAL_PROBE_COUNTS	8.0	/* offset probe: at least this many counts */
#define VCAL_CLIP		120.0
#define VCAL_CPD_ACCEPT		0.125	/* after VCAL_STEPS: the best within 0.5 % */
#define VCAL_SCALE_DIV		2.0	/* offset scale measured over +- this */
#define VCAL_DITHER		4	/* gain means at offsets a quarter count apart (struct dither) */
/*
 * At and below VCAL_QUIET_VDIV the noise is mostly mains hum (the mean of a 25.6 us record wanders by +-1 count
 * at 2 mV/div, BBB 2026-11-16): the record spans 100 ms there, 5 periods at 50 Hz and 6 at 60 Hz.
 */
#define VCAL_QUIET_VDIV		0.02
#define VCAL_FD_QUIET		(100000000u / 128u / 10u - 1u)	/* 781.25 us/sample */

/* 6.7.0 ROM 0xF00BE order: 2, 5, 10 ... 5000 mV */
static const double range_vdiv[M93_RANGE_MAX - M93_RANGE_MIN + 1] = {
	0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5,
};

double m93xx_range_vdiv(int range)
{
	return range < M93_RANGE_MIN || range > M93_RANGE_MAX ? 0 : range_vdiv[range - M93_RANGE_MIN];
}

static void wait_ms(m93xx_delay_fn delay, void *arg, unsigned ms)
{
	if (delay != NULL)
		delay(arg, ms);
}

static int dac(struct bus *bus, uint32_t addr, long code, unsigned settle_ms, m93xx_delay_fn delay, void *arg)
{
	int rv = bus_write16(bus, addr, (uint16_t)(code < 0 ? 0 : code > 0xffff ? 0xffff : code)) != 0 ? -EIO : 0;

	wait_ms(delay, arg, settle_ms);
	return rv;
}

/* VCAL in mV at the amplifier input: the 1/40 tap (CAL40) below VCAL_TAP40_MV, as 6.7.0's a91d4 */
static int vcal(struct bus *bus, struct m93xx_regs *r, double mv, unsigned settle_ms, m93xx_delay_fn delay,
    void *arg)
{
	bool tap40 = fabs(mv) < VCAL_TAP40_MV;
	uint16_t w = (uint16_t)((r->trig & ~(TRIG_CAL40 << 8)) | (tap40 ? TRIG_CAL40 << 8 : 0));

	if (w != r->trig && m93xx_trig_write(bus, r, w) != 0)
		return -EIO;
	return dac(bus, M93_DAC_CAL, lround(M93_VCAL_ZERO - mv * M93_VCAL_CODES_PER_MV * (tap40 ? 10 : 1)), settle_ms,
	    delay, arg);
}

/*
 * Dither for the gain measurement: at 5 V/div the signal has no noise, every sample of a record is the same, and a
 * mean moves in whole counts, 4 % of the +-12 count stimulus (BBB 2026-11-16). So each mean is taken at n offset
 * DAC codes a 1/n count apart around the zero (the offset scale does not depend on the gain).
 */
struct dither {
	long zero;
	double step;		/* offset codes per 1/n count */
	unsigned n;
};

static int dithered_mean(struct bus *bus, struct m93xx_regs *r, int ch, const struct dither *d, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, float *mean)
{
	float m, sum = 0;
	unsigned j;
	int rv;

	for (j = 0; j < d->n; j++) {
		if ((d->n > 1 && (rv = dac(bus, M93_DAC_OFFSET(ch), d->zero + lround(j * d->step), settle_ms, delay,
		    arg)) != 0) || (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m)) != 0)
			return rv;
		sum += m - (float)j / (float)d->n;	/* the dither itself out */
	}
	*mean = sum / (float)d->n;
	return 0;
}

/* counts per division at a gain DAC code */
static int cpd_at(struct bus *bus, struct m93xx_regs *r, int ch, double vdiv, long gain, const struct dither *d,
    unsigned settle_ms, m93xx_delay_fn delay, void *arg, double *cpd)
{
	double mv = fmin(VCAL_DIV * vdiv * 1000, VCAL_MAX_MV);
	float p, n;
	int rv;

	if ((rv = dac(bus, M93_DAC_GAIN(ch), gain, 0, delay, arg)) != 0 ||
	    (rv = vcal(bus, r, mv, settle_ms, delay, arg)) != 0 ||
	    (rv = dithered_mean(bus, r, ch, d, settle_ms, delay, arg, &p)) != 0 ||
	    (rv = vcal(bus, r, -mv, settle_ms, delay, arg)) != 0 ||
	    (rv = dithered_mean(bus, r, ch, d, settle_ms, delay, arg, &n)) != 0)
		return rv;
	if (fabsf(p) > VCAL_CLIP || fabsf(n) > VCAL_CLIP)
		return -ERANGE;
	*cpd = (p - n) / (2 * mv / (vdiv * 1000));
	return 0;
}

/*
 * The gain DAC for M93_COUNTS_PER_DIV: secant steps inside a bracket (the gain rises with the code, flattening
 * towards M93_GAIN_MIN, where 5 V/div lands), bisection when a step leaves it.
 */
static int find_gain(struct bus *bus, struct m93xx_regs *r, int ch, double vdiv, const struct dither *d,
    unsigned settle_ms, m93xx_delay_fn delay, void *arg, struct m93xx_vcal_report *rep, uint16_t *gain)
{
	double lo = M93_GAIN_MIN, hi = M93_GAIN_MAX, x0 = DAC_MID, x1, x2, f0, f1, best = 0, best_f = 0;
	int rv, i;

	if ((rv = cpd_at(bus, r, ch, vdiv, lround(x0), d, settle_ms, delay, arg, &f0)) != 0)
		return rv;
	rep->cpd_mid = (float)f0;
	if (f0 <= 0)
		return -ERANGE;
	if (f0 < M93_COUNTS_PER_DIV)
		lo = x0;
	else
		hi = x0;
	x1 = fmin(fmax(x0 * M93_COUNTS_PER_DIV / f0, lo), hi);	/* gain about proportional */
	for (i = 0; i < VCAL_STEPS; i++) {
		rep->steps++;
		if ((rv = cpd_at(bus, r, ch, vdiv, lround(x1), d, settle_ms, delay, arg, &f1)) != 0)
			return rv;
		if (best == 0 || fabs(f1 - M93_COUNTS_PER_DIV) < fabs(best_f - M93_COUNTS_PER_DIV)) {
			best = x1;
			best_f = f1;
		}
		if (fabs(f1 - M93_COUNTS_PER_DIV) < VCAL_CPD_TOL)
			break;
		if (f1 < M93_COUNTS_PER_DIV)
			lo = x1;
		else
			hi = x1;
		x2 = f1 != f0 ? x1 + (M93_COUNTS_PER_DIV - f1) * (x1 - x0) / (f1 - f0) : lo - 1;
		if (!(x2 > lo && x2 < hi))
			x2 = (lo + hi) / 2;
		if (lround(x2) == lround(x1) || hi - lo < 2)
			break;
		x0 = x1;
		f0 = f1;
		x1 = x2;
	}
	rep->cpd = (float)best_f;
	if (fabs(best_f - M93_COUNTS_PER_DIV) >= VCAL_CPD_ACCEPT)
		return -ERANGE;
	*gain = (uint16_t)lround(best);
	return 0;
}

/* the offset DAC for an ADC mean of 0 at 0 V, and its codes per division */
static int find_zero(struct bus *bus, struct m93xx_regs *r, int ch, unsigned settle_ms, m93xx_delay_fn delay,
    void *arg, struct m93xx_vcal_report *rep, uint16_t *zero, float *per_div)
{
	double x = DAC_MID, k, d;
	float m0, m1;
	int rv, i;

	if ((rv = vcal(bus, r, 0, settle_ms, delay, arg)) != 0 ||
	    (rv = dac(bus, M93_DAC_OFFSET(ch), lround(x), settle_ms, delay, arg)) != 0 ||
	    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m0)) != 0)
		return rv;
	rep->zero_mid = m0;
	/* counts per offset code: a probe step large enough to see */
	for (d = 0x40;; d *= 2) {
		if ((rv = dac(bus, M93_DAC_OFFSET(ch), lround(x + d), settle_ms, delay, arg)) != 0 ||
		    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m1)) != 0)
			return rv;
		if (fabsf(m1 - m0) >= VCAL_PROBE_COUNTS && fabsf(m1) < VCAL_CLIP && fabsf(m0) < VCAL_CLIP)
			break;
		if (d >= 0x4000)
			return -ERANGE;
	}
	k = (m1 - m0) / d;
	for (i = 0; i < VCAL_STEPS; i++) {
		rep->steps++;
		x = fmin(fmax(x - m0 / k, 0), 0xffff);
		if ((rv = dac(bus, M93_DAC_OFFSET(ch), lround(x), settle_ms, delay, arg)) != 0 ||
		    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m0)) != 0)
			return rv;
		rep->zero = m0;
		if (fabsf(m0) < VCAL_ZERO_TOL || fabsf(m0) < fabs(k))
			break;	/* within tolerance, or within one code */
	}
	if (fabsf(m0) >= fmax(0.5, fabs(k)))
		return -ERANGE;
	*zero = (uint16_t)lround(x);
	/* the scale over +-VCAL_SCALE_DIV: the probe step alone was 10 % off (BBB 2026-11-16, 1 V/div) */
	d = VCAL_SCALE_DIV * M93_COUNTS_PER_DIV / k;
	if ((rv = dac(bus, M93_DAC_OFFSET(ch), lround(x + d), settle_ms, delay, arg)) != 0 ||
	    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m1)) != 0 ||
	    (rv = dac(bus, M93_DAC_OFFSET(ch), lround(x - d), settle_ms, delay, arg)) != 0 ||
	    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m0)) != 0)
		return rv;
	if (fabsf(m1) > VCAL_CLIP || fabsf(m0) > VCAL_CLIP || m1 == m0)
		return -ERANGE;
	*per_div = (float)(M93_COUNTS_PER_DIV * (double)(lround(x + d) - lround(x - d)) / (m1 - m0));
	return 0;
}

int m93xx_vcal_run(struct bus *bus, struct m93xx_regs *r, int ch, int range, unsigned settle_ms, m93xx_delay_fn delay,
    void *arg, struct m93xx_vcal_report *rep)
{
	struct m93xx_vcal_report local = { 0 };
	struct m93xx_vcal *v;
	uint16_t fe, trig, gain, offset, g = DAC_MID, z = DAC_MID;
	uint32_t fd;
	struct dither dith;
	float per_div;
	bool quiet;
	int i, rv, rv2 = 0;

	if (ch < 0 || ch > 3 || range < M93_RANGE_MIN || range > M93_RANGE_MAX)
		return -EINVAL;
	for (i = 0; i < 4; i++)
		if (r->fe[i] & FE_50OHM)
			return -EBUSY;
	if (r->trig & TRIG_EXT50)
		return -EBUSY;
	if (rep == NULL)
		rep = &local;
	fe = r->fe[ch];
	trig = r->trig;
	gain = r->gain[ch];
	offset = r->offset[ch];
	fd = r->fd;

	quiet = m93xx_range_vdiv(range) <= VCAL_QUIET_VDIV;
	rv = m93xx_fe_write(bus, r, ch, (uint16_t)(m93xx_fe_word(range, CPL_GND) | (fe & (FE_TRIG1 | FE_TRIG2 | FE_BWL))),
	    delay, arg);
	if (rv >= 0)
		rv = m93xx_timebase(bus, r, quiet ? VCAL_FD_QUIET : MTB_FD_IDLE);
	/* zero first with the gain at mid, so the gain stimulus stays inside the ADC, then gain, then zero again */
	if (rv >= 0)
		rv = dac(bus, M93_DAC_GAIN(ch), DAC_MID, settle_ms, delay, arg);
	if (rv >= 0)
		rv = find_zero(bus, r, ch, settle_ms, delay, arg, rep, &z, &per_div);
	if (rv >= 0) {
		/* quiet ranges: slow records, the hum dithers them; the others: 4 offsets a quarter count apart */
		dith.zero = z;
		dith.n = quiet ? 1 : VCAL_DITHER;
		dith.step = per_div / M93_COUNTS_PER_DIV / dith.n;
		rv = find_gain(bus, r, ch, m93xx_range_vdiv(range), &dith, settle_ms, delay, arg, rep, &g);
	}
	if (rv >= 0)
		rv = dac(bus, M93_DAC_GAIN(ch), g, settle_ms, delay, arg);
	if (rv >= 0)
		rv = find_zero(bus, r, ch, settle_ms, delay, arg, rep, &z, &per_div);
	if (rv >= 0) {
		v = &r->vcal[ch][range - M93_RANGE_MIN];
		v->gain = g;
		v->zero = z;
		v->per_div = per_div;
		v->valid = true;
	}

	if (vcal(bus, r, 0, 0, delay, arg) != 0 || dac(bus, M93_DAC_CAL, DAC_MID, 0, delay, arg) != 0 ||
	    m93xx_trig_write(bus, r, trig) != 0 || dac(bus, M93_DAC_GAIN(ch), gain, 0, delay, arg) != 0 ||
	    dac(bus, M93_DAC_OFFSET(ch), offset, 0, delay, arg) != 0 || m93xx_timebase(bus, r, fd) != 0 ||
	    m93xx_fe_write(bus, r, ch, fe, delay, arg) < 0)
		rv2 = -EIO;
	return rv < 0 ? rv : rv2;
}

int m93xx_vert_set(struct bus *bus, struct m93xx_regs *r, int ch, int range, int coupling, double offset_div,
    m93xx_delay_fn delay, void *arg)
{
	const struct m93xx_vcal *v;
	int w, grade;
	double off;

	if (ch < 0 || ch > 3 || (w = m93xx_fe_word(range, coupling)) < 0)
		return -EINVAL;
	grade = m93xx_fe_write(bus, r, ch, (uint16_t)(w | (r->fe[ch] & (FE_TRIG1 | FE_TRIG2 | FE_BWL))), delay, arg);
	if (grade < 0)
		return grade;
	r->range[ch] = (uint8_t)range;
	r->cpl[ch] = (uint8_t)coupling;
	v = &r->vcal[ch][range - M93_RANGE_MIN];
	r->gain[ch] = v->valid ? v->gain : DAC_MID;
	off = v->valid ? v->zero + offset_div * v->per_div : DAC_MID;
	r->offset[ch] = (uint16_t)(off < 0 ? 0 : off > 0xffff ? 0xffff : lround(off));
	if (bus_write16(bus, M93_DAC_GAIN(ch), r->gain[ch]) != 0 || bus_write16(bus, M93_DAC_OFFSET(ch), r->offset[ch]) != 0)
		return -EIO;
	return grade;
}

#define CAL_HEAD	8	/* magic, version, payload size */

static uint32_t sum(const uint8_t *p, unsigned n)
{
	uint32_t s = 0;

	while (n-- > 0)
		s += *p++;
	return s;
}

int m93xx_cal_pack(const struct m93xx_regs *r, uint8_t *buf, unsigned len)
{
	unsigned n = CAL_HEAD + sizeof(r->tcal) + sizeof(r->vcal);
	uint32_t s;

	if (len < n + 4)
		return -ENOSPC;
	memcpy(buf, "C93", 4);
	buf[4] = M93_CAL_VERSION;
	buf[5] = 0;
	buf[6] = (uint8_t)((n - CAL_HEAD) >> 8);
	buf[7] = (uint8_t)(n - CAL_HEAD);
	memcpy(buf + CAL_HEAD, r->tcal, sizeof(r->tcal));
	memcpy(buf + CAL_HEAD + sizeof(r->tcal), r->vcal, sizeof(r->vcal));
	s = sum(buf, n);
	buf[n] = (uint8_t)(s >> 24);
	buf[n + 1] = (uint8_t)(s >> 16);
	buf[n + 2] = (uint8_t)(s >> 8);
	buf[n + 3] = (uint8_t)s;
	return (int)(n + 4);
}

int m93xx_cal_unpack(struct m93xx_regs *r, const uint8_t *buf, unsigned len)
{
	unsigned n = CAL_HEAD + sizeof(r->tcal) + sizeof(r->vcal);
	uint32_t s;

	if (len != n + 4 || memcmp(buf, "C93", 4) != 0 || buf[4] != M93_CAL_VERSION ||
	    (unsigned)(buf[6] << 8 | buf[7]) != n - CAL_HEAD)
		return -EINVAL;
	s = (uint32_t)buf[n] << 24 | (uint32_t)buf[n + 1] << 16 | (uint32_t)buf[n + 2] << 8 | buf[n + 3];
	if (s != sum(buf, n))
		return -EINVAL;
	memcpy(r->tcal, buf + CAL_HEAD, sizeof(r->tcal));
	memcpy(r->vcal, buf + CAL_HEAD + sizeof(r->tcal), sizeof(r->vcal));
	return 0;
}
