/* RGB565 drawing (ui_draw.h) */
#include <stdlib.h>

#include "ui_draw.h"

void ui_canvas_init(struct ui_canvas *c, ui_color *px, int w, int h, int stride)
{
	c->px = px;
	c->w = w;
	c->h = h;
	c->stride = stride;
	ui_noclip(c);
}

void ui_clip(struct ui_canvas *c, int x0, int y0, int x1, int y1)
{
	c->cx0 = x0 < 0 ? 0 : x0;
	c->cy0 = y0 < 0 ? 0 : y0;
	c->cx1 = x1 > c->w ? c->w : x1;
	c->cy1 = y1 > c->h ? c->h : y1;
}

void ui_noclip(struct ui_canvas *c)
{
	ui_clip(c, 0, 0, c->w, c->h);
}

void ui_pixel(struct ui_canvas *c, int x, int y, ui_color col)
{
	if (x >= c->cx0 && x < c->cx1 && y >= c->cy0 && y < c->cy1)
		c->px[y * c->stride + x] = col;
}

void ui_fill(struct ui_canvas *c, int x, int y, int w, int h, ui_color col)
{
	int x1 = x + w, y1 = y + h, i;
	ui_color *p;

	if (x < c->cx0)
		x = c->cx0;
	if (y < c->cy0)
		y = c->cy0;
	if (x1 > c->cx1)
		x1 = c->cx1;
	if (y1 > c->cy1)
		y1 = c->cy1;
	for (; y < y1; y++)
		for (p = c->px + y * c->stride + x, i = x; i < x1; i++)
			*p++ = col;
}

void ui_hline(struct ui_canvas *c, int x0, int x1, int y, ui_color col)
{
	int t;

	if (x1 < x0) {
		t = x0;
		x0 = x1;
		x1 = t;
	}
	ui_fill(c, x0, y, x1 - x0 + 1, 1, col);
}

void ui_vline(struct ui_canvas *c, int x, int y0, int y1, ui_color col)
{
	int t;

	if (y1 < y0) {
		t = y0;
		y0 = y1;
		y1 = t;
	}
	ui_fill(c, x, y0, 1, y1 - y0 + 1, col);
}

void ui_rect(struct ui_canvas *c, int x, int y, int w, int h, ui_color col)
{
	ui_hline(c, x, x + w - 1, y, col);
	ui_hline(c, x, x + w - 1, y + h - 1, col);
	ui_vline(c, x, y, y + h - 1, col);
	ui_vline(c, x + w - 1, y, y + h - 1, col);
}

void ui_line(struct ui_canvas *c, int x0, int y0, int x1, int y1, ui_color col)
{
	int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy, e2;

	if (x0 == x1) {
		ui_vline(c, x0, y0, y1, col);
		return;
	}
	if (y0 == y1) {
		ui_hline(c, x0, x1, y0, col);
		return;
	}
	for (;;) {
		ui_pixel(c, x0, y0, col);
		if (x0 == x1 && y0 == y1)
			break;
		e2 = 2 * e;
		if (e2 >= dy) {
			e += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			e += dx;
			y0 += sy;
		}
	}
}

/* a over b, a weight 0..15 */
static ui_color blend(ui_color a, ui_color b, unsigned w)
{
	unsigned r = ((a >> 11) * w + (b >> 11) * (15 - w)) / 15;
	unsigned g = (((a >> 5) & 0x3f) * w + ((b >> 5) & 0x3f) * (15 - w)) / 15;
	unsigned bl = ((a & 0x1f) * w + (b & 0x1f) * (15 - w)) / 15;

	return (ui_color)(r << 11 | g << 5 | bl);
}

int ui_text(struct ui_canvas *c, const struct ui_font *f, int x, int y, const char *s, ui_color col)
{
	int x0 = x, i, j, px, py;
	const uint8_t *g;
	unsigned v;
	ui_color *p;

	for (; *s != '\0'; s++) {
		if (*s == '\n') {
			x = x0;
			y += f->h;
			continue;
		}
		if ((unsigned char)*s >= 32 && (unsigned char)*s <= 126) {
			g = f->bits + (size_t)((unsigned char)*s - 32) * f->w * f->h / 2;
			for (j = 0; j < f->h; j++) {
				py = y + j;
				if (py < c->cy0 || py >= c->cy1)
					continue;
				for (i = 0; i < f->w; i++) {
					px = x + i;
					v = (g[(j * f->w + i) / 2] >> ((i & 1) ? 0 : 4)) & 15;
					if (v == 0 || px < c->cx0 || px >= c->cx1)
						continue;
					p = c->px + py * c->stride + px;
					*p = v == 15 ? col : blend(col, *p, v);
				}
			}
		}
		x += f->w;
	}
	return x;
}

int ui_text_width(const struct ui_font *f, const char *s)
{
	int n = 0, best = 0;

	for (; *s != '\0'; s++) {
		if (*s == '\n') {
			n = 0;
			continue;
		}
		if (++n > best)
			best = n;
	}
	return best * f->w;
}
