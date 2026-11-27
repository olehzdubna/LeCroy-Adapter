/*
 * 9304 acquisition (docs/18 part 7), after 6.7.0's forced-trigger path 2be4a, the stop b5cfc, the
 * end-of-acquisition interrupt 2a65a (level 6 = _ITMB) and the TBData read 2b028.
 *
 * While armed the buffer memory is written continuously: reads change and CPU writes do not stick. Only after
 * m93xx_acq_stop() does the buffer hold the record. The record's position in the ring comes from the MTB411's
 * EA, to 16 words; after a real trigger RT places the trigger to a fraction of a sample.
 */
#include <errno.h>
#include <stddef.h>

#include "model.h"

/* stop to readout, in sample periods: 4 measured at 20 us/sample, doubled */
#define ACQ_TRIG_LAT		5.25	/* samples from the trigger to the end, beyond PO and RT (measured) */
#define ACQ_SETTLE_SAMPLES	8
#define ACQ_SETTLE_MIN_NS	20000u

int m93xx_record(struct bus *bus, struct m93xx_regs *r, uint32_t points)
{
	if (points < 16 || points > M93X_REC_MAX(r) || points % 16 != 0)
		return -EINVAL;
	r->rec = points;
	return m93xx_write_be(bus, M93_MTB + 0x04, points / 16 + 1, 2);
}

int m93xx_timebase(struct bus *bus, struct m93xx_regs *r, uint32_t fd)
{
	r->fd = fd;
	return m93xx_write_be(bus, M93_MTB + MTB_FD, fd, 4);
}

uint64_t m93xx_sample_ns(const struct m93xx_regs *r)
{
	/* 937x _TRIB DISFD or n = 1: the MTB411 FD is not in the path, fd_clk_ns is the sample period */
	if ((r->trib & TRIB_DISFD) || (r->trib != 0 && (r->trib & 15u) == 15u))
		return r->fd_clk_ns;
	return (r->fd_clk_ns != 0 ? r->fd_clk_ns : 10u) * ((uint64_t)r->fd + 1);
}

uint64_t m93xx_acq_fill_ns(const struct m93xx_regs *r)
{
	return m93xx_ring_words(r) * m93xx_sample_ns(r);
}

uint64_t m93xx_acq_settle_ns(const struct m93xx_regs *r)
{
	uint64_t ns = ACQ_SETTLE_SAMPLES * m93xx_sample_ns(r);

	return ns > ACQ_SETTLE_MIN_NS ? ns : ACQ_SETTLE_MIN_NS;
}

int m93xx_acq_arm(struct bus *bus, struct m93xx_regs *r, uint32_t post)
{
	int rv = 0;

	if (r->swreg & SWREG_RMIE) {
		r->swreg &= (uint8_t)~SWREG_RMIE;
		rv |= bus_write8(bus, M93_SWREG, r->swreg);
	}
	rv |= bus_write16(bus, M93_ACQCTL(0), MMC_MODE_FORCED);	/* class 0 shadow 0 | 0x43e */
	rv |= bus_write16(bus, M93_ACQCTL(0) + 2, 0);
	/*
	 * 937x (_TRIB set): ITTEP 0 before every arm, ahead of +0x0e as in 8.2.2's apply (FUN_1000bfee). Without it
	 * RT, DRT and IT miss the trigger by up to one 32 ns RT tick, at random; after +0x0e it zeroes them
	 * (docs/19 §2.26).
	 */
	if (r->trib != 0)
		rv |= m93xx_write_be(bus, M93_MTB + MTB_ITTEP, 0, 2);
	rv |= m93xx_write_be(bus, M93_MTB + 0x0e, 0, 1);
	rv |= m93xx_write_be(bus, M93_MTB + MTB_PE, m93xx_ring_words(r) / 16 - 1, 2);	/* the whole ring */
	rv |= m93xx_write_be(bus, M93_MTB + MTB_PO, post, 4);
	rv |= m93xx_write_be(bus, M93_MTB + MTB_RUN, 1, 1);
	return rv != 0 ? -EIO : 0;
}

bool m93xx_acq_ready(struct bus *bus)
{
	uint8_t st;

	return m93xx_mtb_read(bus, MTB_RUN, &st, 1) == 0 && (st & MTB_ST_READY) != 0;
}

int m93xx_acq_force(struct bus *bus)
{
	return m93xx_write_be(bus, M93_MTB + MTB_FORCE, 1, 2);
}

bool m93xx_acq_done(struct bus *bus)
{
	return (bus_status(bus) & STATUS_ITMB) == 0;
}

int m93xx_acq_stop(struct bus *bus, struct m93xx_regs *r)
{
	int rv = 0;

	(void)r;
	rv |= m93xx_write_be(bus, M93_MTB + MTB_RUN, 0, 1);
	rv |= m93xx_write_be(bus, M93_MTB + 0x0e, 0, 1);
	return rv != 0 ? -EIO : 0;
}

