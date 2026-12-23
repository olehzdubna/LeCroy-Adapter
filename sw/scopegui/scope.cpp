#include "scope.h"

#include <QDebug>
#include <QProcess>
#include <algorithm>
#include <cmath>
#include <cstring>

// The menu knobs work the menus beside MENU 6 (the upper knob) and MENU 7 (the lower one): lines on the LC panel
// join each knob to its key.
static const int knobSlot[2] = { 5, 6 };

// POWER OFF: the countdown; the adapter's answer; the host's end, which ends this program first
static const int kOffCountMs = 10000, kOffAdapterMs = 8000, kOffHostMs = 60000;

static const char *const kTrigModes[] = { "AUTO", "NORM", "SNGL", "STOP" };

// CAL BNC Setup, as on the LC (the adapter's calbnc names, in the order of enum lc584_calbnc_mode)
static const char *const kCalModes[] = { "CAL signal", "Off", "Pass/Fail", "Trigger Out", "Trigger Rdy", "DC Level" };
static const char *const kCalCmd[] = { "cal", "off", "passfail", "trigout", "trigrdy", "dc" };
static const int kCalHz[] = { 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000, 1000000, 2000000 };
static const int kCalModeCount = int(sizeof(kCalModes) / sizeof(kCalModes[0]));
static const int kCalSignal = 0, kCalOff = 1, kCalMvMin = 50, kCalMvMax = 1000;
static const int kCalFreqs = int(sizeof(kCalHz) / sizeof(kCalHz[0]));

static const char *const kArithNames[WM_ARITHS] = { "Sum", "Difference", "Product", "Ratio" };

// the smallest 1-2-5 value at or above v
static double ceil125(double v)
{
	if (!(v > 0) || !std::isfinite(v))
		return 1;
	const double e = std::pow(10, std::floor(std::log10(v))), m = v / e;

	return (m <= 1.000001 ? 1 : m <= 2.000001 ? 2 : m <= 5.000001 ? 5 : 10) * e;
}

// 1, 2, 5, 10 ... for step 0, 1, 2, 3 ...
static double zoomFactor(int z)
{
	static const double m[3] = { 1, 2, 5 };

	return m[z % 3] * std::pow(10, z / 3);
}

// d 1-2-5 steps from v (> 0), within lo .. hi
static double step125(double v, int d, double lo, double hi)
{
	for (; d > 0; d--)
		v = wm_step125(v, 1);
	for (; d < 0; d++)
		v = wm_step125(v, -1);
	return qBound(lo, v, hi);
}

// a signed value in 1-2-5 steps through 0: ... -min, 0, min, 2 min ...
static double stepSigned(double v, int d, double vmin)
{
	for (; d != 0; d -= d > 0 ? 1 : -1) {
		const int dir = d > 0 ? 1 : -1;

		if (v == 0)
			v = dir * vmin;
		else if ((v > 0) == (dir > 0))
			v = (v > 0 ? 1 : -1) * std::min(wm_step125(std::fabs(v), 1), vmin * 1e6);
		else
			v = std::fabs(v) <= vmin * 1.000001 ? 0 : (v > 0 ? 1 : -1) * wm_step125(std::fabs(v), -1);
	}
	return v;
}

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
	ui_init(u, &host);
	u->sample_min_ns = 0.5;		// LC584: 2 GS/s with four channels
	u->tdiv_min = 0;		// 1 ns/div: LcScreen::drawTraces interpolates
	u->range_max = UI_RANGES - 1;	// and 10 V/div, and VAR (any V/div, lc584_vert_var)
	u->var_ok = true;
	u->roll_from_s = 0.1;		// roll from 100 ms/div (WAVE_REQ_ROLL, docs/12 §11.22)
	ui_apply_all(u);
	if (wm_init(&wm) != 0)
		qFatal("scopegui: no memory for the math");
	for (auto &v : volts)
		v.resize(WAVE_POINTS_MAX);
	mathSettings = u->s;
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
	u->need_mask = uint8_t(wm_channels_needed(&wm));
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
			    reinterpret_cast<const int8_t *>(frame.data() + sizeof(struct wave_hdr)), dmOn);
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
	// try again in 2 s, also when the link was never up: at boot the first try can come before the USB link is
	// (Network unreachable), and the lost link's own way back below never runs then
	if (!up && !reconnect.isActive())
		reconnect.start(2000);
	if (up == live)
		return;
	live = up;
	u->have_frame = false;
	if (up) {
		adapter = "adapter " + adapterHost;
		applyAll();		// every setting to the adapter
	} else
		adapter = "adapter " + adapterHost + ": " + why;
	qInfo().noquote() << adapter;
	emit changed();
}

