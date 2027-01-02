// The scope's screen: what it holds, the 20 ms tick, keys and knobs. Its other parts: adapter, traces, menus, setup, demod, measure, persist and
// status.cpp; the drawing is in lcscreen.cpp.
#include "scope.h"
#include "panelboard.h"

#include <QDebug>
#include <QGuiApplication>
#include <QSettings>
#include <cmath>

// The menu knobs work the menus beside MENU 6 (the upper knob) and MENU 7 (the lower one): lines on the LC panel
// join each knob to its key.
static const int knobSlot[2] = { 5, 6 };

QString lcEng(double v, const QString &unit, int digits)
{
	static const struct {
		double f;
		const char *p;
	} pre[] = {
		{ 1e9, "G" }, { 1e6, "M" }, { 1e3, "k" }, { 1, "" }, { 1e-3, "m" }, { 1e-6, "\u00b5" }, { 1e-9, "n" },
		{ 1e-12, "p" }, { 1e-15, "f" },
	};
	const double a = std::fabs(v);

	if (a < 1e-15)
		return "0 " + unit;
	for (const auto &p : pre)
		if (a >= p.f * 0.9995)
			return QString::number(v / p.f, 'g', digits) + " " + QString::fromUtf8(p.p) + unit;
	return QString::number(v, 'g', digits) + " " + unit;
}

QString lcCoupling(int coupling, bool longName)
{
	switch (coupling) {
	case WAVE_CPL_AC1M:
		return longName ? "AC 1M\u03a9" : "AC";
	case WAVE_CPL_GND:
		return longName ? "Grounded" : "GND";
	case WAVE_CPL_DC50:
		return longName ? "DC 50\u03a9" : "50\u03a9";
	default:
		return longName ? "DC 1M\u03a9" : "DC";
	}
}

Scope::Scope(QObject *parent)
    : QObject(parent), u(new struct ui), sim(new struct wave_sim), map(&fp_map_9304), mapName("9304"),
      frame(WAVE_FRAME_MAX), dmRes(new struct dm_result)
{
	struct ui_host host;

	wave_sim_init(sim);
	dmSt = dm_new();
	demodChanged();		// the simulator's channel 3: a modulated carrier as the setup (docs/23)
	host.ctx = this;
	host.vert = hostVert;
	host.timebase = hostTimebase;
	host.trigger = hostTrigger;
	host.smart = hostSmart;
	host.holdoff = hostHoldoff;
	host.ext50 = hostExt50;
	host.sequence = hostSequence;
	ui_init(u, &host);
	u->sample_min_ns = 0.5;		// LC584: 2 GS/s with four channels
	u->tdiv_min = 0;		// 1 ns/div, faster with one or two inputs (ui_tdiv_low): LcScreen::drawTraces interpolates
	u->range_max = UI_RANGES - 1;	// and 10 V/div, and VAR (any V/div, lc584_vert_var)
	u->var_ok = true;
	u->rec_max = 2000000;		// "record up to": an LC584AL, both MAM424s of a path (lc584_acq_max)
	u->comb_ok = true;		// Channel Use: 4 GS/s and 4 M on two inputs, 8 GS/s and 8 M on one
	u->delay_ok = true;		// post-trigger delay (tb584 ... exact <post>)
	u->hold_ok = true;		// trig584 holdoff (docs/12 §11.48)
	u->window_ok = true;		// trig584 .. win (docs/12 §11.49)
	u->ext_ok = true;		// trig584 ext, ext5, line (docs/12 §11.50)
	u->smart_ok = true;		// pulse width, interval and dropout (trig584 width, interval, dropout; docs/12 §11.27)
	u->ris_ok = true;		// RIS, to 100 ps/div (tb584 ... ris, docs/12 §11.26)
	u->seq_ok = true;		// Sequence (seq584, docs/12 §11.25)
	u->roll_from_s = 0.1;		// roll from 100 ms/div (WAVE_REQ_ROLL, docs/12 §11.22)
	ui_apply_all(u);
	if (wm_init(&wm) != 0)
		qFatal("scopegui: no memory for the math");
	for (auto &v : volts)
		v.resize(WAVE_POINTS_MAX);
	mathSettings = pSettings = u->s;
	pClock.start();
	for (int i = 0; i < MEAS_LINES; i++)
		wp_default(&ms.custom[i], i == 0 ? WP_PKPK : i == 1 ? WP_FREQ : WP_NONE);
	msgAge.start();
	fpsClock.start();
	reapplied.start();
	connect(&timer, &QTimer::timeout, this, &Scope::tick);
	timer.start(20);		// 50 frames/s at most: more would never be seen
	connect(&wl, &ScopeLink::connectionChanged, this, &Scope::adapterUp);
	connect(&wl, &ScopeLink::frameReceived, this, &Scope::adapterFrame);
	connect(&wl, &ScopeLink::commandDone, this, &Scope::adapterDone);
	reconnect.setSingleShot(true);
	connect(&reconnect, &QTimer::timeout, this, [this] { wl.connectTo(adapterHost); });
	lightTimer.setSingleShot(true);
	lightTimer.setInterval(40);
	connect(&lightTimer, &QTimer::timeout, this, &Scope::applyLight);
	lightSave.setSingleShot(true);
	lightSave.setInterval(3000);
	connect(&lightSave, &QTimer::timeout, this, &Scope::saveLight);
	if (QGuiApplication::platformName() == "eglfs") {
		const QSettings kept(kLightFile, QSettings::IniFormat);

		brightness = qBound(kBrightMin, kept.value("brightness", kBright).toInt(), 100);
		contrast = qBound(0, kept.value("contrast", kContrast).toInt(), 100);
	}
}

