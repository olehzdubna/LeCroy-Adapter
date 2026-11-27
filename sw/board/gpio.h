/*
 * AM335x GPIO banks, direct register access (TRM 25).
 */
#ifndef BOARD_GPIO_H
#define BOARD_GPIO_H

#include <stdbool.h>
#include <stdint.h>

#define GPIO_PIN(bank, n)	((bank) * 32 + (n))

/* Enable the clocks of GPIO banks 0..3. 0 or -errno. */
int gpio_init(void);

void gpio_output(unsigned pin, bool level);
void gpio_input(unsigned pin);
void gpio_set(unsigned pin, bool level);
bool gpio_get(unsigned pin);

#endif
