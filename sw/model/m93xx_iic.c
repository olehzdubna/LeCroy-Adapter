/*
 * PCD8584 I2C controller of the 93xx main board (docs/chips/93xx/pcd8584.md) and of the LC584 (pcd8584_eeprom.md): S0
 * at +0, S1 at +2 of its base + 0x100 x bus, the bus picked by a 74HC4351 on address bits 8..10. Init and control codes are 6.7.0's and 8.2.2's (FUN_1003838a).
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

int pcd8584_init(struct bus *bus, uint32_t s0)
{
	uint8_t v;
	int rv;

	rv = bus_write8(bus, s0 + 2, 0x80);	/* next S0 write: own address */
	rv |= bus_write8(bus, s0, 0x55);
	rv |= bus_read8(bus, s0, &v);
	if (rv != 0 || v != 0x55)
		return -ENODEV;
	rv = bus_write8(bus, s0 + 2, 0xa0);	/* next S0 write: clock register S2 */
	rv |= bus_write8(bus, s0, 0x18);	/* 8 MHz input, 90 kHz SCL */
	rv |= bus_write8(bus, s0 + 2, CTL_IDLE);
	return rv != 0 ? -EIO : 0;
}

/* wait until mask in S1 equals want; returns S1 or -ETIMEDOUT */
static int wait_s1(struct bus *bus, uint32_t s0, uint8_t mask, uint8_t want)
{
	uint8_t st;
	int i;

	for (i = 0; i < IIC_POLLS; i++) {
		if (bus_read8(bus, s0 + 2, &st) != 0)
			return -EIO;
		if ((st & mask) == want)
			return st;
	}
	return -ETIMEDOUT;
}

/* address or data byte sent: wait for PIN, then the acknowledge */
static int sent(struct bus *bus, uint32_t s0)
{
	int st = wait_s1(bus, s0, S1_PIN, 0);

	if (st < 0)
		return st;
	return (st & S1_LRB) ? -EIO : 0;
}

int pcd8584_read(struct bus *bus, uint32_t s0, uint8_t dev, uint8_t off, uint8_t *buf, unsigned n)
{
	uint8_t dummy;
	unsigned i;
	int rv, st;

	if (n == 0)
		return -EINVAL;
	st = wait_s1(bus, s0, S1_NBB, S1_NBB);
	if (st < 0)
		return st;
	/* write the word address, then a repeated start for reading */
	rv = bus_write8(bus, s0, (uint8_t)(dev << 1));
	rv |= bus_write8(bus, s0 + 2, CTL_START);
	if (rv == 0)
		rv = sent(bus, s0);
	if (rv == 0) {
		rv = bus_write8(bus, s0, off);
		if (rv == 0)
			rv = sent(bus, s0);
	}
	if (rv == 0) {
		rv = bus_write8(bus, s0 + 2, CTL_RESTART);
		rv |= bus_write8(bus, s0, (uint8_t)(dev << 1 | 1));
		if (rv == 0)
			rv = sent(bus, s0);
	}
	if (rv != 0) {
		bus_write8(bus, s0 + 2, CTL_STOP);
		return rv;
	}
	/* reading S0 starts the next byte; the last one is not acknowledged, then STOP before reading it */
	if (n == 1)
		bus_write8(bus, s0 + 2, CTL_NACK);
	bus_read8(bus, s0, &dummy);
	for (i = 0; i < n; i++) {
		st = wait_s1(bus, s0, S1_PIN, 0);
		if (st < 0) {
			bus_write8(bus, s0 + 2, CTL_STOP);
			return st;
		}
		if (i == n - 1)
			bus_write8(bus, s0 + 2, CTL_STOP);
		else if (i == n - 2)
			bus_write8(bus, s0 + 2, CTL_NACK);
		if (bus_read8(bus, s0, &buf[i]) != 0)
			return -EIO;
	}
	return 0;
}

/* 9.3.0's sequence on the LC584 (i2c_read 0x106008): polls 12 us apart, STOP after the word address, and up to ten
 * tries for each address. *step tells where it stopped: 1 bus busy, 2 address, 3 word address, 4 data; *s1 the status */