void Scope::adapterFrame(const QByteArray &f)
{
	const auto *h = reinterpret_cast<const struct wave_hdr *>(f.constData());
	const bool demod = reqDemod;
	QString st = "adapter " + adapterHost;

	if (off >= OFF_ADAPTER)
		return;
	if (demod)		// the next record comes in while this one is demodulated
		requestNext();
	deliverFrame(h, reinterpret_cast<const int8_t *>(f.constData() + sizeof(struct wave_hdr)), demod);
	if (h->status & WAVE_ST_ERROR)
		st += ": no frames (lc584 init?)";
	// lc584 init forgets the front-end settings: send them again
	for (int i = 0; i < UI_CHANNELS && (h->status & (WAVE_ST_TRIGGERED | WAVE_ST_AUTO)); i++)
		if ((h->ch_mask & (1u << i)) && !(h->ch[i].flags & WAVE_CH_SET) && reapplied.elapsed() > 3000) {
			reapplied.restart();
			applyAll();
		}
	if (st != adapter) {
		adapter = st;
		qInfo().noquote() << adapter;
	}
}

// a request to the adapter when none is out
void Scope::requestNext()
{
	struct wave_req req;

	if (wl.isConnected() && !wl.waiting() && nextRequest(&req)) {
		reqDemod = dmOn;
		wl.request(req);
		reqAge.start();
		reqLimitMs = req.timeout_ms + 3000;
	}
}

// a frame to the demodulator or to the ui core, as its request was
void Scope::deliverFrame(const struct wave_hdr *h, const int8_t *d, bool demod)
{
	fpsFrames++;
	if (demod) {
		demodFrame(h, d);
	} else {
		ui_frame(u, h, d);
		runMath();
	}
}

void Scope::adapterDone(const QString &line, int rc, const QString &output)
{
	if (off == OFF_ADAPTER && line.startsWith("poweroff arm")) {
		if (rc != 0)
			qWarning().noquote() << QString("adapter: %1: rc %2: %3").arg(line).arg(rc).arg(output.trimmed());
		powerOffHost(rc == 0);
		return;
	}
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
		s->wl.command(QString("vert %1 %2 %3 %4 %5").arg(n, c->var_vdiv > 0 ?
		    QString::number(c->var_vdiv, 'g', 4) : QString(ui_range_names[c->range]),
		    c->coupling == WAVE_CPL_AC1M ? "ac" : "dc").arg(c->offset_div, 0, 'f', 2)
		    .arg(bwl[c->bwl >= 0 && c->bwl <= 2 ? c->bwl : 0]), "vert" + n);
}

// demodulating, the demodulator owns the time base: the core's push sends the demodulator's again instead
void Scope::hostTimebase(void *ctx, double sample_ns, uint32_t rec_points)
{
	auto *s = static_cast<Scope *>(ctx);

	if (s->dmOn)
		s->dmPeriod = 0;
	else
		s->sendTimebase(sample_ns, rec_points);
}

void Scope::sendTimebase(double sample_ns, uint32_t rec_points)
{
	wave_sim_timebase(sim, sample_ns, rec_points);
	if (live)
		wl.command(QString("tb584 %1 %2").arg(sample_ns, 0, 'g', 9).arg(rec_points), "tb");
}

void Scope::hostTrigger(void *ctx, int src, int slope, int cpl, float level_div)
{
	auto *s = static_cast<Scope *>(ctx);

	wave_sim_trigger(s->sim, src, slope, cpl, level_div);
	if (s->live)	// the software trigger has no coupling of its own yet
		s->wl.command(QString("trig584 %1 %2 %3").arg(src + 1).arg(slope ? "neg" : "pos")
		    .arg(level_div, 0, 'f', 3), "trig");
}

