// scopegui: the scope's screen on the J721E host (docs/20 §7)
#include <QGuiApplication>
#include <QFile>
#include <QTimer>
#include <cstdio>

#include "lcscreen.h"
#include "panellink.h"
#include "scope.h"

static const char usage[] =
    "scopegui [options]\n"
    "  --adapter HOST     the adapter's address (default 10.58.4.2, the USB link): panel, wave and command ports\n"
    "  --no-panel         no panel link (keyboard only)\n"
    "  --sim              simulated signals: no wave or command link\n"
    "  --window WxH       a window of that size (default: full screen on eglfs/linuxfb, else 960x720)\n"
    "  --splash           play the opening scene first; a key or a knob ends it\n"
    "  --splash-once FILE the same, unless FILE exists; creates it (in /run: once per boot)\n"
    "  --poweroff CMD     what UTILITIES, POWER OFF runs to shut this host down (none: it only counts down)\n"
    "  --panel-bus NAME   the I2C bus to the panel's controller board (default: the DisplayPort link's; sim: a simulated board)\n"
    "  --events LIST      keys and knob turns at 1.5 s, e.g. \"TRIGGER SETUP;MENU 2;TIME/DIV:2;WAIT:500;STOP\" (WAIT in ms)\n"
    "  --shot FILE [--ms N]  save the screen after N ms (default 2000) and quit\n"
    "Keyboard: F1-F7 MENU 1-7, Esc RETURN, 1-4 CHANNEL, T/B/D trigger/timebase/display setup, Q/W and A/S the\n"
    "menu knobs, arrows TIME/DIV and VOLTS/DIV, V VAR, PgUp/PgDn OFFSET, +/- LEVEL, Space STOP/AUTO, N NORM, G SNGL,\n"
    "F FIND; M MATH SETUP, U UTILITIES, 5-8 TRACE ON/OFF A-D, Tab SELECT A B C D, R RESET, C CLEAR SWEEP,\n"
    "I SHOW STATUS,\n"
    "Z/X ZOOM X, [/] ZOOM Y, ,/. ZOOM POSITION X, ;/' ZOOM POSITION Y; Ctrl+X quit.\n";

int main(int argc, char **argv)
{
	QGuiApplication app(argc, argv);
	const QStringList a = app.arguments();
	const QString platform = QGuiApplication::platformName();
	QString host = "10.58.4.2";
	int i;

	if (a.contains("--help") || a.contains("-h")) {
		fputs(usage, stdout);
		return 0;
	}
	if ((i = int(a.indexOf("--adapter"))) > 0 && i + 1 < a.size())
		host = a[i + 1];

	Scope scope;

	if ((i = int(a.indexOf("--poweroff"))) > 0 && i + 1 < a.size())
		scope.setPowerOffCommand(a[i + 1]);
	if ((i = int(a.indexOf("--panel-bus"))) > 0 && i + 1 < a.size())
		scope.setPanelBus(a[i + 1]);
	LcScreen screen(&scope);
	PanelLink panel;

	QObject::connect(&panel, &PanelLink::hello, &scope, &Scope::panelHello);
	QObject::connect(&panel, &PanelLink::button, &scope, &Scope::panelButton);
	QObject::connect(&panel, &PanelLink::knob, &scope, &Scope::panelKnob);
	QObject::connect(&panel, &PanelLink::stateChanged, &scope, &Scope::panelState);
	if (!a.contains("--no-panel"))
		panel.start(host);
	if (!a.contains("--sim"))
		scope.startAdapter(host);

	if ((i = int(a.indexOf("--window"))) > 0 && i + 1 < a.size()) {
		const QStringList wh = a[i + 1].split('x');

		screen.resize(wh.value(0).toInt(), wh.value(1).toInt());
		screen.show();
	} else if (platform == "eglfs" || platform == "linuxfb") {
		screen.showFullScreen();
	} else {
		screen.resize(960, 720);
		screen.show();
	}
	bool splash = a.contains("--splash");

	if ((i = int(a.indexOf("--splash-once"))) > 0 && i + 1 < a.size()) {
		QFile mark(a[i + 1]);

		splash |= !mark.exists() && mark.open(QIODevice::WriteOnly);
	}
	if (splash) {
		QObject::connect(&panel, &PanelLink::button, &screen, [&screen](int, bool pressed) {
			if (pressed)
				screen.endSplash();
		});
		// a whole step (four counts): the panel can send a stray count by itself after it connects
		QObject::connect(&panel, &PanelLink::knob, &screen, [&screen, turned = 0](int, int delta) mutable {
			turned += delta;
			if (turned >= 4 || turned <= -4)
				screen.endSplash();
		});
		screen.startSplash();
	}
	QGuiApplication::setOverrideCursor(Qt::BlankCursor);

	if ((i = int(a.indexOf("--events"))) > 0 && i + 1 < a.size()) {
		const QString ev = a[i + 1];

		QStringList now;
		int at = 1500;
		const auto plan = [&] {
			QTimer::singleShot(at, &scope, [&scope, now] {
				for (const QString &e : now) {
					if (e.contains(':'))
						scope.knob(e.section(':', 0, 0), e.section(':', 1).toInt());
					else
						scope.key(e);
				}
			});
			now.clear();
		};

		for (const QString &e : ev.split(';', Qt::SkipEmptyParts)) {
			if (e.startsWith("WAIT:")) {
				plan();
				at += e.section(':', 1).toInt();
			} else {
				now << e;
			}
		}
		plan();
	}
	if ((i = int(a.indexOf("--shot"))) > 0 && i + 1 < a.size()) {
		const int ms = a.contains("--ms") ? a.value(a.indexOf("--ms") + 1).toInt() : 2000;
		const QString f = a[i + 1];

		QTimer::singleShot(ms, &screen, [&screen, f] {
			screen.grabFramebuffer().save(f);
			QGuiApplication::quit();
		});
	}
	return app.exec();
}
