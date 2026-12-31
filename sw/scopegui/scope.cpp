#include "scope.h"
#include "gamma.h"
#include "panelboard.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QSettings>
#include <algorithm>
#include <cmath>
#include <cstring>

// The menu knobs work the menus beside MENU 6 (the upper knob) and MENU 7 (the lower one): lines on the LC panel
// join each knob to its key.
static const int knobSlot[2] = { 5, 6 };

// POWER OFF: the countdown; the adapter's answer; the host's end, which ends this program first
// persistence: a frame's sweeps take the adapter about kBurstMs, and this processor kBurstLoadMs
static const int kBurstMs = 20;
static const double kBurstLoadMs = 10;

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

// the same for a spectrum's Hz/div, with 2.5: the 2 ms/div and the like would fill only half of the screen
static double ceilHz(double v)
{
	const double c = ceil125(v);

	return v <= c / 2 * 1.000001 ? c / 2 : c;		// only 5 can be halved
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

// Screen Setup, in %: with less brightness the menus could not be read any more to turn it up again
static const char kLightFile[] = "/var/lib/scopegui/screen.ini";
static const int kBrightMin = 20, kBright = 100, kContrast = 50;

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
	ui_auto_stop(u);
	u->have_frame = false;
	seqSent.clear();
	stAbout.clear();
	stAboutOut = stAboutNone = false;
	stAsked.invalidate();
	stSeq = {};
	stShots.clear();
	probeOut = false;
	for (QString &n : probeName)
		n.clear();
	if (up) {
		adapter = "adapter " + adapterHost;
		stLink.since = QDateTime::currentDateTime();
		stLink.ups++;
		applyAll();		// every setting to the adapter
		sendRecal();
	} else {
		adapter = "adapter " + adapterHost + ": " + why;
		stLink.why = why;
	}
	qInfo().noquote() << adapter;
	emit changed();
}

