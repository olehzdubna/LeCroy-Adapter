// The scope screen in the LC-series layout (docs/20 §7): grid, displayed trace labels on the left, the menu column
// on the right, acquisition summary, trigger configuration and trigger status at the bottom. Drawn on a 640 x 480
// canvas, the LC's own screen, scaled to the window and centred, so it fits a 1920 x 1080 monitor and the iPad 3
// panel (4:3) alike. A QOpenGLWindow, so QPainter draws through Qt's OpenGL paint engine and the GPU does the
// filling and the lines: as a QWidget, Qt's software painter and the texture upload of every frame took 1.1 of the
// AI-64's A72 cores at 1920 x 1080 (docs/20 §7). What changes only with the settings (grid, markers, labels, menus,
// the summary) is a layer kept in a texture; each frame draws that, the traces and the few live items over it.
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFont>
#include <QImage>
#include <QOpenGLTextureBlitter>
#include <QOpenGLWindow>
#include <array>
#include <memory>
#include <vector>

class Scope;
class QOpenGLFramebufferObject;
class QPainter;
struct LcMenu;

class LcScreen : public QOpenGLWindow {
	Q_OBJECT
public:
	explicit LcScreen(Scope *scope);
	~LcScreen() override;
	double renderMs() const { return lastMs; }
	void startSplash();		// the opening scene (splash.h), over the running screen
	void endSplash() { splashT = -1; }

protected:
	void paintGL() override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	void drawGrid(QPainter &p);
	void drawIqGrid(QPainter &p);
	void drawTraces(QPainter &p);
	void drawDemod(QPainter &p);
	void drawPersist(QPainter &p);
	void drawMath(QPainter &p);
	void drawMarkers(QPainter &p);
	struct Label {
		int trace;		// 0..3 channels 1-4, 4..7 traces A-D
		double y0;		// the box's top
	};
	std::vector<Label> labels() const;
	void drawLabels(QPainter &p);
	void drawMenus(QPainter &p);
	void drawMenu(QPainter &p, const LcMenu &m, int slot);
	void drawBottom(QPainter &p);
	void drawMode(QPainter &p);
	void drawStatus(QPainter &p);
	void drawCounts(QPainter &p);
	void drawTop(QPainter &p);
	void drawLive(QPainter &p);
	void drawCursors(QPainter &p);
	void drawParams(QPainter &p);
	void drawPowerOff(QPainter &p);
	QByteArray layerKey() const;
	void drawLayer(const QPointF &org, double s);
	void drawSplash(QPainter &p, const QPointF &org, double s);

	Scope *scope;
	QFont font, small;
	double lastMs = 0;
	unsigned frameSeen = 0;
	bool blink = false;
	std::unique_ptr<QOpenGLFramebufferObject> layer;	// the static layer, in a texture
	QByteArray layerRec;				// the key it was drawn for
	QOpenGLTextureBlitter blitter;
	QImage iq;					// the symbols, plotted (drawDemod)
	std::array<qint64, 5> iqKey{};			// what iq was plotted from: redrawn when it changes
	QImage pers;					// the persistence maps (drawPersist)
	uint32_t persSeen = 0;				// their Scope::persistStamp()
	QElapsedTimer persAge;				// since it was drawn
	int layerCount = 0, layerRate = 0;		// layer redraws, per second
	QElapsedTimer layerClock;
	double splashT = -1;				// s into the opening scene, < 0: not playing
	QElapsedTimer splashClock;			// since its last frame
};
