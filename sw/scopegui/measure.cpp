// CURSORS/MEASURE (docs/24): the cursors and the parameters of the traces, their menus and statistics. The parameters
// themselves are sw/math/wmeas.c; the drawing is in lcscreen.cpp.
#include "scope.h"

#include <algorithm>
#include <cmath>

namespace {

const enum wp_param kStd[2][MEAS_LINES] = {
	{ WP_PKPK, WP_MEAN, WP_SDEV, WP_RMS, WP_AMPL },
	{ WP_PERIOD, WP_WIDTH, WP_RISE, WP_FALL, WP_DELAY },
};
const struct {
	const char *name;
	unsigned mask;
} kCats[] = {
	{ "All", ~0u }, { "Amplitude", WP_CAT_AMPL }, { "Time", WP_CAT_TIME }, { "Cyclic", WP_CAT_CYCLIC },
	{ "Two traces", WP_CAT_TWO },
};
const double kHyst[] = { 0.5, 1, 2, 5 };

QString pname(enum wp_param p)
{
	return QString::fromUtf8(wp_infos[p].name);
}

QString divs(double d)
{
	return QString::number(d, 'f', 2) + " div";
}
}  // namespace

QString measText(double v, const char *unit, int digits)
{
	const QString un = QString::fromUtf8(unit);

	if (un.isEmpty())
		return QString::number(v, 'g', 6);
	if (un == "%" || un == "\u00b0")
		return QString::number(v, 'f', std::fabs(v) < 99.995 ? 2 : 1) + " " + un;
	return lcEng(v, un, digits);
}

QString measText(double v, const char *unit, int dec, int chars)
{
	static const char *const pre[] = { "p", "n", "\u00b5", "m", "", "k", "M", "G" };
	const QString un = QString::fromUtf8(unit);
	const double a = std::fabs(v);
	const bool plain = un == "%" || un == "\u00b0";
	int e = 0;

	if (dec == MEAS_NODEC || un.isEmpty() || !(a >= 1e-15))
		return measText(v, unit);
	if (!plain)
		e = std::clamp(int(std::floor(std::log10(a / 0.9995) / 3)), -4, 3);
	const double x = v / std::pow(10, 3 * e);
	const int before = std::max(int(std::floor(std::log10(std::fabs(x) / 0.9995))) + 1, 1);	// digits left of the point

	for (int n = 7; ; n--) {
		const int after = std::max(std::min(3 * e - dec, n - before), 4 - before);
		const QString t = QString::number(x, 'f', std::max(after, 0)) + " " + (plain ? QString() : QString::fromUtf8(pre[e + 4])) + un;

		if (n <= 4 || t.size() - 1 <= chars)
			return t;
	}
}

// --- a source as the screen has it ---

// the scale the channel's frame was taken with, at the tip of the probe that is chosen now: volts/div and the ground's place
void Scope::frameScale(int ch, double *vdiv, double *off) const
{
	const struct wave_ch &hc = u->hdr.ch[ch];
	const bool known = hc.volts_per_div > 0;

	*vdiv = (known ? double(hc.volts_per_div) : ui_vdiv_bnc(&u->s.ch[ch])) * ui_atten(&u->s.ch[ch]);
	*off = known ? hc.offset_div : u->s.ch[ch].offset_div;
}

bool Scope::sourceShown(int src) const
{
	return src < WM_CHANNELS ? u->s.ch[src].on && (ui_inputs(u) & (1u << src)) : wm.show[src - WM_CHANNELS];
}

QString Scope::sourceUnit(int src) const
{
	return src < WM_CHANNELS ? QString("V") : QString::fromLatin1(wm.out[src - WM_CHANNELS].unit);
}

