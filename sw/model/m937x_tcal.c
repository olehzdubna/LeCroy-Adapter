/*
 * 937x trigger threshold calibration (docs/19 §2.23), after the 9304's m93xx_tcal_run(): the input cut off with
 * VOFF3, the offset DAC as the level, the trigger as the comparator detector, and a line of threshold code against
 * ADC counts.
 */
#include <errno.h>
#include <math.h>
#include <stddef.h>

#include "model.h"

#define TC_COUNTS		30.0	/* counts between points */
#define TC_CLIP			110.0	/* a mean beyond this is clipped by the ADC */
#define TC_RELAY_MS		100	/* m937x_vert_set() */
#define TC_VOFF3_RATIO		1.42	/* VOFF3 high over VOFF1 high, counts per code (m937x_vcal.c) */
#define TC_FD			74	/* 3 us per sample at the 40 ns FD clock of init9374 */
#define TC_CENTERED		15.0	/* counts: close enough to 0 to measure the slope from */
#define TC_WALK			100.0	/* counts per recentring step while clipped */
#define TC_RECENTER		12
#define TC_HYST_NOISE		15.0	/* counts: noise may hide the hysteresis (2 mV/div: -3) */

static void wait_ms(m93xx_delay_fn delay, void *arg, unsigned ms)
{
	if (delay != NULL)
		delay(arg, ms);
}

static int level(struct bus *bus, struct m93xx_regs *r, int ch, double code, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, float *mean)
{
	if (code < 0 || code > 0xffff)
		return -ERANGE;
	r->offset[ch] = (uint16_t)lround(code);
	if (bus_write16(bus, M93_DAC_OFFSET(ch), r->offset[ch]) != 0)
		return -EIO;
	wait_ms(delay, arg, settle_ms);
	return m93xx_acq_mean(bus, r, ch, delay, arg, mean);
}

static int set_thr(struct bus *bus, struct m93xx_regs *r, int ch, uint16_t code)
{
	r->thr937[ch] = code;
	return bus_write16(bus, M937_THR(ch), code) != 0 ? -EIO : 0;
}

/* threshold at far, armed, then at code: 1 if the trigger fired within settle_ms, 0 if not, or -errno */
static int fires(struct bus *bus, struct m93xx_regs *r, int ch, uint16_t far, uint16_t code, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg)
{
	bool fired;
	int rv;

	if ((rv = set_thr(bus, r, ch, far)) != 0)
		return rv;
	wait_ms(delay, arg, settle_ms);
	if (m93xx_acq_arm(bus, r, 0) != 0)
		return -EIO;
	if (!m93xx_poll_ms(m93xx_acq_ready, bus, M93_READY_MS, delay, arg)) {
		m93xx_acq_stop(bus, r);
		return -ETIMEDOUT;
	}
	if (m93xx_acq_done(bus)) {		/* fired before the move: the comparator was not on the quiet side */
		m93xx_acq_stop(bus, r);
		return -ERANGE;
	}
	rv = set_thr(bus, r, ch, code);
	fired = m93xx_poll_ms(m93xx_acq_done, bus, settle_ms, delay, arg);
	rv |= m93xx_acq_stop(bus, r);
	return rv != 0 ? -EIO : fired;
}

/* rising: from 0 (the highest level) the trigger fires for every code at or above the switch; falling: from 0xFFFF */
static int search(struct bus *bus, struct m93xx_regs *r, int ch, bool falling, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, uint16_t *code)
{
	uint16_t far = falling ? 0xffff : 0;
	uint32_t lo = 0, hi = 0xffff, mid;
	int rv;

	if ((rv = m937x_trig_edge(bus, r, ch, falling, TCPL_DC, far)) != 0)
		return rv;
	if ((rv = fires(bus, r, ch, far, falling ? 0 : 0xffff, settle_ms, delay, arg)) <= 0)
		return rv < 0 ? rv : -ERANGE;
	while (hi - lo > 1) {
		mid = (lo + hi) / 2;
		if ((rv = fires(bus, r, ch, far, (uint16_t)mid, settle_ms, delay, arg)) < 0)
			return rv;
		if ((rv != 0) != falling)
			hi = mid;
		else
			lo = mid;
	}
	*code = (uint16_t)(falling ? lo : hi);
	return 0;
}