Scope::~Scope()
{
	// the sockets close after this body and would call back into the freed ui core
	disconnect(&wl, nullptr, this, nullptr);
	wm_free(&wm);
	dm_free(dmSt);
	delete u;
	delete sim;
}

// the next frame: a request to the adapter when none is out, or one from the simulator; then a redraw
void Scope::tick()
{
	struct wave_req req;
	size_t n;

	powerOffTick();
	measAsk();
	persistAge();
	statusTick();
	if (off >= OFF_ADAPTER) {
		// no more frames
	} else if (live) {
		requestNext();
		if (wl.waiting() && reqAge.isValid() && reqAge.elapsed() > reqLimitMs) {
			// no frame: start again (the adapter went away without closing the link)
			adapterUp(false, "no frame for " + QString::number(reqAge.elapsed() / 1000.0, 'f', 1) + " s");
			wl.disconnectFrom();
		}
	} else if (nextRequest(&req)) {
		n = wave_sim_frame(sim, &req, seq++, frame.data(), frame.size());
		if (n >= sizeof(struct wave_hdr))
			deliverFrame(reinterpret_cast<const struct wave_hdr *>(frame.data()),
			    reinterpret_cast<const int8_t *>(frame.data() + sizeof(struct wave_hdr)), dmOn, reqAsk);
	}
	if (fpsClock.elapsed() >= 1000) {
		const double s = double(fpsClock.restart()) / 1000;

		u->fps = float(fpsFrames / s);
		fpsFrames = 0;
		stRate.sweepRate = stRate.sweeps / s;
		stRate.byteRate = double(stRate.bytes) / s;
		stRate.answerMs = stRate.waits > 0 ? stRate.waitMs / stRate.waits : 0;
		stRate.sweeps = stRate.waits = 0;
		stRate.bytes = 0;
		stRate.waitMs = 0;
	}
	emit changed();
}

void Scope::notice(const QString &s)
{
	msg = s;
	msgAge.restart();
}

QString Scope::message() const
{
	return !msg.isEmpty() && msgAge.elapsed() < 4000 ? msg : QString();
}

// the core's own notices ("not implemented yet") go to the message line too
void Scope::takeCoreNotice()
{
	if (u->message[0] != '\0') {
		notice(QString::fromLatin1(u->message));
		u->message[0] = '\0';
		u->message_ticks = 0;
	}
}

