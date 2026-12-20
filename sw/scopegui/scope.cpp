#include "scope.h"

#include <QDebug>
#include <cmath>

// The menu knobs work the menus beside MENU 6 (the upper knob) and MENU 7 (the lower one): lines on the LC panel
// join each knob to its key.
static const int knobSlot[2] = { 5, 6 };

static const char *const kTrigModes[] = { "AUTO", "NORM", "SNGL", "STOP" };

QString lcEng(double v, const QString &unit, int digits)
{
	static const struct {
		double f;
		const char *p;
	} pre[] = {
		{ 1e9, "G" }, { 1e6, "M" }, { 1e3, "k" }, { 1, "" }, { 1e-3, "m" }, { 1e-6, "\u00b5" }, { 1e-9, "n" },
		{ 1e-12, "p" },
	};
	const double a = std::fabs(v);

	if (a < 1e-15)
		return "0 " + unit;
	for (const auto &p : pre)
		if (a >= p.f * 0.9995)
			return QString::number(v / p.f, 'g', digits) + " " + QString::fromUtf8(p.p) + unit;
	return QString::number(v, 'g', digits) + " " + unit;
}

Scope::Scope(QObject *parent)
    : QObject(parent), u(new struct ui), sim(new struct wave_sim), map(&fp_map_9304), mapName("9304"),
      frame(sizeof(struct wave_hdr) + UI_CHANNELS * WAVE_POINTS_MAX)
{
	struct ui_host host;

	wave_sim_init(sim);
	host.ctx = this;
	host.vert = hostVert;
	host.timebase = hostTimebase;
	host.trigger = hostTrigger;
	ui_init(u, &host);
	u->sample_min_ns = 0.5;		// LC584: 2 GS/s with four channels
	ui_apply_all(u);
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
}

Scope::~Scope()
{
	// the sockets close after this body and would call back into the freed ui core
	disconnect(&wl, nullptr, this, nullptr);
	delete u;
	delete sim;
}

// the next frame: a request to the adapter when none is out, or one from the simulator; then a redraw
void Scope::tick()
{
	struct wave_req req;
	size_t n;

	if (live) {
		if (wl.isConnected() && !wl.waiting() && ui_next_request(u, &req)) {
			wl.request(req);
			reqAge.start();
			reqLimitMs = req.timeout_ms + 3000;
		} else if (wl.waiting() && reqAge.isValid() && reqAge.elapsed() > reqLimitMs) {
			// no frame: start again (the adapter went away without closing the link)
			adapterUp(false, "no frame for " + QString::number(reqAge.elapsed() / 1000.0, 'f', 1) + " s");
			wl.disconnectFrom();
		}
	} else if (ui_next_request(u, &req)) {
		n = wave_sim_frame(sim, &req, seq++, frame.data(), frame.size());
		if (n >= sizeof(struct wave_hdr)) {
			ui_frame(u, reinterpret_cast<const struct wave_hdr *>(frame.data()),
			    reinterpret_cast<const int8_t *>(frame.data() + sizeof(struct wave_hdr)));
			fpsFrames++;
		}
	}
	if (fpsClock.elapsed() >= 1000) {
		u->fps = float(fpsFrames * 1000.0 / double(fpsClock.restart()));
		fpsFrames = 0;
	}
	emit changed();
}

// --- the adapter (sw/scopepanel/link.cpp): wave port 5001, command port 5000 ---

void Scope::startAdapter(const QString &h)
{
	adapterHost = h;
	adapter = "adapter " + adapterHost + ": connecting";
	wl.connectTo(adapterHost);
}

void Scope::adapterUp(bool up, const QString &why)
{
	if (up == live)
		return;
	live = up;
	u->have_frame = false;
	if (up) {
		adapter = "adapter " + adapterHost;
		ui_apply_all(u);	// every setting to the adapter
	} else {
		adapter = "adapter " + adapterHost + ": " + why;
		reconnect.start(2000);
	}
	qInfo().noquote() << adapter;
	emit changed();
}

