/*
 * 93xx main-board power-on initialisation, following 6.7.0 (docs/18 §2, §4-6), up to and not including the
 * front ends: nothing here switches a relay, so the 30 ms overload poll (docs/18 part 6) is not needed yet.
 *
 * Steps, in 6.7.0 order:
 *   identification and _CCPU level (FUN_331c, FUN_360e)
 *   buffer-memory sizing, channels 4..1 (3aa4a)
 *   gain/offset DACs to mid-scale (a7914, start of the autocal), CAL DAC to mid-scale (3c3e2)
 *   MST412 defaults (27f14, ROM 0xEE93C)
 *   MTB411 stopped and idle (b5cfc, a90f6, 29eae, 2b160), never armed
 *   _SWREG to its normal value
 * The power-on beep (c0478) is left to the caller, which can sleep.
 *
 * The MTB411 status is not read. Its reads need m93xx_mtb_read() (docs/16 §3.3a), and 6.7.0 does not check it here.
 *
 * m93xx_overload_poll() is docs/18 part 6, the 30 ms overload watch that 6.7.0 starts in init step 18.
 */
#include <errno.h>
#include <stddef.h>

#include "model.h"

#define LOG(...)	do { if (log != NULL) log(arg, __VA_ARGS__); } while (0)

/* 6.7.0 ROM 0xEE93C */
static const uint8_t mst412_defaults[M93_MST412_LEN] = { 0xbf, 0xff, 0xff, 0xff, 0xff, 0x00 };

/*
 * MTB411 idle set-up for class 0, written in this order. Values from a90f6 (the autocal set-up): base period
 * 10 ns, 128 points at 200 ns, interleave 4 x 4 (class descriptor 0xE8FAB +0x0D/+0x0E).
 */
static const struct {
	uint8_t off, len;
	uint32_t val;
} mtb_idle[] = {
	{ MTB_RUN, 1, 0 },		/* b5cfc: stop */
	{ 0x0e, 1, 0 },
	{ 0x08, 1, 0 },
	{ MTB_MODE, 1, 0x08 },		/* 29eae: mode 0 | 8 */
	{ 0x06, 2, 0 },
	{ 0x04, 2, M93_REC_POINTS / 16 + 1 },
	{ MTB_FD, 4, MTB_FD_IDLE },	/* fine divider: sample period / base period - 1 */
	{ 0x02, 2, 0xffff },
	{ 0x10, 4, 1 },
	{ 0x20, 4, 0 },
	{ 0x24, 4, 0 },
	{ 0x18, 1, 0 },			/* 2b160 */
};

int m93xx_write_be(struct bus *bus, uint32_t addr, uint32_t val, unsigned len)
{
	unsigned i;
	int rv = 0;

	for (i = 0; i < len; i++)
		if (bus_write8(bus, addr + i, (uint8_t)(val >> (8 * (len - 1 - i)))) != 0)
			rv = -EIO;
	return rv;
}

int m93xx_mtb_read(struct bus *bus, unsigned off, uint8_t *buf, unsigned n)
{
	if (off + n > MTB_LEN)
		return -EINVAL;
	return bus_read8_fixed(bus, M93_MTB + off, buf, n, M93_MTB_READ_NS);
}

int m93xx_init(struct bus *bus, struct model_info *mi, struct m93xx_regs *regs, model_log_fn log, void *arg)
{
	unsigned i, failed = 0;
	int ch, rv;

	LOG("1. identification\n");
	rv = model_detect(bus, mi, log, arg);
	if (rv != 0 || mi->family != FAMILY_93XX || mi->cls != 0) {
		LOG("   no 9304/9310/9314 main board (%d)\n", rv);
		return rv != 0 ? rv : -ENODEV;
	}
	LOG("   %s, class %d, status %02x\n", mi->name, mi->cls, mi->status);

	m93xx_fe_reset(regs);		/* the caller pulsed _RESET: every 74HC594 is 0 */

	LOG("2. buffer memory\n");
	for (ch = 3; ch >= 0; ch--) {
		if (m93xx_mem_size(bus, ch, 0x200000, &mi->mem_points[ch], log, arg) != 0) {
			mi->mem_points[ch] = 0;
			failed++;
		}
	}

	LOG("3. gain/offset, CAL and threshold DACs to mid-scale\n");
	for (ch = 0; ch < 4; ch++) {
		regs->gain[ch] = regs->offset[ch] = DAC_MID;
		if (bus_write16(bus, M93_DAC_GAIN(ch), DAC_MID) != 0 ||
		    bus_write16(bus, M93_DAC_OFFSET(ch), DAC_MID) != 0) {
			LOG("   ch%d: BERR\n", ch + 1);
			failed++;
		}
	}
	/* 3c3e2's default: without it VCAL, the ground-coupling level, is arbitrary */
	if (bus_write16(bus, M93_DAC_CAL, DAC_MID) != 0) {
		LOG("   CAL: BERR\n");
		failed++;
	}
	/* trigger thresholds at mid-scale, about 0 V [not from 6.7.0, which sets them in the apply] */
	regs->thr[0] = regs->thr[1] = DAC_MID;
	if (bus_write16(bus, M93_THR_A, DAC_MID) != 0 || bus_write16(bus, M93_THR_B, DAC_MID) != 0) {
		LOG("   thresholds: BERR\n");
		failed++;
	}

	LOG("4. MST412 defaults\n");
	for (i = 0; i < M93_MST412_LEN; i++) {
		regs->mst[i] = mst412_defaults[i];
		if (bus_write8(bus, M93_MST412 + i, regs->mst[i]) != 0) {
			LOG("   +%u: BERR\n", i);
			failed++;
		}
	}

	LOG("5. MTB411 stopped and idle, not armed\n");
	for (i = 0; i < sizeof(mtb_idle) / sizeof(mtb_idle[0]); i++) {
		if (m93xx_write_be(bus, M93_MTB + mtb_idle[i].off, mtb_idle[i].val, mtb_idle[i].len) != 0) {
			LOG("   +%02x: BERR\n", mtb_idle[i].off);
			failed++;
		}
	}

	regs->fd = MTB_FD_IDLE;
	regs->fd_clk_ns = 0;	/* 100 MHz, not a 937x _TRIB clock */
	regs->trib = 0;		/* none on the 930x; a previous init9374 must not change the sample period */
	regs->rec = M93_REC_POINTS;

	LOG("6. _SWREG %02x\n", SWREG_NORMAL);
	regs->swreg = SWREG_NORMAL;
	if (bus_write8(bus, M93_SWREG, regs->swreg) != 0) {
		LOG("   BERR\n");
		failed++;
	}

	if (failed != 0)
		LOG("%u step(s) failed\n", failed);
	return failed != 0 ? -EIO : 0;
}

unsigned m93xx_overload_poll(struct bus *bus, struct m93xx_overload *ov)
{
	unsigned i, now = 0, fresh;
	uint8_t st;

	ov->polls++;
	if (!bus_serial_bit(bus, M93_SER_OVERLOAD))
		return 0;
	/* 7d558(11, read, 1 byte) */
	bus_serial(bus, M93_SER_STATUS, NULL, &st, 8, SER_STROBE_BEFORE | SER_END);
	for (i = 0; i < 4; i++)
		if (st & STATUS_OVL_CH(i))
			now |= 1u << i;
	if (st & STATUS_OVL_EXT)
		now |= 1u << M93_OVL_EXT;
	for (i = 0; i < 5; i++)
		if (now & (1u << i))
			ov->hits[i]++;
	ov->status = st;
	fresh = now & ~ov->latched;
	ov->latched |= now;
	return fresh;
}
