/*
 * BBB user LEDs USR0..3 (gpmc_a5..a8 = GPIO1_21..24) as boot and run status, readable without the UART.
 * Without this the pins are inputs whose pull-ups (from the DT's user_leds_s0, applied by libbsd) light USR1/USR3.
 */
#ifndef BOARD_LEDS_H
#define BOARD_LEDS_H

#include <stdbool.h>

enum led {
	LED_HEARTBEAT,	/* USR0: blinks 1 Hz while RTEMS tasks run */
	LED_NET,	/* USR1: DHCP lease bound */
	LED_ADAPTER,	/* USR2: ad init done, BUSEN = 1 */
	LED_ERROR,	/* USR3: fatal error (set by the fatal extension, heartbeat stops) */
};

/* Pads to GPIO outputs, all LEDs off, heartbeat task started. Call first in Init. 0 or -errno. */
int leds_init(void);

void led_set(enum led led, bool on);

/* For CONFIGURE_INITIAL_EXTENSIONS: lights LED_ERROR on any fatal error. */
void leds_fatal_extension(int source, bool always_set_to_false, unsigned long code);

#endif