void Scope::adapterFrame(const QByteArray &f)
{
	const auto *h = reinterpret_cast<const struct wave_hdr *>(f.constData());
	QString st = "adapter " + adapterHost;

	ui_frame(u, h, reinterpret_cast<const int8_t *>(f.constData() + sizeof(struct wave_hdr)));
	fpsFrames++;
	if (h->status & WAVE_ST_ERROR)
		st += ": no frames (lc584 init?)";
	// lc584 init forgets the front-end settings: send them again
	for (int i = 0; i < UI_CHANNELS && (h->status & (WAVE_ST_TRIGGERED | WAVE_ST_AUTO)); i++)
		if ((h->ch_mask & (1u << i)) && !(h->ch[i].flags & WAVE_CH_SET) && reapplied.elapsed() > 3000) {
			reapplied.restart();
			ui_apply_all(u);
		}
	if (st != adapter) {
		adapter = st;
		qInfo().noquote() << adapter;
	}
}

void Scope::adapterDone(const QString &line, int rc, const QString &output)
{
	if (rc == 0)
		return;
	const QString why = output.trimmed().section('\n', -1);

	qWarning().noquote() << QString("adapter: %1: rc %2: %3").arg(line).arg(rc).arg(output.trimmed());
	notice(line.section(' ', 0, 0) + ": " + (why.isEmpty() ? QString("rc %1").arg(rc) : why));
	emit changed();
}

// the ui core's settings: always to the simulator, and as the LC584's shell commands while connected
void Scope::hostVert(void *ctx, int ch, const struct ui_channel *c)
{
	static const char *const bwl[] = { "full", "200m", "25m" };
	auto *s = static_cast<Scope *>(ctx);
	const QString n = QString::number(ch + 1);

	wave_sim_vert(s->sim, ch, c);
	if (s->live)
		s->wl.command(QString("vert %1 %2 %3 %4 %5").arg(n, ui_range_names[c->range],
		    c->coupling == WAVE_CPL_AC1M ? "ac" : "dc").arg(c->offset_div, 0, 'f', 2)
		    .arg(bwl[c->bwl >= 0 && c->bwl <= 2 ? c->bwl : 0]), "vert" + n);
}

void Scope::hostTimebase(void *ctx, double sample_ns, uint32_t rec_points)
{
	auto *s = static_cast<Scope *>(ctx);

	wave_sim_timebase(s->sim, sample_ns, rec_points);
	if (s->live)
		s->wl.command(QString("tb584 %1 %2").arg(sample_ns, 0, 'g', 9).arg(rec_points), "tb");
}

void Scope::hostTrigger(void *ctx, int src, int slope, int cpl, float level_div)
{
	auto *s = static_cast<Scope *>(ctx);

	wave_sim_trigger(s->sim, src, slope, cpl, level_div);
	if (s->live)	// the software trigger has no coupling of its own yet
		s->wl.command(QString("trig584 %1 %2 %3").arg(src + 1).arg(slope ? "neg" : "pos")
		    .arg(level_div, 0, 'f', 3), "trig");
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

// --- menus ---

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
	default:
		break;
	}
	for (int k = 0; k < 2; k++)
		if (g.slot[knobSlot[k]].turn)
			g.slot[knobSlot[k]].knob = k + 1;
	return g;
}

