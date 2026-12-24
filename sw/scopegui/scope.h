// The scope behind the screen: the portable ui core (sw/ui/ui.c) for the settings, time base and frame requests, the
// waveform math for the traces A-D (sw/math, docs/22), the LC-series menus on the MENU keys, the frame source, and
// the panel's codes turned into key names (sw/panel/fp_map.c). The frames come from the adapter's wave port while it is connected (the settings go to its
// command port as the LC584's shell commands), else from the simulator.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <deque>
#include <functional>
#include <memory>
#include <vector>

#include "../scopepanel/link.h"

extern "C" {
#include "demod.h"
#include "fp_map.h"
#include "ui.h"
#include "wave_sim.h"
#include "wmath.h"
#include "wmeas.h"
}

#define LC_SLOTS	7	// the MENU 1..7 keys beside the screen

// One menu beside a MENU key, as on the LC series: a frame with its name set into the top edge, holding a list of
// options (the selected one in inverse video), an action in capitals, or a value that a menu knob sets.
struct LcMenu {
	QString title;
	QStringList items;
	int sel = -1;
	QString action;
	QString value;
	int knob = 0;			// 1 or 2: the menu knob that works this menu
	std::function<void()> press;
	std::function<void(int)> turn;
	bool empty() const { return title.isEmpty() && items.isEmpty() && action.isEmpty() && value.isEmpty(); }
};

struct LcGroup {
	QString name;			// above the column, e.g. "TRIGGER SETUP"; empty: no menus open
	LcMenu slot[LC_SLOTS];
};

// How a trace A-D is shown: its vertical scale and the position of its zero, and the horizontal zoom (a 1-2-5 step
// from the source's own scale) and position of the zoom window's centre, in the source's divisions.
struct TraceView {
	double ydiv = 1;		// units/div
	double ypos = 0;		// the zero level, divisions above the centre
	int xzoom = 0;			// 0: x1, 1: x2, 2: x5, 3: x10 ...
	double xoff = 0;		// the window's centre, source divisions from the screen's centre
	bool fit = true;		// scale it from the next result
};

// The CAL BNC as UTILITIES, CAL BNC Setup sets it (the adapter's calbnc command)
struct CalBnc {
	int mode = 0;			// enum lc584_calbnc_mode: CAL signal, Off, Pass/Fail, Trigger Out, Trigger Rdy, DC
	bool pulse = false;
	int freq = 1;			// index of kCalHz: 1 kHz
	int mv = 1000;
};

#define MEAS_LINES	5	// parameters on the screen

// CURSORS/MEASURE (docs/24). Places on the screen in divisions: x from the left edge, y from the centre.
struct MeasSetup {
	enum { OFF, CURSORS, PARAMS };
	enum { STD_VOLTAGE, STD_TIME, CUSTOM };
	int top = OFF;
	// cursors
	bool ampl = false, absolute = false, both = false, track = false;
	double tRef = 2, tDif = 8, vRef = -2, vDif = 2;
	// parameters
	int pmode = STD_VOLTAGE;
	bool stats = false, parTrack = false;
	int trace = 0;			// Standard Voltage and Time
	double from = 0, to = 10;
	struct wp_def custom[MEAS_LINES] = {};
	int line = 0, cat = 0;		// CHANGE PARAM: the line and the category
	bool toSrc = false;		// and which source of two the knob sets
};

class Scope : public QObject {
	Q_OBJECT
public:
	explicit Scope(QObject *parent = nullptr);
	~Scope() override;

	const struct ui &engine() const { return *u; }
	LcGroup group();
	QString message() const;		// the line above the grid, "" when there is none
	QString linkState() const { return link; }
	QString adapterState() const { return adapter; }
	QString keymapName() const { return mapName; }
	bool simulated() const { return !live; }
	// frames and settings over the adapter's wave and command ports; without it, simulated signals
	void startAdapter(const QString &host);

	// display settings (DISPLAY SETUP)
	bool dotJoin = true;
	bool traceLabels = true;
	int gridPct = 60;

