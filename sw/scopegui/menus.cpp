// The menus of the channels, the trigger, the time base and the display.
#include "scope.h"

#include <algorithm>
#include <cmath>

static const char *const kTrigModes[] = { "AUTO", "NORM", "SNGL", "STOP" };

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
