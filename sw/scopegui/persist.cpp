// Persistence on the screen (docs/25): the ANALOG PERSIST key, the menus of DISPLAY SETUP, and which sweeps go into the
// maps of the traces (sw/math/wpers.c).
#include "scope.h"

#include <algorithm>
#include <cmath>

static const double kPersistS[] = { 0.5, 1, 2, 5, 10, 20, 0 };	// 0: infinite
static const int kPersistN = int(sizeof(kPersistS) / sizeof(kPersistS[0]));

static QString persistText(int i)
{
	return kPersistS[i] > 0 ? QString("%1 s").arg(kPersistS[i]) : QString("Infinite");
}

// is this source shown through its map? Not in a roll, which has no sweeps.
bool Scope::persisted(int src) const
{
	if (!ps.on || dmOn || ui_rolling(u) || !sourceShown(src))
		return false;
	int above = 0;		// Top 2: the first two of the trace labels

	for (int s = 0; s < src; s++)
		above += sourceShown(s);
	return !ps.top2 || above < 2;
}

void Scope::persistClear()
{
	for (auto &m : pmap)
		if (m)
			pm_clear(m.get());
	pSweeps = 0;
	pStamp++;
}

void Scope::persistSwitch()
{
	ps.on = !ps.on;
	pSweeps = 0;
	pStamp++;
	for (auto &m : pmap)
		m.reset();
}

// The sweep on the screen into the maps. They start again when a setting changes that moves the traces: of the
// acquisition, or of a trace A-D.
void Scope::persistAdd()
{
	if (!ps.on || dmOn || ui_rolling(u) || (u->hdr.status & WAVE_ST_ROLL))
		return;

	QByteArray key;
	const auto raw = [&key](const auto &v) { key.append(reinterpret_cast<const char *>(&v), qsizetype(sizeof v)); };
	raw(wm.def);
	for (const TraceView &v : views) {
		raw(v.ydiv);
		raw(v.ypos);
		raw(v.xzoom);
		raw(v.xoff);
	}
	if (key != pKey || !sameAcquisition(pSettings)) {
		persistClear();
		pKey = key;
		pSettings = u->s;
	}
	if (!frameAsk.settled && nextComes())	// from before a setting changed, perhaps
		return;

	const ChannelGrid g = channelGrid();
	const struct wave_hdr &h = u->hdr;
	int group = 1;
	const int pairs = u->peak ? ui_peaks(u, &group) : 0;

	for (int s = 0; s < WM_SOURCES; s++) {
		if (!persisted(s)) {
			pmap[s].reset();
			continue;
		}
		if (!pmap[s])
			pmap[s] = std::make_unique<struct pm_map>();
		struct pm_map *const m = pmap[s].get();

		if (s >= WM_CHANNELS) {
			const struct wm_wave &o = wm.out[s - WM_CHANNELS];
			const TraceView &v = views[s - WM_CHANNELS];
			double left, xdiv;

			traceAxis(s - WM_CHANNELS, &left, &xdiv);
			for (const float *y : { o.y, o.envelope ? o.y2 : nullptr })
				if (y != nullptr && o.valid && v.ydiv > 0)
					pm_points(m, (o.x0 - left) / xdiv, o.dx / xdiv, y, o.n, 1 / v.ydiv, v.ypos, dotJoin);
			continue;
		}
		if (!(h.ch_mask & (1u << s)) || h.points == 0)
			continue;
		const double perCode = 1 / (h.ch[s].counts_per_div > 0 ? h.ch[s].counts_per_div : UI_COUNTS_PER_DIV);
		// codes at the ADC's limits lie on the grid's edges, as in the lines; the original firmware leaves them out,
		// and with them a glitch that goes over the edge
		const auto add = [&](double x0, double dx, bool join) {
			pm_points(m, x0, dx, pY.data(), uint32_t(pY.size()), perCode, 0, join);
		};

		if (g.up > 1) {
			pY.resize(size_t(g.i1 - g.i0) * g.up + 1);
			wm_interp(u->data[s], h.points, uint32_t(g.i0), uint32_t(g.i1), g.up, pY.data());
			add(g.x0 + g.i0 * g.step, g.step / g.up, true);
		} else {
			pY.assign(u->data[s], u->data[s] + h.points);
			add(g.x0, g.step, dotJoin && !((h.status & WAVE_ST_SEQ) && h.seg == 0));
		}
		// Peak Detect: the way over the extremes between the points, too, both of a pair within its points
		if (pairs > 0) {
			pY.assign(u->peaks[s], u->peaks[s] + 2 * pairs);
			add(g.x0 + (0.25 * group - 0.5 / h.decim) * g.step, 0.5 * group * g.step, dotJoin);
		}
	}
	pSweeps++;
	pStamp++;
}

