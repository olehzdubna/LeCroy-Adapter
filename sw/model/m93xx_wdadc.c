/*
 * Main-board ADC0858 "watchdog" ADC (docs/chips/93xx/adc0858.md): device 18 (0x0141_7000), DO on read mux I7,
 * EOC on device 19 (0x0140_2000); on the LC584 at 0x3441_7000 and 0x3440_2000. Sequence of 8.2.2 FUN_10026f54 / FUN_10026568 and the National ADC0851/8 data
 * sheet: after power-up the chip is in watchdog mode, and leaves it only if CS goes high for less than 32 oscillator
 * periods (about 32 us) between reading the status and loading the new mode word, so the whole set-up runs here,
 * not as separate shell commands. Mode 1110 + 12 zero bits = Auto A/D conversion of the 8 single-ended inputs;
 * each result follows EOC, data LSB first, and CS high starts the next channel.
 */
#include <errno.h>
#include <stddef.h>

#include "model.h"

#define WD_DEV		(window + 0x17000u)
#define WD_EOC		(window + 0x2000u)
#define WD_EOC_POLLS	5000	/* a conversion is 17..18 oscillator periods, about 18 us; each poll is a few us */
#define WD_EOC_LOW_POLLS	50	/* the conversion start: EOC low within a few us of CS high */

static uint8_t rev8(uint8_t b)
{
	uint8_t r = 0;
	int i;

	for (i = 0; i < 8; i++, b >>= 1)
		r = (uint8_t)(r << 1 | (b & 1));
	return r;
}

int m93xx_wdadc_scan(struct bus *bus, uint32_t window, uint8_t val[8])
{
	static const uint8_t mode[2] = { 0xe0, 0x00 };	/* Auto A/D conversion, all pairs single-ended */
	uint8_t rx[4], eoc;
	unsigned ch, i;

	/* the status word, then at once (CS high for microseconds) the new mode word */
	bus_serial(bus, WD_DEV, NULL, rx, 32, SER_STROBE_BEFORE | SER_END);
	bus_serial(bus, WD_DEV, mode, NULL, 16, SER_STROBE_BEFORE | SER_END);
	for (ch = 0; ch < 8; ch++) {
		/*
		 * EOC goes low 1..2 oscillator periods after CS goes high and high again at the end of the conversion;
		 * a read while it is low aborts the scan, so wait for the low first (8.2.2 waits 30 us before polling)
		 */
		for (i = 0; i < WD_EOC_LOW_POLLS; i++) {
			bus_serial(bus, WD_EOC, NULL, &eoc, 1, SER_STROBE_BEFORE | SER_END);
			if (!(eoc & 0x80))
				break;
		}
		for (i = 0; i < WD_EOC_POLLS; i++) {
			bus_serial(bus, WD_EOC, NULL, &eoc, 1, SER_STROBE_BEFORE | SER_END);
			if (eoc & 0x80)
				break;
		}
		if (i == WD_EOC_POLLS)
			return -ETIMEDOUT;
		bus_serial(bus, WD_DEV, NULL, rx, 32, SER_STROBE_BEFORE | SER_END);
		/* 8.2.2: bits 30..23 of the 32-bit word, bit-reversed (the data comes LSB first) */
		val[ch] = rev8((uint8_t)(((uint32_t)rx[0] << 24 | (uint32_t)rx[1] << 16 | (uint32_t)rx[2] << 8 | rx[3]) >> 23));
	}
	return 0;
}