LcGroup Scope::group()
{
	LcGroup g;

	switch (grp) {
	case G_CHANNEL:
		channelMenus(g);
		break;
	case G_TRIGGER:
		triggerMenus(g);
		break;
	case G_TIMEBASE:
		timebaseMenus(g);
		break;
	case G_DISPLAY:
		displayMenus(g);
		break;
	case G_SCREEN:
		screenMenus(g);
		break;
	case G_BOARD:
		boardMenus(g);
		break;
	case G_PERSIST:
		persistMenus(g);
		break;
	case G_MATH:
		mathMenus(g);
		break;
	case G_REDEFINE:
		redefineMenus(g);
		break;
	case G_UTIL:
		utilMenus(g);
		break;
	case G_CALBNC:
		calbncMenus(g);
		break;
	case G_DEMOD:
		demodMenus(g);
		break;
	case G_SEGMENT:
		segmentMenus(g);
		break;
	case G_SPECIAL:
		specialMenus(g);
		break;
	case G_MEAS:
		measureMenus(g);
		break;
	case G_MEASCHG:
		measChangeMenus(g);
		break;
	case G_MEASSET:
		measSetupMenus(g);
		break;
	case G_STATUS:
		statusMenus(g);
		break;
	case G_COUPLING:
		couplingMenus(g);
		break;
	default:
		break;
	}
	for (int k = 0; k < 2; k++)
		if (g.slot[knobSlot[k]].turn)
			g.slot[knobSlot[k]].knob = k + 1;
	return g;
}

void Scope::key(const QString &name)
{
	const QByteArray n = name.toLatin1();
	static const QStringList core = {
		"TRACE 1", "TRACE 2", "TRACE 3", "TRACE 4", "AUTO", "NORM", "SNGL", "STOP", "FIND", "ZERO", "VAR",
		"ZERO DELAY", "AUTO SETUP",
	};

	msg.clear();
	if (off != OFF_NONE) {
		if (off == OFF_COUNT) {
			off = OFF_NONE;
			notice("POWER OFF cancelled");
			qInfo("power off: cancelled");
		}
		emit changed();
		return;
	}
	if (name == "AUTO SETUP") {
		if (dmOn)
			setDemod(false);
		if (!ui_auto_running(u))
			autoAge.start();
	} else {
		ui_auto_stop(u);	// also for the menus, which set u->s themselves
	}
	if (name.size() == 6 && name.startsWith("MENU ") && name[5] >= '1' && name[5] <= '7') {
		LcGroup g = group();
		const LcMenu &m = g.slot[name[5].digitValue() - 1];

		if (m.press)
			m.press();
	} else if (name.startsWith("CHANNEL ")) {
		ui_key(u, n.constData());
		grp = grp == G_COUPLING ? G_COUPLING : G_CHANNEL;	// COUPLING's menus for another channel
	} else if (name == "COUPLING") {
		grp = G_COUPLING;
	} else if (name == "TRIGGER SETUP") {
		grp = G_TRIGGER;
	} else if (name == "TIMEBASE SETUP") {
		grp = G_TIMEBASE;
	} else if (name == "DISPLAY") {
		grp = G_DISPLAY;
	} else if (name == "ANALOG PERSIST") {
		persistSwitch();
	} else if (name == "MATH SETUP") {
		grp = G_MATH;
	} else if (name == "UTILITIES") {
		grp = G_UTIL;
	} else if (name == "CURSORS/MEASURE") {
		grp = G_MEAS;
	} else if (name == "SHOW STATUS") {
		grp = G_STATUS;
	} else if (name.startsWith("ZOOM TRACE ") || name == "SELECT A B C D" || name == "RESET" ||
	    name == "CLEAR SWEEP") {
		traceKey(name);
	} else if (name == "RETURN") {	// one level up
		grp = grp == G_REDEFINE || grp == G_DEMOD ? G_MATH : grp == G_CALBNC || grp == G_SPECIAL ? G_UTIL :
		    grp == G_SEGMENT ? G_TIMEBASE : grp == G_PERSIST || grp == G_SCREEN ? G_DISPLAY : grp == G_BOARD ? G_SCREEN :
		    grp == G_MEASCHG ? G_MEAS : grp == G_MEASSET ? G_MEASCHG : G_NONE;
	} else if (core.contains(name)) {
		ui_key(u, n.constData());
	} else {
		notice(name + ": not available yet");
	}
	takeCoreNotice();
	if (u->s.trig_mode == UI_TRIG_STOP)	// no new frame will come: the zooms may have moved
		measure(false);
	stBuilt.invalidate();	// a status page shows it at once
	statusTick();
	emit changed();
}