// every setting to the adapter: the ui core's, and the CAL BNC (lc584 init sets it to its default)
void Scope::applyAll()
{
	ui_apply_all(u);
	sendCalBnc();
}

void Scope::sendCalBnc()
{
	if (live)
		wl.command(QString("calbnc %1 %2 %3 %4").arg(kCalCmd[cal.mode], cal.pulse ? "pulse" : "square")
		    .arg(kCalHz[cal.freq]).arg(cal.mv), "calbnc");
}

// --- the traces A-D (sw/math) ---

// The channels of the frame in volts, at their times from the trigger, then the shown traces. The accumulations
// (averages, extrema) start again when an acquisition setting changes, as CLEAR SWEEPS does.
void Scope::runMath()
{
	const struct wave_hdr &h = u->hdr;
	const struct ui_settings &s = u->s;
	struct wm_wave ch[WM_CHANNELS];
	bool any = false;

	for (int k = 0; k < WM_TRACES; k++)
		any |= wm.show[k];
	if (!any || !u->have_frame || h.points == 0)
		return;
	if (std::memcmp(&s, &mathSettings, sizeof(s)) != 0) {
		wm_clear(&wm);
		mathSettings = s;
	}
	const double dt = h.sample_ns * (h.decim != 0 ? h.decim : 1) * 1e-9;
	const double tp = ui_trace_tp(u);
	const double tdiv = ui_tdiv_s(u);

	for (int c = 0; c < WM_CHANNELS; c++) {
		struct wm_wave &w = ch[c];
		const struct wave_ch &hc = h.ch[c];
		const bool known = hc.volts_per_div > 0;
		const double cpd = hc.counts_per_div > 0 ? hc.counts_per_div : UI_COUNTS_PER_DIV;
		const double vdiv = known ? hc.volts_per_div : ui_vdiv(&s.ch[c]);
		const double off = known ? hc.offset_div : s.ch[c].offset_div;

		std::memset(&w, 0, sizeof(w));
		w.y = volts[c].data();
		w.valid = (h.ch_mask & (1u << c)) != 0;
		if (!w.valid)
			continue;
		w.n = std::min<uint32_t>(h.points, WAVE_POINTS_MAX);
		for (uint32_t i = 0; i < w.n; i++)
			w.y[i] = float((u->data[c][i] / cpd - off) * vdiv);
		w.dx = dt;
		w.x0 = -tp * dt;
		w.sweeps = 1;
		w.div_hint = float(vdiv);
		std::strcpy(w.unit, "V");
	}
	wm.x_left = -s.trig_pct / 100.0 * 10 * tdiv;
	wm.x_span = 10 * tdiv;
	wm_eval(&wm, ch);
	for (int k = 0; k < WM_TRACES; k++)
		if (wm.show[k] && views[k].fit && wm.out[k].valid)
			fitTrace(k);
}

// A scale for a new result. What keeps its source's units and place (a zoom, an average, ERES, extrema) lies on
// its source: the channel's V/div and zero, or the other trace's scale. Else the result's own hint (V/div of the
// source, 10 dB for a spectrum) or one from its range, with a spectrum's top 1 div under the grid's top and
// anything else centred.
void Scope::fitTrace(int k)
{
	const struct wm_wave &o = wm.out[k];
	const struct wm_def &d = wm.def[k];
	const int src = d.src[0];
	TraceView &v = views[k];
	double lo = INFINITY, hi = -INFINITY;

	if (d.type == WM_ZOOM || d.type == WM_AVERAGE || d.type == WM_ERES || d.type == WM_EXTREMA) {
		if (src < WM_CHANNELS) {
			v.ydiv = o.div_hint > 0 ? o.div_hint : 1;
			v.ypos = u->s.ch[src].offset_div;
			v.fit = false;
			return;
		}
		if (!views[src - WM_CHANNELS].fit) {
			v.ydiv = views[src - WM_CHANNELS].ydiv;
			v.ypos = views[src - WM_CHANNELS].ypos;
			v.fit = false;
			return;
		}
	}

	for (uint32_t i = 0; i < o.n; i++) {
		for (const float *y : { o.y, o.envelope ? o.y2 : o.y })
			if (std::isfinite(y[i])) {
				lo = std::min(lo, double(y[i]));
				hi = std::max(hi, double(y[i]));
			}
	}
	if (!(lo <= hi))
		return;
	v.ydiv = ceil125(o.div_hint > 0 ? o.div_hint : std::max(hi - lo, std::max(std::fabs(hi), 1e-12) * 0.1) / 6);
	if (std::strncmp(o.unit, "dB", 2) == 0)
		v.ypos = std::round(3 - hi / v.ydiv);
	else
		v.ypos = -std::round((hi + lo) / 2 / v.ydiv);
	v.ypos = qBound(-20.0, v.ypos, 20.0);
	v.fit = false;
}