void Scope::channelMenus(LcGroup &g)
{
	const int ch = u->active_ch;
	struct ui_channel &c = u->s.ch[ch];
	LcMenu *m = g.slot;

	g.name = QString("CHANNEL %1").arg(ch + 1);
	m[0].title = "trace";
	m[0].items = QStringList{ "On", "Off" };
	m[0].sel = c.on ? 0 : 1;
	m[0].press = [&c] { c.on = !c.on; };
	m[1].title = "coupling";
	m[1].items = QStringList{ "DC 1M\u03a9", "AC 1M\u03a9" };
	m[1].sel = c.coupling == WAVE_CPL_AC1M ? 1 : 0;
	m[1].press = [this, &c, ch] {
		c.coupling = c.coupling == WAVE_CPL_AC1M ? WAVE_CPL_DC1M : WAVE_CPL_AC1M;
		ui_changed(u, UI_CHG_VERT, ch);
	};
	m[2].title = "bandwidth";
	m[2].items = QStringList{ "Full", "200MHz", "25MHz" };
	m[2].sel = c.bwl;
	m[2].press = [this, &c, ch] {
		c.bwl = (c.bwl + 1) % 3;
		ui_changed(u, UI_CHG_VERT | (ch == u->s.trig_src ? UI_CHG_TRIGGER : 0), ch);
	};
	m[3].action = "FIND OFFSET";
	m[3].press = [this] { ui_key(u, "FIND"); };
	m[5].title = "offset";
	m[5].value = (c.offset_div > 0 ? "+" : "") + lcEng(c.offset_div * ui_ranges[c.range], "V");
	m[5].turn = [this](int d) { ui_knob(u, "OFFSET", d); };
	m[5].press = [this] { ui_key(u, "ZERO"); };
	m[6].title = "V/div";
	m[6].value = lcEng(ui_ranges[c.range], "V");
	m[6].turn = [this](int d) { ui_knob(u, "VOLTS/DIV", d); };
}

void Scope::triggerMenus(LcGroup &g)
{
	struct ui_settings &s = u->s;
	const QString src = QString::number(s.trig_src + 1);
	LcMenu *m = g.slot;

	g.name = "TRIGGER SETUP";
	m[0].title = "type";
	m[0].items = QStringList{ "Edge" };
	m[0].sel = 0;
	m[1].title = "trigger on";
	m[1].items = QStringList{ "1", "2", "3", "4" };
	m[1].sel = s.trig_src;
	m[1].press = [this, &s] {
		s.trig_src = (s.trig_src + 1) % UI_CHANNELS;
		ui_changed(u, UI_CHG_TRIGGER, 0);
	};
	m[2].title = "coupling " + src;
	m[2].items = QStringList{ "DC", "AC", "LFREJ", "HFREJ", "HF" };
	m[2].sel = s.trig_cpl;
	m[2].press = [this, &s] {
		s.trig_cpl = (s.trig_cpl + 1) % 5;
		ui_changed(u, UI_CHG_TRIGGER, 0);
	};
	m[3].title = "slope " + src;
	m[3].items = QStringList{ "Pos", "Neg" };
	m[3].sel = s.trig_slope;
	m[3].press = [this, &s] {
		s.trig_slope ^= 1;
		ui_changed(u, UI_CHG_TRIGGER, 0);
	};
	m[5].title = "level";
	m[5].value = lcEng(s.trig_level_div * ui_ranges[s.ch[s.trig_src].range], "V");
	m[5].turn = [this](int d) { ui_knob(u, "LEVEL", d); };
	m[5].press = [this, &s] {
		s.trig_level_div = 0;
		ui_changed(u, UI_CHG_TRIGGER, 0);
	};
	m[6].title = "mode";
	m[6].items = QStringList{ "Auto", "Norm", "Single", "Stop" };
	m[6].sel = s.trig_mode;
	m[6].press = [this, &s] { ui_key(u, kTrigModes[(s.trig_mode + 1) % 4]); };
	m[6].turn = [this, &s](int d) { ui_key(u, kTrigModes[((s.trig_mode + d) % 4 + 4) % 4]); };
}

void Scope::timebaseMenus(LcGroup &g)
{
	struct ui_settings &s = u->s;
	double sample_ns;
	uint32_t rec;
	LcMenu *m = g.slot;

	ui_timebase(u, &sample_ns, &rec);
	g.name = "TIMEBASE SETUP";
	m[0].title = "sampling";
	m[0].items = QStringList{ "Real Time" };
	m[0].sel = 0;
	m[1].title = "record";
	m[1].value = QString("%1 pts").arg(rec);
	m[2].title = "sample rate";
	m[2].value = lcEng(1e9 / sample_ns, "S/s");
	m[3].action = "CENTER TRIGGER";
	m[3].press = [&s] { s.trig_pct = 50; };
	m[5].title = "pre-trigger";
	m[5].value = QString("%1 %").arg(s.trig_pct);
	m[5].turn = [this](int d) { ui_knob(u, "DELAY", d); };
	m[5].press = [&s] { s.trig_pct = 50; };
	m[6].title = "time/div";
	m[6].value = lcEng(ui_tdiv_s(u), "s");
	m[6].turn = [this](int d) { ui_knob(u, "TIME/DIV", d); };
}

