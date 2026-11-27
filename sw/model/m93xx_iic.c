/*
 * 93xx main-board PCD8584 I2C controller (docs/chips/93xx/pcd8584.md): S0 at +0, S1 at +2 of 0x0308_0000 + 0x100 x
 * bus, the bus picked by the 74HC4351 on DA8..10. Init and control codes are 6.7.0's and 8.2.2's (FUN_1003838a).
 * The chip only answers reads after its first write, which selects its bus interface (9374, 2026-11-18).
 */
#include <errno.h>
#include <stddef.h>

#include "model.h"

#define S1_PIN		0x80	/* read: 0 = byte done */
#define S1_LRB		0x08	/* read: last received bit, 1 = no acknowledge */
#define S1_NBB		0x01	/* read: 1 = bus free */
#define CTL_START	0xc5
#define CTL_RESTART	0x45
#define CTL_STOP	0xc3
#define CTL_NACK	0x40	/* receive the next byte without acknowledging it */
#define CTL_IDLE	0xc1
#define IIC_POLLS	5000	/* a byte at 90 kHz is about 100 us; each poll is a bus cycle */

static uint32_t s0(int ibus) { return M93_IIC + 0x100u * (uint32_t)ibus; }

int m93xx_iic_init(struct bus *bus)
{
	uint8_t v;
	int rv;

	rv = bus_write8(bus, s0(M93_IIC_EEPROM_BUS) + 2, 0x80);	/* next S0 write: own address */
	rv |= bus_write8(bus, s0(M93_IIC_EEPROM_BUS), 0x55);
	rv |= bus_read8(bus, s0(M93_IIC_EEPROM_BUS), &v);
	if (rv != 0 || v != 0x55)
		return -ENODEV;
	rv = bus_write8(bus, s0(M93_IIC_EEPROM_BUS) + 2, 0xa0);	/* next S0 write: clock register S2 */
	rv |= bus_write8(bus, s0(M93_IIC_EEPROM_BUS), 0x18);	/* 8 MHz input, 90 kHz SCL */
	rv |= bus_write8(bus, s0(M93_IIC_EEPROM_BUS) + 2, CTL_IDLE);
	return rv != 0 ? -EIO : 0;
}

/* wait until mask in S1 equals want; returns S1 or -ETIMEDOUT */
static int wait_s1(struct bus *bus, int ibus, uint8_t mask, uint8_t want)
{
	uint8_t st;
	int i;

	for (i = 0; i < IIC_POLLS; i++) {
		if (bus_read8(bus, s0(ibus) + 2, &st) != 0)
			return -EIO;
		if ((st & mask) == want)
			return st;
	}
	return -ETIMEDOUT;
}

/* address or data byte sent: wait for PIN, then the acknowledge */
static int sent(struct bus *bus, int ibus)
{
	int st = wait_s1(bus, ibus, S1_PIN, 0);

	if (st < 0)
		return st;
	return (st & S1_LRB) ? -EIO : 0;
}

int m93xx_iic_read(struct bus *bus, int ibus, uint8_t dev, uint8_t off, uint8_t *buf, unsigned n)
{
	uint8_t dummy;
	unsigned i;
	int rv, st;

	if (ibus < 0 || ibus > 7 || n == 0)
		return -EINVAL;
	st = wait_s1(bus, ibus, S1_NBB, S1_NBB);
	if (st < 0)
		return st;
	/* write the word address, then a repeated start for reading */
	rv = bus_write8(bus, s0(ibus), (uint8_t)(dev << 1));
	rv |= bus_write8(bus, s0(ibus) + 2, CTL_START);
	if (rv == 0)
		rv = sent(bus, ibus);
	if (rv == 0) {
		rv = bus_write8(bus, s0(ibus), off);
		if (rv == 0)
			rv = sent(bus, ibus);
	}
	if (rv == 0) {
		rv = bus_write8(bus, s0(ibus) + 2, CTL_RESTART);
		rv |= bus_write8(bus, s0(ibus), (uint8_t)(dev << 1 | 1));
		if (rv == 0)
			rv = sent(bus, ibus);
	}
	if (rv != 0) {
		bus_write8(bus, s0(ibus) + 2, CTL_STOP);
		return rv;
	}
	/* reading S0 starts the next byte; the last one is not acknowledged, then STOP before reading it */
	if (n == 1)
		bus_write8(bus, s0(ibus) + 2, CTL_NACK);
	bus_read8(bus, s0(ibus), &dummy);
	for (i = 0; i < n; i++) {
		st = wait_s1(bus, ibus, S1_PIN, 0);
		if (st < 0) {
			bus_write8(bus, s0(ibus) + 2, CTL_STOP);
			return st;
		}
		if (i == n - 1)
			bus_write8(bus, s0(ibus) + 2, CTL_STOP);
		else if (i == n - 2)
			bus_write8(bus, s0(ibus) + 2, CTL_NACK);
		if (bus_read8(bus, s0(ibus), &buf[i]) != 0)
			return -EIO;
	}
	return 0;
}
