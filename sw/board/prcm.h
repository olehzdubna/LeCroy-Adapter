/*
 * AM335x PRCM helpers.
 */
#ifndef BOARD_PRCM_H
#define BOARD_PRCM_H

#include <stdint.h>

/* Program the display PLL output (LCDC functional clock) and select it for the LCDC. 0 or -errno. */
int prcm_disp_pll_set(uint32_t khz, uint32_t *actual_khz);

#endif
