// The scope screen in the LC-series layout (docs/20 §7): grid, displayed trace labels on the left, the menu column
// on the right, acquisition summary, trigger configuration and trigger status at the bottom. Drawn on a 640 x 480
// canvas, the LC's own screen, scaled to the window and centred, so it fits a 1920 x 1080 monitor and the iPad 3
// panel (4:3) alike.
#pragma once

#include <QFont>
#include <QWidget>

class Scope;
class QPainter;
struct LcMenu;

class LcScreen : public QWidget {
	Q_OBJECT
public:
	explicit LcScreen(Scope *scope, QWidget *parent = nullptr);
	double renderMs() const { return lastMs; }

protected:
	void paintEvent(QPaintEvent *) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	void drawGrid(QPainter &p);
	void drawTraces(QPainter &p);
	void drawMarkers(QPainter &p);
	void drawLabels(QPainter &p);
	void drawMenus(QPainter &p);
	void drawMenu(QPainter &p, const LcMenu &m, int slot);
	void drawBottom(QPainter &p);
	void drawTop(QPainter &p);

	Scope *scope;
	QFont font, small;
	double lastMs = 0;
	unsigned frameSeen = 0;
	bool blink = false;
};