void Scope::sourceAxis(int src, double *left, double *xdiv, bool *freq) const
{
	*freq = src >= WM_CHANNELS && wm.out[src - WM_CHANNELS].freq;
	if (src >= WM_CHANNELS) {
		traceAxis(src - WM_CHANNELS, left, xdiv);
	} else {
		*xdiv = ui_tdiv_s(u);
		*left = -ui_trig_div(u) * *xdiv;
	}
}

double Scope::sourceUnits(int src, double ydiv) const
{
	double vdiv, off;

	if (src >= WM_CHANNELS)
		return (ydiv - views[src - WM_CHANNELS].ypos) * views[src - WM_CHANNELS].ydiv;
	frameScale(src, &vdiv, &off);
	return (ydiv - off) * vdiv;
}

double Scope::sourceY(int src, double x, bool *onPoint) const
{
	const struct wave_hdr &h = u->hdr;
	double left, xdiv, p, perDiv, y;
	bool freq;

	*onPoint = false;
	if (src >= WM_CHANNELS) {
		const struct wm_wave &o = wm.out[src - WM_CHANNELS];
		const TraceView &v = views[src - WM_CHANNELS];

		if (!o.valid || !(o.dx > 0) || !(v.ydiv > 0))
			return NAN;
		sourceAxis(src, &left, &xdiv, &freq);
		p = (left + x * xdiv - o.x0) / o.dx;
		perDiv = xdiv / o.dx;
		y = wp_at(&o, left + x * xdiv) / v.ydiv + v.ypos;
	} else {
		const double cpd = h.ch[src].counts_per_div > 0 ? h.ch[src].counts_per_div : UI_COUNTS_PER_DIV;

		if (!u->have_frame || !(h.ch_mask & (1u << src)) || h.points < 2)
			return NAN;
		perDiv = ui_tdiv_s(u) * 1e9 / ui_point_ns(u);
		p = ui_trace_tp(u) + (x - ui_trig_div(u)) * perDiv;
		if (!(p >= 0) || p > h.points - 1)
			return NAN;
		const uint32_t i = std::min<uint32_t>(uint32_t(p), h.points - 2u);
		const double f = p - i;

		if (interpolated()) {		// on the curve the screen draws
			float fine[WM_INTERP_MAX + 1];
			const int k = std::min(int(f * WM_INTERP_MAX), WM_INTERP_MAX - 1);

			wm_interp(u->data[src], h.points, i, i + 1, WM_INTERP_MAX, fine);
			y = (fine[k] + (f * WM_INTERP_MAX - k) * double(fine[k + 1] - fine[k])) / cpd;
		} else {
			y = (u->data[src][i] + f * (u->data[src][i + 1] - u->data[src][i])) / cpd;
		}
	}
	*onPoint = std::fabs(p - std::round(p)) <= 0.006 * perDiv;	// as near as the knob can set it
	return y;
}

// few samples a division: sin(x)/x between them
bool Scope::interpolated() const
{
	const struct wave_hdr &h = u->hdr;

	return dotJoin && !(h.status & WAVE_ST_ROLL) && !((h.status & WAVE_ST_SEQ) && h.seg == 0) && h.points > 1 &&
	    ui_tdiv_s(u) * 1e9 / ui_point_ns(u) < 39;	// 10 ns/div and faster at 2 GS/s
}

ChannelGrid Scope::channelGrid() const
{
	const struct wave_hdr &h = u->hdr;
	ChannelGrid g;

	// the trigger at its sub-sample position (trig_pos), placed at trig_pct of the screen, as in sw/ui/ui.c; in
	// roll the newest point at the right edge (ui_trace_tp)
	g.step = ui_point_ns(u) / (ui_tdiv_s(u) * 1e9);
	g.x0 = ui_trig_div(u) - ui_trace_tp(u) * g.step;
	// few samples a division: sin(x)/x between them, 100 points a division or so, over the samples on the grid and
	// one either side; as dots only the samples themselves
	if (interpolated())
		g.up = unsigned(std::clamp(std::ceil(100 * g.step), 1.0, double(WM_INTERP_MAX)));
	g.i0 = std::clamp(int(std::floor(-g.x0 / g.step)) - 1, 0, std::max(0, h.points - 2));
	g.i1 = std::clamp(int(std::ceil((10 - g.x0) / g.step)) + 1, g.i0 + 1, std::max(g.i0 + 1, h.points - 1));
	return g;
}

