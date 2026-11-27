/*
 * 9304 trigger threshold calibration of path A (docs/18 part 5), after 6.7.0's a8444: a DC level on the channel
 * from its offset DAC at ground coupling, and the threshold codes at which the comparator switches up and down,
 * fitted to a line against the ADC counts. 6.7.0 reads the comparator as serial device 13 (a7222, three reads per
 * code); here the trigger is the detector (see m93xx_tcal_run() in model.h).
 */
#include <errno.h>
#include <math.h>
#include <stddef.h>

#include "model.h"

#define TCAL_PROBE		0x100	/* offset DAC step that measures counts per code */
#define TCAL_COUNTS		30.0	/* counts between points */
#define TCAL_CLIP		110.0	/* a mean beyond this is clipped by the ADC */

/* nominal line (BBB 2026-11-16, CH1): -68.7 codes per count, rising switch at 0x81d0, 620 codes hysteresis */
#define TCAL_NOM_RISE		33230.0f
#define TCAL_NOM_FALL		32610.0f
#define TCAL_NOM_SLOPE		-68.7f

/* plausible lines (slope for a normal range; an inverting one has it positive) */
#define TCAL_SLOPE_MIN		-140.0
#define TCAL_SLOPE_MAX		-30.0
#define TCAL_HYST_MAX		30.0	/* counts */
#define TCAL_RESID_MAX		200.0	/* codes, about 3 counts */

static void wait_ms(m93xx_delay_fn delay, void *arg, unsigned ms)
{
	if (delay != NULL)
		delay(arg, ms);
}

static int set_offset(struct bus *bus, struct m93xx_regs *r, int ch, uint16_t code)
{
	r->offset[ch] = code;
	return bus_write16(bus, M93_DAC_OFFSET(ch), code) != 0 ? -EIO : 0;
}

/* a stimulus level: the offset DAC, settled like the thresholds */
static int stimulus(struct bus *bus, struct m93xx_regs *r, int ch, uint16_t code, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg)
{
	int rv = set_offset(bus, r, ch, code);

	wait_ms(delay, arg, settle_ms);
	return rv;
}

static int set_thr(struct bus *bus, struct m93xx_regs *r, uint16_t code)
{
	r->thr[0] = code;
	return bus_write16(bus, M93_THR_A, code) != 0 ? -EIO : 0;
}

/* threshold at far, armed, then at code: 1 if the trigger fired within settle_ms, 0 if not, or -errno */
static int fires(struct bus *bus, struct m93xx_regs *r, uint16_t far, uint16_t code, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg)
{
	bool fired;
	int rv;

	if ((rv = set_thr(bus, r, far)) != 0)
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
	rv = set_thr(bus, r, code);
	fired = m93xx_poll_ms(m93xx_acq_done, bus, settle_ms, delay, arg);
	rv |= m93xx_acq_stop(bus, r);
	return rv != 0 ? -EIO : fired;
}

/*
 * The switch point for an edge (falling: the user's, as for m93xx_trig_edge()). For the comparator, rising: from 0
 * (the highest level) the trigger fires for every code at or above it; falling: from 0xFFFF, at or below it. An
 * inverting range turns the user's edge into the comparator's other one.
 */
static int search(struct bus *bus, struct m93xx_regs *r, int ch, bool falling, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, uint16_t *code)
{
	bool down = falling != ((r->fe[ch] & FE_INVERT) != 0);
	uint16_t far = down ? 0xffff : 0;
	uint32_t lo = 0, hi = 0xffff, mid;
	int rv;

	if ((rv = m93xx_trig_edge(bus, r, ch, falling, TCPL_DC, far, delay, arg)) != 0)
		return rv;
	/* the far end itself must not fire, the other end must */
	if ((rv = fires(bus, r, far, down ? 0 : 0xffff, settle_ms, delay, arg)) <= 0)
		return rv < 0 ? rv : -ERANGE;
	while (hi - lo > 1) {
		mid = (lo + hi) / 2;
		if ((rv = fires(bus, r, far, (uint16_t)mid, settle_ms, delay, arg)) < 0)
			return rv;
		if ((rv != 0) != down)
			hi = mid;
		else
			lo = mid;
	}
	*code = (uint16_t)(down ? lo : hi);
	return 0;
}