void Scope::adapterFrame(const QByteArray &f)
{
	const auto *h = reinterpret_cast<const struct wave_hdr *>(f.constData());
	const bool demod = reqDemod;
	const FrameAsk ask = reqAsk;
	const uint32_t fresh = u->fresh;
	QString st = "adapter " + adapterHost;

	if (off >= OFF_ADAPTER)
		return;
	stRate.bytes += quint64(f.size());
	stRate.waitMs += double(reqAge.nsecsElapsed()) * 1e-6;
	stRate.waits++;
	frontEnd(h, ask);
	// the next record comes in while this one is demodulated, or its sweeps go into the maps
	if (!ui_auto_running(u) && (demod || (wave_sweeps(h) > 1 && u->s.trig_mode != UI_TRIG_SINGLE)))
		requestNext();
	deliverFrame(h, reinterpret_cast<const int8_t *>(f.constData() + sizeof(struct wave_hdr)), demod, ask);
	// persistence shows every sweep, also those between two redraws: the next one at once
	if (ps.on && u->fresh != fresh && !ui_rolling(u))
		requestNext();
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

// the probes that were put on or taken off, and an input that the adapter took off 50 ohm
void Scope::frontEnd(const struct wave_hdr *h, const FrameAsk &ask)
{
	float was[UI_CHANNELS];

	for (int i = 0; i < UI_CHANNELS; i++) {
		was[i] = u->s.ch[i].probe;
		const unsigned f = h->ch[i].flags;
		const bool bus = (f & WAVE_CH_PROBE) && WAVE_CH_PROBE_CODE(f) == WAVE_PR_BUS;

		if (!(h->ch[i].counts_per_div > 0))
			continue;
		if (!bus && !probeName[i].isEmpty())
			notice(QString("channel %1: %2 removed").arg(i + 1).arg(probeName[i]));
		if (!bus)
			probeName[i].clear();
		probeAsk[i] = bus && probeName[i].isEmpty();
	}
	if (!probeOut && std::find(probeAsk, probeAsk + UI_CHANNELS, true) != probeAsk + UI_CHANNELS) {
		probeOut = true;
		wl.ask("probe584");
	}
	const unsigned grounded = ui_front_end(u, h, ask.settled && std::memcmp(&u->s, &ask.settings, sizeof(u->s)) == 0);
	for (int i = 0; i < UI_CHANNELS; i++) {
		if (u->s.ch[i].probe != was[i] && probeName[i].isEmpty())
			notice(u->s.ch[i].probe > 0 ? QString("channel %1: probe x%2").arg(i + 1).arg(double(u->s.ch[i].probe)) :
			    QString("channel %1: probe removed").arg(i + 1));
		if (grounded & (1u << i)) {
			notice(QString("channel %1: OVERLOAD at 50\u03a9, input grounded").arg(i + 1));
			qWarning("overload: channel %d grounded", i + 1);
		}
	}
	if (grounded & (1u << UI_SRC_EXT)) {
		notice("external trigger input: OVERLOAD at 50\u03a9, now 1M\u03a9");
		qWarning("overload: EXT to 1 Mohm");
	}
}

// true: the answer to frontEnd()'s question, a line for each ProBus probe:
// "probe <n> <name> <serial> <x> <highest V/div at the BNC> <dc|dc,ac> <offset> <its limit, V at the tip>", or "probe <n> <name>" for one the adapter cannot set
bool Scope::probeAnswer(const QString &line, int rc, const QString &output)
{
	if (line != "probe584")
		return false;
	probeOut = false;
	if (rc != 0) {			// firmware from before it: asked once, not with every frame
		for (int i = 0; i < UI_CHANNELS; i++)
			if (probeAsk[i])
				probeName[i] = "ProBus";
		return true;
	}
	for (const QString &l : output.split('\n', Qt::SkipEmptyParts)) {
		const QStringList f = l.split(' ', Qt::SkipEmptyParts);
		const int ch = f.size() >= 3 && f[0] == "probe" ? f[1].toInt() - 1 : -1;

		if (ch < 0 || ch >= UI_CHANNELS || !probeAsk[ch])
			continue;
		probeAsk[ch] = false;
		probeName[ch] = f[2] == "-" ? "ProBus" : f[2];
		struct ui_fet fet = {};
		if (f.size() >= 7) {
			fet.atten = f[4].toFloat();
			fet.vdiv_max = f[5].toFloat();
			fet.ac = f[6].split(',').contains("ac");
			fet.on = fet.atten > 0;
			fet.offset_max = fet.on && f.size() >= 9 ? f[8].toFloat() / fet.atten : 0;
		}
		ui_fet_set(u, ch, &fet);
		notice(QString("channel %1: %2").arg(ch + 1).arg(probeName[ch]) +
		    (fet.on ? QString(" x%1").arg(double(fet.atten)) : ", not supported"));
	}
	emit changed();
	return true;
}

// a request to the adapter when none is out
void Scope::requestNext()
{
	struct wave_req req;

	if (wl.isConnected() && !wl.waiting() && !statusWantsTimes() && nextRequest(&req)) {
		reqDemod = dmOn;
		wl.request(req);
		reqAge.start();
		// the record and the post-trigger delay come after the trigger
		reqLimitMs = req.timeout_ms + 3000 + qint64((2 * 10 + u->s.delay_div) * ui_tdiv_s(u) * 1000);
	}
}

// a frame to the demodulator or to the ui core, as its request was; of a burst every sweep, the parameters are the last one's
void Scope::deliverFrame(const struct wave_hdr *h, const int8_t *d, bool demod, const FrameAsk &ask)
{
	const unsigned n = wave_sweeps(h);
	QElapsedTimer took;

	fpsFrames++;
	if (demod) {
		stRate.sweeps++;
		demodFrame(h, d);
		return;
	}
	const uint32_t before = u->fresh;
	const bool autoSetup = ui_auto_running(u);
	took.start();
	for (unsigned k = 0; k < n; k++) {
		const uint32_t fresh = u->fresh;
		struct wave_hdr one;
		const int8_t *points = wave_sweep(h, d, k, &one);

		ui_frame(u, &one, points);
		// without new data (no trigger yet, a sequence on its way) nothing counts the old again
		if (u->fresh == fresh)
			continue;
		frameAsk = ask;
		frameAsk.settled &= std::memcmp(&u->s, &ask.settings, sizeof(u->s)) == 0;
		runMath();
		if (k + 1 == n)
			measure(true);
		persistAdd();
	}
	if (autoSetup && !ui_auto_running(u)) {		// what it found
		const struct ui_channel &c = u->s.ch[ui_src_shown(u) ? u->s.trig_src : u->active_ch];

		qInfo("%s; %g V/div %+.2f, %g s/div, level %+.2f %s; %d frames, %.2f s", u->message, ui_vdiv(&c), double(c.offset_div),
		    ui_tdiv_s(u), double(UI_SRC(u->s).level_div), UI_SRC(u->s).slope ? "falling" : "rising", u->as.frames,
		    double(autoAge.elapsed()) / 1000);
		takeCoreNotice();
	}
	if (u->fresh != before)
		statusFrame(n, ask.again);
	if (n > 1)
		sweepMs += (double(took.nsecsElapsed()) * 1e-6 / n - sweepMs) / 4;
}

void Scope::adapterDone(const QString &line, int rc, const QString &output)
{
	// AUTO SETUP waits for its settings, not for the next tick
	if (ui_auto_running(u) && off < OFF_ADAPTER)
		requestNext();
	if (off == OFF_ADAPTER && line.startsWith("poweroff arm")) {
		if (rc != 0)
			qWarning().noquote() << QString("adapter: %1: rc %2: %3").arg(line).arg(rc).arg(output.trimmed());
		powerOffHost(rc == 0);
		return;
	}
	if (probeAnswer(line, rc, output) || statusAnswer(line, rc, output) || rc == 0)
		return;
	const QString why = output.trimmed().section('\n', -1);

	qWarning().noquote() << QString("adapter: %1: rc %2: %3").arg(line).arg(rc).arg(output.trimmed());
	stLink.failed++;
	stLink.error = line.section(' ', 0, 0) + ": " + (why.isEmpty() ? QString("rc %1").arg(rc) : why);
	notice(stLink.error);
	emit changed();
}

// the ui core's settings: always to the simulator, and as the LC584's shell commands while connected
void Scope::hostVert(void *ctx, int ch, const struct ui_channel *c)
{
	static const char *const bwl[] = { "full", "200m", "25m" };
	static const char *const cpl[] = { "dc", "ac", "gnd", "dc50" };	// WAVE_CPL_*
	auto *s = static_cast<Scope *>(ctx);
	const QString n = QString::number(ch + 1);

	wave_sim_vert(s->sim, ch, c);
	if (s->live)
		s->wl.command(QString("vert %1 %2 %3 %4 %5").arg(n, c->var_vdiv > 0 ?
		    QString::number(c->var_vdiv, 'g', 4) : QString(ui_range_names[c->range]),
		    cpl[c->coupling & 3]).arg(c->offset_div, 0, 'f', 2)
		    .arg(bwl[c->bwl >= 0 && c->bwl <= 2 ? c->bwl : 0]), "vert" + n);
}

// at every connection too: the adapter may have another screen's setting
void Scope::sendRecal()
{
	if (live)
		wl.command(recal ? "zero584 auto on" : "zero584 auto off", "recal");
}

// before each time base; the adapter hears of it only when it changes, so that one without seq584 has no errors
void Scope::hostSequence(void *ctx, int count, double auto_s)
{
	auto *s = static_cast<Scope *>(ctx);
	const QString c = count != 0 ? QString("seq584 %1 %2").arg(count).arg(std::llround(auto_s * 1000)) : QString();

	wave_sim_sequence(s->sim, count, auto_s);
	if (!s->live || c == s->seqSent)
		return;
	s->wl.command(c.isEmpty() ? "seq584 off" : c, "seq");
	s->seqSent = c;
}

// demodulating, the demodulator owns the time base: the core's push sends the demodulator's again instead
void Scope::hostTimebase(void *ctx, double sample_ns, uint32_t rec_points)
{
	auto *s = static_cast<Scope *>(ctx);

	if (s->dmOn)
		s->dmPeriod = 0;
	else
		s->sendTimebase(sample_ns, rec_points, true);
}

// exact: the screen's rate and record as they are, and the post-trigger delay; else the adapter picks the rate
void Scope::sendTimebase(double sample_ns, uint32_t rec_points, bool exact)
{
	const double delay = exact ? u->s.delay_div * ui_tdiv_s(u) : 0;

	wave_sim_timebase(sim, sample_ns, rec_points);
	// the demodulator's records (not exact) are of four inputs
	const unsigned in = exact ? ui_inputs(u) : 0xf;
	QString inputs;

	for (int i = 0; i < UI_CHANNELS; i++)
		if (in & (1u << i))
			inputs += QChar('1' + i);
	sim->delay_s = delay;
	sim->inputs = uint8_t(in);
	if (live)
		wl.command(QString("tb584 %1 %2%3").arg(sample_ns, 0, 'g', 9).arg(rec_points)
			   .arg(exact ? QString(" exact %1 %2").arg(std::llround(delay * 1e9 / sample_ns))
			   .arg(inputs + (ui_ris_bins(u) != 0 ? " ris" : "")) : ""), "tb");
}

// the adapter takes a channel's trigger levels in divisions and the external input's in volts
static double levelUnit(const struct ui *u)
{
	return ui_src_shown(u) ? 1 : ui_src_vdiv(u);
}

void Scope::hostExt50(void *ctx, bool on)
{
	auto *s = static_cast<Scope *>(ctx);

	if (s->live)
		s->wl.command(on ? "trig584 ext50 on" : "trig584 ext50 off", "ext50");
}

void Scope::hostSmart(void *ctx, int type, double lt_s, double gt_s)
{
	static const char *const names[] = { "edge", "width", "interval", "dropout", "runt", "slew" };
	auto *s = static_cast<Scope *>(ctx);
	QString t = QString("trig584 ") + names[type];

	wave_sim_smart(s->sim, type, lt_s, gt_s);
	wave_sim_upper(s->sim, UI_SRC(s->u->s).upper_div);
	if (s->live && type >= UI_TRIG_RUNT)
		s->wl.command(QString("trig584 upper %1").arg(double(UI_SRC(s->u->s).upper_div) * levelUnit(s->u), 0, 'f', 3), "upper");
	if (lt_s > 0)
		t += QString(" lt %1").arg(lt_s * 1e9, 0, 'f', 2);
	if (gt_s > 0)
		t += QString(" gt %1").arg(gt_s * 1e9, 0, 'f', 2);
	if (s->live)
		s->wl.command(t, "smart");
}

void Scope::hostHoldoff(void *ctx, double hold_s, int events)
{
	auto *s = static_cast<Scope *>(ctx);

	wave_sim_holdoff(s->sim, hold_s, events);
	if (s->live)
		s->wl.command("trig584 holdoff " + (events > 0 ? QString("events %1").arg(events) :
		    hold_s > 0 ? QString("time %1").arg(hold_s * 1e9, 0, 'f', 2) : QString("off")), "hold");
}

void Scope::hostTrigger(void *ctx, int src, int slope, int cpl, float level_div)
{
	static const char *const names[] = { "dc", "ac", "lfrej", "hfrej", "hf" }, *const slopes[] = { "pos", "neg", "win" };
	auto *s = static_cast<Scope *>(ctx);

	static const char *const srcs[] = { "1", "2", "3", "4", "ext", "ext5", "line" };	// UI_SRC_*
	const float window = UI_SRC(s->u->s).window_div;
	const double unit = levelUnit(s->u);

	wave_sim_window(s->sim, window);
	wave_sim_trigger(s->sim, src, slope, cpl, level_div);
	if (!s->live)
		return;
	QString t = QString("trig584 %1 %2").arg(srcs[src], slopes[slope]);

	if (src != UI_SRC_LINE)
		t += QString(" %1 %2").arg(level_div * unit, 0, 'f', 3).arg(names[cpl]);
	if (slope == UI_SLOPE_WINDOW)
		t += QString(" %1").arg(window * unit, 0, 'f', 3);
	s->wl.command(t, "trig");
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

// The channels of the frame in volts, at their times from the trigger
void Scope::channelWaves()
{
	const struct wave_hdr &h = u->hdr;
	const double dt = ui_point_ns(u) * 1e-9;
	const double tp = ui_trace_tp(u);

	for (int c = 0; c < WM_CHANNELS; c++) {
		struct wm_wave &w = chw[c];
		const double cpd = h.ch[c].counts_per_div > 0 ? h.ch[c].counts_per_div : UI_COUNTS_PER_DIV;
		double vdiv, off;

		frameScale(c, &vdiv, &off);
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
}

// is there another frame to come?
bool Scope::nextComes() const
{
	return u->s.trig_mode != UI_TRIG_STOP && !(u->s.trig_mode == UI_TRIG_SINGLE && u->single_done);
}

// The acquisition's settings are those of `then`. The trigger mode may differ: a stop keeps what has been accumulated, also
// when a frame was on its way, and a start goes on with it.
bool Scope::sameAcquisition(const struct ui_settings &then) const
{
	struct ui_settings now = u->s;

	now.trig_mode = then.trig_mode;
	return std::memcmp(&now, &then, sizeof(now)) == 0;
}

// The shown traces from the channels. The accumulations (averages, extrema, statistics) start again when an
// acquisition setting changes, as CLEAR SWEEPS does.
void Scope::runMath()
{
	const double tdiv = ui_tdiv_s(u);
	bool any = false;

	for (int k = 0; k < WM_TRACES; k++)
		any |= wm.show[k];
	if ((!any && ms.top != MeasSetup::PARAMS) || !u->have_frame || u->hdr.points == 0)
		return;
	if (!sameAcquisition(mathSettings)) {
		wm_clear(&wm);
		measClear();
		mathSettings = u->s;
	}
	channelWaves();
	if (!any)
		return;
	wm.x_left = -ui_trig_div(u) * tdiv;
	wm.x_span = 10 * tdiv;
	wm.skip = !frameAsk.settled && nextComes();	// from before a setting changed, perhaps: the averages go without it
	wm_eval(&wm, chw);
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
		base = ceilHz(o.n * o.dx / 10);
		*xdiv = base / f;
		*left = v.xoff * base;
	} else {		// time: the main time base, the trigger where the screen has it; the zoom about the centre
		base = ui_tdiv_s(u);
		*xdiv = base / f;
		*left = (5 - ui_trig_div(u)) * base + v.xoff * base - 5 * *xdiv;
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
		measClear();
		persistClear();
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
	m[1].value = lcCoupling(c.coupling, true) + (ui_atten(&c) != 1 ? QString("\n%1 x%2").arg(u->fet[ch].on ? probeName[ch] : "probe").arg(ui_atten(&c)) : "");
	m[1].press = [this] { grp = G_COUPLING; };
	m[1].more = true;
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

// The original's COUPLING menu (operator's manual, chapter 5). Its list has Grounded between any two of the others.
void Scope::couplingMenus(LcGroup &g)
{
	static const int order[] = { WAVE_CPL_DC50, WAVE_CPL_GND, WAVE_CPL_DC1M, WAVE_CPL_GND, WAVE_CPL_AC1M };
	static const int limits[] = { WAVE_BWL_FULL, WAVE_BWL_25M, WAVE_BWL_200M };
	const int ch = u->active_ch;
	struct ui_channel &c = u->s.ch[ch];
	// a FET probe has its own: no 50 ohm, and AC with some
	const int first = u->fet[ch].on ? 2 : 0, last = u->fet[ch].on && !u->fet[ch].ac ? 3 : 4;
	LcMenu *m = g.slot;
	int &at = cplAt[ch];

	if (order[at] != c.coupling || at < first || at > last)	// set elsewhere: an overload, a preset, another probe
		at = int(std::find(order + first, order + last + 1, c.coupling) - order);
	const auto go = [this, ch, &at, first, last](int d) {
		return [this, ch, &at, d, first, last] {
			const int to = std::clamp(at + d, first, last);

			if (to != at)
				ui_coupling_set(u, ch, order[at = to]);
		};
	};
	g.name = QString("CHANNEL %1").arg(ch + 1);
	m[0].title = "Coupling";
	m[0].list = true;
	m[0].items = QStringList{ "DC 50\u03a9", "Grounded", "DC 1M\u03a9", "Grounded", "AC 1M\u03a9" }.mid(first, last - first + 1);
	m[0].sel = at - first;
	m[0].press = go(-1);
	m[1].press = go(1);
	m[2].title = "V/div Offset";
	m[2].items = QStringList{ "NORMAL", "ECL", "TTL" };
	m[2].sel = ui_preset(u, ch);
	m[2].press = [this, ch] { ui_preset_next(u, ch); };
	m[3].title = "BWL";
	m[3].items = QStringList{ "OFF", "25MHz", "200MHz" };
	const int lim = int(std::find(limits, limits + 3, c.bwl) - limits) % 3;
	m[3].sel = lim;
	m[3].press = [this, &c, ch, lim] {
		c.bwl = limits[(lim + 1) % 3];
		ui_changed(u, UI_CHG_VERT | (ch == u->s.trig_src ? UI_CHG_TRIGGER : 0), ch);
	};
	if (c.probe > 0) {
		m[5].title = "Probe sensed";
		m[5].value = (u->fet[ch].on ? probeName[ch] + " " : QString()) + QString("x%1").arg(double(c.probe));
		return;
	}
	// five lines of the attenuations, with the present one in the middle where there are enough
	const int now = int(std::find(ui_attens, ui_attens + UI_ATTENS, float(ui_atten(&c))) - ui_attens);
	const int top = std::clamp(now - 2, 0, UI_ATTENS - 5);
	m[5].title = "Probe Atten";
	m[5].list = true;
	for (int i = top; i < top + 5; i++)
		m[5].items << QString("x%1").arg(double(ui_attens[i]));
	m[5].sel = now - top;
	m[5].press = [this, ch] { ui_atten_step(u, ch, -1); };
	m[6].press = [this, ch] { ui_atten_step(u, ch, 1); };
	m[5].turn = [this, ch](int d) { ui_atten_step(u, ch, d); };
}

void Scope::triggerMenus(LcGroup &g)
{
	struct ui_settings &s = u->s;
	const QString src = ui_src_names[s.trig_src];
	const bool ext = s.trig_src == UI_SRC_EXT || s.trig_src == UI_SRC_EXT5, mains = s.trig_src == UI_SRC_LINE;
	LcMenu *m = g.slot;

	g.name = "TRIGGER SETUP";
	m[0].title = "type";
	m[0].items = QStringList{ "Edge", "Glitch", "Interval", "Dropout", "Runt", "Slew Rate" };
	m[0].sel = s.trig_type;
	m[0].press = [this, &s] { ui_trig_type_set(u, (s.trig_type + 1) % UI_TRIG_TYPES); };
	m[1].title = "trigger on";
	for (int k = 0; k < ui_trig_srcs(u); k++)
		m[1].items << ui_src_names[k];
	m[1].sel = s.trig_src;
	m[1].press = [this] { ui_trig_src_next(u); };
	if (!mains) {
		m[2].title = (ext ? "Cplg " : "coupling ") + src;
		m[2].items = QStringList{ "DC", "AC", "LFREJ", "HFREJ", "HF" }.mid(0, ui_trig_cpls(u));
		m[2].sel = ui_trig_cpl(u);
		m[2].press = [this] { ui_trig_cpl_next(u); };
	}
	if (ext) {			// in the place of the mode, which has keys of its own
		m[4].title = "External";
		m[4].items = QStringList{ "DC 1M\u03a9", "DC 50\u03a9" };
		m[4].sel = s.ext50;
		m[4].press = [this, &s] { ui_ext50_set(u, !s.ext50); };
	}
	m[3].title = "slope " + src;
	m[3].items = QStringList{ "Pos", "Neg", "Window" }.mid(0, ui_slopes(u));
	m[3].sel = UI_SRC(s).slope;
	m[3].press = [this] { ui_slope_next(u); };
	if (const struct ui_limits *q = ui_limits(u)) {
		// the manual's SMART TRIGGER menus for Glitch, Interval and Dropout; the level and the mode have keys of their own
		const bool runt = s.trig_type == UI_TRIG_RUNT, slew = s.trig_type == UI_TRIG_SLEW, width = s.trig_type == UI_TRIG_WIDTH;

		if (s.trig_type == UI_TRIG_DROPOUT) {
			m[3].title = "after last";
			m[3].items = QStringList{ "Pos edge", "Neg edge" };
			m[5].title = "no edge for";
			m[5].value = lcEng(q->gt_s, "s");
			m[5].turn = [this](int d) { ui_limit_turn(u, true, d); };
			return;
		}
		if (ui_two_levels(u)) {
			m[3].title = "with";
			m[3].items = slew ? QStringList{ "dV", "dT", "Slope" } : QStringList{ "Level", "Width", "Edge" };
			m[3].sel = trigWith;
			m[3].press = [this] { trigWith = (trigWith + 1) % 3; };
			if (trigWith == 0) {
				m[5].title = "upper level";
				m[5].value = lcEng(ui_level_volts(u, UI_SRC(s).upper_div), "V");
				m[5].turn = [this](int d) { ui_upper_turn(u, d); };
				m[6].title = "lower level";
				m[6].value = lcEng(ui_level_volts(u, UI_SRC(s).level_div), "V");
				m[6].turn = [this](int d) { ui_knob(u, "LEVEL", d); };
				return;
			}
			if (trigWith == 2) {
				m[5].title = slew ? "with slope" : "at end of";
				m[5].items = slew ? QStringList{ "Positive", "Negative" } : QStringList{ "Pos runt", "Neg runt" };
				m[5].sel = UI_SRC(s).slope;
				m[5].press = [this] { ui_slope_next(u); };
				return;
			}
		} else {
			m[3].title = width ? "at end of" : "between";
			m[3].items = width ? QStringList{ "Pos pulse", "Neg pulse" } : QStringList{ "Pos edges", "Neg edges" };
		}
		for (int k = 0; k < 2; k++) {
			LcMenu &l = m[5 + k];

			l.title = QString(k == 0 ? "" : q->lt_on ? (q->lt_s > q->gt_s ? "& " : "OR ") : "") +
			    (slew ? "dT " : runt ? "runt " : width ? "width " : "interval ") + (k == 0 ? "\u2264" : "\u2265");
			l.items = QStringList{ "Off", "On" };
			l.sel = k == 0 ? q->lt_on : q->gt_on;
			l.value = lcEng(k == 0 ? q->lt_s : q->gt_s, "s");
			l.press = [this, k] { ui_limit_press(u, k == 1); };
			l.turn = [this, k](int d) { ui_limit_turn(u, k == 1, d); };
		}
		return;
	}
	if (ui_window(u)) {	// the level has its knob
		m[5].title = "window size";
		m[5].value = windowText();
		m[5].turn = [this](int d) { ui_window_turn(u, d); };
		m[5].press = [this] { ui_window_turn(u, -1000); };	// the smallest, as the original
	} else if (!mains) {		// the line triggers where it crosses zero
		m[5].title = "level";
		m[5].value = lcEng(ui_level_volts(u, UI_SRC(s).level_div), "V");
		m[5].turn = [this](int d) { ui_knob(u, "LEVEL", d); };
		m[5].press = [this, &s] {
			UI_SRC(s).level_div = 0;
			ui_changed(u, UI_CHG_TRIGGER, 0);
		};
	}
	if (!ext) {
		m[4].title = "mode";
		m[4].items = QStringList{ "Auto", "Norm", "Single", "Stop" };
		m[4].sel = s.trig_mode;
		m[4].press = [this, &s] { ui_key(u, kTrigModes[(s.trig_mode + 1) % 4]); };
	}
	m[6].title = "holdoff";
	m[6].items = QStringList{ "Off", "Time", "Evts" };
	m[6].sel = ui_hold(u);
	m[6].value = holdText();
	m[6].press = [this] { ui_hold_next(u); };
	m[6].turn = [this](int d) { ui_hold_turn(u, d); };
}

// a window's size, "± 148 mV"; empty with the other slopes
QString Scope::windowText() const
{
	return ui_window(u) ? "\u00b1 " + lcEng(double(UI_SRC(u->s).window_div) * ui_src_vdiv(u), "V") : QString();
}

QString Scope::holdText() const
{
	return ui_hold(u) == UI_HOLD_TIME ? lcEng(u->s.hold_s, "s") : ui_hold(u) == UI_HOLD_EVENTS ? QString("%1 evts").arg(u->s.hold_n) :
	    QString();
}

QString Scope::smartText() const
{
	const struct ui_settings &s = u->s;

	if (!u->smart_ok || s.trig_type == UI_TRIG_EDGE)
		return holdText().isEmpty() ? QString() : "H'off " + holdText();
	const struct ui_limits &q = s.lim[s.trig_type - 1];
	QString t = s.trig_type == UI_TRIG_WIDTH ? "width" : s.trig_type == UI_TRIG_INTERVAL ? "interval" :
	    s.trig_type == UI_TRIG_DROPOUT ? "dropout" :
	    QString(s.trig_type == UI_TRIG_RUNT ? "runt to " : "slew to ") + lcEng(ui_level_volts(u, UI_SRC(s).upper_div), "V");

	if (q.lt_on)
		t += " \u2264 " + lcEng(q.lt_s, "s");
	if (q.gt_on)
		t += QString(q.lt_on ? q.lt_s > q.gt_s ? " &" : " or" : "") + " \u2265 " + lcEng(q.gt_s, "s");
	return t;
}

// The manual's TIMEBASE menus for the LC564 and LC584 (chapter 7): sampling, sample clock, channel use, sequence and
// "record up to"; between them what is acquired. What the adapter cannot do yet says so.
void Scope::timebaseMenus(LcGroup &g)
{
	LcMenu *m = g.slot;
	double sample_ns;
	uint32_t rec;
	const auto later = [this](const char *what) {
		return [this, what] { notice(QString(what) + ": not available yet"); };
	};

	ui_timebase(u, &sample_ns, &rec);
	g.name = "TIMEBASE";
	m[0].title = "Sampling";
	m[0].items = QStringList{ "Single Shot", "RIS" };
	m[0].sel = u->s.ris ? 1 : 0;
	m[0].press = [this] { ui_ris_set(u, !u->s.ris); };
	if (u->s.seq)			// Sequence is always Single Shot
		m[0] = LcMenu();
	m[1].title = "Sample Clock";
	m[1].items = QStringList{ "Internal", "External" };
	m[1].sel = 0;
	m[1].press = later("External clock");
	m[2].title = "Channel Use";
	m[2].items = QStringList{ "4", "2", "1", "Automatic" };
	m[2].sel = u->s.chan_use;
	m[2].press = [this] {
		u->s.chan_use = (u->s.chan_use + 1) % 4;
		ui_changed(u, UI_CHG_TIMEBASE, 0);
	};
	m[3].title = "Peak Detect";	// the manual has it on other models, under Channel Use
	m[3].items = QStringList{ "Off", "On" };
	m[3].sel = u->peak ? 1 : 0;
	m[3].press = [this] { u->peak = !u->peak; };
	m[4].title = "for " + lcEng(10 * ui_tdiv_s(u), "s");
	m[4].value = lcEng(std::round(ui_samples(u)), "pts") + "\n" + lcEng(1e9 / sample_ns, "S/s");
	m[5].title = "Sequence";
	m[5].items = QStringList{ "Off", "On" };
	m[5].sel = u->s.seq ? 1 : 0;
	m[5].press = [this] { ui_seq_set(u, !u->s.seq, u->s.seq_count); };
	if (u->s.seq) {
		m[3] = LcMenu();
		m[3].action = "SELECT SEGMENT";
		m[3].press = [this] { grp = G_SEGMENT; };
		m[3].more = true;
		m[5].value = QString("%1 segments").arg(u->s.seq_count);
		m[5].turn = [this](int d) { ui_seq_step(u, d); };
	}
	m[6].title = u->s.seq ? "Max segment" : "Record up to";
	m[6].value = lcEng(ui_record(u), "samples");
	m[6].turn = [this](int d) { ui_record_step(u, d); };
	m[6].press = [this] {
		ui_record_step(u, ui_records[u->s.rec] >= ui_record_max(u) ? -UI_RECORDS : 1);
	};
}

// what the grid shows of a sequence, and so what the traces A-D work on
void Scope::segmentMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "SEGMENTS";
	m[5].title = "Selected";
	m[5].items = QStringList{ "Segment", "All" };
	m[5].sel = u->seq_view != 0 ? 0 : 1;
	m[5].press = [this] {
		ui_seq_show(u, u->seq_view != 0 ? 0 : segment);
	};
	if (u->seq_view != 0)
		segment = u->seq_view;
	m[6].title = "Segment";
	m[6].value = QString::number(segment);
	m[6].turn = [this](int d) {
		ui_seq_show(u, std::max(1, segment + d));
		segment = std::max(1, u->seq_view);
	};
}

void Scope::specialMenus(LcGroup &g)
{
	static const double t[] = { 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000 };
	LcMenu *m = g.slot;

	g.name = "SPECIAL MODES";
	// OM 12-19, Channels: the adapter finds the inputs' zeros again when the scope warms up or cools down
	m[0].title = "Auto Recal";
	m[0].items = QStringList{ "On", "Off" };
	m[0].sel = recal ? 0 : 1;
	m[0].press = [this] {
		recal = !recal;
		sendRecal();
		notice(recal ? "automatic recalibration on: 0.1 s without acquisitions now and then" : "automatic recalibration off: the zeros may drift");
	};
	m[6].title = "AUTO sequence";
	m[6].value = "ends after\n" + lcEng(u->s.seq_auto_s, "s");
	m[6].turn = [this](int d) {
		int i = 0;

		while (i < int(std::size(t)) - 1 && t[i] < u->s.seq_auto_s * 0.999)
			i++;
		u->s.seq_auto_s = t[std::clamp(i + d, 0, int(std::size(t)) - 1)];
		ui_changed(u, UI_CHG_TIMEBASE, 0);
	};
}

void Scope::displayMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "DISPLAY SETUP";
	// the places of the operator's manual (ch. 11); no XY and no other grids yet
	persistMenu(m[1]);
	if (ps.on) {
		m[2].action = "Persistence\nSetup";
		m[2].press = [this] { grp = G_PERSIST; };
		m[2].more = true;
		saturationMenus(g);
	} else {
		m[2].title = "Dot Join";
		m[2].items = QStringList{ "OFF", "On" };
		m[2].sel = dotJoin;
		m[2].press = [this] { dotJoin = !dotJoin; };
		m[6].title = "Grid";
		m[6].value = QString("intensity\n%1 %").arg(gridPct);
		m[6].turn = [this](int d) { gridPct = qBound(0, gridPct + 5 * d, 100); };
	}
	m[3].title = "trace labels";
	m[3].items = QStringList{ "OFF", "On" };
	m[3].sel = traceLabels;
	m[3].press = [this] { traceLabels = !traceLabels; };
	m[4].action = "Screen\nSetup";
	m[4].press = [this] { grp = G_SCREEN; };
	m[4].more = true;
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
		g.slot[k].more = true;
	}
	g.slot[4].action = QString("DEMODULATION\n%1").arg(dmOn ? QString("%1 on %2").arg(dm_name(dms.mod))
	    .arg(dmSrc + 1) : QString("Off"));
	g.slot[4].press = [this] { grp = G_DEMOD; };
	g.slot[4].more = true;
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
	measAsk();
	// for persistence many sweeps a frame, but no more than leave this processor time for the screen
	u->burst = ps.on ? unsigned(std::clamp(kBurstLoadMs / sweepMs, 1.0, 255.0)) : 0;
	u->burst_ms = kBurstMs;
	u->busy = live && wl.commandsOut();
	if (!(dmOn ? demodRequest(req) : ui_next_request(u, req)))
		return false;
	const bool cross = req->flags & WAVE_REQ_CROSS;
	reqAsk = { (req->flags & WAVE_REQ_HIST) != 0, cross ? req->cross_mask : 0u, cross ? req->edge_mask : 0u,
		!live || !wl.commandsOut(), u->s, (req->flags & WAVE_REQ_SEQ) && req->roll_pos != 0 };
	return true;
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
		sendTimebase(p * 1e9, n, false);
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
	const double vdiv = (h->ch[c].volts_per_div > 0 ? double(h->ch[c].volts_per_div) : ui_vdiv_bnc(&u->s.ch[c])) *
	    ui_atten(&u->s.ch[c]);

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

// --- the panel port ---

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
