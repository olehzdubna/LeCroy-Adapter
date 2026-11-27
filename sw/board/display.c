/*
 * BBB HDMI display: AM335x LCDC in raster mode feeding the TDA19988 (docs/17 §4.4).
 * LCDC programming after FreeBSD sys/arm/ti/am335x/am335x_lcd.c:
 *
 * Copyright 2013 Oleksandr Tymoshenko <gonzo@freebsd.org>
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
#include <stdio.h>
#include <string.h>

#include <rtems.h>
#include <rtems/counter.h>

#include "am335x.h"
#include "display.h"
#include "i2c.h"
#include "prcm.h"
#include "tda19988.h"

#define LCD_CTRL		0x04
#define   CTRL_RASTER_MODE		(1u << 0)
#define   CTRL_AUTO_UFLOW_RESTART	(1u << 1)
#define   CTRL_DIV_SHIFT		8
#define LCD_RASTER_CTRL		0x28
#define   RASTER_CTRL_PALMODE_DATA	(2u << 20)
#define   RASTER_CTRL_REQDLY_SHIFT	12
#define   RASTER_CTRL_LCDTFT		(1u << 7)
#define   RASTER_CTRL_LCDEN		(1u << 0)
#define LCD_RASTER_TIMING_0	0x2c
#define LCD_RASTER_TIMING_1	0x30
#define LCD_RASTER_TIMING_2	0x34
#define   TIMING_2_PHSVS		(1u << 25)
#define   TIMING_2_IPC			(1u << 22)
#define   TIMING_2_IHS			(1u << 21)
#define   TIMING_2_IVS			(1u << 20)
#define LCD_LCDDMA_CTRL		0x40
#define   LCDDMA_CTRL_FB0_FB1		(1u << 0)
#define   LCDDMA_CTRL_BURST_16		(4u << 4)
#define LCD_LCDDMA_FB0_BASE	0x44
#define LCD_LCDDMA_FB0_CEILING	0x48
#define LCD_LCDDMA_FB1_BASE	0x4c
#define LCD_LCDDMA_FB1_CEILING	0x50
#define LCD_SYSCONFIG		0x54
#define   SYSCONFIG_SMART		((2u << 4) | (2u << 2))
#define LCD_IRQSTATUS_RAW	0x58
#define LCD_IRQSTATUS		0x5c
#define LCD_IRQENABLE_CLEAR	0x64
#define LCD_CLKC_ENABLE		0x6c
#define   CLKC_ENABLE_ALL		7u	/* DMA, LIDD, core */
#define LCD_CLKC_RESET		0x70
#define   CLKC_RESET_MAIN		(1u << 3)

#define LCDC_DIV		2		/* LCDC fclk = 2 * pixel clock, as FreeBSD and Linux */
#define FB_MAX_BYTES		(1280 * 1024 * 2)

/* VESA DMT and CEA-861 timings; LCDC limits: pixel clock <= 126 MHz, width multiple of 16 */
const struct video_mode display_modes[] = {
	{ "1280x720@60",  74250, 1280, 1390, 1430, 1650,  720,  725,  730,  750, false, false },
	{ "1024x768@60",  65000, 1024, 1048, 1184, 1344,  768,  771,  777,  806, true,  true  },
	{ "800x600@60",   40000,  800,  840,  968, 1056,  600,  601,  605,  628, false, false },
	{ "640x480@60",   25175,  640,  656,  752,  800,  480,  490,  492,  525, true,  true  },
	{ "1280x1024@60",108000, 1280, 1328, 1440, 1688, 1024, 1025, 1028, 1066, false, false },
};
const size_t display_mode_count = sizeof(display_modes) / sizeof(display_modes[0]);

static int tda_version = -1;
static uint16_t *fb;

static void lcd_write(uint32_t off, uint32_t val)
{
	amx_write(AMX_LCDC + off, val);
}

static uint32_t lcd_read(uint32_t off)
{
	return amx_read(AMX_LCDC + off);
}

/* lcd_data0..15, vsync, hsync, pclk, ac_bias_en: mode 0, output, pulls off (P8_27..46). */
static void lcd_pinmux(void)
{
	uint32_t off;

	for (off = 0x8a0; off <= 0x8ec; off += 4)
		amx_write(AMX_CTRL + off, 0x08);
}

static void lcdc_stop(void)
{
	int i;

	if ((lcd_read(LCD_RASTER_CTRL) & RASTER_CTRL_LCDEN) == 0)
		return;
	lcd_write(LCD_RASTER_CTRL, lcd_read(LCD_RASTER_CTRL) & ~RASTER_CTRL_LCDEN);
	/* let the current frame finish (raster done) */
	for (i = 0; i < 50 && (lcd_read(LCD_IRQSTATUS_RAW) & (1u << 1)) == 0; i++)
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(1));
}