static int measure(struct bus *bus, struct m93xx_regs *r, int ch, unsigned settle_ms, m93xx_delay_fn delay,
    void *arg, struct m93xx_tcal_point *pts, unsigned *npts)
{
	long center = r->offset[ch], off;
	float m0, m1, per_code;
	int k, rv, step;
	unsigned n = 0;

	/* counts per offset code, then steps of about TCAL_COUNTS around the channel's zero (m93xx_vert_set()) */
	if ((rv = stimulus(bus, r, ch, center, settle_ms, delay, arg)) != 0 ||
	    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m0)) != 0 ||
	    (rv = stimulus(bus, r, ch, (uint16_t)(center + TCAL_PROBE), settle_ms, delay, arg)) != 0 ||
	    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &m1)) != 0)
		return rv;
	per_code = (m1 - m0) / TCAL_PROBE;
	if (fabsf(per_code) < 1e-3f)
		return -ERANGE;
	step = (int)lroundf((float)TCAL_COUNTS / per_code);
	for (k = -(M93_TCAL_POINTS / 2); k <= M93_TCAL_POINTS / 2; k++) {
		off = center + (long)k * step;
		if (off < 0 || off > 0xffff)
			continue;
		pts[n].offset = (uint16_t)off;
		if ((rv = stimulus(bus, r, ch, pts[n].offset, settle_ms, delay, arg)) != 0 ||
		    (rv = m93xx_acq_mean(bus, r, ch, delay, arg, &pts[n].mean)) != 0)
			return rv;
		if (fabsf(pts[n].mean) > TCAL_CLIP)
			continue;
		if ((rv = search(bus, r, ch, false, settle_ms, delay, arg, &pts[n].rise)) != 0 ||
		    (rv = search(bus, r, ch, true, settle_ms, delay, arg, &pts[n].fall)) != 0)
			return rv;
		n++;
	}
	*npts = n;
	return 0;
}

int m93xx_tcal_fit(const struct m93xx_tcal_point *pts, unsigned n, bool inv, double hyst_min, struct m93xx_tcal *c)
{
	double sx = 0, sr = 0, sf = 0, sxx = 0, sxr = 0, sxf = 0, d, slope, rise, fall, e;
	unsigned i;

	if (n < 3)
		return -ERANGE;
	for (i = 0; i < n; i++) {
		sx += pts[i].mean;
		sr += pts[i].rise;
		sf += pts[i].fall;
		sxx += (double)pts[i].mean * pts[i].mean;
		sxr += (double)pts[i].mean * pts[i].rise;
		sxf += (double)pts[i].mean * pts[i].fall;
	}
	d = n * sxx - sx * sx;
	if (d <= 0)
		return -ERANGE;
	slope = ((n * sxr - sx * sr) + (n * sxf - sx * sf)) / (2 * d);
	rise = (sr - slope * sx) / n;
	fall = (sf - slope * sx) / n;
	if ((inv ? -slope : slope) < TCAL_SLOPE_MIN || (inv ? -slope : slope) > TCAL_SLOPE_MAX ||
	    (fall - rise) / slope <= hyst_min || (fall - rise) / slope > TCAL_HYST_MAX)
		return -ERANGE;
	for (i = 0; i < n; i++) {
		e = fabs(rise + slope * pts[i].mean - pts[i].rise);
		if (e > TCAL_RESID_MAX || fabs(fall + slope * pts[i].mean - pts[i].fall) > TCAL_RESID_MAX)
			return -ERANGE;
	}
	c->rise = (float)rise;
	c->fall = (float)fall;
	c->slope = (float)slope;
	c->valid = true;
	return 0;
}

