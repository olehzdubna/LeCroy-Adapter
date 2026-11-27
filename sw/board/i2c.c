/*
 * Polled AM335x I2C master for I2C0..2, 100 kHz (TRM 21.3, register map 21.4).
 */
#include <errno.h>

#include <rtems/counter.h>

#include "am335x.h"
#include "i2c.h"

#define I2C_SYSC		0x10
#define I2C_IRQSTATUS_RAW	0x24
#define I2C_IRQSTATUS		0x28
#define I2C_IRQENABLE_CLR	0x30
#define I2C_SYSS		0x90
#define I2C_BUF			0x94
#define I2C_CNT			0x98
#define I2C_DATA		0x9c
#define I2C_CON			0xa4
#define I2C_OA			0xa8
#define I2C_SA			0xac
#define I2C_PSC			0xb0
#define I2C_SCLL		0xb4
#define I2C_SCLH		0xb8

#define ST_AL			(1u << 0)
#define ST_NACK			(1u << 1)
#define ST_ARDY			(1u << 2)
#define ST_RRDY			(1u << 3)
#define ST_XRDY			(1u << 4)
#define ST_BB			(1u << 12)

#define CON_EN			(1u << 15)
#define CON_MST			(1u << 10)
#define CON_TRX			(1u << 9)
#define CON_STP			(1u << 1)
#define CON_STT			(1u << 0)

#define TIMEOUT_US		20000

#define CM_PER_I2C1_CLKCTRL	0x048
#define CM_PER_I2C2_CLKCTRL	0x044

/* I2C2 on P9_20 (uart1_ctsn) / P9_19 (uart1_rtsn), mode 3: receiver on, pull-up, slow slew */
#define PAD_I2C2_SDA		0x978
#define PAD_I2C2_SCL		0x97c
#define PAD_I2C			0x73

static const uint32_t base[I2C_NBUS] = { AMX_I2C0, 0x4802a000u, 0x4819c000u };
static const uint32_t clkctrl[I2C_NBUS] = {
	AMX_CM_WKUP + CM_WKUP_I2C0_CLKCTRL, AMX_CM_PER + CM_PER_I2C1_CLKCTRL, AMX_CM_PER + CM_PER_I2C2_CLKCTRL,
};

static uint32_t rd(int bus, uint32_t off)
{
	return amx_read(base[bus] + off);
}

static void wr(int bus, uint32_t off, uint32_t val)
{
	amx_write(base[bus] + off, val);
}

/* Wait for any of mask in IRQSTATUS_RAW; returns the status or 0 on timeout. */
static uint32_t wait_status(int bus, uint32_t mask)
{
	int i;
	uint32_t st;

	for (i = 0; i < TIMEOUT_US; i++) {
		st = rd(bus, I2C_IRQSTATUS_RAW);
		if (st & mask)
			return st;
		rtems_counter_delay_nanoseconds(1000);
	}
	return 0;
}

int i2c_init(int bus)
{
	int i;

	if (bus < 0 || bus >= I2C_NBUS)
		return -EINVAL;
	if (amx_module_enable(clkctrl[bus]) != 0)
		return -ETIMEDOUT;
	if (bus == 2) {
		amx_write(AMX_CTRL + PAD_I2C2_SDA, PAD_I2C | 3);
		amx_write(AMX_CTRL + PAD_I2C2_SCL, PAD_I2C | 3);
	}

	wr(bus, I2C_CON, 0);
	wr(bus, I2C_SYSC, 2);			/* SRST */
	wr(bus, I2C_CON, CON_EN);
	for (i = 0; (rd(bus, I2C_SYSS) & 1) == 0; i++) {	/* RDONE */
		if (i == TIMEOUT_US)
			return -ETIMEDOUT;
		rtems_counter_delay_nanoseconds(1000);
	}
	wr(bus, I2C_CON, 0);

	/* 48 MHz / (PSC+1) = 12 MHz; tLOW = (SCLL+7)/12 MHz, tHIGH = (SCLH+5)/12 MHz -> 100 kHz */
	wr(bus, I2C_PSC, 3);
	wr(bus, I2C_SCLL, 53);
	wr(bus, I2C_SCLH, 55);
	wr(bus, I2C_OA, 0);
	wr(bus, I2C_BUF, 0);				/* FIFO thresholds 1 byte */
	wr(bus, I2C_IRQENABLE_CLR, 0x7fff);		/* polled */
	wr(bus, I2C_CON, CON_EN);
	return 0;
}

static int fail(int bus)
{
	wr(bus, I2C_CON, rd(bus, I2C_CON) | CON_STP);
	wr(bus, I2C_IRQSTATUS, 0x7fff);
	return -EIO;
}

int i2c_xfer(int bus, uint8_t addr, const uint8_t *wbuf, size_t wlen, uint8_t *rbuf, size_t rlen)
{
	uint32_t st;
	size_t i;
	int n;

	if (bus < 0 || bus >= I2C_NBUS)
		return -EINVAL;
	for (n = 0; rd(bus, I2C_IRQSTATUS_RAW) & ST_BB; n++) {
		if (n == TIMEOUT_US)
			return -EBUSY;
		rtems_counter_delay_nanoseconds(1000);
	}
	wr(bus, I2C_IRQSTATUS, 0x7fff);
	wr(bus, I2C_SA, addr);

	if (wlen > 0) {
		wr(bus, I2C_CNT, wlen);
		wr(bus, I2C_CON, CON_EN | CON_MST | CON_TRX | CON_STT | (rlen == 0 ? CON_STP : 0));
		for (i = 0; i < wlen; i++) {
			st = wait_status(bus, ST_XRDY | ST_NACK | ST_AL);
			if (st == 0 || (st & (ST_NACK | ST_AL)))
				return fail(bus);
			wr(bus, I2C_DATA, wbuf[i]);
			wr(bus, I2C_IRQSTATUS, ST_XRDY);
		}
		st = wait_status(bus, ST_ARDY | ST_NACK | ST_AL);
		if (st == 0 || (st & (ST_NACK | ST_AL)))
			return fail(bus);
		wr(bus, I2C_IRQSTATUS, ST_ARDY);
	}

	if (rlen > 0) {
		wr(bus, I2C_CNT, rlen);
		wr(bus, I2C_CON, CON_EN | CON_MST | CON_STT | CON_STP);
		for (i = 0; i < rlen; i++) {
			st = wait_status(bus, ST_RRDY | ST_NACK | ST_AL);
			if (st == 0 || (st & (ST_NACK | ST_AL)))
				return fail(bus);
			rbuf[i] = rd(bus, I2C_DATA) & 0xff;
			wr(bus, I2C_IRQSTATUS, ST_RRDY);
		}
		st = wait_status(bus, ST_ARDY | ST_NACK | ST_AL);
		if (st == 0 || (st & (ST_NACK | ST_AL)))
			return fail(bus);
		wr(bus, I2C_IRQSTATUS, ST_ARDY);
	}
	return 0;
}
