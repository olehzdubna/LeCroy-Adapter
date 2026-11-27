/*
 * 93xx main board: _CCPU level, identification and buffer-memory sizing (docs/15 §5, docs/16 §3).
 * Expected on a 9304: 0x02C0_0000 and 0x0310_0000 answer, 0x0370_0000 silent, 0x02D0_0000 low byte 0,
 * status & 0xF0 = 0xC0.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "model.h"

/* 6.7.0 ROM 0xEFF50: the sizing pattern, data in the upper byte */
static const uint16_t mem_pattern[10] = {
	0x1500, 0x2a00, 0x3600, 0x4a00, 0x5500, 0x6300, 0x7500, 0x8a00, 0x9900, 0xaa00,
};

#define LOG(...)	do { if (log != NULL) log(arg, __VA_ARGS__); } while (0)

/*
 * The 9304's MCL404 DAC never acknowledges reads (it is write-only, docs/16 §3.3a), so the channel 4 buffer
 * (6.7.0's "acquisition board present" probe) is the fallback. With C21 cut, PP1 has no effect on the 9304 and
 * the first level that answers is kept.
 */
int m93xx_find_ccpu(struct bus *bus, struct model_info *mi, model_log_fn log, void *arg)
{
	static const uint32_t probes[] = { M93_DAC, M93_BUF(3) };
	unsigned i;
	int level;

	for (i = 0; i < sizeof(probes) / sizeof(probes[0]); i++) {
		for (level = 0; level < 2; level++) {
			bus_ctrl(bus, CTRL_PP1, level ? CTRL_PP1 : 0);
			if (bus_probe(bus, probes[i], 2)) {
				LOG("  _CCPU: 0x%08x answers with PP1 = %d\n", probes[i], level);
				mi->ccpu_pp1 = level;
				return 0;
			}
			LOG("  _CCPU: 0x%08x silent with PP1 = %d\n", probes[i], level);
		}
	}
	return -ENODEV;
}

static void set_name(struct model_info *mi, const char *name)
{
	strncpy(mi->name, name, sizeof(mi->name) - 1);
	mi->name[sizeof(mi->name) - 1] = '\0';
}

int m93xx_identify(struct bus *bus, struct model_info *mi, model_log_fn log, void *arg)
{
	uint16_t w;
	uint8_t st;
	bool p;

	mi->family = FAMILY_93XX;
	mi->cls = -1;

	p = bus_probe(bus, M93_BUF(3), 2);
	LOG("  0x%08x %-7s (expect answers: acquisition board present)\n", M93_BUF(3),
	    p ? "answers" : "silent");
	if (!p)
		return -ENODEV;

	p = bus_probe(bus, M93_ACQCTL(0), 2);
	LOG("  0x%08x %-7s (expect answers: silent = 9320)\n", M93_ACQCTL(0), p ? "answers" : "silent");
	if (!p) {
		mi->cls = 6;
		set_name(mi, "9320");
		return 0;
	}

	p = bus_probe(bus, M93_PROBE_9360, 2);
	LOG("  0x%08x %-7s (expect silent: 9310 family)\n", M93_PROBE_9360, p ? "answers" : "silent");
	if (p) {
		/* 8.2.2 FUN_10037a7c: bit 7 of serial devices 27 and 25 (docs/19 §2) */
		bus_serial(bus, M93_SER_ID27, NULL, &st, 8, SER_STROBE_BEFORE | SER_END);
		LOG("  serial 0x%08x 0x%02x (bit 7 set: 9380 family)\n", M93_SER_ID27, st);
		if (st & 0x80) {
			mi->cls = 10;
			set_name(mi, "938x");
		} else {
			bus_serial(bus, M93_SER_ID25, NULL, &st, 8, SER_STROBE_BEFORE | SER_END);
			LOG("  serial 0x%08x 0x%02x (bit 7 set: 9370 family, clear: 9350)\n", M93_SER_ID25, st);
			mi->cls = (st & 0x80) ? 9 : 8;
			set_name(mi, (st & 0x80) ? "937x" : "935x");
		}
		/* the read path is scrambled until ADC-BUF has TYP 1 and both pairs enabled (docs/19 §2.4) */
		LOG("  ADC-BUF 0x%08x = 0x%02x\n", M93_SVCON, SVCON_NORMAL);
		return bus_write8(bus, M93_SVCON, SVCON_NORMAL) != 0 ? -EIO : 0;
	}

	if (bus_write16(bus, M93_PROBE_CLASS, 0x55aa) != 0 || bus_read16(bus, M93_PROBE_CLASS, &w) != 0) {
		LOG("  0x%08x silent (expected to answer)\n", M93_PROBE_CLASS);
		return -EIO;
	}
	LOG("  0x%08x wrote 0x55aa, read 0x%04x, low byte %02x (expect 00: class 0)\n",
	    M93_PROBE_CLASS, w, w & 0xff);
	if ((w & 0xff) != 0) {
		mi->cls = 7;
		set_name(mi, "9360");
		return 0;
	}
	mi->cls = 0;

	/* [verify] read protocol of device 11: strobe loads, 8 bits MSB first, then deselect */
	bus_serial(bus, M93_SER_STATUS, NULL, &st, 8, SER_STROBE_BEFORE | SER_END);
	mi->status = st;
	LOG("  serial 0x%08x status 0x%02x (& 0xf0 = 0xc0: 930x)\n", M93_SER_STATUS, st);
	set_name(mi, (st & 0xf0) == 0xc0 ? "9304" : "931x");
	return 0;
}