static void lcdc_start(const struct video_mode *m, uint32_t fb_phys, size_t fb_bytes)
{
	uint32_t hbp, hfp, hsw, vbp, vfp, vsw, w, h;
	uint32_t t0 = 0, t1 = 0, t2 = 0;

	lcd_write(LCD_CLKC_ENABLE, CLKC_ENABLE_ALL);
	lcd_write(LCD_CLKC_RESET, CLKC_RESET_MAIN);
	rtems_counter_delay_nanoseconds(250000);
	lcd_write(LCD_CLKC_RESET, 0);

	lcd_write(LCD_CTRL, CTRL_RASTER_MODE | CTRL_AUTO_UFLOW_RESTART |
	    (LCDC_DIV << CTRL_DIV_SHIFT));

	hbp = m->htotal - m->hsync_end - 1;
	hfp = m->hsync_start - m->hdisplay - 1;
	hsw = m->hsync_end - m->hsync_start - 1;
	vbp = m->vtotal - m->vsync_end;
	vfp = m->vsync_start - m->vdisplay;
	vsw = m->vsync_end - m->vsync_start - 1;
	w = m->hdisplay - 1;
	h = m->vdisplay - 1;

	t0 |= (hbp & 0xff) << 24 | (hfp & 0xff) << 16 | (hsw & 0x3f) << 10;
	t0 |= ((w >> 4) & 0x3f) << 4 | ((w >> 10) & 1) << 3;	/* pixels per line / 16 - 1 */
	t2 |= ((hbp >> 8) & 3) << 4 | ((hfp >> 8) & 3) | ((hsw >> 6) & 0xf) << 27;
	t1 |= (vbp & 0xff) << 24 | (vfp & 0xff) << 16 | (vsw & 0x3f) << 10 | (h & 0x3ff);
	t2 |= ((h >> 10) & 1) << 26;

	/* syncs on the falling pixel clock edge; polarity as FreeBSD drives the TDA19988 */
	t2 |= TIMING_2_PHSVS;
	if (!m->nhsync)
		t2 |= TIMING_2_IHS;
	if (m->nvsync)
		t2 |= TIMING_2_IVS;
	t2 |= 255u << 8;				/* AC bias */

	lcd_write(LCD_RASTER_TIMING_0, t0);
	lcd_write(LCD_RASTER_TIMING_1, t1);
	lcd_write(LCD_RASTER_TIMING_2, t2);

	lcd_write(LCD_LCDDMA_CTRL, LCDDMA_CTRL_FB0_FB1 | LCDDMA_CTRL_BURST_16);
	lcd_write(LCD_LCDDMA_FB0_BASE, fb_phys);
	lcd_write(LCD_LCDDMA_FB0_CEILING, fb_phys + fb_bytes - 1);
	lcd_write(LCD_LCDDMA_FB1_BASE, fb_phys);
	lcd_write(LCD_LCDDMA_FB1_CEILING, fb_phys + fb_bytes - 1);

	lcd_write(LCD_IRQENABLE_CLEAR, 0x3ff);	/* polled */
	lcd_write(LCD_IRQSTATUS, 0x3ff);
	lcd_write(LCD_RASTER_CTRL, RASTER_CTRL_LCDTFT | (128u << RASTER_CTRL_REQDLY_SHIFT) |
	    RASTER_CTRL_PALMODE_DATA);
	lcd_write(LCD_RASTER_CTRL, lcd_read(LCD_RASTER_CTRL) | RASTER_CTRL_LCDEN);
	lcd_write(LCD_SYSCONFIG, SYSCONFIG_SMART);
}

int display_init(struct display *d, const struct video_mode *mode)
{
	size_t bytes = (size_t)mode->hdisplay * mode->vdisplay * 2;
	uint32_t fclk_khz;
	int rv;

	if (bytes > FB_MAX_BYTES)
		return -EINVAL;

	if (tda_version < 0) {
		rv = i2c_init(0);
		if (rv != 0)
			return rv;
		tda_version = tda19988_start();
		if (tda_version < 0)
			return tda_version;
	}
	if (fb == NULL) {
		fb = rtems_cache_coherent_allocate(FB_MAX_BYTES, 64, 0);
		if (fb == NULL)
			return -ENOMEM;
	}

	lcd_pinmux();
	/* LCDC registers are only accessible with the module enabled (SW_WKUP clock domain) */
	amx_write(AMX_CM_PER + CM_PER_LCDC_CLKSTCTRL, 2);
	rv = amx_module_enable(AMX_CM_PER + CM_PER_LCDC_CLKCTRL);
	if (rv != 0)
		return rv;
	lcdc_stop();
	rv = prcm_disp_pll_set(mode->pclk_khz * LCDC_DIV, &fclk_khz);
	if (rv != 0)
		return rv;

	memset(fb, 0, bytes);
	lcdc_start(mode, (uint32_t)(uintptr_t)fb, bytes);
	tda19988_set_mode(mode);

	d->mode = mode;
	d->fb = fb;
	d->pclk_khz = fclk_khz / LCDC_DIV;
	d->tda_version = (uint16_t)tda_version;
	return 0;
}

int display_read_edid(uint8_t edid[128])
{
	if (tda_version < 0)
		return -ENODEV;
	return tda19988_read_edid(edid);
}

