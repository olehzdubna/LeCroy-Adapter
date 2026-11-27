/*
 * Drawing on an RGB565 framebuffer (docs/20 §3): the BBB LCDC format (board/display.h), and QImage::Format_RGB16 in
 * the desktop app. Plain C, no allocation; everything clips to the canvas clip rectangle.
 */
#ifndef UI_UI_DRAW_H
#define UI_UI_DRAW_H

#include <stdint.h>

typedef uint16_t ui_color;

#define UI_RGB(r, g, b)	((ui_color)((((r) & 0xf8) << 8) | (((g) & 0xfc) << 3) | ((b) >> 3)))

/* ASCII 32..126, 4-bit coverage, two pixels per byte (high nibble first), rows top to bottom */
struct ui_font {
	uint8_t w, h;
	const uint8_t *bits;
};

extern const struct ui_font ui_font_8x16;
extern const struct ui_font ui_font_6x12;

struct ui_canvas {
	ui_color *px;
	int w, h, stride;		/* stride in pixels */
	int cx0, cy0, cx1, cy1;		/* clip, x1/y1 exclusive */
};

void ui_canvas_init(struct ui_canvas *c, ui_color *px, int w, int h, int stride);
void ui_clip(struct ui_canvas *c, int x0, int y0, int x1, int y1);	/* intersected with the canvas */
void ui_noclip(struct ui_canvas *c);

void ui_fill(struct ui_canvas *c, int x, int y, int w, int h, ui_color col);
void ui_rect(struct ui_canvas *c, int x, int y, int w, int h, ui_color col);	/* outline */
void ui_pixel(struct ui_canvas *c, int x, int y, ui_color col);
void ui_hline(struct ui_canvas *c, int x0, int x1, int y, ui_color col);
void ui_vline(struct ui_canvas *c, int x, int y0, int y1, ui_color col);
void ui_line(struct ui_canvas *c, int x0, int y0, int x1, int y1, ui_color col);

/* Text from (x, y) top left, blended over what is there; newlines start a new row. Returns the end x. */
int ui_text(struct ui_canvas *c, const struct ui_font *f, int x, int y, const char *s, ui_color col);
int ui_text_width(const struct ui_font *f, const char *s);

#endif
