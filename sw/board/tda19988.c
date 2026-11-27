/*
 * NXP TDA19988 HDMI transmitter.
 * Register map and sequences after FreeBSD sys/arm/ti/am335x/tda19988.c:
 *
 * Copyright (c) 2015 Oleksandr Tymoshenko <gonzo@freebsd.org>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted
 * provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice, this list of
 *    conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of
 *    conditions and the following disclaimer in the documentation and/or other materials provided
 *    with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
 * OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
 * STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#include <errno.h>

#include <rtems.h>
#include <rtems/counter.h>

#include "i2c.h"
#include "tda19988.h"

#define TDA_ADDR		0x70
#define TDA_CEC_ADDR		0x34

#define MKREG(page, addr)	(((page) << 8) | (addr))
#define REGPAGE(reg)		(((reg) >> 8) & 0xff)
#define REGADDR(reg)		((reg) & 0xff)

#define TDA_VERSION		MKREG(0x00, 0x00)
#define TDA_MAIN_CNTRL0		MKREG(0x00, 0x01)
#define   MAIN_CNTRL0_SR		(1 << 0)
#define TDA_VERSION_MSB		MKREG(0x00, 0x02)
#define TDA_SOFTRESET		MKREG(0x00, 0x0a)
#define TDA_DDC_CTRL		MKREG(0x00, 0x0b)
#define   DDC_ENABLE			0
#define TDA_INT_FLAGS_2		MKREG(0x00, 0x11)
#define   INT_FLAGS_2_EDID_BLK_RD	(1 << 1)
#define TDA_VIP_CNTRL_0		MKREG(0x00, 0x20)
#define TDA_VIP_CNTRL_1		MKREG(0x00, 0x21)
#define TDA_VIP_CNTRL_2		MKREG(0x00, 0x22)
#define TDA_VIP_CNTRL_3		MKREG(0x00, 0x23)
#define   VIP_CNTRL_3_SYNC_HS		(2 << 4)
#define   VIP_CNTRL_3_V_TGL		(1 << 2)
#define   VIP_CNTRL_3_H_TGL		(1 << 1)
#define TDA_VIP_CNTRL_4		MKREG(0x00, 0x24)
#define   VIP_CNTRL_4_BLANKIT_NDE	(0 << 2)
#define   VIP_CNTRL_4_BLC_NONE		(0 << 0)
#define TDA_VIP_CNTRL_5		MKREG(0x00, 0x25)
#define TDA_MUX_VP_VIP_OUT	MKREG(0x00, 0x27)
#define TDA_MAT_CONTRL		MKREG(0x00, 0x80)
#define   MAT_CONTRL_MAT_BP		(1 << 2)
#define TDA_VIDFORMAT		MKREG(0x00, 0xa0)
#define TDA_REFPIX_MSB		MKREG(0x00, 0xa1)
#define TDA_REFLINE_MSB		MKREG(0x00, 0xa3)
#define TDA_NPIX_MSB		MKREG(0x00, 0xa5)
#define TDA_NLINE_MSB		MKREG(0x00, 0xa7)
#define TDA_VS_LINE_STRT_1_MSB	MKREG(0x00, 0xa9)
#define TDA_VS_PIX_STRT_1_MSB	MKREG(0x00, 0xab)
#define TDA_VS_LINE_END_1_MSB	MKREG(0x00, 0xad)
#define TDA_VS_PIX_END_1_MSB	MKREG(0x00, 0xaf)
#define TDA_VS_LINE_STRT_2_MSB	MKREG(0x00, 0xb1)
#define TDA_VS_PIX_STRT_2_MSB	MKREG(0x00, 0xb3)
#define TDA_VS_LINE_END_2_MSB	MKREG(0x00, 0xb5)
#define TDA_VS_PIX_END_2_MSB	MKREG(0x00, 0xb7)
#define TDA_HS_PIX_START_MSB	MKREG(0x00, 0xb9)
#define TDA_HS_PIX_STOP_MSB	MKREG(0x00, 0xbb)
#define TDA_VWIN_START_1_MSB	MKREG(0x00, 0xbd)
#define TDA_VWIN_END_1_MSB	MKREG(0x00, 0xbf)
#define TDA_VWIN_START_2_MSB	MKREG(0x00, 0xc1)
#define TDA_VWIN_END_2_MSB	MKREG(0x00, 0xc3)
#define TDA_DE_START_MSB	MKREG(0x00, 0xc5)
#define TDA_DE_STOP_MSB		MKREG(0x00, 0xc7)
#define TDA_TBG_CNTRL_0		MKREG(0x00, 0xca)
#define   TBG_CNTRL_0_SYNC_ONCE		(1 << 7)
#define   TBG_CNTRL_0_SYNC_MTHD		(1 << 6)
#define TDA_TBG_CNTRL_1		MKREG(0x00, 0xcb)
#define   TBG_CNTRL_1_DWIN_DIS		(1 << 6)
#define   TBG_CNTRL_1_TGL_EN		(1 << 2)
#define   TBG_CNTRL_1_V_TGL		(1 << 1)
#define   TBG_CNTRL_1_H_TGL		(1 << 0)
#define TDA_ENABLE_SPACE	MKREG(0x00, 0xd6)
#define TDA_HVF_CNTRL_0		MKREG(0x00, 0xe4)
#define TDA_HVF_CNTRL_1		MKREG(0x00, 0xe5)
#define TDA_RPT_CNTRL		MKREG(0x00, 0xf0)
#define TDA_PLL_SERIAL_1	MKREG(0x02, 0x00)
#define   PLL_SERIAL_1_SRL_MAN_IP	(1 << 6)
#define TDA_PLL_SERIAL_2	MKREG(0x02, 0x01)
#define   PLL_SERIAL_2_SRL_PR(x)	(((x) & 0xf) << 4)
#define   PLL_SERIAL_2_SRL_NOSC(x)	(((x) & 0x3) << 0)
#define TDA_PLL_SERIAL_3	MKREG(0x02, 0x02)
#define   PLL_SERIAL_3_SRL_DE		(1 << 2)
#define   PLL_SERIAL_3_SRL_CCIR		(1 << 0)
#define TDA_SERIALIZER		MKREG(0x02, 0x03)
#define TDA_BUFFER_OUT		MKREG(0x02, 0x04)
#define TDA_PLL_SCG1		MKREG(0x02, 0x05)
#define TDA_PLL_SCG2		MKREG(0x02, 0x06)
#define TDA_PLL_SCGN1		MKREG(0x02, 0x07)
#define TDA_PLL_SCGN2		MKREG(0x02, 0x08)
#define TDA_PLL_SCGR1		MKREG(0x02, 0x09)
#define TDA_PLL_SCGR2		MKREG(0x02, 0x0a)
#define TDA_SEL_CLK		MKREG(0x02, 0x11)
#define   SEL_CLK_ENA_SC_CLK		(1 << 3)
#define   SEL_CLK_SEL_VRF_CLK(x)	(((x) & 3) << 1)
#define   SEL_CLK_SEL_CLK1		(1 << 0)
#define TDA_ANA_GENERAL		MKREG(0x02, 0x12)
#define TDA_EDID_DATA0		MKREG(0x09, 0x00)
#define TDA_EDID_CTRL		MKREG(0x09, 0xfa)
#define TDA_DDC_ADDR		MKREG(0x09, 0xfb)
#define TDA_DDC_OFFS		MKREG(0x09, 0xfc)
#define TDA_DDC_SEGM_ADDR	MKREG(0x09, 0xfd)
#define TDA_DDC_SEGM		MKREG(0x09, 0xfe)
#define TDA_ENC_CNTRL		MKREG(0x11, 0x0d)
#define   ENC_CNTRL_DVI_MODE		(0 << 2)
#define TDA_TX3			MKREG(0x12, 0x9a)
#define TDA_TX4			MKREG(0x12, 0x9b)
#define   TX4_PD_RAM			(1 << 1)
#define TDA_HDCP_TX33		MKREG(0x12, 0xb8)
#define   HDCP_TX33_HDMI		(1 << 1)
#define TDA_CURPAGE_ADDR	0xff
#define TDA_CEC_ENAMODS		0xff
#define   ENAMODS_RXSENS		(1 << 2)
#define   ENAMODS_HDMI			(1 << 1)
#define TDA_CEC_FRO_IM_CLK_CTRL	0xfb
#define   CEC_FRO_IM_CLK_CTRL_GHOST_DIS	(1 << 7)
#define   CEC_FRO_IM_CLK_CTRL_IMCLK_SEL	(1 << 1)

#define TDA19988		0x0301

static int current_page = -1;

static void delay_us(uint32_t us)
{
	rtems_counter_delay_nanoseconds(us * 1000u);
}

static int set_page(uint8_t page)
{
	uint8_t cmd[2] = { TDA_CURPAGE_ADDR, page };
	int rv;

	if (current_page == page)
		return 0;
	rv = i2c_xfer(0, TDA_ADDR, cmd, 2, NULL, 0);
	current_page = rv == 0 ? page : -1;
	return rv;
}

static int cec_write(uint8_t reg, uint8_t val)
{
	uint8_t cmd[2] = { reg, val };

	return i2c_xfer(0, TDA_CEC_ADDR, cmd, 2, NULL, 0);
}

static int block_read(uint16_t reg, uint8_t *buf, size_t len)
{
	uint8_t a = REGADDR(reg);
	int rv;

	rv = set_page(REGPAGE(reg));
	return rv != 0 ? rv : i2c_xfer(0, TDA_ADDR, &a, 1, buf, len);
}

static uint8_t reg_read(uint16_t reg)
{
	uint8_t val = 0;

	block_read(reg, &val, 1);
	return val;
}

static void reg_write(uint16_t reg, uint8_t val)
{
	uint8_t cmd[2] = { REGADDR(reg), val };

	if (set_page(REGPAGE(reg)) == 0)
		i2c_xfer(0, TDA_ADDR, cmd, 2, NULL, 0);
}

static void reg_write2(uint16_t reg, uint16_t val)
{
	uint8_t cmd[3] = { REGADDR(reg), val >> 8, val & 0xff };

	if (set_page(REGPAGE(reg)) == 0)
		i2c_xfer(0, TDA_ADDR, cmd, 3, NULL, 0);
}

static void reg_set(uint16_t reg, uint8_t bits)
{
	reg_write(reg, reg_read(reg) | bits);
}

static void reg_clear(uint16_t reg, uint8_t bits)
{
	reg_write(reg, reg_read(reg) & ~bits);
}

int tda19988_start(void)
{
	uint8_t b;
	uint16_t version;
	int rv;

	current_page = -1;
	rv = cec_write(TDA_CEC_ENAMODS, ENAMODS_RXSENS | ENAMODS_HDMI);
	if (rv != 0)
		return rv;
	delay_us(1000);

	/* reset core, then the transmitter */
	reg_set(TDA_SOFTRESET, 3);
	delay_us(100);
	reg_clear(TDA_SOFTRESET, 3);
	delay_us(100);
	reg_set(TDA_MAIN_CNTRL0, MAIN_CNTRL0_SR);
	reg_clear(TDA_MAIN_CNTRL0, MAIN_CNTRL0_SR);

	/* PLL common configuration */
	reg_write(TDA_PLL_SERIAL_1, 0x00);
	reg_write(TDA_PLL_SERIAL_2, PLL_SERIAL_2_SRL_NOSC(1));
	reg_write(TDA_PLL_SERIAL_3, 0x00);
	reg_write(TDA_SERIALIZER, 0x00);
	reg_write(TDA_BUFFER_OUT, 0x00);
	reg_write(TDA_PLL_SCG1, 0x00);
	reg_write(TDA_SEL_CLK, SEL_CLK_SEL_CLK1 | SEL_CLK_ENA_SC_CLK);
	reg_write(TDA_PLL_SCGN1, 0xfa);
	reg_write(TDA_PLL_SCGN2, 0x00);
	reg_write(TDA_PLL_SCGR1, 0x5b);
	reg_write(TDA_PLL_SCGR2, 0x00);
	reg_write(TDA_PLL_SCG2, 0x10);
	reg_write(TDA_MUX_VP_VIP_OUT, 0x24);

	b = reg_read(TDA_VERSION);
	version = b;
	b = reg_read(TDA_VERSION_MSB);
	version |= b << 8;
	version &= ~0x30;			/* feature bits */

	reg_write(TDA_DDC_CTRL, DDC_ENABLE);
	reg_write(TDA_TX3, 39);
	cec_write(TDA_CEC_FRO_IM_CLK_CTRL,
	    CEC_FRO_IM_CLK_CTRL_GHOST_DIS | CEC_FRO_IM_CLK_CTRL_IMCLK_SEL);

	/* RGB 4:4:4 video input port mapping for the BBB LCD wiring */
	reg_write(TDA_VIP_CNTRL_0, 0x23);
	reg_write(TDA_VIP_CNTRL_1, 0x01);
	reg_write(TDA_VIP_CNTRL_2, 0x45);
	return version;
}