// --- the parameters ---

int Scope::measTrace() const
{
	if (sourceShown(ms.trace))
		return ms.trace;
	for (int s = 0; s < WM_SOURCES; s++)
		if (sourceShown(s))
			return s;
	return ms.trace;
}

struct wp_def Scope::measDef(int line) const
{
	struct wp_def d;

	if (ms.pmode == MeasSetup::CUSTOM)
		return ms.custom[line];
	wp_default(&d, kStd[ms.pmode][line]);
	d.src = measTrace();
	return d;
}

// the channels the custom parameters take: the frames must hold them, shown or not
unsigned Scope::measChannels() const
{
	unsigned m = 0;

	if (ms.top != MeasSetup::PARAMS || ms.pmode != MeasSetup::CUSTOM)
		return 0;
	for (const struct wp_def &d : ms.custom) {
		if (d.param == WP_NONE)
			continue;
		if (d.src < WM_CHANNELS)
			m |= 1u << d.src;
		if ((wp_infos[d.param].cat & WP_CAT_TWO) && d.src2 < WM_CHANNELS)
			m |= 1u << d.src2;
	}
	return m;
}

// the channels whose 50 % crossings the parameters on the screen use: a search of the record that takes some ms
unsigned Scope::measCross() const
{
	unsigned m = 0;

	if (ms.top != MeasSetup::PARAMS)
		return 0;
	for (int i = 0; i < MEAS_LINES; i++) {
		const struct wp_def d = measDef(i);

		if (!wp_uses_cross(d.param))
			continue;
		if (d.src < WM_CHANNELS)
			m |= 1u << d.src;
		if ((wp_infos[d.param].cat & WP_CAT_TWO) && d.src2 < WM_CHANNELS)
			m |= 1u << d.src2;
	}
	return m;
}

// and those whose edges are timed at the samples beside them
unsigned Scope::measEdges() const
{
	unsigned m = 0;

	for (int i = 0; ms.top == MeasSetup::PARAMS && i < MEAS_LINES; i++) {
		const struct wp_def d = measDef(i);

		if (wp_edge_kind(&d) >= 0 && d.src < WM_CHANNELS)
			m |= 1u << d.src;
	}
	return m;
}

// what the next frame has to have for them
void Scope::measAsk()
{
	u->need_mask = uint8_t(wm_channels_needed(&wm) | measChannels());
	u->hist = ms.top == MeasSetup::PARAMS;
	u->hist_div[0] = ms.from;
	u->hist_div[1] = ms.to;
	u->cross = uint8_t(measCross());
	u->edges = uint8_t(measEdges());
}

