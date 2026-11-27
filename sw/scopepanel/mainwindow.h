// The mock-up window: screen, soft keys and panel; the screen core (sw/ui) decides what to show and which settings
// go to the scope, and this window routes them to the adapter (ScopeLink) or to the simulator.
#pragma once

#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QTimer>

#include "link.h"
#include "screen.h"

extern "C" {
#include "ui.h"
#include "wave_sim.h"
}

class MainWindow : public QMainWindow {
	Q_OBJECT
public:
	explicit MainWindow(QWidget *parent = nullptr);
	~MainWindow() override;
	void connectLive() { setLive(true); }
	void key(const QString &n) { ui_key(u, n.toUtf8().constData()); }
	void knob(const QString &n, int d) { ui_knob(u, n.toUtf8().constData(), d); }

protected:
	void keyPressEvent(QKeyEvent *e) override;

private:
	// struct ui_host
	void opVert(int ch, const struct ui_channel &c);
	void opTimebase(double sample_ns, uint32_t rec);
	void opTrigger(int src, int slope, int cpl, float level_div);

	void setLive(bool live);
	void requestFrame();
	void onFrame(const QByteArray &f);
	void tick();

	struct ui *u;
	struct wave_sim *sim;
	ScreenView *screen;
	ScopeLink link;
	QLineEdit *hostEdit;
	QPushButton *connectBtn, *initBtn;
	QLabel *status;
	QTimer timer;
	QElapsedTimer fpsClock;
	uint32_t fpsFrames = 0;
	bool live = false;
	int sentBwl[UI_CHANNELS];	// the last bwl9374 per channel, -1 unknown
};
