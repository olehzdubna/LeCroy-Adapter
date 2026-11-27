/*
 * AM335x register access for the board layer (docs/17 §3).
 * Addresses from the AM335x TRM (SPRUH73Q); only what the board code uses.
 */
#ifndef BOARD_AM335X_H
#define BOARD_AM335X_H

#include <stdint.h>

#define AMX_CM_PER		0x44e00000u
#define AMX_CM_WKUP		0x44e00400u
#define AMX_CM_DPLL		0x44e00500u
#define AMX_CTRL		0x44e10000u	/* control module, pad config at +0x800 */
#define AMX_I2C0		0x44e0b000u
#define AMX_LCDC		0x4830e000u

/* CM_PER */
#define CM_PER_LCDC_CLKCTRL	0x018
#define CM_PER_LCDC_CLKSTCTRL	0x148

/* CM_WKUP */
#define CM_IDLEST_DPLL_DISP	0x048
#define CM_CLKSEL_DPLL_DISP	0x054
#define CM_CLKMODE_DPLL_DISP	0x098
#define CM_DIV_M2_DPLL_DISP	0x0a4
#define CM_WKUP_I2C0_CLKCTRL	0x0b8

/* CM_DPLL */
#define CLKSEL_LCDC_PIXEL_CLK	0x034

/* CM_*_CLKCTRL fields */
#define CLKCTRL_MODULEMODE_ENABLE	2u
#define CLKCTRL_IDLEST(v)		(((v) >> 16) & 3u)

static inline uint32_t amx_read(uintptr_t addr)
{
	return *(volatile uint32_t *)addr;
}

static inline void amx_write(uintptr_t addr, uint32_t val)
{
	*(volatile uint32_t *)addr = val;
}

/* Enable a module clock and wait until the module is functional. */
int amx_module_enable(uintptr_t clkctrl);

#endif
