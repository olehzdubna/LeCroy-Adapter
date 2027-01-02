// UTILITIES: CAL BNC Setup, POWER OFF (docs/20 §7), and Screen Setup's brightness and contrast.
#include "scope.h"
#include "gamma.h"
#include "panelboard.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <algorithm>

// POWER OFF: the countdown; the adapter's answer; the host's end, which ends this program first
static const int kOffCountMs = 10000, kOffAdapterMs = 8000, kOffHostMs = 60000;

// CAL BNC Setup, as on the LC (the adapter's calbnc names, in the order of enum lc584_calbnc_mode)
static const char *const kCalModes[] = { "CAL signal", "Off", "Pass/Fail", "Trigger Out", "Trigger Rdy", "DC Level" };
static const char *const kCalCmd[] = { "cal", "off", "passfail", "trigout", "trigrdy", "dc" };
static const int kCalHz[] = { 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000, 1000000, 2000000 };
static const int kCalModeCount = int(sizeof(kCalModes) / sizeof(kCalModes[0]));
static const int kCalSignal = 0, kCalOff = 1, kCalMvMin = 50, kCalMvMax = 1000;
static const int kCalFreqs = int(sizeof(kCalHz) / sizeof(kCalHz[0]));

void Scope::sendCalBnc()
{
	if (live)
		wl.command(QString("calbnc %1 %2 %3 %4").arg(kCalCmd[cal.mode], cal.pulse ? "pulse" : "square")
		    .arg(kCalHz[cal.freq]).arg(cal.mv), "calbnc");
}

void Scope::screenMenus(LcGroup &g)
{
	const auto set = [&g, this](int i, const char *title, int &pct, int least, int normal) {
		LcMenu &m = g.slot[i];

		m.title = title;
		m.value = QString("%1 %\nkey: %2 %").arg(pct).arg(normal);
		m.press = [this, &pct, normal] {
			pct = normal;
			lightTurned();
		};
		m.turn = [this, &pct, least](int d) {
			pct = qBound(least, pct + 5 * d, 100);
			lightTurned();
		};
	};

	g.name = "SCREEN";
	g.slot[4].action = "Panel Board\nSetup";
	g.slot[4].more = true;
	g.slot[4].press = [this] {
		if (!board) {
			board = std::make_unique<PanelBoard>(boardBus);
			connect(board.get(), &PanelBoard::changed, this, &Scope::changed);
		}
		boardAsk.invalidate();
		board->open();
		grp = G_BOARD;
	};
	set(5, "Brightness", brightness, kBrightMin, kBright);
	set(6, "Contrast", contrast, 0, kContrast);
}

// the knobs can be faster than the display output, which takes one table a frame; and not every step goes to the card
void Scope::lightTurned()
{
	if (!lightTimer.isActive())
		lightTimer.start();
	lightSave.start();
}

void Scope::saveLight()
{
	if (!lightHere)
		return;
	QDir().mkpath(QFileInfo(kLightFile).path());

	QSettings kept(kLightFile, QSettings::IniFormat);

	kept.setValue("brightness", brightness);
	kept.setValue("contrast", contrast);
	kept.sync();
	if (kept.status() != QSettings::NoError)
		qWarning("screen: %s cannot be written", kLightFile);
}

void Scope::applyLight()
{
	lightHere = screenGamma(brightness, contrast);
	if (!lightHere && (brightness != kBright || contrast != kContrast))
		notice("no gamma table on this display");
}

// UTILITIES, as on the LC; POWER OFF in the place of its HARDCOPY SETUP, and only CAL BNC Setup of the rest yet
void Scope::utilMenus(LcGroup &g)
{
	static const char *const names[] = { "POWER OFF", "TIME/DATE SETUP", "GPIB/RS232 SETUP",
		"MASS STORAGE UTILITIES", "SPECIAL MODES", "CAL BNC SETUP" };

	g.name = "UTILITIES";
	for (int i = 0; i < 6; i++) {
		g.slot[i].action = names[i];
		g.slot[i].press = i == 0 ? std::function<void()>([this] {
			off = OFF_COUNT;
			offClock.start();
			qInfo("power off: counting down");
		}) : i == 4 ? std::function<void()>([this] { grp = G_SPECIAL; }) :
		    i == 5 ? std::function<void()>([this] { grp = G_CALBNC; }) :
		    std::function<void()>([this, i] { notice(QString(names[i]) + ": not available yet"); });
		g.slot[i].more = i > 0;
	}
}