// The hits fade while sweeps can come: stopped, the picture stays
void Scope::persistAge()
{
	const double t = kPersistS[ps.time];

	if (!ps.on || t <= 0 || pSweeps == 0 || !nextComes()) {
		pClock.restart();
		return;
	}
	const double dt = double(pClock.nsecsElapsed()) / 1e9;

	if (dt < std::max(t / 20, 0.04))
		return;
	pClock.restart();
	for (auto &m : pmap)
		if (m)
			pm_age(m.get(), dt, t);
	pStamp++;
}

bool Scope::persistShade(int src, uint8_t *shade) const
{
	return persisted(src) && pmap[src] && pm_shade(pmap[src].get(), ps.sat[src], shade);
}

// "Persistence", its key does the same
void Scope::persistMenu(LcMenu &m)
{
	m.title = "Persistence";
	m.items = QStringList{ "OFF", "On" };
	m.sel = ps.on;
	if (ps.on)
		m.value = "(" + persistText(ps.time) + ")";
	m.press = [this] { persistSwitch(); };
}

// "For trace" and "saturate at", on the knobs of both groups
void Scope::saturationMenus(LcGroup &g)
{
	LcMenu *m = g.slot;
	const auto step = [this](int d) { ps.sel = ((ps.sel + d) % (WM_SOURCES + 1) + WM_SOURCES + 1) % (WM_SOURCES + 1); };
	const auto set = [this](double v) {
		for (int s = 0; s < WM_SOURCES; s++)
			if (ps.sel == s || ps.sel == WM_SOURCES)
				ps.sat[s] = v;
		pStamp++;
	};
	const double now = ps.sat[ps.sel % WM_SOURCES];		// All: they follow trace 1

	m[5].title = "For trace";
	m[5].items = QStringList{ "1", "2", "3", "4", "A", "B", "C", "D", "All" };
	m[5].sel = ps.sel;
	m[5].press = [step] { step(1); };
	m[5].turn = step;
	m[6].title = "saturate at";
	m[6].value = QString("%1 %\ntoggle zero").arg(now);
	m[6].press = [this, set, now] {
		if (now > 0)
			ps.satWas = now;
		set(now > 0 ? 0 : ps.satWas);
	};
	m[6].turn = [set, now](int d) {		// 1 % a step up to 10 %, then 5 %
		double v = now;

		for (; d != 0; d -= d > 0 ? 1 : -1)
			v = qBound(0.0, d > 0 ? v + (v < 10 ? 1 : 5) : v - (v <= 10 ? 1 : 5), 100.0);
		set(v);
	};
}

// PERSISTENCE, from DISPLAY SETUP's "Persistence Setup"
void Scope::persistMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "PERSISTENCE";
	m[0].title = "Last Trace";
	m[0].items = QStringList{ "OFF", "On" };
	m[0].sel = ps.last;
	m[0].press = [this] { ps.last = !ps.last; };
	m[1].title = "Persist for";
	for (int i = 0; i < kPersistN; i++)
		m[1].items << persistText(i);
	m[1].sel = ps.time;
	m[1].press = [this] { ps.time = (ps.time + 1) % kPersistN; };
	m[3].title = "Persist";
	m[3].items = QStringList{ "All traces", "Top 2" };
	m[3].sel = ps.top2;
	m[3].press = [this] {
		ps.top2 = !ps.top2;
		pStamp++;
	};
	m[4].title = "Using";
	m[4].items = QStringList{ "Analog", "Color Graded" };
	m[4].sel = ps.graded;
	m[4].press = [this] {
		ps.graded = !ps.graded;
		pStamp++;
	};
	saturationMenus(g);
}