// The parameters of the frame on the screen; a new one counts in the statistics
void Scope::measure(bool count)
{
	struct wp_src src[WM_SOURCES];
	unsigned done = 0;
	const auto get = [&](int s) -> const struct wp_src * {
		struct wp_src &q = src[s];
		double left, xdiv;
		bool freq;

		if (done & (1u << s))
			return &q;
		done |= 1u << s;
		q = {};
		q.w = s < WM_CHANNELS ? &chw[s] : wm.show[s - WM_CHANNELS] ? &wm.out[s - WM_CHANNELS] : nullptr;
		sourceAxis(s, &left, &xdiv, &freq);
		q.from = left + ms.from * xdiv;
		q.to = left + ms.to * xdiv;
		q.clip_lo = q.clip_hi = NAN;
		if (s < WM_CHANNELS) {
			const double cpd = u->hdr.ch[s].counts_per_div > 0 ? u->hdr.ch[s].counts_per_div : UI_COUNTS_PER_DIV;
			double off;

			frameScale(s, &q.div, &off);
			q.clip_hi = (126.5 / cpd - off) * q.div;
			q.clip_lo = (-127.5 / cpd - off) * q.div;
			int from, to;
			if (const uint32_t *n = ui_hist(u, s, &from, &to))
				q.hist = { n, (-128 / cpd - off) * q.div, q.div / cpd, uint32_t(from), uint32_t(to) };
			if (const struct wave_cross *c = ui_cross(u, s))
				q.cross = { c->at, c->n, double(WAVE_CROSS_FRAC) * u->hdr.decim };
			if (const struct wave_edges *e = ui_edges(u, s)) {
				for (int k = 0; k < WP_EDGE_KINDS; k++) {
					q.edges.n[k] = e->n[k];
					q.edges.mean[k] = double(e->mean[k]);
				}
				q.edges.less = e->less;
				q.edge_points = 1.0 / u->hdr.decim;
			}
		} else {
			q.div = views[s - WM_CHANNELS].ydiv;
		}
		wp_prepare(&q);
		return &q;
	};

	if (ms.top != MeasSetup::PARAMS || !u->have_frame)
		return;
	// a frame asked for before the points or the time base changed is shown, not counted (roll and sequence have
	// their own numbers of points; stopped, there is no other frame to come)
	if (!(u->hdr.status & (WAVE_ST_ROLL | WAVE_ST_SEQ)) && u->hdr.points != ui_points(u) && u->s.trig_mode != UI_TRIG_STOP)
		count = false;
	// neither is one whose histogram is of another part of the record: from, to or the trigger's place have moved
	for (int s = 0; s < WM_CHANNELS && u->s.trig_mode != UI_TRIG_STOP; s++)
		if (chw[s].valid && get(s)->ok && get(s)->hist.n != nullptr && !get(s)->all)
			count = false;
	// nor one that can be from before a setting changed: with another V/div a signal can be cut off, for example; nor one
	// asked for before the trace or the parameter changed, without the histogram or the crossings that the next one has;
	// where there is no next one, or it has none, all count
	const bool next = nextComes();
	if (next && !frameAsk.settled)
		count = false;
	if (next && u->hdr.version >= 2 && u->hdr.decim > 1 && !(u->hdr.status & (WAVE_ST_ROLL | WAVE_ST_SEQ | WAVE_ST_RIS)) &&
	    (!frameAsk.hist || (measCross() & u->hdr.ch_mask & ~frameAsk.cross) || (measEdges() & u->hdr.ch_mask & ~frameAsk.edges)))
		count = false;
	for (int i = 0; i < MEAS_LINES; i++) {
		const struct wp_def d = measDef(i);
		const bool two = wp_infos[d.param].cat & WP_CAT_TWO;

		if (d.param == WP_NONE) {
			mval[i] = {};
			continue;
		}
		wp_compute(&d, get(d.src), two ? get(d.src2) : nullptr, &mval[i]);
		if (mval[i].valid) {
			const double s = mval[i].step;
			const int dec = s > 0 ? int(std::floor(std::log10(s) + 1e-6)) : MEAS_NODEC;

			// a digit does not come and go as the number of periods goes one up and down
			if (dec != mdec[i] - 1 || s < 0.7 * std::pow(10, mdec[i]))
				mdec[i] = dec;
		}
		if (count)
			wp_stat_add(&mstat[i], &mval[i]);
	}
	if (count)
		mSweeps++;
	const struct wp_src *t = get(measTrace());
	const unsigned n = t->ok ? unsigned(t->n) : 0;

	// it goes one up and down with the trigger's place between two points: not worth a new menu each time
	if (n > mPoints + 1 || n + 1 < mPoints)
		mPoints = n;
}

void Scope::measClear()
{
	std::fill(std::begin(mstat), std::end(mstat), wp_stat{});
	mSweeps = 0;
}