uint32_t display_lcdc_status(void)
{
	uint32_t st = lcd_read(LCD_IRQSTATUS_RAW);

	lcd_write(LCD_IRQSTATUS, st);
	return st;
}

void display_present(const struct display *d, const uint16_t *src)
{
	size_t n = (size_t)d->mode->hdisplay * d->mode->vdisplay, i;
	uint16_t *dst = d->fb;

	if (!d->rot180) {
		memcpy(dst, src, n * 2);
		return;
	}
	for (i = 0; i < n; i++)
		dst[n - 1 - i] = src[i];
}

/*
 * Test pattern (hdmitest, adaptertest disp):
 *   - 1-pixel white border: every edge visible = timing and DE window right, no overscan cut
 *   - corner squares: red top-left, green top-right, blue bottom-left, white bottom-right
 *   - 8 colour bars: white yellow cyan green magenta red blue black
 *   - ramps: red (5 bit), green (6 bit), blue (5 bit), grey: smooth = all data bits wired
 */
static void fill(const struct display *disp, int x0, int y0, int w, int h, uint16_t c)
{
	int x, y, stride = disp->mode->hdisplay;

	if (disp->rot180) {
		x0 = stride - x0 - w;
		y0 = disp->mode->vdisplay - y0 - h;
	}
	for (y = y0; y < y0 + h; y++)
		for (x = x0; x < x0 + w; x++)
			disp->fb[y * stride + x] = c;
}

void display_test_pattern(const struct display *disp)
{
	static const uint16_t bars[8] = {
		RGB565(255, 255, 255), RGB565(255, 255, 0), RGB565(0, 255, 255), RGB565(0, 255, 0),
		RGB565(255, 0, 255), RGB565(255, 0, 0), RGB565(0, 0, 255), RGB565(0, 0, 0),
	};
	int w = disp->mode->hdisplay, h = disp->mode->vdisplay;
	int bar_h = h * 6 / 10, ramp_h = (h - bar_h) / 4, i, x, v;
	uint16_t white = RGB565(255, 255, 255);

	for (i = 0; i < 8; i++)
		fill(disp, i * w / 8, 0, (i + 1) * w / 8 - i * w / 8, bar_h, bars[i]);

	for (x = 0; x < w; x++) {
		v = x * 256 / w;
		fill(disp, x, bar_h + 0 * ramp_h, 1, ramp_h, RGB565(v, 0, 0));
		fill(disp, x, bar_h + 1 * ramp_h, 1, ramp_h, RGB565(0, v, 0));
		fill(disp, x, bar_h + 2 * ramp_h, 1, ramp_h, RGB565(0, 0, v));
		fill(disp, x, bar_h + 3 * ramp_h, 1, h - bar_h - 3 * ramp_h, RGB565(v, v, v));
	}

	fill(disp, 0, 0, w, 1, white);
	fill(disp, 0, h - 1, w, 1, white);
	fill(disp, 0, 0, 1, h, white);
	fill(disp, w - 1, 0, 1, h, white);
	fill(disp, w / 2, 0, 1, bar_h, RGB565(128, 128, 128));
	fill(disp, 0, bar_h / 2, w, 1, RGB565(128, 128, 128));

	fill(disp, 8, 8, 48, 48, RGB565(255, 0, 0));
	fill(disp, w - 56, 8, 48, 48, RGB565(0, 255, 0));
	fill(disp, 8, h - 56, 48, 48, RGB565(0, 0, 255));
	fill(disp, w - 56, h - 56, 48, 48, white);
}

void display_print_edid(void)
{
	uint8_t e[128];
	int i, d, rv;
	uint8_t *t;

	rv = display_read_edid(e);
	if (rv != 0) {
		printf("EDID: read failed (%d) - monitor connected and powered?\n", rv);
		return;
	}
	for (i = 0; i < 128; i++)
		printf("%02x%s", e[i], (i % 16) == 15 ? "\n" : " ");
	printf("vendor %c%c%c, product %04x, EDID %d.%d\n",
	    '@' + ((e[8] >> 2) & 0x1f), '@' + (((e[8] & 3) << 3) | (e[9] >> 5)), '@' + (e[9] & 0x1f),
	    e[10] | e[11] << 8, e[18], e[19]);
	for (d = 0; d < 4; d++) {
		t = &e[54 + 18 * d];
		if (t[0] | t[1]) {
			printf("timing %d: %d x %d, pixel clock %d kHz, hblank %d, vblank %d\n", d,
			    t[2] | (t[4] & 0xf0) << 4, t[5] | (t[7] & 0xf0) << 4,
			    (t[0] | t[1] << 8) * 10, t[3] | (t[4] & 0x0f) << 8,
			    t[6] | (t[7] & 0x0f) << 8);
		} else if (t[3] == 0xfc) {
			printf("name: ");
			for (i = 5; i < 18 && t[i] != '\n'; i++)
				putchar(t[i]);
			putchar('\n');
		}
	}
}

