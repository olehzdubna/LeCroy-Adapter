// The traces: the channels in volts, A-D (sw/math), their time axes, zoom, and the menus of MATH SETUP.
#include "scope.h"

#include <algorithm>
#include <cmath>
#include <cstring>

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