void Scope::knob(const QString &name, int delta)
{
	if (off != OFF_NONE)
		return;
	ui_auto_stop(u);

	static const QStringList core = { "VOLTS/DIV", "OFFSET", "TIME/DIV", "DELAY", "LEVEL" };

	if (name == "MENU KNOB 1" || name == "MENU KNOB 2") {
		LcGroup g = group();
		const LcMenu &m = g.slot[knobSlot[name.endsWith('1') ? 0 : 1]];

		if (m.turn)
			m.turn(delta);
	} else if (dmOn && name == "TIME/DIV") {
		notice("TIME/DIV: the demodulation sets the sample rate");
	} else if (core.contains(name)) {
		ui_knob(u, name.toLatin1().constData(), delta);
	} else if (name.startsWith("ZOOM ")) {
		zoomKnob(name, delta);
	} else {
		notice(name + ": not available yet");
	}
	takeCoreNotice();
	if (u->s.trig_mode == UI_TRIG_STOP)	// no new frame will come: the zooms may have moved
		measure(false);
	stBuilt.invalidate();	// a status page shows it at once
	statusTick();
	emit changed();
}

void Scope::panelHello(const QString &model, int version)
{
	// the 937x panel shares the 9304's matrix (docs/16 §2.6); the LC584 has its own names on it
	map = model == "lc584" ? &fp_map_lc584 : &fp_map_9304;
	mapName = map->model;
	panelModel = model;
	panelVersion = version;
	notice(QString("front panel %1 (68HC05 version %2)").arg(model).arg(version, 2, 16, QChar('0')));
	emit changed();
}

void Scope::panelButton(int code, bool pressed)
{
	const char *name = code >= 0 && code < 64 ? fp_map_button(map, uint8_t(code)) : nullptr;

	// every panel event goes to the log (stderr, the journal on the AI-64): what the key mapping needs
	qInfo().noquote() << QString("panel: key %1 (%2%3) %4 %5").arg(code).arg(QChar('A' + ((code >> 3) & 7)))
		.arg(code & 7).arg(pressed ? "pressed" : "released").arg(name != nullptr ? name : "-");
	if (!pressed)
		return;
	if (name != nullptr) {
		key(QString::fromLatin1(name));
	} else if (off == OFF_COUNT) {
		key(QString());		// any key
	} else {
		notice(QString("key %1 (%2%3) is not in the map").arg(code).arg(QChar('A' + ((code >> 3) & 7)))
			   .arg(code & 7));
		emit changed();
	}
}

// the panel's counts, four a step (fp_knob_steps)
void Scope::panelKnob(int code, int delta)
{
	const char *name = code >= 0 && code < FP_KNOBS ? fp_map_knob(map, uint8_t(code)) : nullptr;
	const int steps = code >= 0 && code < FP_KNOBS ? fp_knob_steps(&knobAcc, uint8_t(code), delta) : 0;

	qInfo().noquote() << QString("panel: knob %1 %2 %3, %4 steps").arg(code).arg(delta)
	    .arg(name != nullptr ? name : "-").arg(steps);
	if (name != nullptr) {
		if (steps != 0)
			knob(QString::fromLatin1(name), steps);
	} else {
		notice(QString("knob %1 is not in the map").arg(code));
		emit changed();
	}
}

void Scope::panelState(const QString &text)
{
	qInfo().noquote() << text;
	link = text;
	emit changed();
}