void Scope::traceAxis(int k, double *left, double *xdiv) const
{
	const struct wm_wave &o = wm.out[k];
	const TraceView &v = views[k];
	const double f = zoomFactor(v.xzoom);
	double base;

	if (o.freq) {		// a spectrum: 10 div hold its half sample rate; the zoom grows from 0 Hz
		base = ceil125(o.n * o.dx / 10);
		*xdiv = base / f;
		*left = v.xoff * base;
	} else {		// time: the main time base, the trigger where the screen has it; the zoom about the centre
		base = ui_tdiv_s(u);
		*xdiv = base / f;
		*left = (0.5 - u->s.trig_pct / 100.0) * 10 * base + v.xoff * base - 5 * *xdiv;
	}
}

void Scope::redefine(const struct wm_def &d, bool refit)
{
	wm_set(&wm, redefK, &d);
	if (refit)
		views[redefK].fit = true;
	if (u->s.trig_mode == UI_TRIG_STOP)	// no new frame will come: work on the last one
		runMath();
}

// TRACE ON/OFF A-D, SELECT A B C D, RESET, CLEAR SWEEP
void Scope::traceKey(const QString &name)
{
	if (name.startsWith("ZOOM TRACE ")) {
		const int k = name.at(11).toLatin1() - 'A';

		wm.show[k] = !wm.show[k];
		if (wm.show[k]) {
			selTrace = k;
			views[k].fit = views[k].fit || !wm.out[k].valid;
			if (u->s.trig_mode == UI_TRIG_STOP)
				runMath();
		}
	} else if (name == "SELECT A B C D") {
		for (int i = 1; i <= WM_TRACES; i++)
			if (wm.show[(selTrace + i) % WM_TRACES]) {
				selTrace = (selTrace + i) % WM_TRACES;
				break;
			}
	} else if (name == "RESET") {
		views[selTrace] = TraceView();
	} else if (name == "CLEAR SWEEP") {
		wm_clear(&wm);
	}
}

