/*
 * BBB HDMI display: LCDC raster + TDA19988 (docs/17 §4.4).
 * RGB565 framebuffer in the BSP's coherent (no-cache, Normal memory) area.
 */
#ifndef BOARD_DISPLAY_H
#define BOARD_DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct video_mode {
	const char *name;
	uint32_t pclk_khz;
	uint16_t hdisplay, hsync_start, hsync_end, htotal;
	uint16_t vdisplay, vsync_start, vsync_end, vtotal;
	bool nhsync, nvsync;
};

extern const struct video_mode display_modes[];
extern const size_t display_mode_count;

struct display {
	const struct video_mode *mode;
	uint16_t *fb;			/* width * height RGB565 */
	uint32_t pclk_khz;		/* actual, from the display PLL and LCDC divider */
	uint16_t tda_version;		/* 0x0301 = TDA19988, 0 = not answering */
	bool rot180;			/* panel mounted upside down: drawing turns the picture by 180 degrees
					   (the LCDC and the TDA19988 cannot); kept across display_init() */
};

#define RGB565(r, g, b)	((uint16_t)((((r) & 0xf8) << 8) | (((g) & 0xfc) << 3) | ((b) >> 3)))

/* Bring up I2C0 and the TDA19988 (once), then the LCDC in the given mode. 0 or -errno. */
int display_init(struct display *d, const struct video_mode *mode);

/* Read EDID block 0 through the TDA19988 DDC master. 0 or -errno. */
int display_read_edid(uint8_t edid[128]);

/* Copy a whole screen (width * height RGB565, e.g. rendered off-screen) into the framebuffer, turned if rot180. */
void display_present(const struct display *d, const uint16_t *src);

/* Colour bars, ramps, border and corner squares (see display.c). */
void display_test_pattern(const struct display *d);

/* EDID block 0 in hex, then vendor, product, detailed timings and name. */
void display_print_edid(void);

/* LCDC raw interrupt status (sync lost, FIFO underflow, frame done), cleared on read. */
uint32_t display_lcdc_status(void);

#endif
