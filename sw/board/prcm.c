/*
 * AM335x PRCM: module clocks and the display PLL (TRM 8.1.6, 8.1.12).
 */
#include <errno.h>

#include <rtems/counter.h>

#include "am335x.h"
#include "prcm.h"

#define DPLL_EN_MASK		7u
#define DPLL_EN_MN_BYPASS	4u
#define DPLL_EN_LOCK		7u
#define IDLEST_ST_DPLL_CLK	(1u << 0)
#define IDLEST_ST_MN_BYPASS	(1u << 8)

#define CLKINP_KHZ		24000u	/* BBB master oscillator */
#define DPLL_N			23u	/* REFCLK = 24 MHz / (N+1) = 1 MHz */

int amx_module_enable(uintptr_t clkctrl)
{
	int i;

	amx_write(clkctrl, (amx_read(clkctrl) & ~3u) | CLKCTRL_MODULEMODE_ENABLE);
	for (i = 0; i < 10000; i++) {
		if (CLKCTRL_IDLEST(amx_read(clkctrl)) == 0)
			return 0;
		rtems_counter_delay_nanoseconds(1000);
	}
	return -ETIMEDOUT;
}

static int wait_idlest(uint32_t mask, uint32_t want)
{
	int i;

	for (i = 0; i < 10000; i++) {
		if ((amx_read(AMX_CM_WKUP + CM_IDLEST_DPLL_DISP) & mask) == want)
			return 0;
		rtems_counter_delay_nanoseconds(1000);
	}
	return -ETIMEDOUT;
}

/*
 * CLKOUT = M / (N+1) * 24 MHz / M2 with REFCLK fixed at 1 MHz, so the step is 1 MHz / M2.
 * Pick the M2 with the smallest error that keeps M in 250..1000 (DCO = 2 * M MHz).
 */
int prcm_disp_pll_set(uint32_t khz, uint32_t *actual_khz)
{
	uint32_t m2, m, best_m = 0, best_m2 = 0, err, best_err = UINT32_MAX;
	uintptr_t wkup = AMX_CM_WKUP;
	int rv;

	for (m2 = 1; m2 <= 31; m2++) {
		m = (khz * m2 + 500) / 1000;
		if (m < 250 || m > 1000)
			continue;
		err = m * 1000 / m2 > khz ? m * 1000 / m2 - khz : khz - m * 1000 / m2;
		if (err < best_err) {
			best_err = err;
			best_m = m;
			best_m2 = m2;
		}
	}
	if (best_m == 0)
		return -EINVAL;

	amx_write(wkup + CM_CLKMODE_DPLL_DISP,
	    (amx_read(wkup + CM_CLKMODE_DPLL_DISP) & ~DPLL_EN_MASK) | DPLL_EN_MN_BYPASS);
	rv = wait_idlest(IDLEST_ST_MN_BYPASS, IDLEST_ST_MN_BYPASS);
	if (rv != 0)
		return rv;

	amx_write(wkup + CM_CLKSEL_DPLL_DISP, (best_m << 8) | DPLL_N);
	amx_write(wkup + CM_DIV_M2_DPLL_DISP,
	    (amx_read(wkup + CM_DIV_M2_DPLL_DISP) & ~0x1fu) | best_m2);

	amx_write(wkup + CM_CLKMODE_DPLL_DISP,
	    (amx_read(wkup + CM_CLKMODE_DPLL_DISP) & ~DPLL_EN_MASK) | DPLL_EN_LOCK);
	rv = wait_idlest(IDLEST_ST_DPLL_CLK, IDLEST_ST_DPLL_CLK);
	if (rv != 0)
		return rv;

	/* LCDC pixel clock source: DISP PLL CLKOUTM2 */
	amx_write(AMX_CM_DPLL + CLKSEL_LCDC_PIXEL_CLK, 0);

	if (actual_khz != NULL)
		*actual_khz = best_m * CLKINP_KHZ / (DPLL_N + 1) / best_m2;
	return 0;
}