int m93xx_mem_size(struct bus *bus, int ch, uint32_t max_points, uint32_t *points,
    model_log_fn log, void *arg)
{
	uint32_t base = M93_BUF(ch) + 0x10, step, n = 0;
	uint16_t pat, v, first;
	int rv;

	rv = bus_write16(bus, base, mem_pattern[0]);
	if (rv != 0)
		return rv;
	for (step = 1; step * 256 < max_points; step++) {
		uint32_t a = base + step * 512;

		pat = mem_pattern[step % 10];
		/* the pre-fill shows a wrap even where the pattern repeats the first word */
		bus_write16(bus, a, 0xff00);
		bus_read16(bus, base, &first);
		if ((first & 0xff00) != mem_pattern[0]) {
			LOG("  ch%d: wrap at +0x%x (first location now %04x)\n", ch + 1, step * 512,
			    first);
			break;
		}
		bus_write16(bus, a, pat);
		rv = bus_read16(bus, a, &v);
		if (rv != 0 || (v & 0xff00) != pat) {
			LOG("  ch%d: mismatch at +0x%x: wrote %04x read %04x\n", ch + 1, step * 512,
			    pat, v);
			break;
		}
		n = step;
	}
	*points = (n + 1) * 256 / 1024 * 1024;
	LOG("  ch%d: %u points\n", ch + 1, (unsigned)*points);
	return 0;
}

int m93xx_mem_size_9370(struct bus *bus, int ch, uint32_t max_points, uint32_t *points,
    model_log_fn log, void *arg)
{
	/* the MDX416 stores a 16-byte row one row late: 10 words written 8 words early (8.2.2 FUN_10035f6c) */
	const uint32_t first = M93_BUF(ch) + 0x100;
	uint16_t fill[10], v0, v;
	uint32_t row = first, step, steps = max_points / 256;
	unsigned i;
	int rv;

	rv = bus_write8(bus, M93_SVCON, 0);
	rv |= bus_write8(bus, M93_ACQCTL(ch), MDX_SIZING);
	for (step = 0; rv == 0 && step < steps; step++, row += 0x200) {
		for (i = 0; i < 10; i++)
			fill[i] = 0xff00;
		rv |= bus_write16_block(bus, row - 0x10, fill, 10);
		rv |= bus_write16_block(bus, row - 0x10, mem_pattern, 10);
		rv |= bus_read16(bus, row, &v);
		rv |= bus_read16(bus, first, &v0);
		for (i = 0; i < 10; i++)
			fill[i] = 0;
		rv |= bus_write16_block(bus, row - 0x10, fill, 10);
		if (rv != 0 || (v & 0xff00) != mem_pattern[0] || (step > 0 && (v0 & 0xff00) == mem_pattern[0])) {
			LOG("  ch%d: stop at +0x%x: read %04x, first row %04x\n", ch + 1,
			    (unsigned)(row - M93_BUF(ch)), v, v0);
			row += 0x200;	/* as 8.2.2, which steps before testing */
			break;
		}
	}
	rv |= bus_write8(bus, M93_ACQCTL(ch), 0);
	rv |= bus_write8(bus, M93_SVCON, SVCON_NORMAL);
	/* 8.2.2 returns the halfwords up to the stop row, rounded down to 1024 */
	*points = (row - M93_BUF(ch)) / 2 / 1024 * 1024;
	LOG("  ch%d: %u points\n", ch + 1, (unsigned)*points);
	return rv != 0 ? -EIO : 0;
}
