#include "screen.h"

#include <QPainter>

ScreenView::ScreenView(int w, int h, QWidget *parent) : QWidget(parent), img(w, h, QImage::Format_RGB16)
{
	img.fill(Qt::black);
	ui_canvas_init(&canvas, reinterpret_cast<ui_color *>(img.bits()), w, h, int(img.bytesPerLine() / 2));
	setMinimumSize(w / 2, h / 2);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void ScreenView::render(struct ui *u)
{
	ui_render(u, &canvas);
	update();
}

void ScreenView::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	QSize s = img.size().scaled(size(), Qt::KeepAspectRatio);
	QRect r(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s);

	p.fillRect(rect(), Qt::black);
	p.setRenderHint(QPainter::SmoothPixmapTransform, s != img.size());
	p.drawImage(r, img);
}
