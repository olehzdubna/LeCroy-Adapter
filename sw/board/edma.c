/*
 * EDMA3 (TRM ch. 11): manually started, AB-synchronized transfers on one channel, queue 0 = TPTC0.
 */
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

#include <rtems.h>
#include <rtems/rtems/clock.h>

#include "am335x.h"
#include "edma.h"
#include "prcm.h"

#define TPCC			0x49000000u
#define TPTC0			0x49800000u
#define CM_PER_TPTC0_CLKCTRL	0x024
#define CM_PER_TPCC_CLKCTRL	0x0bc

#define CC_DCHMAP(ch)		(0x100 + 4 * (ch))	/* PaRAM set << 5 */
#define CC_DMAQNUM(ch)		(0x240 + 4 * ((ch) / 8))
#define CC_EMR			0x300
#define CC_EMCR			0x308
#define CC_CCERR		0x318
#define CC_CCERRCLR		0x31c
#define CC_ESR			0x1010
#define CC_EECR			0x1028
#define CC_SECR			0x1040
#define CC_IPR			0x1068
#define CC_ICR			0x1070
#define CC_PARAM(set)		(0x4000 + 32 * (set))
#define TC_ERRSTAT		0x120
#define TC_ERRCLR		0x128

#define OPT_AB_SYNC		(1u << 2)
#define OPT_TCC(n)		((uint32_t)(n) << 12)
#define OPT_TCINTEN		(1u << 20)

#define CH			12u		/* its event stays off: only edma_read() starts it */
#define TIMEOUT_NS		200000000u

static enum { OFF, READY, STUCK } state;

int edma_init(void)
{
	int rv;

	if (state != OFF)
		return state == READY ? 0 : -ENODEV;
	rv = amx_module_enable(AMX_CM_PER + CM_PER_TPCC_CLKCTRL);
	if (rv == 0)
		rv = amx_module_enable(AMX_CM_PER + CM_PER_TPTC0_CLKCTRL);
	if (rv != 0)
		return rv;
	amx_write(TPCC + CC_EECR, 1u << CH);
	amx_write(TPCC + CC_DCHMAP(CH), CH << 5);
	amx_write(TPCC + CC_DMAQNUM(CH), amx_read(TPCC + CC_DMAQNUM(CH)) & ~(7u << (CH % 8 * 4)));
	state = READY;
	return 0;
}

int edma_read(uintptr_t from, void *to, unsigned size, int stride, unsigned n)
{
	const uintptr_t p = TPCC + CC_PARAM(CH);
	const uint32_t bit = 1u << CH;
	uint64_t t0;
	bool done;

	if (state != READY)
		return -ENODEV;
	if ((size != 1 && size != 2) || n == 0 || n > 65535 || stride < -32768 || stride > 32767 || from % size != 0 ||
	    (uintptr_t)to % size != 0)
		return -EINVAL;
	amx_write(TPCC + CC_SECR, bit);
	amx_write(TPCC + CC_EMCR, bit);
	amx_write(TPCC + CC_ICR, bit);
	amx_write(TPCC + CC_CCERRCLR, amx_read(TPCC + CC_CCERR));
	amx_write(TPTC0 + TC_ERRCLR, amx_read(TPTC0 + TC_ERRSTAT));
	amx_write(p + 0x00, OPT_TCINTEN | OPT_TCC(CH) | OPT_AB_SYNC);
	amx_write(p + 0x04, from);
	amx_write(p + 0x08, (uint32_t)n << 16 | size);
	amx_write(p + 0x0c, (uintptr_t)to);
	amx_write(p + 0x10, (uint32_t)size << 16 | ((uint32_t)stride & 0xffffu));
	amx_write(p + 0x14, 0xffffu);		/* no link */
	amx_write(p + 0x18, 0);
	amx_write(p + 0x1c, 1);
	__asm__ volatile ("dsb" ::: "memory");
	t0 = rtems_clock_get_uptime_nanoseconds();
	amx_write(TPCC + CC_ESR, bit);
	for (;;) {
		done = (amx_read(TPCC + CC_IPR) & bit) != 0;
		if ((amx_read(TPCC + CC_EMR) & bit) != 0 || amx_read(TPTC0 + TC_ERRSTAT) != 0) {
			state = STUCK;
			return -EIO;
		}
		if (done)
			break;
		if (rtems_clock_get_uptime_nanoseconds() - t0 > TIMEOUT_NS) {
			state = STUCK;
			return -ETIMEDOUT;
		}
	}
	amx_write(TPCC + CC_ICR, bit);
	__asm__ volatile ("dsb" ::: "memory");
	return 0;
}