int tda19988_read_edid(uint8_t buf[128])
{
	int i, rv = -ETIMEDOUT;

	reg_clear(TDA_TX4, TX4_PD_RAM);
	reg_set(TDA_INT_FLAGS_2, INT_FLAGS_2_EDID_BLK_RD);

	reg_write(TDA_DDC_ADDR, 0xa0);
	reg_write(TDA_DDC_OFFS, 0);
	reg_write(TDA_DDC_SEGM_ADDR, 0x60);
	reg_write(TDA_DDC_SEGM, 0);
	reg_write(TDA_EDID_CTRL, 1);
	reg_write(TDA_EDID_CTRL, 0);

	for (i = 0; i < 100; i++) {
		if (reg_read(TDA_INT_FLAGS_2) & INT_FLAGS_2_EDID_BLK_RD) {
			rv = block_read(TDA_EDID_DATA0, buf, 128);
			break;
		}
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(10));
	}

	reg_clear(TDA_INT_FLAGS_2, INT_FLAGS_2_EDID_BLK_RD);
	reg_set(TDA_TX4, TX4_PD_RAM);
	return rv;
}

void tda19988_set_mode(const struct video_mode *m)
{
	uint16_t ref_pix, ref_line, hs_pix_start, hs_pix_stop, de_start, de_stop;
	uint16_t vs1_line_start, vs1_line_end, vwin1_line_start, vwin1_line_end;
	uint32_t div;
	uint8_t reg;

	hs_pix_start = m->hsync_start - m->hdisplay;
	hs_pix_stop = m->hsync_end - m->hdisplay;
	de_start = m->htotal - m->hdisplay;
	de_stop = m->htotal;
	/* +3 pipeline delay, + HSYNC width as FreeBSD passes it as hskew for the LCDC */
	ref_pix = hs_pix_start + 3 + (m->hsync_end - m->hsync_start);
	ref_line = 1 + m->vsync_start - m->vdisplay;
	vwin1_line_start = m->vtotal - m->vdisplay - 1;
	vwin1_line_end = vwin1_line_start + m->vdisplay;
	vs1_line_start = m->vsync_start - m->vdisplay;
	vs1_line_end = vs1_line_start + m->vsync_end - m->vsync_start;

	div = 148500 / m->pclk_khz;
	if (div != 0) {
		div--;
		if (div > 3)
			div = 3;
	}

	/* DVI, HDCP off */
	reg_set(TDA_TBG_CNTRL_1, TBG_CNTRL_1_DWIN_DIS);
	reg_clear(TDA_HDCP_TX33, HDCP_TX33_HDMI);
	reg_write(TDA_ENC_CNTRL, ENC_CNTRL_DVI_MODE);

	/* no pre-filter or interpolator */
	reg_write(TDA_HVF_CNTRL_0, 0);
	reg_write(TDA_VIP_CNTRL_5, 0);
	reg_write(TDA_VIP_CNTRL_4, VIP_CNTRL_4_BLANKIT_NDE | VIP_CNTRL_4_BLC_NONE);

	reg_clear(TDA_PLL_SERIAL_3, PLL_SERIAL_3_SRL_CCIR);
	reg_clear(TDA_PLL_SERIAL_1, PLL_SERIAL_1_SRL_MAN_IP);
	reg_clear(TDA_PLL_SERIAL_3, PLL_SERIAL_3_SRL_DE);
	reg_write(TDA_SERIALIZER, 0);
	reg_write(TDA_HVF_CNTRL_1, 0);		/* VQR full range */

	reg_write(TDA_RPT_CNTRL, 0);
	reg_write(TDA_SEL_CLK, SEL_CLK_SEL_VRF_CLK(0) | SEL_CLK_SEL_CLK1 | SEL_CLK_ENA_SC_CLK);
	reg_write(TDA_PLL_SERIAL_2, PLL_SERIAL_2_SRL_NOSC(div) | PLL_SERIAL_2_SRL_PR(0));

	reg_set(TDA_MAT_CONTRL, MAT_CONTRL_MAT_BP);
	reg_write(TDA_ANA_GENERAL, 0x09);
	reg_clear(TDA_TBG_CNTRL_0, TBG_CNTRL_0_SYNC_MTHD);

	/* sync on rising HSYNC/VSYNC */
	reg = VIP_CNTRL_3_SYNC_HS;
	if (m->nhsync)
		reg |= VIP_CNTRL_3_H_TGL;
	if (m->nvsync)
		reg |= VIP_CNTRL_3_V_TGL;
	reg_write(TDA_VIP_CNTRL_3, reg);

	reg = TBG_CNTRL_1_TGL_EN;
	if (m->nhsync)
		reg |= TBG_CNTRL_1_H_TGL;
	if (m->nvsync)
		reg |= TBG_CNTRL_1_V_TGL;
	reg_write(TDA_TBG_CNTRL_1, reg);

	reg_write(TDA_VIDFORMAT, 0x00);
	reg_write2(TDA_REFPIX_MSB, ref_pix);
	reg_write2(TDA_REFLINE_MSB, ref_line);
	reg_write2(TDA_NPIX_MSB, m->htotal);
	reg_write2(TDA_NLINE_MSB, m->vtotal);
	reg_write2(TDA_VS_LINE_STRT_1_MSB, vs1_line_start);
	reg_write2(TDA_VS_PIX_STRT_1_MSB, hs_pix_start);
	reg_write2(TDA_VS_LINE_END_1_MSB, vs1_line_end);
	reg_write2(TDA_VS_PIX_END_1_MSB, hs_pix_start);
	reg_write2(TDA_VS_LINE_STRT_2_MSB, 0);
	reg_write2(TDA_VS_PIX_STRT_2_MSB, 0);
	reg_write2(TDA_VS_LINE_END_2_MSB, 0);
	reg_write2(TDA_VS_PIX_END_2_MSB, 0);
	reg_write2(TDA_HS_PIX_START_MSB, hs_pix_start);
	reg_write2(TDA_HS_PIX_STOP_MSB, hs_pix_stop);
	reg_write2(TDA_VWIN_START_1_MSB, vwin1_line_start);
	reg_write2(TDA_VWIN_END_1_MSB, vwin1_line_end);
	reg_write2(TDA_VWIN_START_2_MSB, 0);
	reg_write2(TDA_VWIN_END_2_MSB, 0);
	reg_write2(TDA_DE_START_MSB, de_start);
	reg_write2(TDA_DE_STOP_MSB, de_stop);
	reg_write(TDA_ENABLE_SPACE, 0x00);

	/* must be the last register set */
	reg_clear(TDA_TBG_CNTRL_0, TBG_CNTRL_0_SYNC_ONCE);
}
