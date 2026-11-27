// The scope screen: an RGB565 image drawn by the portable core (ui_render), shown scaled with its aspect ratio.
#pragma once

#include <QImage>
#include <QWidget>

extern "C" {
#include "ui.h"
}

class ScreenView : public QWidget {
	Q_OBJECT
public:
	explicit ScreenView(int w = 1024, int h = 768, QWidget *parent = nullptr);
	void render(struct ui *u);
	QSize sizeHint() const override { return img.size(); }

protected:
	void paintEvent(QPaintEvent *) override;

private:
	QImage img;
	struct ui_canvas canvas;
};