// the ZOOM + MATH knobs work the selected trace
void Scope::zoomKnob(const QString &name, int delta)
{
	TraceView &v = views[selTrace];
	const struct wm_wave &o = wm.out[selTrace];

	if (!wm.show[selTrace]) {
		notice(QString("trace %1 is off: TRACE ON/OFF %1").arg(QChar('A' + selTrace)));
		return;
	}
	if (name == "ZOOM X") {
		const int z = qBound(0, v.xzoom + delta, 15);
		double left, xdiv;

		v.xzoom = z;
		traceAxis(selTrace, &left, &xdiv);
		// no further than 0.4 points a division (the LC584's limit)
		while (v.xzoom > 0 && o.valid && o.dx > 0 && xdiv / o.dx < 0.4) {
			v.xzoom--;
			traceAxis(selTrace, &left, &xdiv);
		}
	} else if (name == "ZOOM POSITION X") {	// 0.2 div of the zoomed trace a step; a spectrum from 0 Hz on
		v.xoff = qBound(o.freq ? 0.0 : -5.0, v.xoff + delta * 0.2 / zoomFactor(v.xzoom), o.freq ? 10.0 : 5.0);
	} else if (name == "ZOOM Y") {
		for (int i = 0; i < std::abs(delta); i++)
			v.ydiv = wm_step125(v.ydiv, delta > 0 ? -1 : 1);
	} else if (name == "ZOOM POSITION Y") {
		v.ypos = qBound(-20.0, v.ypos + 0.1 * delta, 20.0);
	}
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
	m[5].value = (c.offset_div > 0 ? "+" : "") + lcEng(c.offset_div * ui_vdiv(&c), "V");
	m[5].turn = [this](int d) { ui_knob(u, "OFFSET", d); };
	m[5].press = [this] { ui_key(u, "ZERO"); };
	m[6].title = c.var_vdiv > 0 ? "V/div VAR" : "V/div";
	m[6].value = lcEng(ui_vdiv(&c), "V");
	m[6].press = [this] { ui_key(u, "VAR"); };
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
	m[5].value = lcEng(s.trig_level_div * ui_vdiv(&s.ch[s.trig_src]), "V");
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
	if (u->have_frame && u->hdr.sample_ns > 0) {	// what the hardware does: the LC584 picks its own rate (tb584)
		sample_ns = u->hdr.sample_ns;
		rec = u->hdr.rec_points;
	}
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

// ZOOM + MATH: REDEFINE A-D, each with what the trace is now
void Scope::mathMenus(LcGroup &g)
{
	char name[32];

	g.name = "ZOOM + MATH";
	for (int k = 0; k < WM_TRACES; k++) {
		g.slot[k].action = QString("REDEFINE %1\n%2").arg(QChar('A' + k))
			.arg(QString::fromLatin1(wm_name(&wm.def[k], name, sizeof(name))));
		g.slot[k].press = [this, k] {
			redefK = k;
			grp = G_REDEFINE;
		};
	}
	g.slot[4].action = QString("DEMODULATION\n%1").arg(dmOn ? QString("%1 on %2").arg(dm_name(dms.mod))
	    .arg(dmSrc + 1) : QString("Off"));
	g.slot[4].press = [this] { grp = G_DEMOD; };
}

// SETUP OF A: use Math?, Math Type, what the type takes, its source on the lower knob (OM ch. 10)
void Scope::redefineMenus(LcGroup &g)
{
	const int k = redefK;
	const struct wm_def d = wm.def[k];
	LcMenu *m = g.slot;
	// the next source up or down, never the trace itself
	const auto nextSrc = [k](int src, int dir) {
		do
			src = ((src + dir) % WM_SOURCES + WM_SOURCES) % WM_SOURCES;
		while (src == WM_SRC_TRACE(k));
		return src;
	};
	const auto source = [this, &d, nextSrc](LcMenu &mm, const QString &title, int which) {
		mm.title = title;
		mm.value = wm_source_name(d.src[which]);
		mm.turn = [this, d, which, nextSrc](int dd) {
			struct wm_def n = d;

			for (int i = 0; i < std::abs(dd); i++)
				n.src[which] = nextSrc(n.src[which], dd > 0 ? 1 : -1);
			redefine(n, true);
		};
		mm.press = [mm] { mm.turn(1); };
	};
	const auto sweeps = [this, &d](LcMenu &mm) {
		mm.title = "for";
		mm.value = QString("%1 sweeps").arg(d.sweeps);
		mm.turn = [this, d](int dd) {
			struct wm_def n = d;

			n.sweeps = uint32_t(std::lround(step125(d.sweeps, dd, 1, 1e6)));
			redefine(n, false);
		};
	};
	// press: the next of count values of a field
	const auto cycle = [this, &d](LcMenu &mm, int count, std::function<void(struct wm_def &, int)> set, int cur,
	    bool refit) {
		mm.press = [this, d, count, set, cur, refit] {
			struct wm_def n = d;

			set(n, (cur + 1) % count);
			redefine(n, refit);
		};
	};

	g.name = QString("SETUP OF %1").arg(QChar('A' + k));
	m[0].title = "use Math?";
	m[0].items = QStringList{ "No", "Yes" };
	m[0].sel = d.type == WM_ZOOM ? 0 : 1;
	m[0].press = [this, d] {
		struct wm_def n = d;

		n.type = d.type == WM_ZOOM ? WM_ARITH : WM_ZOOM;
		redefine(n, true);
	};
	if (d.type == WM_ZOOM) {
		source(m[6], "zoom of", 0);
		return;
	}
	m[1].title = "Math Type";
	m[1].value = wm_type_names[d.type];
	cycle(m[1], WM_TYPES - 1, [](struct wm_def &n, int i) { n.type = wm_type(i + 1); }, d.type - 1, true);
	switch (d.type) {
	case WM_ARITH:
		m[2].title = "operator";
		m[2].value = kArithNames[d.arith];
		cycle(m[2], WM_ARITHS, [](struct wm_def &n, int i) { n.arith = wm_arith(i); }, d.arith, true);
		source(m[5], "1st", 0);
		source(m[6], "2nd", 1);
		break;
	case WM_AVERAGE:
		m[2].title = "Avg Type";
		m[2].items = QStringList{ "Summed", "Continuous" };
		m[2].sel = d.avg;
		cycle(m[2], 2, [](struct wm_def &n, int i) { n.avg = wm_avg(i); }, d.avg, false);
		if (d.avg == WM_AVG_SUMMED) {
			sweeps(m[5]);
		} else {
			m[5].title = "weight";
			m[5].value = QString("1:%1").arg((1 << d.weight) - 1);
			m[5].turn = [this, d](int dd) {
				struct wm_def n = d;

				n.weight = qBound(1, d.weight + dd, WM_WEIGHTS);
				redefine(n, false);
			};
		}
		source(m[6], "of", 0);
		break;
	case WM_ERES:
		m[5].title = "enhance by";
		m[5].value = QString("%1 bits").arg(0.5 * d.eres, 0, 'f', 1);
		m[5].turn = [this, d](int dd) {
			struct wm_def n = d;

			n.eres = qBound(1, d.eres + dd, WM_ERES_STEPS);
			redefine(n, false);
		};
		source(m[6], "of", 0);
		break;
	case WM_EXTREMA:
		m[2].title = "show";
		m[2].items = QStringList{ "Envelope", "Roof", "Floor" };
		m[2].sel = d.ext_view;
		// the view only: the roof and floor go on
		m[2].press = [this, d] { wm.def[redefK].ext_view = wm_ext_view((d.ext_view + 1) % WM_EXT_VIEWS); };
		sweeps(m[5]);
		source(m[6], "of", 0);
		break;
	case WM_FFT:
		m[2].title = "result";
		m[2].value = wm_fft_out_names[d.fft_out];
		cycle(m[2], WM_FFT_OUTS, [](struct wm_def &n, int i) { n.fft_out = wm_fft_out(i); }, d.fft_out, true);
		m[3].title = "window";
		m[3].value = wm_window_names[d.window];
		cycle(m[3], WM_WINDOWS, [](struct wm_def &n, int i) { n.window = wm_window(i); }, d.window, false);
		m[4].title = "suppress DC";
		m[4].items = QStringList{ "Off", "On" };
		m[4].sel = d.dc_suppress ? 1 : 0;
		cycle(m[4], 2, [](struct wm_def &n, int i) { n.dc_suppress = i != 0; }, d.dc_suppress ? 1 : 0, false);
		if (wm.out[k].valid && wm.out[k].freq) {
			m[5].title = "points";
			m[5].value = QString("%1\n%2").arg(2 * wm.out[k].n).arg(lcEng(wm.out[k].dx, "Hz"));
		}
		source(m[6], "of", 0);
		break;
	case WM_FFTAVG:
		sweeps(m[5]);
		source(m[6], "of FFT", 0);
		break;
	case WM_FUNCTION:
		m[5].title = "function";
		m[5].value = wm_func_names[d.func];
		m[5].turn = [this, d](int dd) {
			struct wm_def n = d;

			n.func = wm_func(((d.func + dd) % WM_FUNCS + WM_FUNCS) % WM_FUNCS);
			redefine(n, true);
		};
		m[5].press = [m5 = m[5]] { m5.turn(1); };
		source(m[6], "of", 0);
		break;
	case WM_RESCALE: {
		const QString unit = wm.out[k].valid ? QString::fromLatin1(wm.out[k].unit) : QString("V");
		const double bmin = ceil125(0.01 * (views[k].ydiv > 0 ? views[k].ydiv : 1));

		source(m[2], "of", 0);
		m[2].turn = nullptr;
		m[5].title = "multiply by";
		m[5].value = QString::number(d.a, 'g', 4);
		m[5].turn = [this, d](int dd) {
			struct wm_def n = d;

			n.a = (d.a < 0 ? -1 : 1) * step125(std::fabs(d.a), dd, 1e-3, 1e6);
			redefine(n, true);
		};
		m[5].press = [this, d] {
			struct wm_def n = d;

			n.a = -d.a;
			redefine(n, true);
		};
		m[6].title = "add";
		m[6].value = (d.b > 0 ? "+" : "") + lcEng(d.b, unit);
		m[6].turn = [this, d, bmin](int dd) {
			struct wm_def n = d;

			n.b = stepSigned(d.b, dd, bmin);
			redefine(n, false);
		};
		m[6].press = [this, d] {
			struct wm_def n = d;

			n.b = 0;
			redefine(n, false);
		};
		break;
	}
	default:
		break;
	}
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
		}) : i == 5 ? std::function<void()>([this] { grp = G_CALBNC; }) :
		    std::function<void()>([this, i] { notice(QString(names[i]) + ": not available yet"); });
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