static int measure(struct bus *bus, struct m93xx_regs *r, int ch, const struct m93xx_vcal *v, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, struct m93xx_tcal_point *pts, unsigned *npts)
{
	const struct m937x_eeprom *e = &r->ee937[ch];
	double s3 = TC_VOFF3_RATIO * M93_COUNTS_PER_DIV / (double)v->per_div, center, step, code;
	float m0, m1;
	unsigned n = 0;
	int k, rv;

	/*
	 * the code for 0 counts on the VOFF3 scale, from the vertical calibration (m937x_vcal_run(): base = s x
	 * (voff_zero - zero) counts at the VOFF3 null), then measured: counts per code over one step
	 */
	center = (double)e->voff3_null - ((double)e->voff_zero - (double)v->zero) / TC_VOFF3_RATIO;
	/* the estimate is coarse at high gain (x12.5: clipped): walk to 0 counts on the nominal slope */
	for (k = 0; k < TC_RECENTER; k++) {
		if ((rv = level(bus, r, ch, center, settle_ms, delay, arg, &m0)) != 0)
			return rv;
		if (fabsf(m0) <= TC_CENTERED)
			break;
		center -= fabsf(m0) > TC_CLIP ? (m0 > 0 ? TC_WALK : -TC_WALK) / s3 : (double)m0 / s3;
	}
	if (k == TC_RECENTER)
		return -ERANGE;
	step = TC_COUNTS / s3;
	if ((rv = level(bus, r, ch, center + step, settle_ms, delay, arg, &m1)) != 0)
		return rv;
	if (fabsf(m0) > TC_CLIP || fabsf(m1) > TC_CLIP || fabsf(m1 - m0) < 3.0f)
		return -ERANGE;
	step = TC_COUNTS * step / (double)(m1 - m0);
	center -= (double)m0 * step / TC_COUNTS;
	for (k = -(M93_TCAL_POINTS / 2); k <= M93_TCAL_POINTS / 2; k++) {
		code = center + k * step;
		if ((rv = level(bus, r, ch, code, settle_ms, delay, arg, &pts[n].mean)) != 0)
			return rv;
		pts[n].offset = r->offset[ch];
		if (fabsf(pts[n].mean) > TC_CLIP)
			continue;
		if ((rv = search(bus, r, ch, false, settle_ms, delay, arg, &pts[n].rise)) != 0 ||
		    (rv = search(bus, r, ch, true, settle_ms, delay, arg, &pts[n].fall)) != 0)
			return rv;
		n++;
	}
	*npts = n;
	return 0;
}

int m937x_tcal_run(struct bus *bus, struct m93xx_regs *r, int ch, int range, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, struct m93xx_tcal_point *pts)
{
	struct m93xx_tcal_point local[M93_TCAL_POINTS];
	const struct m93xx_vcal *v;
	uint32_t fe[4], tribt, fd;
	uint16_t thr[5], offset, gain;
	uint8_t tcpl[5], tsrc, rng, cpl;
	unsigned n = 0, g;
	int i, rv, rv2 = 0;

	if (ch < 0 || ch > 3 || range < M93_RANGE_MIN || range > M93_RANGE_MAX)
		return -EINVAL;
	v = &r->vcal[ch][range - M93_RANGE_MIN];
	g = r->vcal_g937[ch][range - M93_RANGE_MIN];
	if (!v->valid || !r->ee937[ch].valid || v->per_div == 0 || g > 2)
		return -ENODATA;
	if (pts == NULL)
		pts = local;
	for (i = 0; i < 4; i++)
		fe[i] = r->fe24[i];
	for (i = 0; i < 5; i++) {
		tcpl[i] = r->tcpl937[i];
		thr[i] = r->thr937[i];
	}
	tsrc = r->tsrc937;
	tribt = r->tribt937;
	offset = r->offset[ch];
	gain = r->gain[ch];
	rng = r->range[ch];
	cpl = r->cpl[ch];
	fd = r->fd;

	rv = m937x_vert_set(bus, r, ch, range, true, 0, delay, arg);
	if (rv == 0)
		rv = m937x_fe_write(bus, r, ch, (r->fe24[ch] & ~(FE937_RELAY_MASK | FE937_VOFF3)) | FE937_RELAY_CUT |
		    FE937_VOFF3);
	wait_ms(delay, arg, TC_RELAY_MS);
	if (rv == 0)
		rv = m93xx_timebase(bus, r, TC_FD);
	if (rv == 0)
		rv = measure(bus, r, ch, v, settle_ms, delay, arg, pts, &n);
	if (rv == 0)
		rv = m93xx_tcal_fit(pts, n, false, -TC_HYST_NOISE, &r->tcal937[ch][g]);

	r->tsrc937 = tsrc;
	r->tribt937 = tribt;
	for (i = 0; i < 5; i++) {
		r->tcpl937[i] = tcpl[i];
		r->thr937[i] = thr[i];
	}
	for (i = 0; i < 4; i++)
		if (m937x_fe_write(bus, r, i, fe[i]) != 0)
			rv2 = -EIO;
	r->gain[ch] = gain;
	r->offset[ch] = offset;
	r->range[ch] = rng;
	r->cpl[ch] = cpl;
	if (bus_write16(bus, M93_DAC_GAIN(ch), gain) != 0 || bus_write16(bus, M93_DAC_OFFSET(ch), offset) != 0 ||
	    m93xx_timebase(bus, r, fd) != 0 || m937x_trig_apply(bus, r) != 0)
		rv2 = -EIO;
	wait_ms(delay, arg, TC_RELAY_MS);
	return rv != 0 ? rv : rv2;
}

int m937x_tcal_code(const struct m93xx_regs *r, int ch, bool falling, double counts, uint16_t *code)
{
	const struct m93xx_tcal *c;
	double x;

	if (ch < 0 || ch > 3)
		return -EINVAL;
	if (r->range[ch] < M93_RANGE_MIN || r->range[ch] > M93_RANGE_MAX || r->vcal_g937[ch][r->range[ch] - M93_RANGE_MIN] > 2)
		return -ENODATA;
	c = &r->tcal937[ch][r->vcal_g937[ch][r->range[ch] - M93_RANGE_MIN]];
	if (!c->valid)
		return -ENODATA;
	x = (falling ? c->fall : c->rise) + c->slope * counts;
	*code = x <= 0 ? 0 : x >= 0xffff ? 0xffff : (uint16_t)lround(x);
	return 0;
}