// another set-up: its statistics begin with the frame on the screen, unless that has the points of another one
void Scope::measChanged()
{
	const bool fine = ms.top == MeasSetup::PARAMS;


	measClear();
	if (u->fine != fine) {
		u->fine = fine;
		wm_clear(&wm);			// the averages' traces get another length
		ui_changed(u, UI_CHG_TIMEBASE, 0);
	}
	if (ms.top == MeasSetup::PARAMS) {
		if (chw[0].n == 0 || u->s.trig_mode == UI_TRIG_STOP)
			channelWaves();
		measure(true);
	}
}

std::vector<Scope::MeasLine> Scope::measLines() const
{
	std::vector<MeasLine> l;

	for (int i = 0; ms.top == MeasSetup::PARAMS && i < MEAS_LINES; i++) {
		const struct wp_def d = measDef(i);

		if (d.param == WP_NONE)
			continue;
		QString n = pname(d.param) + "(" + wm_source_name(d.src);
		if (wp_infos[d.param].cat & WP_CAT_TWO)
			n += QString(",") + wm_source_name(d.src2);
		l.push_back(MeasLine{ n + ")", d.src, mval[i], mstat[i], mdec[i] });
	}
	return l;
}

// --- the knobs ---

// Finer when turned slowly: a step is one hundredth of a division, more when the steps come fast
double Scope::cursorStep(int which, int delta)
{
	const qint64 ms_ = which == curKnob && curClock.isValid() ? curClock.elapsed() : 1000;

	curKnob = which;
	curClock.start();
	return delta * 0.01 * (ms_ < 40 ? 10 : ms_ < 100 ? 4 : 1);
}

// one of a pair of positions, or both with their distance kept, inside lo to hi
void Scope::movePair(double &a, double &b, bool both, double by, double lo, double hi)
{
	if (both)
		by = std::clamp(by, lo - std::min(a, b), hi - std::max(a, b));
	a = std::round(std::clamp(a + by, lo, hi) * 100) / 100;
	if (both)
		b = std::round(std::clamp(b + by, lo, hi) * 100) / 100;
}

// --- the menus ---