// --- demodulation (docs/23) ---

static const double kRollOffs[] = { 0.2, 0.22, 0.25, 0.3, 0.35, 0.4, 0.5 };
static const int kRollOffCount = int(sizeof(kRollOffs) / sizeof(kRollOffs[0]));

// a value and its knob step: the step cycles from the value's decade down four decades
static double nextStep(double v, double step)
{
	const double top = std::pow(10.0, std::floor(std::log10(v)));

	step /= 10;
	return step < top / 1e4 * 0.999 ? top : step;
}

// the digits that show the step: 10.0004 MHz at 100 Hz
static QString stepValue(double v, double step, const QString &unit)
{
	const int d = int(std::floor(std::log10(v)) - std::floor(std::log10(step))) + 1;

	return lcEng(v, unit, std::max(3, d)) + "\nby " + lcEng(step, unit);
}

void Scope::demodMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "DEMODULATION";
	m[0].title = "demodulate";
	m[0].items = QStringList{ "Off", "On" };
	m[0].sel = dmOn ? 1 : 0;
	m[0].press = [this] { setDemod(!dmOn); };
	m[1].title = "source";
	m[1].value = QString("Channel %1").arg(dmSrc + 1);
	m[1].press = [this] {
		dmSrc = (dmSrc + 1) % UI_CHANNELS;
		demodChanged();
	};
	m[2].title = "modulation";
	m[2].value = dm_name(dms.mod);
	m[2].press = [this] {
		dms.mod = static_cast<enum dm_mod>((dms.mod + 1) % DM_MODS);
		demodChanged();
	};
	m[3].title = "roll-off";
	m[3].value = QString::number(dms.alpha, 'f', 2);
	m[3].press = [this] {
		int k = 0;

		while (k < kRollOffCount && kRollOffs[k] <= dms.alpha + 1e-9)
			k++;
		dms.alpha = kRollOffs[k % kRollOffCount];
		demodChanged();
	};
	m[4].title = "find carrier";
	m[4].items = QStringList{ "Off", "On" };
	m[4].sel = dms.auto_fc ? 1 : 0;
	m[4].press = [this] {
		dms.auto_fc = !dms.auto_fc;
		demodChanged();
	};
	demodStepMenu(m[5], "carrier", dms.fc_hz, dmFcStep, "Hz", 1e9);
	demodStepMenu(m[6], "symbol rate", dms.rs_hz, dmRsStep, "Bd", 500e6);
}