	// the traces A-D: definitions, results, which are on, and how they are shown
	const struct wm_engine &math() const { return wm; }
	const TraceView &view(int k) const { return views[k]; }
	int selectedTrace() const { return selTrace; }
	// the horizontal axis of trace k: the value at the left grid edge and the units/div (s or Hz)
	void traceAxis(int k, double *left, double *xdiv) const;
	const CalBnc &calBnc() const { return cal; }

	// cursors and parameters (measure.cpp). A source: 0..3 the channels, 4..7 the traces A-D
	const MeasSetup &measSetup() const { return ms; }
	struct MeasLine {
		QString name;		// "rise(1)"
		int src;
		struct wp_value val;
		struct wp_stat stat;
	};
	std::vector<MeasLine> measLines() const;	// empty: Parameters is off
	unsigned measSweeps() const { return mSweeps; }
	bool sourceShown(int src) const;
	QString sourceUnit(int src) const;
	void sourceAxis(int src, double *left, double *xdiv, bool *freq) const;
	// where its trace is, y at x (NaN: nowhere), and whether x is on one of its points; y in its units
	double sourceY(int src, double x, bool *onPoint) const;
	double sourceUnits(int src, double ydiv) const;
	bool interpolated() const;	// the channels are drawn with sin(x)/x

	// UTILITIES, POWER OFF (docs/20 §7): a countdown that any key ends, then the adapter is told to switch the
	// supply off after the host, then the host shuts down with this command ("": no host to shut down, a desktop)
	void setPowerOffCommand(const QString &c) { offCmd = c; }
	QStringList powerOffText() const;	// the banner's lines, empty when there is none

	// Demodulation (MATH SETUP, DEMODULATION; sw/math/demod.c, docs/23): full-rate records of the source channel
	// at the sample rate the setup needs, the symbols of each, the last few kept for the screen
	bool demodOn() const { return dmOn; }
	const struct dm_setup &demodSetup() const { return dms; }
	int demodSource() const { return dmSrc; }
	const struct dm_result &demodResult() const { return *dmRes; }
	const std::deque<std::vector<float>> &demodTrail() const { return dmTrail; }	// i, q pairs; oldest first
	double demodRate() const { return dmPeriod > 0 ? 1 / dmPeriod : 0; }
	double demodMs() const { return dmMs; }
	unsigned demodClipped() const { return dmClip; }
	unsigned demodCaptures() const { return dmFrames; }
	QString demodNote() const { return dmNote; }	// why there is no result, "" when there is one

public slots:
	void key(const QString &name);
	void knob(const QString &name, int delta);
	void panelHello(const QString &model, int version);
	void panelButton(int code, bool pressed);
	void panelKnob(int code, int delta);
	void panelState(const QString &text);

signals:
	void changed();

private:
	enum Group { G_NONE, G_CHANNEL, G_TRIGGER, G_TIMEBASE, G_DISPLAY, G_MATH, G_REDEFINE, G_UTIL, G_CALBNC, G_DEMOD, G_SEGMENT, G_SPECIAL,
		G_MEAS, G_MEASCHG, G_MEASSET };
	void tick();
	void notice(const QString &s);
	void powerOffTick();
	void powerOffHost(bool adapterArmed);
	static void hostVert(void *ctx, int ch, const struct ui_channel *c);
	static void hostTimebase(void *ctx, double sample_ns, uint32_t rec_points);
	static void hostSequence(void *ctx, int count, double auto_s);
	void sendTimebase(double sample_ns, uint32_t rec_points, bool exact);
	static void hostSmart(void *ctx, int type, double lt_s, double gt_s);
	static void hostTrigger(void *ctx, int src, int slope, int cpl, float level_div);
	void adapterUp(bool up, const QString &why);
	void adapterFrame(const QByteArray &f);
	void requestNext();
	void deliverFrame(const struct wave_hdr *h, const int8_t *d, bool demod);
	void adapterDone(const QString &line, int rc, const QString &output);
	void takeCoreNotice();
	void channelMenus(LcGroup &g);
	void triggerMenus(LcGroup &g);
	void timebaseMenus(LcGroup &g);
	void segmentMenus(LcGroup &g);
	void specialMenus(LcGroup &g);
	void displayMenus(LcGroup &g);
	void mathMenus(LcGroup &g);
	void redefineMenus(LcGroup &g);
	void utilMenus(LcGroup &g);
	void calbncMenus(LcGroup &g);
	void demodMenus(LcGroup &g);
	void demodStepMenu(LcMenu &m, const char *title, double &v, double &step, const char *unit, double max);
	void setDemod(bool on);
	void demodChanged();
	bool nextRequest(struct wave_req *req);
	bool demodRequest(struct wave_req *req);
	void demodFrame(const struct wave_hdr *h, const int8_t *data);
	void applyAll();
	void frameScale(int ch, double *vdiv, double *off) const;
	int measTrace() const;
	struct wp_def measDef(int line) const;
	unsigned measChannels() const;
	void measure(bool count);
	void measClear();
	void measChanged();
	double cursorStep(int which, int delta);
	static void movePair(double &a, double &b, bool both, double by, double lo, double hi);
	void measureMenus(LcGroup &g);
	void measChangeMenus(LcGroup &g);
	void measSetupMenus(LcGroup &g);
	void sendCalBnc();
	void channelWaves();
	void runMath();
	void fitTrace(int k);
	void redefine(const struct wm_def &d, bool refit);
	void traceKey(const QString &name);
	void zoomKnob(const QString &name, int delta);