void Scope::measureMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "MEASURE";
	m[0].items = QStringList{ "Off", "Cursors", "Parameters" };
	m[0].sel = ms.top;
	m[0].press = [this] {
		ms.top = (ms.top + 1) % 3;
		measChanged();
	};
	if (ms.top == MeasSetup::CURSORS) {
		double &ref = ms.ampl ? ms.vRef : ms.tRef, &dif = ms.ampl ? ms.vDif : ms.tDif;
		const double lo = ms.ampl ? -4 : 0, hi = ms.ampl ? 4 : 10;

		m[1].title = "mode";
		m[1].items = QStringList{ "Time", "Amplitude" };
		m[1].sel = ms.ampl;
		m[1].press = [this] { ms.ampl = !ms.ampl; };
		m[2].title = "type";
		m[2].items = QStringList{ "Relative", "Absolute" };
		m[2].sel = ms.absolute;
		m[2].press = [this] { ms.absolute = !ms.absolute; };
		if (ms.absolute) {
			m[5].action = "Cursor\nposition";
			m[5].turn = [this, &ref, &dif, lo, hi](int d) { movePair(ref, dif, false, cursorStep(5, d), lo, hi); };
			return;
		}
		m[3].title = "show";
		m[3].items = QStringList{ "Diff-Ref", "Diff & Ref" };
		m[3].sel = ms.both;
		m[3].press = [this] { ms.both = !ms.both; };
		m[5].title = "Ref cursor";
		m[5].items = QStringList{ "Track", "Off", "On" };
		m[5].sel = ms.track ? 2 : 1;
		m[5].press = [this] { ms.track = !ms.track; };
		m[5].turn = [this, &ref, &dif, lo, hi](int d) { movePair(ref, dif, ms.track, cursorStep(5, d), lo, hi); };
		m[6].action = "Difference\ncursor";
		m[6].turn = [this, &ref, &dif, lo, hi](int d) { movePair(dif, ref, false, cursorStep(6, d), lo, hi); };
		return;
	}
	if (ms.top != MeasSetup::PARAMS)
		return;
	m[1].title = "mode";
	m[1].items = QStringList{ "Std Voltage", "Std Time", "Custom" };
	m[1].sel = ms.pmode;
	m[1].press = [this] {
		ms.pmode = (ms.pmode + 1) % 3;
		measChanged();
	};
	m[2].title = "statistics";
	m[2].items = QStringList{ "Off", "On" };
	m[2].sel = ms.stats;
	m[2].press = [this] { ms.stats = !ms.stats; };	// they go on counting while not shown
	if (ms.pmode == MeasSetup::CUSTOM) {
		m[3].action = "CHANGE\nPARAMETERS";
		m[3].press = [this] { grp = G_MEASCHG; };
		m[3].more = true;
	} else {
		std::vector<int> on;

		m[3].title = "on trace";
		for (int s = 0; s < WM_SOURCES; s++)
			if (sourceShown(s)) {
				if (s == measTrace())
					m[3].sel = int(on.size());
				on.push_back(s);
				m[3].items << wm_source_name(s);
			}
		if (!on.empty())
			m[3].press = [this, on, k = m[3].sel] {
				ms.trace = on[size_t(k + 1) % on.size()];
				measChanged();
			};
	}
	m[5].title = "from";
	m[5].items = QStringList{ "Track", "Off", "On" };
	m[5].sel = ms.parTrack ? 2 : 1;
	m[5].value = divs(ms.from);
	m[5].press = [this] { ms.parTrack = !ms.parTrack; };
	m[5].turn = [this](int d) {
		movePair(ms.from, ms.to, ms.parTrack, cursorStep(5, d), 0, 10);
		measChanged();
	};
	m[6].title = "to";
	m[6].value = divs(ms.to);
	if (ms.pmode != MeasSetup::CUSTOM)
		m[6].value += "\n" + (mPoints < 10000 ? QString("%1 pts").arg(mPoints) : lcEng(mPoints, "pts"));
	m[6].turn = [this](int d) {
		movePair(ms.to, ms.from, false, cursorStep(6, d), 0, 10);
		measChanged();
	};
}

void Scope::measChangeMenus(LcGroup &g)
{
	struct wp_def &d = ms.custom[ms.line];
	const unsigned mask = kCats[ms.cat].mask;
	LcMenu *m = g.slot;
	std::vector<enum wp_param> ps{ WP_NONE };

	g.name = "CHANGE PARAM";
	m[0].title = "On line";
	m[0].items = QStringList{ "1", "2", "3", "4", "5" };
	m[0].sel = ms.line;
	m[0].press = [this] { ms.line = (ms.line + 1) % MEAS_LINES; };
	m[1].title = "Category";
	for (const auto &c : kCats)
		m[1].items << c.name;
	m[1].sel = ms.cat;
	m[1].press = [this] { ms.cat = (ms.cat + 1) % int(std::size(kCats)); };
	if (wp_infos[d.param].set != 0) {
		m[3].action = "MORE " + pname(d.param) + "\nSETUP";
		m[3].press = [this] { grp = G_MEASSET; };
		m[3].more = true;
	} else {
		m[3].action = "DELETE ALL\nPARAMETERS";
		m[3].press = [this] {
			for (struct wp_def &c : ms.custom)
				c.param = WP_NONE;
			measChanged();
		};
	}
	m[5].title = "measure";
	for (int p = 1; p < WP_PARAMS; p++)
		if (wp_infos[p].cat & mask)
			ps.push_back(static_cast<enum wp_param>(p));
	for (size_t i = 0; i < ps.size(); i++) {
		m[5].items << pname(ps[i]);
		if (ps[i] == d.param)
			m[5].sel = int(i);
	}
	const auto choose = [this, &d, ps, k = m[5].sel](int by) {
		const int n = int(ps.size()), src = d.src, src2 = d.src2;
		const int to = k < 0 ? 0 : std::clamp(k + by, 0, n - 1);

		if (ps[size_t(to)] == d.param)
			return;
		wp_default(&d, ps[size_t(to)]);
		d.src = src;
		d.src2 = src2;
		ms.toSrc = false;
		measChanged();
	};
	m[5].turn = choose;
	if (d.param == WP_NONE)
		return;
	const bool two = wp_infos[d.param].cat & WP_CAT_TWO;

	int &s = two && ms.toSrc ? d.src2 : d.src;
	const auto turn = [this, &s](int by) {
		s = std::clamp(s + by, 0, WM_SOURCES - 1);
		measChanged();
	};
	m[6].turn = turn;
	if (two) {
		m[6].title = "source";
		m[6].items = QStringList{ QString("From %1").arg(wm_source_name(d.src)), QString("to %1").arg(wm_source_name(d.src2)) };
		m[6].sel = ms.toSrc;
		m[6].press = [this] { ms.toSrc = !ms.toSrc; };
	} else {
		m[6].title = "of";
		for (int i = 0; i < WM_SOURCES; i++)
			m[6].items << wm_source_name(i);
		m[6].sel = d.src;
		m[6].press = [this, &d] {
			d.src = (d.src + 1) % WM_SOURCES;
			measChanged();
		};
	}
}