// a value the menu knob sets in steps; a press: the next step down
void Scope::demodStepMenu(LcMenu &m, const char *title, double &v, double &step, const char *unit, double max)
{
	m.title = title;
	m.value = stepValue(v, step, unit);
	m.press = [&v, &step] { step = nextStep(v, step); };
	m.turn = [this, &v, &step, max](int d) {
		v = qBound(step, v + d * step, max);
		demodChanged();
	};
}

void Scope::setDemod(bool on)
{
	dmOn = on;
	dmPeriod = 0;
	demodChanged();
	if (!on)		// the time base the screen had
		ui_changed(u, UI_CHG_TIMEBASE, 0);
}

// a setting changed: the symbols kept are of the old one
void Scope::demodChanged()
{
	// the simulated transmitter follows, as the other settings: the carrier 0.04 % off, for "find carrier"
	wave_sim_mod(sim, dms.mod, dms.fc_hz * 1.0004, dms.rs_hz, dms.alpha, 0.2);
	dmTrail.clear();
	dmRes->n = 0;
	dmRes->err = nullptr;
	dmNote = "waiting for a record";
}

bool Scope::nextRequest(struct wave_req *req)
{
	return dmOn ? demodRequest(req) : ui_next_request(u, req);
}

// a full-rate record of the source: its sample period and length from the setup (dm_period, dm_record)
bool Scope::demodRequest(struct wave_req *req)
{
	const double p = dm_period(&dms, u->sample_min_ns * 1e-9);
	unsigned n;

	if (u->s.trig_mode == UI_TRIG_STOP)
		return false;
	if (p <= 0) {
		dmNote = QString("carrier + bandwidth above %1").arg(lcEng(1e9 / u->sample_min_ns / 2.5, "Hz"));
		return false;
	}
	n = dm_record(&dms, p, WAVE_POINTS_LONG);
	if (p != dmPeriod || n != dmPoints) {
		dmPeriod = p;
		dmPoints = n;
		sendTimebase(p * 1e9, n);
	}
	wave_req_init(req);
	req->flags = WAVE_REQ_FORCE;
	req->timeout_ms = 100;
	req->points = uint16_t(n);
	req->ch_mask = uint8_t(1u << dmSrc);
	req->trig_pct = 50;
	return true;
}

