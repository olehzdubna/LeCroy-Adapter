/*
 * An I2C clock generator in place of the adapter's X1 (docs/12 §11.38): an Si5351A at 0x60 on I2C2, as on the
 * Adafruit 2045 breakout (25 MHz crystal). Its outputs go to two lifted pins of U18:
 *   CLK1 -> pin 1 (1A), through two inverters BCK
 *   CLK2 -> pin 5 (3A), through one inverter HBCKC
 * CLK0 is free, and off.
 * BCK stays near the 16 MHz it always had (U11, U12 and the main board's PCD8584 run from it), HBCKC goes up to the
 * 32 MHz of the original CPU card. Both come from one PLL, so HBCKC has a fixed delay after BCK that can be set.
 *
 * Portable: the chip is reached through struct clkgen_io. Registers: Silicon Labs AN619; the order of the writes: the
 * Si5351A/B/C-B data sheet, figure 10.
 */
#ifndef BOARD_CLKGEN_H
#define BOARD_CLKGEN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CLKGEN_ADDR		0x60
#define CLKGEN_BCK_OUT		1u		/* CLK1; HBCKC is on the next one, CLK2 */
#define CLKGEN_VCO_MHZ		800u		/* 32 x 25 MHz */
#define CLKGEN_STEP_NS		(1000.0 / (4 * CLKGEN_VCO_MHZ))	/* 0.3125 ns, a quarter of the VCO's period */

struct clkgen_io {
	/* write wlen bytes, then read rlen bytes after a repeated start (if any): 0 or -errno */
	int (*xfer)(void *ctx, const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen);
	void (*delay_us)(void *ctx, unsigned us);
	void *ctx;
};

struct clkgen_rate {
	uint8_t mhz;			/* HBCKC, rounded down: its name in the commands */
	uint8_t hbckc_div, bck_div;	/* of the VCO */
	uint8_t delay;			/* HBCKC after BCK, in steps, if nobody says another: the middle of the good range */
};

#define CLKGEN_DEF_MHZ		32u		/* without a saved setting: as the original CPU card */

/* The rates in rising order, NULL after the last one. BCK is 16 to 20 MHz, HBCKC the same or twice that. */
const struct clkgen_rate *clkgen_rate(unsigned i);
const struct clkgen_rate *clkgen_rate_find(unsigned mhz);

/* the delays there are: 0 to one period of HBCKC, in steps of CLKGEN_STEP_NS */
unsigned clkgen_steps(const struct clkgen_rate *r);

/* 0 if the chip answers and has started, else -ENODEV or -ETIMEDOUT */
int clkgen_probe(const struct clkgen_io *io);

/*
 * Set both outputs, HBCKC's rising edge `delay` steps after BCK's (at U18's outputs, its gates taken as 5 ns each). Both
 * clocks end with a whole cycle and stand still for some 15 ms meanwhile: no bus cycle may run. 0, -EINVAL, -EIO (no
 * answer), -EILSEQ (a register reads back wrong) or -ETIMEDOUT (no lock). After a failure the outputs are off.
 */
int clkgen_set(const struct clkgen_io *io, const struct clkgen_rate *r, unsigned delay);

/* true if the chip is locked and still set like that: it forgets everything with its supply */
bool clkgen_is(const struct clkgen_io *io, const struct clkgen_rate *r, unsigned delay);

/*
 * The longest run of good ones among n places on a circle (the delays tried, a period of HBCKC): its length, and in *mid
 * the one in its middle. 0 if there is none; n, and *mid 0, if all are good.
 */
unsigned clkgen_window(const bool *good, unsigned n, unsigned *mid);

#endif
