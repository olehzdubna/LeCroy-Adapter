/*
 * AM335x GPIO banks, direct register access (TRM 25.4).
 */
#include "am335x.h"
#include "gpio.h"

#define GPIO_CTRL		0x130
#define GPIO_OE			0x134	/* 1 = input */
#define GPIO_DATAIN		0x138
#define GPIO_CLEARDATAOUT	0x190
#define GPIO_SETDATAOUT		0x194

static const uintptr_t bank_base[4] = { 0x44e07000u, 0x4804c000u, 0x481ac000u, 0x481ae000u };
static const uintptr_t bank_clkctrl[4] = {
	AMX_CM_WKUP + 0x08, AMX_CM_PER + 0xac, AMX_CM_PER + 0xb0, AMX_CM_PER + 0xb4,
};

int gpio_init(void)
{
	int b, rv;

	for (b = 0; b < 4; b++) {
		rv = amx_module_enable(bank_clkctrl[b]);
		if (rv != 0)
			return rv;
		amx_write(bank_base[b] + GPIO_CTRL, 0);		/* module enabled, no gating */
	}
	return 0;
}

void gpio_set(unsigned pin, bool level)
{
	amx_write(bank_base[pin / 32] + (level ? GPIO_SETDATAOUT : GPIO_CLEARDATAOUT),
	    1u << (pin % 32));
}

void gpio_output(unsigned pin, bool level)
{
	uintptr_t oe = bank_base[pin / 32] + GPIO_OE;

	gpio_set(pin, level);
	amx_write(oe, amx_read(oe) & ~(1u << (pin % 32)));
}

void gpio_input(unsigned pin)
{
	uintptr_t oe = bank_base[pin / 32] + GPIO_OE;

	amx_write(oe, amx_read(oe) | (1u << (pin % 32)));
}

bool gpio_get(unsigned pin)
{
	return (amx_read(bank_base[pin / 32] + GPIO_DATAIN) >> (pin % 32)) & 1;
}
