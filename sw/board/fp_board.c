/*
 * Front-panel link on the adapter (docs/16 §2.2 wire timing):
 *   frame: -SFPR low around the whole message (McSPI FORCE)
 *   byte:  wait -FPCP = 0, -CPFP low, 8 clocks full duplex, wait -FPCP = 1, -CPFP high
 * 6.7.0 allows 160 polls for the first wait and 1000 for the second; times here: 2 ms and 10 ms.
 */
#include <errno.h>

#include <rtems.h>
#include <rtems/counter.h>

#include "adapter.h"
#include "am335x.h"
#include "fp_board.h"
#include "gpio.h"

#define MCSPI0			0x48030000u
#define MCSPI_SYSCONFIG		0x110
#define MCSPI_SYSSTATUS		0x114
#define MCSPI_MODULCTRL		0x128
#define MCSPI_CH0CONF		0x12c
#define MCSPI_CH0STAT		0x130
#define MCSPI_CH0CTRL		0x134
#define MCSPI_TX0		0x138
#define MCSPI_RX0		0x13c
#define   CONF_PHA		(1u << 0)
#define   CONF_POL		(1u << 1)
#define   CONF_CLKD(n)		((n) << 2)	/* 48 MHz / 2^n */
#define   CONF_EPOL		(1u << 6)	/* SPIEN (-SFPR) active low */
#define   CONF_WL8		(7u << 7)
#define   CONF_DPE0		(1u << 16)	/* no transmit on d0 */
#define   CONF_FORCE		(1u << 20)
#define   STAT_RXS		(1u << 0)
#define   STAT_TXS		(1u << 1)
#define CM_PER_SPI0_CLKCTRL	0x04c

#define PWMSS1			0x48302000u
#define PWMSS_CLKCONFIG		0x08
#define EPWM1			(PWMSS1 + 0x200)
#define EPWM_TBCTL		0x00
#define EPWM_TBPRD		0x0a
#define EPWM_CMPA		0x12
#define EPWM_AQCTLA		0x16
#define CM_PER_EPWMSS1_CLKCTRL	0x0cc
#define CTRL_PWMSS_CTRL		0x664

#define READY_TIMEOUT_US	2000
#define ACK_TIMEOUT_US		10000

static struct fp_board_stats stats;

static void spi_write(uint32_t off, uint32_t val)
{
	amx_write(MCSPI0 + off, val);
}

static uint32_t spi_read(uint32_t off)
{
	return amx_read(MCSPI0 + off);
}

static void epwm_write16(uint32_t off, uint16_t val)
{
	*(volatile uint16_t *)(EPWM1 + off) = val;
}

/* CK4M: 100 MHz TBCLK / 25 = 4 MHz, 48 % duty (the 68HC05 divides by 2 internally) */
static int ck4m_start(void)
{
	int rv;

	rv = amx_module_enable(AMX_CM_PER + CM_PER_EPWMSS1_CLKCTRL);
	if (rv != 0)
		return rv;
	amx_write(AMX_CTRL + CTRL_PWMSS_CTRL, amx_read(AMX_CTRL + CTRL_PWMSS_CTRL) | (1u << 1));
	amx_write(PWMSS1 + PWMSS_CLKCONFIG, amx_read(PWMSS1 + PWMSS_CLKCONFIG) | (1u << 8));
	epwm_write16(EPWM_TBPRD, 24);
	epwm_write16(EPWM_CMPA, 12);
	epwm_write16(EPWM_AQCTLA, (1u << 4) | 2u);	/* set at zero, clear at CMPA up */
	epwm_write16(EPWM_TBCTL, 3u << 14);		/* free run, up count, /1, /1 */
	return 0;
}

