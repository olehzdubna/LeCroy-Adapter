/*
 * BBB user LEDs as status (leds.h).
 */
#include <rtems.h>

#include "am335x.h"
#include "gpio.h"
#include "leds.h"

#define USR_PIN(n)		GPIO_PIN(1, 21 + (n))
#define PAD_GPMC_A5		0x854	/* .. 0x860 for gpmc_a8 */
#define PAD_GPIO_OUT		0x0f	/* mode 7, pull disabled, receiver off */
#define GPIO1_SETDATAOUT	(0x4804c000u + 0x194)

static bool ready;

void led_set(enum led led, bool on)
{
	if (ready)
		gpio_set(USR_PIN(led), on);
}

static void heartbeat(rtems_task_argument arg)
{
	bool on = false;

	(void)arg;
	for (;;) {
		on = !on;
		led_set(LED_HEARTBEAT, on);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(500));
	}
}

int leds_init(void)
{
	rtems_id id;
	int i, rv;

	rv = gpio_init();
	if (rv != 0)
		return rv;
	for (i = 0; i < 4; i++) {
		gpio_output(USR_PIN(i), false);
		amx_write(AMX_CTRL + PAD_GPMC_A5 + 4 * i, PAD_GPIO_OUT);
	}
	ready = true;
	/* low priority on purpose: a busy or hung system stops the blinking */
	if (rtems_task_create(rtems_build_name('L', 'E', 'D', 'S'), 200, RTEMS_MINIMUM_STACK_SIZE,
	    RTEMS_DEFAULT_MODES, RTEMS_DEFAULT_ATTRIBUTES, &id) == RTEMS_SUCCESSFUL)
		rtems_task_start(id, heartbeat, 0);
	return 0;
}

void leds_fatal_extension(int source, bool always_set_to_false, unsigned long code)
{
	(void)source;
	(void)always_set_to_false;
	(void)code;
	/* direct register write: no locks, works from any context */
	if (ready)
		*(volatile uint32_t *)GPIO1_SETDATAOUT = 1u << 24;
}