int m93xx_tcal_run(struct bus *bus, struct m93xx_regs *r, int ch, bool inverting, unsigned settle_ms,
    m93xx_delay_fn delay, void *arg, struct m93xx_tcal_point *pts)
{
	struct m93xx_tcal_point local[M93_TCAL_POINTS];
	uint16_t fe[4], trig, tvext, thr, offset, gain;
	uint8_t range, cpl;
	uint32_t fd;
	unsigned n = 0;
	int i, rv, rv2 = 0;

	if (ch < 0 || ch > 3)
		return -EINVAL;
	for (i = 0; i < 4; i++)
		if (r->fe[i] & FE_50OHM)
			return -EBUSY;
	if (r->trig & TRIG_EXT50)
		return -EBUSY;
	if (pts == NULL)
		pts = local;
	for (i = 0; i < 4; i++)
		fe[i] = r->fe[i];
	trig = r->trig;
	tvext = r->tvext;
	thr = r->thr[0];
	offset = r->offset[ch];
	gain = r->gain[ch];
	range = r->range[ch];
	cpl = r->cpl[ch];
	fd = r->fd;

	/* the calibration range with its vertical calibration, if any (gain DAC, zero) */
	rv = m93xx_vert_set(bus, r, ch, inverting ? M93_TCAL_RANGE_INV : M93_TCAL_RANGE, CPL_GND, 0, delay, arg);
	if (rv >= 0)
		rv = m93xx_timebase(bus, r, MTB_FD_IDLE);
	if (rv >= 0)
		rv = measure(bus, r, ch, settle_ms, delay, arg, pts, &n);
	if (rv >= 0)
		rv = m93xx_tcal_fit(pts, n, inverting, 0, &r->tcal[ch][inverting]);

	r->gain[ch] = gain;
	r->range[ch] = range;
	r->cpl[ch] = cpl;
	if (bus_write16(bus, M93_DAC_GAIN(ch), gain) != 0)
		rv2 = -EIO;
	if (m93xx_timebase(bus, r, fd) != 0 || set_offset(bus, r, ch, offset) != 0 || set_thr(bus, r, thr) != 0 ||
	    m93xx_trig_write(bus, r, trig) != 0 || m93xx_tvext_write(bus, r, tvext, delay, arg) < 0)
		rv2 = -EIO;
	for (i = 0; i < 4; i++)
		if (r->fe[i] != fe[i] && m93xx_fe_write(bus, r, i, fe[i], delay, arg) < 0)
			rv2 = -EIO;
	return rv < 0 ? rv : rv2;
}

static const struct m93xx_tcal *line(const struct m93xx_regs *r, int ch, bool *inv)
{
	static const struct m93xx_tcal nominal[2] = {
		{ TCAL_NOM_RISE, TCAL_NOM_FALL, TCAL_NOM_SLOPE, true },
		{ TCAL_NOM_FALL, TCAL_NOM_RISE, -TCAL_NOM_SLOPE, true },	/* mirrored */
	};

	*inv = (r->fe[ch] & FE_INVERT) != 0;
	return r->tcal[ch][*inv].valid ? &r->tcal[ch][*inv] : &nominal[*inv];
}

uint16_t m93xx_tcal_code(const struct m93xx_regs *r, int ch, bool falling, double counts)
{
	const struct m93xx_tcal *c;
	bool inv;
	double code;

	if (ch < 0 || ch > 3)
		return 0xffff;
	c = line(r, ch, &inv);
	code = (falling ? c->fall : c->rise) + c->slope * counts;
	return code <= 0 ? 0 : code >= 0xffff ? 0xffff : (uint16_t)lround(code);
}

double m93xx_tcal_counts(const struct m93xx_regs *r, int ch)
{
	const struct m93xx_tcal *c;
	bool inv, falling;

	if (ch < 0 || ch > 3)
		return 0;
	c = line(r, ch, &inv);
	falling = ((r->trig & TRIG_RISE << 8) == 0) != inv;
	return ((double)r->thr[0] - (falling ? c->fall : c->rise)) / c->slope;
}