static int spi_init(void)
{
	int i, rv;

	rv = amx_module_enable(AMX_CM_PER + CM_PER_SPI0_CLKCTRL);
	if (rv != 0)
		return rv;
	spi_write(MCSPI_SYSCONFIG, 1u << 1);		/* soft reset */
	for (i = 0; (spi_read(MCSPI_SYSSTATUS) & 1) == 0; i++) {
		if (i == 1000)
			return -ETIMEDOUT;
		rtems_counter_delay_nanoseconds(1000);
	}
	spi_write(MCSPI_MODULCTRL, 1u << 0);		/* master, single channel, SPIEN used */
	/* mode 3, 187.5 kHz (the original ran ~250 kHz), receive d0 = SDRD, send d1 = SDWD */
	spi_write(MCSPI_CH0CONF, CONF_PHA | CONF_POL | CONF_CLKD(8) | CONF_EPOL | CONF_WL8 |
	    CONF_DPE0);
	return 0;
}

void fp_board_reset(struct bus *bus, bool assert)
{
	bus_ctrl(bus, CTRL_FPRT_N | CTRL_FPRESET_N, assert ? 0 : CTRL_FPRT_N | CTRL_FPRESET_N);
}

int fp_board_init(struct bus *bus)
{
	int rv;

	rv = ck4m_start();
	if (rv == 0)
		rv = spi_init();
	if (rv != 0)
		return rv;
	gpio_set(PIN_CPFP_N, true);
	fp_board_reset(bus, true);
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(20));
	fp_board_reset(bus, false);
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(100));	/* 68HC05 start-up */
	return 0;
}

bool fp_board_fpcp(void)
{
	return gpio_get(PIN_FPCP_N);
}

static bool wait_fpcp(bool level, uint32_t timeout_us)
{
	uint64_t end = rtems_clock_get_uptime_nanoseconds() + (uint64_t)timeout_us * 1000u;

	while (gpio_get(PIN_FPCP_N) != level) {
		if (rtems_clock_get_uptime_nanoseconds() > end)
			return false;
	}
	return true;
}

static int link_begin(void *ctx)
{
	(void)ctx;
	spi_write(MCSPI_CH0CONF, spi_read(MCSPI_CH0CONF) | CONF_FORCE);	/* -SFPR low */
	spi_write(MCSPI_CH0CTRL, 1);
	rtems_counter_delay_nanoseconds(5000);		/* 4-10 us before the first strobe */
	return 0;
}

static int link_xchg(void *ctx, uint8_t tx, uint8_t *rx)
{
	int i;

	(void)ctx;
	if (!wait_fpcp(false, READY_TIMEOUT_US)) {
		stats.timeouts_ready++;
		return -ETIMEDOUT;
	}
	gpio_set(PIN_CPFP_N, false);
	(void)spi_read(MCSPI_RX0);
	for (i = 0; (spi_read(MCSPI_CH0STAT) & STAT_TXS) == 0; i++)
		if (i == 100000)
			goto spi_timeout;
	spi_write(MCSPI_TX0, tx);
	for (i = 0; (spi_read(MCSPI_CH0STAT) & STAT_RXS) == 0; i++)
		if (i == 100000)
			goto spi_timeout;
	*rx = spi_read(MCSPI_RX0) & 0xff;
	if (!wait_fpcp(true, ACK_TIMEOUT_US)) {
		gpio_set(PIN_CPFP_N, true);
		stats.timeouts_ack++;
		return -ETIMEDOUT;
	}
	gpio_set(PIN_CPFP_N, true);
	return 0;

spi_timeout:
	gpio_set(PIN_CPFP_N, true);
	return -EIO;
}

static void link_end(void *ctx)
{
	(void)ctx;
	spi_write(MCSPI_CH0CTRL, 0);
	spi_write(MCSPI_CH0CONF, spi_read(MCSPI_CH0CONF) & ~CONF_FORCE);	/* -SFPR high */
}

/* -FPCP low between frames: the panel has a message (docs/16 §2.2 step 6) */
static bool link_ready(void *ctx)
{
	(void)ctx;
	return !gpio_get(PIN_FPCP_N);
}

static void link_wait(void *ctx)
{
	(void)ctx;
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(1));
}

static const struct fp_link link = { link_begin, link_xchg, link_end, NULL, link_ready, link_wait };

const struct fp_link *fp_board_link(void)
{
	return &link;
}

const struct fp_board_stats *fp_board_stats(void)
{
	return &stats;
}