	struct ui *u;
	struct wave_sim *sim;
	QTimer timer;
	Group grp = G_NONE;
	int segment = 1;		// the segment last selected
	int trigWith = 0;		// TRIGGER SETUP, "with": Runt's Level, Width, Edge; Slew Rate's dV, dT, Slope
	QString seqSent;		// the adapter's sequence setting, as sent on this link; empty: off
	const struct fp_map *map;
	struct fp_knob_acc knobAcc = {};	// the panel's counts not yet a step
	QString mapName, link, msg;
	ScopeLink wl;
	QTimer reconnect;
	QString adapterHost, adapter;
	bool live = false;		// connected: the frames are the adapter's
	int reqLimitMs = 0;		// the request out: its trigger wait plus 3 s
	QElapsedTimer msgAge, fpsClock, reapplied, reqAge;
	uint32_t seq = 0, fpsFrames = 0;
	std::vector<uint8_t> frame;
	struct wm_engine wm;
	std::vector<float> volts[WM_CHANNELS];	// the channels in volts, for the math and the parameters
	struct wm_wave chw[WM_CHANNELS] = {};
	struct ui_settings mathSettings;	// the settings the accumulations were made with
	TraceView views[WM_TRACES];
	int selTrace = 0;			// the trace the zoom knobs and RESET work on
	int redefK = 0;				// the trace REDEFINE is open for
	CalBnc cal;
	MeasSetup ms;
	struct wp_value mval[MEAS_LINES] = {};
	struct wp_stat mstat[MEAS_LINES] = {};
	unsigned mSweeps = 0, mPoints = 0;
	QElapsedTimer curClock;			// since the knob curKnob moved a cursor
	int curKnob = 0;
	bool dmOn = false;
	int dmSrc = 2;				// channel 3: the simulator's modulated carrier
	struct dm_setup dms = { DM_QPSK, 10e6, 1e6, 0.35, true, true };
	enum { OFF_NONE, OFF_COUNT, OFF_ADAPTER, OFF_HOST } off = OFF_NONE;
	bool offArmed = false;			// the adapter switches the supply off
	QElapsedTimer offClock;			// since the stage began
	QString offCmd;
	double dmFcStep = 1e6, dmRsStep = 1e5;	// what a menu knob step changes
	double dmPeriod = 0, dmMs = 0;		// the record's sample period (s); dm_run's time
	unsigned dmPoints = 0, dmClip = 0, dmFrames = 0;
	bool reqDemod = false;			// the request out is the demodulator's
	struct dm_state *dmSt = nullptr;
	std::unique_ptr<struct dm_result> dmRes;
	std::deque<std::vector<float>> dmTrail;
	std::vector<float> dmVolts;
	QString dmNote;
};

// engineering format: 500e-9, "s" -> "500 ns"
QString lcEng(double v, const QString &unit, int digits = 3);
// a parameter: the same, percent, degrees and counts without a prefix
QString measText(double v, const char *unit, int digits = 4);