int m93xx_acq_info(struct bus *bus, struct m93xx_acq_info *ai)
{
	uint8_t b[MTB_RT + 4];

	if (m93xx_mtb_read(bus, 0, b, sizeof(b)) != 0)
		return -EIO;
	ai->st = b[MTB_RUN];
	ai->ea = (unsigned)b[MTB_EA] << 8 | b[MTB_EA + 1];
	ai->it = (uint16_t)(b[MTB_IT] << 8 | b[MTB_IT + 1]);
	ai->rt = (uint32_t)b[MTB_RT] << 24 | (uint32_t)b[MTB_RT + 1] << 16 | (uint32_t)b[MTB_RT + 2] << 8 | b[MTB_RT + 3];
	ai->drt = 0;
	return 0;
}

double m93xx_acq_trig_pos(const struct m93xx_regs *r, const struct m93xx_acq_info *ai, unsigned n, uint32_t post)
{
	return (double)n - ACQ_TRIG_LAT - 16.0 * post - (double)ai->rt / ((double)r->fd + 1);
}

int m93xx_acq_end_block(struct bus *bus, const struct m93xx_regs *r, unsigned *ea)
{
	uint8_t b[2];

	if (m93xx_mtb_read(bus, MTB_EA, b, 2) != 0)
		return -EIO;
	*ea = (unsigned)b[0] << 8 | b[1];
	return *ea * 16 < m93xx_ring_words(r) ? 0 : -ERANGE;
}

int m93xx_acq_read(struct bus *bus, const struct m93xx_regs *r, int ch, unsigned ea, uint16_t *buf, unsigned n)
{
	unsigned ring = m93xx_ring_words(r), first, part;
	int rv;

	if (ch < 0 || ch > 3 || n > r->rec || ea * 16 >= ring)
		return -EINVAL;
	first = (ea * 16 + ring - n) % ring;
	part = first + n <= ring ? n : ring - first;
	rv = bus_read16_block(bus, M93_BUF(ch) + 2 * first, buf, part);
	if (rv == 0 && part < n)
		rv = bus_read16_block(bus, M93_BUF(ch), buf + part, n - part);
	return rv != 0 ? -EIO : 0;
}

int m93xx_acq_read_decim(struct bus *bus, const struct m93xx_regs *r, int ch, unsigned ea, int8_t *out, unsigned n,
    unsigned decim)
{
	uint16_t w[256];
	unsigned ring = m93xx_ring_words(r), pos, i, k, part;

	if (ch < 0 || ch > 3 || decim == 0 || n == 0 || (uint64_t)n * decim > r->rec || ea * 16 >= ring)
		return -EINVAL;
	pos = (ea * 16 + ring - n * decim) % ring;
	for (i = 0; i < n; i += part) {
		/* a run of points up to the wrap or the chunk */
		part = (ring - pos + decim - 1) / decim;
		if (part > n - i)
			part = n - i;
		if (part > sizeof(w) / sizeof(w[0]))
			part = sizeof(w) / sizeof(w[0]);
		if (bus_read16_stride(bus, M93_BUF(ch) + 2 * pos, 2 * decim, w, part) != 0)
			return -EIO;
		for (k = 0; k < part; k++)
			out[i + k] = (int8_t)(w[k] >> 8);
		pos = (pos + part * decim) % ring;
	}
	return 0;
}

bool m93xx_poll_ms(bool (*ok)(struct bus *), struct bus *bus, unsigned ms, m93xx_delay_fn delay, void *arg)
{
	unsigned t;

	for (t = 0;; t++) {
		if (ok(bus))
			return true;
		if (t >= ms)
			return false;
		if (delay != NULL)
			delay(arg, 1);
	}
}

int m93xx_acq_mean(struct bus *bus, struct m93xx_regs *r, int ch, m93xx_delay_fn delay, void *arg, float *mean)
{
	uint16_t buf[M93_MEAN_N];
	unsigned ea, i, n = r->rec < M93_MEAN_N ? r->rec : M93_MEAN_N;
	int sum = 0, rv;

	if (m93xx_acq_arm(bus, r, 0) != 0)
		return -EIO;
	if (!m93xx_poll_ms(m93xx_acq_ready, bus, M93_READY_MS + (unsigned)(2 * m93xx_acq_fill_ns(r) / 1000000u), delay,
	    arg)) {
		m93xx_acq_stop(bus, r);
		return -ETIMEDOUT;
	}
	rv = m93xx_acq_force(bus);
	rv |= m93xx_acq_stop(bus, r);
	if (delay != NULL)
		delay(arg, (unsigned)(m93xx_acq_settle_ns(r) / 1000000u) + 1);
	if (rv != 0)
		return -EIO;
	if ((rv = m93xx_acq_end_block(bus, r, &ea)) != 0 || (rv = m93xx_acq_read(bus, r, ch, ea, buf, n)) != 0)
		return rv;
	for (i = 0; i < n; i++)
		sum += (int8_t)(buf[i] >> 8);
	*mean = (float)sum / (float)n;
	return 0;
}