void Scope::measSetupMenus(LcGroup &g)
{
	struct wp_def &d = ms.custom[ms.line];
	const unsigned set = wp_infos[d.param].set;
	LcMenu *m = g.slot;

	g.name = "SETUP " + pname(d.param);
	m[3].title = "levels are";
	m[3].items = QStringList{ "absolute", "percent" };
	m[3].sel = d.absolute ? 0 : 1;
	m[3].press = [this, &d] {
		d.absolute = !d.absolute;
		measChanged();
	};
	if (set & WP_SET_HYST) {
		m[4].title = "hysteresis";
		for (int i = 0; i < int(std::size(kHyst)); i++) {
			m[4].items << QString::number(kHyst[i]);
			if (d.hyst == kHyst[i])
				m[4].sel = i;
		}
		m[4].value = "divisions";
		m[4].press = [this, &d, k = m[4].sel] {
			d.hyst = kHyst[size_t(k + 1) % std::size(kHyst)];
			measChanged();
		};
	}
	for (int k = 0; k < ((set & WP_SET_TO) ? 2 : 1); k++) {
		LcMenu &q = m[5 + k];
		const int src = k == 1 && (wp_infos[d.param].cat & WP_CAT_TWO) ? d.src2 : d.src;

		q.title = !(set & WP_SET_TO) ? "level" : k == 0 ? "from" : "to";
		q.value = d.absolute ? lcEng(d.volts[k], sourceUnit(src)) : QString::number(d.level[k]) + " %";
		if (set & WP_SET_EDGES) {
			q.items = QStringList{ "Pos", "Neg", "1st" };
			q.sel = d.edge[k];
			q.press = [this, &d, k] {
				d.edge[k] = static_cast<enum wp_edge>((d.edge[k] + 1) % WP_EDGES);
				measChanged();
			};
		}
		q.turn = [this, &d, k, src](int by) {
			if (d.absolute) {	// 0.05 div a step, on whole steps
				const double st = 0.05 * (sourceUnits(src, 1) - sourceUnits(src, 0));

				d.volts[k] = std::round(d.volts[k] / st + by) * st;
				d.volts[k] = std::clamp(d.volts[k], sourceUnits(src, -4), sourceUnits(src, 4));
			} else {
				d.level[k] = std::clamp(d.level[k] + by, 1.0, 99.0);
			}
			measChanged();
		};
	}
}
