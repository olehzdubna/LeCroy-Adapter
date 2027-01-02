// The adapter: its frames and answers, what the next frame is asked for, and the ui core's settings as its commands (docs/20 §2, docs/12 §11).
#include "scope.h"

#include <QDebug>
#include <algorithm>
#include <cmath>
#include <cstring>

// persistence: a frame's sweeps take the adapter about kBurstMs, and this processor kBurstLoadMs
static const int kBurstMs = 20;
static const double kBurstLoadMs = 10;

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

// is there another frame to come?
bool Scope::nextComes() const
{
	return u->s.trig_mode != UI_TRIG_STOP && !(u->s.trig_mode == UI_TRIG_SINGLE && u->single_done);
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