// The adapter first: it stops acquiring, writes its card out and is told to switch the supply off (its poweroff
// command). Then the host; at the end of its shutdown it gives the adapter the word (lc-adapterd --off-now).
void Scope::powerOffTick()
{
	if (off == OFF_COUNT && offClock.elapsed() >= kOffCountMs) {
		if (offCmd.isEmpty()) {
			off = OFF_NONE;
			notice("POWER OFF: no host to shut down (--poweroff)");
		} else if (live && wl.isConnected()) {
			off = OFF_ADAPTER;
			offClock.start();
			wl.command("poweroff arm");
		} else {
			powerOffHost(false);
		}
	} else if (off == OFF_ADAPTER && offClock.elapsed() >= kOffAdapterMs) {
		qWarning("power off: no answer from the adapter");
		powerOffHost(false);
	} else if (off == OFF_HOST && offClock.elapsed() >= kOffHostMs) {
		off = OFF_NONE;
		wl.command("poweroff cancel");
		notice("POWER OFF: the shutdown did not start");
	}
}

void Scope::powerOffHost(bool adapterArmed)
{
	QStringList a = QProcess::splitCommand(offCmd);
	const QString prog = a.isEmpty() ? QString() : a.takeFirst();

	offArmed = adapterArmed;
	off = OFF_HOST;
	offClock.start();
	qInfo().noquote() << "power off:" << offCmd << (adapterArmed ? "" : "(the adapter will not switch the supply off)");
	if (!QProcess::startDetached(prog, a)) {
		off = OFF_NONE;
		wl.command("poweroff cancel");
		notice("POWER OFF: cannot run " + prog);
	}
}

QStringList Scope::powerOffText() const
{
	switch (off) {
	case OFF_COUNT:
		return { "Shutting down...", QString::number(std::max<qint64>(1, (kOffCountMs - offClock.elapsed() + 999) / 1000)),
			"press any key to cancel" };
	case OFF_ADAPTER:
	case OFF_HOST:
		return { "Shutting down...", "", off == OFF_ADAPTER || offArmed ? "the scope switches itself off" :
		    "when the screen is dark, switch off at the front button" };
	default:
		return {};
	}
}

// CAL BNC Setup (OM 12-23): what the CAL BNC gives, sent to the adapter at once
void Scope::calbncMenus(LcGroup &g)
{
	LcMenu *m = g.slot;
	const auto set = [this](const CalBnc &c) {
		cal = c;
		sendCalBnc();
	};

	g.name = "CAL BNC SETUP";
	m[0].title = "mode";
	m[0].value = kCalModes[cal.mode];
	m[0].press = [this, set] {
		CalBnc c = cal;

		c.mode = (c.mode + 1) % kCalModeCount;
		set(c);
	};
	m[1].action = "SET TO DEFAULT";
	m[1].press = [set] { set(CalBnc()); };
	if (cal.mode == kCalSignal) {
		m[2].title = "shape";
		m[2].items = QStringList{ "Square", "Pulse" };
		m[2].sel = cal.pulse ? 1 : 0;
		m[2].press = [this, set] {
			CalBnc c = cal;

			c.pulse = !c.pulse;
			set(c);
		};
	}
	if (cal.mode == kCalOff)
		return;
	m[5].title = "amplitude";
	m[5].value = QString("%1 V\n50\u03a9: %2").arg(cal.mv / 1000.0, 0, 'f', 2).arg(lcEng(cal.mv / 2000.0, "V"));
	m[5].turn = [this, set](int d) {
		CalBnc c = cal;

		c.mv = qBound(kCalMvMin, c.mv + 10 * d, kCalMvMax);
		set(c);
	};
	if (cal.mode == kCalSignal) {
		m[6].title = "frequency";
		m[6].value = lcEng(kCalHz[cal.freq], "Hz");
		m[6].turn = [this, set](int d) {
			CalBnc c = cal;

			c.freq = qBound(0, c.freq + d, kCalFreqs - 1);
			set(c);
		};
	}
}
