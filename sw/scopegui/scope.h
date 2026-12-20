// The scope behind the screen: the portable ui core (sw/ui/ui.c) for the settings, time base and frame requests, the
// LC-series menus on the MENU keys, the frame source, and the panel's codes turned into key names
// (sw/panel/fp_map.c). The frames come from the adapter's wave port while it is connected (the settings go to its
// command port as the LC584's shell commands), else from the simulator.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <vector>

#include "../scopepanel/link.h"

extern "C" {
#include "fp_map.h"
#include "ui.h"
#include "wave_sim.h"
}

#define LC_SLOTS	7	// the MENU 1..7 keys beside the screen

// One menu beside a MENU key, as on the LC series: a frame with its name set into the top edge, holding a list of
// options (the selected one in inverse video), an action in capitals, or a value that a menu knob sets.
struct LcMenu {
	QString title;
	QStringList items;
	int sel = -1;
	QString action;
	QString value;
	int knob = 0;			// 1 or 2: the menu knob that works this menu
	std::function<void()> press;
	std::function<void(int)> turn;
	bool empty() const { return title.isEmpty() && items.isEmpty() && action.isEmpty() && value.isEmpty(); }
};

struct LcGroup {
	QString name;			// above the column, e.g. "TRIGGER SETUP"; empty: no menus open
	LcMenu slot[LC_SLOTS];
};

class Scope : public QObject {
	Q_OBJECT
public:
	explicit Scope(QObject *parent = nullptr);
	~Scope() override;

	const struct ui &engine() const { return *u; }
	LcGroup group();
	QString message() const;		// the line above the grid, "" when there is none
	QString linkState() const { return link; }
	QString adapterState() const { return adapter; }
	QString keymapName() const { return mapName; }
	bool simulated() const { return !live; }
	// frames and settings over the adapter's wave and command ports; without it, simulated signals
	void startAdapter(const QString &host);

	// display settings (DISPLAY SETUP)
	bool dotJoin = true;
	bool traceLabels = true;
	int gridPct = 60;

public slots:
	void key(const QString &name);
	void knob(const QString &name, int delta);
	void panelHello(const QString &model, int version);
	void panelButton(int code, bool pressed);
	void panelKnob(int code, int delta);
	void panelState(const QString &text);

signals:
	void changed();

private:
	enum Group { G_NONE, G_CHANNEL, G_TRIGGER, G_TIMEBASE, G_DISPLAY };
	void tick();
	void notice(const QString &s);
	static void hostVert(void *ctx, int ch, const struct ui_channel *c);
	static void hostTimebase(void *ctx, double sample_ns, uint32_t rec_points);
	static void hostTrigger(void *ctx, int src, int slope, int cpl, float level_div);
	void adapterUp(bool up, const QString &why);
	void adapterFrame(const QByteArray &f);
	void adapterDone(const QString &line, int rc, const QString &output);
	void takeCoreNotice();
	void channelMenus(LcGroup &g);
	void triggerMenus(LcGroup &g);
	void timebaseMenus(LcGroup &g);
	void displayMenus(LcGroup &g);

	struct ui *u;
	struct wave_sim *sim;
	QTimer timer;
	Group grp = G_NONE;
	const struct fp_map *map;
	QString mapName, link, msg;
	ScopeLink wl;
	QTimer reconnect;
	QString adapterHost, adapter;
	bool live = false;		// connected: the frames are the adapter's
	int reqLimitMs = 0;		// the request out: its trigger wait plus 3 s
	QElapsedTimer msgAge, fpsClock, reapplied, reqAge;
	uint32_t seq = 0, fpsFrames = 0;
	std::vector<uint8_t> frame;
};

// engineering format: 500e-9, "s" -> "500 ns"
QString lcEng(double v, const QString &unit, int digits = 3);