void Scope::displayMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "DISPLAY SETUP";
	m[0].title = "dot join";
	m[0].items = QStringList{ "On", "Off" };
	m[0].sel = dotJoin ? 0 : 1;
	m[0].press = [this] { dotJoin = !dotJoin; };
	m[1].title = "trace labels";
	m[1].items = QStringList{ "On", "Off" };
	m[1].sel = traceLabels ? 0 : 1;
	m[1].press = [this] { traceLabels = !traceLabels; };
	m[5].title = "grid intensity";
	m[5].value = QString("%1 %").arg(gridPct);
	m[5].turn = [this](int d) { gridPct = qBound(0, gridPct + 5 * d, 100); };
}

// --- controls ---

void Scope::key(const QString &name)
{
	const QByteArray n = name.toLatin1();
	static const QStringList core = {
		"TRACE 1", "TRACE 2", "TRACE 3", "TRACE 4", "AUTO", "NORM", "SNGL", "STOP", "FIND", "ZERO",
	};

	msg.clear();
	if (name.size() == 6 && name.startsWith("MENU ") && name[5] >= '1' && name[5] <= '7') {
		LcGroup g = group();
		const LcMenu &m = g.slot[name[5].digitValue() - 1];

		if (m.press)
			m.press();
	} else if (name.startsWith("CHANNEL ") || name == "COUPLING") {
		ui_key(u, n.constData());
		grp = G_CHANNEL;
	} else if (name == "TRIGGER SETUP") {
		grp = G_TRIGGER;
	} else if (name == "TIMEBASE SETUP") {
		grp = G_TIMEBASE;
	} else if (name == "DISPLAY") {
		grp = G_DISPLAY;
	} else if (name == "RETURN") {
		grp = G_NONE;
	} else if (core.contains(name)) {
		ui_key(u, n.constData());
	} else {
		notice(name + ": not available yet");
	}
	takeCoreNotice();
	emit changed();
}

void Scope::knob(const QString &name, int delta)
{
	static const QStringList core = { "VOLTS/DIV", "OFFSET", "TIME/DIV", "DELAY", "LEVEL" };

	if (name == "MENU KNOB 1" || name == "MENU KNOB 2") {
		LcGroup g = group();
		const LcMenu &m = g.slot[knobSlot[name.endsWith('1') ? 0 : 1]];

		if (m.turn)
			m.turn(delta);
	} else if (core.contains(name)) {
		ui_knob(u, name.toLatin1().constData(), delta);
	} else {
		notice(name + ": not available yet");
	}
	takeCoreNotice();
	emit changed();
}

// --- the panel port ---

void Scope::panelHello(const QString &model, int version)
{
	// the 937x panel shares the 9304's matrix (docs/16 §2.6); the LC584 has its own names on it
	map = model == "lc584" ? &fp_map_lc584 : &fp_map_9304;
	mapName = map->model;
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
	} else {
		notice(QString("key %1 (%2%3) is not in the map").arg(code).arg(QChar('A' + ((code >> 3) & 7)))
			   .arg(code & 7));
		emit changed();
	}
}

void Scope::panelKnob(int code, int delta)
{
	const char *name = code >= 0 && code < 20 ? fp_map_knob(map, uint8_t(code)) : nullptr;

	qInfo().noquote() << QString("panel: knob %1 %2 %3").arg(code).arg(delta).arg(name != nullptr ? name : "-");
	if (name != nullptr) {
		knob(QString::fromLatin1(name), delta);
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