void Scope::demodFrame(const struct wave_hdr *h, const int8_t *data)
{
	const int c = dmSrc;
	QElapsedTimer t;
	unsigned clip = 0;

	// a frame from before the setup or time base changed: the next one
	if (!dmOn || !(h->status & (WAVE_ST_AUTO | WAVE_ST_TRIGGERED)) || !(h->ch_mask & (1u << c)) ||
	    h->points != dmPoints || std::fabs(h->sample_ns - dmPeriod * 1e9) > 1e-6 * h->sample_ns)
		return;
	data += size_t(wave_ch_count(uint8_t(h->ch_mask & ((1u << c) - 1)))) * h->points;
	const double cpd = h->ch[c].counts_per_div > 0 ? h->ch[c].counts_per_div : UI_COUNTS_PER_DIV;
	const double vdiv = h->ch[c].volts_per_div > 0 ? h->ch[c].volts_per_div : ui_vdiv(&u->s.ch[c]);

	dmVolts.resize(h->points);
	for (unsigned i = 0; i < h->points; i++) {
		dmVolts[i] = float(data[i] / cpd * vdiv);	// the offset goes with the mean
		clip += data[i] == INT8_MAX || data[i] == INT8_MIN;
	}
	t.start();
	dm_run(dmSt, &dms, dmVolts.data(), h->points, 1e9 / h->sample_ns, dmRes.get());
	dmMs = double(t.nsecsElapsed()) / 1e6;
	dmClip = clip;
	dmFrames++;
	if (dmRes->n == 0) {
		dmNote = QString::fromLatin1(dmRes->err != nullptr ? dmRes->err : "no symbols");
		return;
	}
	dmNote.clear();
	std::vector<float> v(2 * size_t(dmRes->n));
	for (unsigned i = 0; i < dmRes->n; i++) {
		v[2 * i] = dmRes->i[i];
		v[2 * i + 1] = dmRes->q[i];
	}
	dmTrail.push_back(std::move(v));
	while (dmTrail.size() > 8)
		dmTrail.pop_front();
}

// --- controls ---

void Scope::key(const QString &name)
{
	const QByteArray n = name.toLatin1();
	static const QStringList core = {
		"TRACE 1", "TRACE 2", "TRACE 3", "TRACE 4", "AUTO", "NORM", "SNGL", "STOP", "FIND", "ZERO", "VAR",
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
	} else if (name == "MATH SETUP") {
		grp = G_MATH;
	} else if (name == "UTILITIES") {
		grp = G_UTIL;
	} else if (name.startsWith("ZOOM TRACE ") || name == "SELECT A B C D" || name == "RESET" ||
	    name == "CLEAR SWEEP") {
		traceKey(name);
	} else if (name == "RETURN") {	// one level up
		grp = grp == G_REDEFINE || grp == G_DEMOD ? G_MATH : grp == G_CALBNC ? G_UTIL : G_NONE;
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
	if (off != OFF_NONE)
		return;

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