static int start_addr(struct bus *bus, uint32_t s0, uint8_t byte, void (*delay_us)(unsigned), uint8_t *step, uint8_t *s1)
{
	int try, i;

	for (try = 0; try < 10; try++) {
		*step = 1;
		*s1 = 0;
		for (i = 0; i < 5 && !(*s1 & S1_NBB); i++) {
			if (delay_us != NULL)
				delay_us(12);
			if (bus_read8(bus, s0 + 2, s1) != 0)
				return -EIO;
		}
		if (*s1 & S1_NBB) {
			*step = 2;
			if (bus_write8(bus, s0, byte) != 0 || bus_write8(bus, s0 + 2, CTL_START) != 0)
				return -EIO;
			for (i = 0, *s1 = S1_PIN; i < 40 && (*s1 & S1_PIN); i++) {
				if (delay_us != NULL)
					delay_us(12);
				if (bus_read8(bus, s0 + 2, s1) != 0)
					return -EIO;
			}
			if (!(*s1 & (S1_PIN | S1_LRB)))
				return 0;
		}
		if (bus_write8(bus, s0 + 2, CTL_STOP) != 0)
			return -EIO;
	}
	return -ETIMEDOUT;
}

static int wait_pin_us(struct bus *bus, uint32_t s0, void (*delay_us)(unsigned), uint8_t *s1)
{
	int i;

	for (i = 0; i < 40; i++) {
		if (delay_us != NULL)
			delay_us(12);
		if (bus_read8(bus, s0 + 2, s1) != 0)
			return -EIO;
		if (!(*s1 & S1_PIN))
			return 0;
	}
	return -ETIMEDOUT;
}

int pcd8584_read_stop(struct bus *bus, uint32_t s0, uint8_t dev, uint8_t off, uint8_t *buf, unsigned n,
    void (*delay_us)(unsigned), uint8_t *step, uint8_t *s1)
{
	uint8_t dummy;
	unsigned i;
	int rv;

	if (n < 2)
		return -EINVAL;
	rv = start_addr(bus, s0, (uint8_t)(dev << 1), delay_us, step, s1);
	if (rv != 0)
		return rv;
	*step = 3;
	rv = bus_write8(bus, s0, off) != 0 ? -EIO : wait_pin_us(bus, s0, delay_us, s1);
	if (rv == 0 && (*s1 & S1_LRB))
		rv = -EIO;
	bus_write8(bus, s0 + 2, CTL_STOP);
	if (rv == 0)
		rv = start_addr(bus, s0, (uint8_t)(dev << 1 | 1), delay_us, step, s1);
	if (rv != 0)
		return rv;
	*step = 4;
	rv = bus_read8(bus, s0, &dummy) != 0 ? -EIO : 0;	/* starts the first byte */
	for (i = 0; rv == 0 && i < n; i++) {
		rv = wait_pin_us(bus, s0, delay_us, s1);
		if (i == n - 1 || rv != 0)
			bus_write8(bus, s0 + 2, CTL_STOP);
		else if (i == n - 2)
			bus_write8(bus, s0 + 2, 0xc0);		/* no acknowledge for the last byte */
		if (bus_read8(bus, s0, &buf[i]) != 0 && rv == 0)
			rv = -EIO;
	}
	return rv;
}

int pcd8584_write(struct bus *bus, uint32_t s0, uint8_t dev, uint8_t v, void (*delay_us)(unsigned))
{
	uint8_t step, s1;
	int rv;

	if ((dev & 0x78) == 0x50)
		return -EPERM;
	rv = start_addr(bus, s0, (uint8_t)(dev << 1), delay_us, &step, &s1);
	if (rv != 0)
		return rv;
	rv = bus_write8(bus, s0, v) != 0 ? -EIO : wait_pin_us(bus, s0, delay_us, &s1);
	if (rv == 0 && (s1 & S1_LRB))
		rv = -EIO;
	if (bus_write8(bus, s0 + 2, CTL_STOP) != 0 && rv == 0)
		rv = -EIO;
	return rv;
}

int m93xx_iic_init(struct bus *bus)
{
	return pcd8584_init(bus, M93_IIC + 0x100u * M93_IIC_EEPROM_BUS);
}

int m93xx_iic_read(struct bus *bus, int ibus, uint8_t dev, uint8_t off, uint8_t *buf, unsigned n)
{
	if (ibus < 0 || ibus > 7)
		return -EINVAL;
	return pcd8584_read(bus, M93_IIC + 0x100u * (uint32_t)ibus, dev, off, buf, n);
}
