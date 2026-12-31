// SHOW STATUS (docs/26): pages of text in place of the grid, after the operator's manual's chapter 16, and one about the
// adapter and the computers. What the adapter knows of itself comes from its "about" command, a sequence's times from
// "seq584 times"; both change nothing there and do not touch the scope's bus.
#include "scope.h"

#include <QCoreApplication>
#include <QFile>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QSysInfo>
#include <algorithm>
#include <cmath>

static const int kPageMs = 250;		// a page is made anew this often, and after a key or a knob
static const int kHostMs = 2000;	// the computers' figures, and the adapter's
static const int kTimesRows = 20;	// lines of Text & Times
static const size_t kShots = 20;
static const double kCols = 66;		// the page's width in characters
static const double kLabel = 3, kValue = 23;	// where names and values begin

static const char *const kPages[] = { "Acquisition", "System", "Text & Times", "Waveform", "Memory Used", "Adapter" };

void Scope::statusMenus(LcGroup &g)
{
	LcMenu *m = g.slot;
	const auto go = [this](int d) {
		return [this, d] { stPage = (stPage + d + ST_PAGES) % ST_PAGES; };
	};

	g.name = "STATUS";
	m[0].list = true;
	for (const char *p : kPages)
		m[0].items << p;
	m[0].sel = stPage;
	m[0].press = go(-1);
	m[1].press = go(1);
	if (stPage == ST_WAVEFORM) {
		m[4].items = QStringList{ "Channels", "Zoom+Math" };
		m[4].sel = stMath;
		m[4].press = [this] { stMath = !stMath; };
	} else if (stPage == ST_TIMES && u->s.seq && int(stSeq.segments) > kTimesRows) {
		const int n = int(stSeq.segments);

		m[6].title = "Segments";
		m[6].value = QString("%1 - %2\nof %3").arg(stFirst).arg(std::min(stFirst + kTimesRows - 1, n)).arg(n);
		m[6].turn = [this, n](int d) {
			stFirst = std::clamp(stFirst + 10 * d, 1, std::max(1, n - kTimesRows + 1));
		};
	}
}

// --- what the pages show ---

void Scope::put(double col, double row, const QString &text, StatusItem::Kind kind)
{
	StatusItem i{ col, row, text, kind };

	if (col + double(text.size()) > kCols)	// not into the menus
		i.text = text.left(int(kCols - col) - 1) + "\u2026";
	stItems.push_back(i);
}

void Scope::putRight(double col, double row, const QString &text, StatusItem::Kind kind)
{
	StatusItem i{ col, row, text, kind };

	i.right = true;
	stItems.push_back(i);
}

void Scope::putSource(double col, double row, int src)
{
	StatusItem i{ col, row, src < WM_CHANNELS ? QString::number(src + 1) : QString(QChar('A' + src - WM_CHANNELS)), StatusItem::CHANNEL };

	i.src = src;
	stItems.push_back(i);
}

void Scope::putBar(double col, double row, double len, double frac)
{
	StatusItem i{ col, row, QString(), StatusItem::BAR };

	i.len = len;
	i.frac = std::clamp(frac, 0.0, 1.0);
	stItems.push_back(i);
}

static QString date(const QDateTime &t)
{
	return QLocale::c().toString(t, "dd-MMM-yyyy");
}

// "2 d 3 h", "2 h 18 min", "3 min 5 s"
static QString duration(qint64 s)
{
	return s >= 86400 ? QString("%1 d %2 h").arg(s / 86400).arg(s / 3600 % 24) :
	    s >= 3600 ? QString("%1 h %2 min").arg(s / 3600).arg(s / 60 % 60) : QString("%1 min %2 s").arg(s / 60).arg(s % 60);
}

// a time by the scope's clock, to the nanosecond: "5.999984 ms"
static QString clockTime(double s)
{
	return s < 1e-6 ? QString("%1 ns").arg(s * 1e9, 0, 'f', 1) : s < 1e-3 ? QString("%1 \u00b5s").arg(s * 1e6, 0, 'f', 3) :
	    s < 1 ? QString("%1 ms").arg(s * 1e3, 0, 'f', 6) : QString("%1 s").arg(s, 0, 'f', 9);
}

// a count in groups of three digits
static QString grouped(double n)
{
	QString t = QString::number(n, 'f', 0);

	for (int i = int(t.size()) - 3; i > 0; i -= 3)
		t.insert(i, ' ');
	return t;
}

static QString megabytes(double bytes)
{
	return bytes >= 9.95e9 ? QString("%1 GB").arg(bytes / 1e9, 0, 'f', 1) : QString("%1 MB").arg(bytes / 1e6, 0, 'f', bytes < 9.95e6 ? 1 : 0);
}

static QByteArray readAll(const QString &name)
{
	QFile f(name);

	return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// a package as the image's package manager has it: "r0.50" and when it was installed
struct Package {
	QString version;
	QDateTime installed;
};
static Package package(const QByteArray &name)
{
	static const QByteArray db = readAll("/var/lib/opkg/status");	// some 1 MB: once
	const QByteArray head = "Package: " + name + "\n";
	const qsizetype at = db.startsWith(head) ? 0 : db.indexOf("\n" + head) + 1;
	Package p;

	if (at == 0 && !db.startsWith(head))
		return p;
	const qsizetype end = db.indexOf("\n\n", at);
	for (const QByteArray &l : db.mid(at, end < 0 ? -1 : end - at).split('\n')) {
		if (l.startsWith("Version: "))
			p.version = QString::fromLatin1(l.mid(l.lastIndexOf('-') + 1)).trimmed();
		else if (l.startsWith("Installed-Time: "))
			p.installed = QDateTime::fromSecsSinceEpoch(l.mid(16).trimmed().toLongLong());
	}
	return p;
}

// what this computer says of itself, at most every kHostMs
struct Host {
	double up = 0, busy = NAN, temp = NAN, memTotal = 0, memFree = 0, own = 0, diskTotal = 0, diskFree = 0;
	int cpus = 1;
	QStringList addresses;
};
static const Host &host()
{
	static Host h;
	static QElapsedTimer age;
	static double lastAll, lastIdle;

	if (age.isValid() && age.elapsed() < kHostMs)
		return h;
	age.start();
	h.up = readAll("/proc/uptime").split(' ').value(0).toDouble();
	// the processors' busy part since the last look: user nice system idle iowait irq softirq steal. Not the load average, which
	// counts kernel tasks that only wait (2.0 on an idle AI-64)
	const QList<QByteArray> cpu = readAll("/proc/stat").split('\n').value(0).simplified().split(' ');
	const double idle = cpu.value(4).toDouble() + cpu.value(5).toDouble();
	double all = 0;
	for (int i = 1; i <= 8; i++)
		all += cpu.value(i).toDouble();
	h.busy = all > lastAll ? 1 - (idle - lastIdle) / (all - lastAll) : NAN;
	lastAll = all;
	lastIdle = idle;
	h.cpus = std::max(1, int(readAll("/proc/cpuinfo").count("processor\t")));
	h.temp = NAN;
	for (int i = 0; i < 16; i++) {		// the hottest place
		const QByteArray t = readAll(QString("/sys/class/thermal/thermal_zone%1/temp").arg(i)).trimmed();

		if (t.isEmpty())
			break;
		h.temp = std::fmax(h.temp, t.toDouble() / 1000);
	}
	for (const QByteArray &l : readAll("/proc/meminfo").split('\n')) {
		const double kb = l.mid(l.indexOf(':') + 1).trimmed().split(' ').value(0).toDouble();

		if (l.startsWith("MemTotal:"))
			h.memTotal = kb * 1024;
		else if (l.startsWith("MemAvailable:"))
			h.memFree = kb * 1024;
	}
	for (const QByteArray &l : readAll("/proc/self/status").split('\n'))
		if (l.startsWith("VmRSS:"))
			h.own = l.mid(6).trimmed().split(' ').value(0).toDouble() * 1024;
	const QStorageInfo disk = QStorageInfo::root();
	h.diskTotal = double(disk.bytesTotal());
	h.diskFree = double(disk.bytesAvailable());
	h.addresses.clear();
	for (const QNetworkInterface &n : QNetworkInterface::allInterfaces()) {
		if ((n.flags() & QNetworkInterface::IsLoopBack) || !(n.flags() & QNetworkInterface::IsRunning))
			continue;
		for (const QNetworkAddressEntry &a : n.addressEntries())
			if (a.ip().protocol() == QAbstractSocket::IPv4Protocol)
				h.addresses << a.ip().toString() + " (" + n.name() + ")";
	}
	return h;
}

// when the frame on the screen was acquired, by this computer's clock; a roll has no such time
QDateTime Scope::statusWhen() const
{
	return !u->have_frame || (u->hdr.status & WAVE_ST_ROLL) ? QDateTime() : u->hdr.status & WAVE_ST_SEQ ? stSeq.end :
	    stShots.empty() ? QDateTime() : stShots.back().when;
}

// --- Acquisition ---

void Scope::statusAcquisition()
{
	static const char *const types[] = { "Edge", "Glitch", "Interval", "Dropout", "Runt", "Slew Rate" };
	static const char *const cpl[] = { "DC", "AC", "LFREJ", "HFREJ", "HF" };
	static const char *const modes[] = { "AUTO", "NORMAL", "SINGLE", "STOPPED" };
	static const char *const bwl[] = { "Full", "200 MHz", "25 MHz" };
	const struct ui_settings &s = u->s;
	const unsigned in = ui_inputs(u);
	double sample_ns;
	uint32_t rec;

	put(24, 0, "ACQUISITION STATUS", StatusItem::HEAD);
	put(0, 1, "Vertical", StatusItem::HEAD);
	const char *const names[] = { "V/div", "Offset", "Coupling", "Bandwidth", "Trace", "Probe" };
	for (int i = 0; i < 6; i++)
		put(kLabel, 2 + i, names[i]);
	for (int k = 0; k < UI_CHANNELS; k++) {
		const struct ui_channel &c = s.ch[k];
		const double col = 26 + 13 * k;

		putSource(col - 5, 1, k);
		putRight(col, 2, lcEng(ui_vdiv(&c), "V"));
		putRight(col, 3, (c.offset_div > 0 ? "+" : "") + lcEng(c.offset_div * ui_vdiv(&c), "V"));
		if (u->overload & (1u << k))
			putRight(col, 4, "OVERLOAD", StatusItem::WARN);
		else
			putRight(col, 4, lcCoupling(c.coupling, true));
		putRight(col, 7, u->fet[k].on ? QString("%1 x%2").arg(probeName[k]).arg(ui_atten(&c)) :
		    QString(c.probe > 0 ? "x%1 sensed" : "x%1").arg(ui_atten(&c)));
		putRight(col, 5, bwl[c.bwl >= 0 && c.bwl <= 2 ? c.bwl : 0]);
		if (in & (1u << k))
			putRight(col, 6, c.on ? "On" : "Off");
		else
			putRight(col, 6, "trig only", StatusItem::DIM);
	}

	ui_timebase(u, &sample_ns, &rec);
	const double pnt = dmOn && dmPeriod > 0 ? dmPeriod * 1e9 : sample_ns;
	const unsigned bins = ui_ris_bins(u);
	const char *const sampling = dmOn ? "Demodulation" : ui_rolling(u) ? "Roll" : s.seq ? "Sequence" : bins != 0 ? "RIS" : "Single Shot";

	put(0, 9, "Time base", StatusItem::HEAD);
	put(kLabel, 10, "Time/div");
	put(kValue, 10, lcEng(ui_tdiv_s(u), "s"));
	put(36, 10, QString("Time/pnt  %1 (%2)").arg(lcEng(pnt * 1e-9, "s"), lcEng(1e9 / pnt, "S/s")));
	put(kLabel, 11, "Sampling");
	put(kValue, 11, sampling);
	if (dmOn)
		put(36, 11, QString("of input  %1, %2 pts").arg(dmSrc + 1).arg(grouped(dmPoints)));
	else if (s.seq)
		put(36, 11, QString("Segments  %1").arg(s.seq_count));
	else if (bins != 0)
		put(36, 11, QString("typically %1 triggers for %2 sets").arg(std::lround(bins * (std::log(double(bins)) + 0.58))).arg(bins));
	put(kLabel, 12, s.seq ? "Pts/segment" : "Pts/div");
	put(kValue, 12, grouped(std::round(ui_samples(u)) / (s.seq ? 1 : 10)));
	put(36, 12, QString("Record    %1 at most").arg(lcEng(ui_record(u), "pts")));
	put(kLabel, 13, "Channel Use");
	QStringList use;
	for (int k = 0; k < UI_CHANNELS; k++)
		if (in & (1u << k))
			use << QString::number(k + 1);
	put(kValue, 13, use.size() == 4 ? "4" : QString("%1 (input %2)").arg(use.size()).arg(use.join(", ")));
	put(36, 13, QString("Peak Detect  %1").arg(u->peak ? "On" : "Off"));

	const QString level = lcEng(ui_level_volts(u, UI_SRC(s).level_div), "V"), smart = smartText();
	const double pos = ui_trig_div(u);

	put(0, 15, "Trigger", StatusItem::HEAD);
	put(kLabel, 16, "Type");
	put(kValue, 16, types[std::clamp(s.trig_type, 0, 5)]);
	put(36, 16, QString("Mode      %1").arg(modes[s.trig_mode]));
	put(kLabel, 17, "Source");
	if (ui_src_shown(u))
		putSource(kValue, 17, s.trig_src);
	else
		put(kValue, 17, ui_src_names[s.trig_src]);
	const QString slope = ui_window(u) ? "Window" : UI_SRC(s).slope ? "Neg" : "Pos";
	put(kValue + (ui_src_shown(u) ? 3 : 6), 17, s.trig_src == UI_SRC_LINE ? slope : QString("%1  %2 %3").arg(slope, cpl[ui_trig_cpl(u)],
	    ui_window(u) ? level + " " + windowText() : level) + (ui_src_shown(u) ? "" : s.ext50 ? "  50\u03a9" : "  1M\u03a9"));
	if (!smart.isEmpty()) {
		put(kLabel, 18, "Condition");
		put(kValue, 18, smart);
	}
	put(kLabel, 19, pos < 0 ? "Post-trigger Delay" : "Pre-trigger Delay");
	put(kValue, 19, pos < 0 ? lcEng(-pos * ui_tdiv_s(u), "s") : QString("%1 % (%2)").arg(10 * pos, 0, 'f', 0).arg(lcEng(pos * ui_tdiv_s(u), "s")));

	put(0, 21, "Acquisitions", StatusItem::HEAD);
	put(kLabel, 22, "Rate");
	put(kValue, 22, QString("%1 sweeps/s in %2 frames/s").arg(stRate.sweepRate, 0, 'f', stRate.sweepRate < 10 ? 1 : 0)
	    .arg(double(u->fps), 0, 'f', u->fps < 10 ? 1 : 0));
	put(kLabel, 23, "Last one");
	if (dmOn) {
		put(kValue, 23, "a record to demodulate");
	} else if (u->have_frame) {
		const uint16_t st = u->hdr.status;

		put(kValue, 23, (statusWhen().isValid() ? statusWhen().toString("hh:mm:ss") + "  " : QString()) +
		    (st & WAVE_ST_SEQ ? "sequence" : st & WAVE_ST_ROLL ? "roll" : st & WAVE_ST_TRIGGERED ? "triggered" : "without a trigger"));
	} else {
		put(kValue, 23, "none", StatusItem::DIM);
	}
	if (const QStringList d = about("dead"); d.size() >= 2 && s.seq) {
		put(kLabel, 24, "Between segments");
		put(kValue, 24, QString("%1 \u00b5s not armed, %2 \u00b5s at most").arg(d[0], d[1]));
	} else if (s.seq && u->seq_running) {
		put(kLabel, 24, "Sequence");
		put(kValue, 24, QString("%1 of %2 segments").arg(u->seq_done).arg(s.seq_count));
	}
	put(kLabel, 25, "Persistence");
	put(kValue, 25, ps.on ? QString("On, %1 sweeps").arg(grouped(persistSweeps())) : "Off");
}

// --- System: the instrument, and every version of ours ---

void Scope::statusSystem()
{
	const QStringList fw = about("firmware"), board = about("board"), mem = about("memory"), cb = about("calibration");
	const QString unknown = !live ? "no adapter link" : stAboutNone ? "its firmware is older than this page" : "asking...";
	double row = 2;
	const auto line = [&](const QString &name, const QString &value, StatusItem::Kind kind = StatusItem::INK) {
		put(kLabel, row, name);
		put(kValue, row++, value, kind);
	};
	const auto sub = [&](const QString &text) { put(kValue, row++, text, StatusItem::DIM); };

	put(26, 0, "SYSTEM STATUS", StatusItem::HEAD);
	put(0, row++, "Instrument", StatusItem::HEAD);
	line("Model", !live ? "simulated signals" : board.isEmpty() ? unknown : "LeCroy " + board[0], live && !board.isEmpty() ?
	    StatusItem::INK : StatusItem::DIM);
	if (mem.size() >= 2) {
		const double one = mem[1].toDouble();
		const int m = int(one / 1e6);		// as the Record menu has it

		line("Acquisition memory", m < 1 ? QString("%1 points per channel").arg(grouped(one)) :
		    QString("%1 M (%2 points) per channel").arg(m).arg(grouped(one)));
		if (u->comb_ok && m >= 1)
			sub(QString("%1 M on two inputs, %2 M on one").arg(2 * m).arg(4 * m));
	}
	if (!cb.isEmpty())
		line("Calibration", QString("%1, version %2, checksum %3").arg(cb[0], cb.value(1), cb.value(2)));
	else if (!stAbout.isEmpty())
		line("Calibration", "none loaded", StatusItem::WARN);
	if (const QDate d = QDate::fromString(cb.value(3), Qt::ISODate); d.isValid())
		sub("saved " + date(d.startOfDay()));
	/* 42 characters fit beside the menu */
	if (const QStringList z = about("zero"); z.size() >= 4) {
		const int min = z[1].toInt() / 60;
		const QString ago = min < 1 ? QString("just now") : QString("%1 min ago").arg(min);

		if (z[0] == "failed")
			put(kValue, row++, "an input's zero not found, " + ago, StatusItem::WARN);
		else
			sub("zeros found " + ago + (z[0] == "off" ? QString(", automatic off") : QString(" at %1 \u00b0C").arg(z[2])));
	}


	row++;
	put(0, row++, "Firmware and software", StatusItem::HEAD);
	if (fw.size() >= 2) {		// date, time, commit: the name of the image is MMDD-HHMM
		const QDateTime t = QDateTime::fromString(fw[0] + " " + fw[1], "yyyy-MM-dd HH:mm");

		line("Adapter firmware", t.isValid() ? t.toString("MMdd-HHmm") : fw.join(' '));
		if (t.isValid())
			sub(QString("built %1 %2%3").arg(date(t), fw[1], fw.size() > 2 ? ", commit " + fw[2] : QString()));
		line("  its system", "RTEMS " + about("system").value(0).remove("rtems-"));	// "rtems-7.0.0 (CPU/model/BSP)"
	} else {
		line("Adapter firmware", unknown, StatusItem::DIM);
	}
	static const struct { const char *name, *pkg; } own[] = {
		{ "Scope screen", "lc-scopegui" }, { "Start service", "lc-adapterd" },
	};
	for (const auto &o : own) {
		const Package p = package(o.pkg);

		if (p.version.isEmpty())
			line(o.name, "not a package here", StatusItem::DIM);
		else
			line(o.name, QString("%1, installed %2").arg(p.version, date(p.installed)));
	}
	line("Front panel", panelVersion < 0 ? QString("no panel link") : QString("%1, 68HC05 version %2").arg(panelModel.toUpper())
	    .arg(panelVersion, 2, 16, QChar('0')), panelVersion < 0 ? StatusItem::DIM : StatusItem::INK);

	row++;
	put(0, row++, "Display computer", StatusItem::HEAD);
	line("System", QSysInfo::prettyProductName());
	line("Kernel", (QSysInfo::kernelType() == "linux" ? QString("Linux") : QSysInfo::kernelType()) + " " + QSysInfo::kernelVersion() + ", " + QSysInfo::currentCpuArchitecture());
	line("Qt", qVersion());
	line("Main memory", megabytes(host().memTotal) + " for Linux");
	if (const QStringList h = about("heap"); h.size() >= 2)
		line("Adapter's memory", megabytes(h[1].toDouble()) + " for programs");
}

// --- Text & Times: the triggers of the last sequence, or of the last acquisitions ---

void Scope::statusTimes()
{
	put(26, 0, "TRIGGER TIMES", StatusItem::HEAD);
	if (!u->s.seq) {
		put(2, 2, "Acquisition", StatusItem::HEAD);
		putRight(47, 2, "since the one before", StatusItem::HEAD);
		putRight(60, 2, "sweeps", StatusItem::HEAD);
		if (ui_rolling(u) || dmOn)
			put(2, 4, ui_rolling(u) ? "a roll has no triggers" : "none in a demodulation", StatusItem::DIM);
		else if (stShots.empty())
			put(2, 4, "none yet", StatusItem::DIM);
		double row = 4;
		for (auto i = stShots.rbegin(); i != stShots.rend(); ++i) {	// the newest first
			put(2, row, date(i->when) + " " + i->when.toString("hh:mm:ss.zzz"));
			if (i + 1 != stShots.rend())
				putRight(47, row, measText(double(i->us - (i + 1)->us) * 1e-6, "s", -6, 7));
			putRight(60, row, QString::number(i->sweeps));
			if (!i->triggered)
				put(61, row, "auto", StatusItem::DIM);
			row++;
		}
		return;
	}
	put(1, 2, "Segment", StatusItem::HEAD);
	put(13, 2, "Time", StatusItem::HEAD);
	putRight(49, 2, "since Segment 1", StatusItem::HEAD);
	putRight(66, 2, "between Segments", StatusItem::HEAD);
	if (stSeq.s.empty()) {
		put(2, 4, !live ? "the times come from the adapter" : u->seq_running ? QString("%1 of %2 segments").arg(u->seq_done).arg(u->s.seq_count) :
		    stSeq.stamp == 0 ? "no sequence yet" : "asking...", StatusItem::DIM);
		return;
	}
	const int before = stSeq.first > 1 ? 1 : 0;	// the first of the times is the one before the page's
	for (size_t i = size_t(before); i < stSeq.s.size(); i++) {
		const double row = 4 + double(i) - before;
		const double t = stSeq.s[i];
		const int n = stSeq.first - before + int(i);
		const QDateTime when = stSeq.end.addMSecs(qint64((t - stSeq.total) * 1000));

		putRight(5, row, QString("%1)").arg(n));
		put(6, row, date(when) + " " + when.toString("hh:mm:ss"));
		if (n > 1)
			putRight(49, row, clockTime(t));
		if (i > 0)
			putRight(66, row, clockTime(t - stSeq.s[i - 1]));
	}
	if (stSeq.segments > 1 && stSeq.total > 0)
		put(1, 25, QString("%1 segments in %2, one every %3").arg(stSeq.segments).arg(lcEng(stSeq.total, "s", 4),
		    lcEng(stSeq.total / (stSeq.segments - 1), "s", 4)), StatusItem::DIM);
}

// --- Waveform: what the frame on the screen has, channel by channel or trace by trace ---

void Scope::statusWaveform()
{
	const struct wave_hdr &h = u->hdr;
	static const char *const chNames[] = { "Trigger date", "time", "V/div", "Offset", "Coupling", "BW-Limit", "Highest", "Lowest", "Time/div",
		"Trigger at", "Time/pnt", "Pnts/div", "Record Type", "Record", "Points shown", "Sweeps" };
	static const double chRows[] = { 4, 5, 8, 9, 10, 11, 12, 13, 16, 17, 18, 19, 21, 22, 23, 24 };

	put(28, 0, "WAVEFORM", StatusItem::HEAD);
	if (stMath) {
		static const char *const names[] = { "Function", "Trace", "Units/div", "Position", "Scale/div", "Points", "Scale/pnt", "From", "Record Type",
			"Sweeps", "Highest", "Lowest" };

		for (int i = 0; i < 12; i++)
			put(kLabel, 4 + i, names[i]);
		for (int k = 0; k < WM_TRACES; k++) {
			const struct wm_wave &o = wm.out[k];
			const TraceView &v = views[k];
			const double col = 27 + 13 * k;
			char name[32];
			double left, xdiv, hi = -INFINITY, lo = INFINITY;
			const QString un = QString::fromLatin1(o.unit), x = o.freq ? "Hz" : "s";

			putSource(col - 6, 2, WM_CHANNELS + k);
			putRight(col, 4, QString::fromLatin1(wm_name(&wm.def[k], name, sizeof(name))));
			putRight(col, 5, wm.show[k] ? "On" : "Off", wm.show[k] ? StatusItem::INK : StatusItem::DIM);
			if (!wm.show[k] || !o.valid) {
				if (wm.show[k] && o.err != nullptr)
					putRight(col, 6, QString::fromLatin1(o.err).left(12), StatusItem::WARN);
				continue;
			}
			traceAxis(k, &left, &xdiv);
			for (uint32_t i = 0; i < o.n; i++) {
				if (o.y[i] > hi)
					hi = double(o.y[i]);
				if (double(o.envelope ? o.y2[i] : o.y[i]) < lo)
					lo = double(o.envelope ? o.y2[i] : o.y[i]);
			}
			putRight(col, 6, lcEng(v.ydiv, un));
			putRight(col, 7, QString("%1 div").arg(v.ypos, 0, 'f', 2));
			putRight(col, 8, lcEng(xdiv, x));
			putRight(col, 9, grouped(o.n));
			putRight(col, 10, lcEng(o.dx, x));
			putRight(col, 11, lcEng(left, x));
			putRight(col, 12, o.freq ? "SPECTRUM" : o.envelope ? "EXTREMA" : wm.def[k].type == WM_AVERAGE ? "AVERAGE" : "SINGLE");
			putRight(col, 13, grouped(o.sweeps));
			if (hi >= lo) {
				putRight(col, 14, lcEng(hi, un));
				putRight(col, 15, lcEng(lo, un));
			}
		}
		return;
	}
	for (size_t i = 0; i < std::size(chNames); i++)
		put(i == 1 ? kLabel + 8 : kLabel, chRows[i], chNames[i]);
	put(0, 7, "Vertical", StatusItem::HEAD);
	put(0, 15, "Horizontal", StatusItem::HEAD);
	for (int k = 0; k < UI_CHANNELS; k++) {
		const double col = 27 + 13 * k;
		const struct wave_ch &c = h.ch[k];

		putSource(col - 6, 2, k);
		if (!u->have_frame || !(h.ch_mask & (1u << k)) || h.points == 0) {
			putRight(col, 4, "not acquired", StatusItem::DIM);
			continue;
		}
		const double cpd = c.counts_per_div > 0 ? c.counts_per_div : UI_COUNTS_PER_DIV;
		const double pts = u->roll_points > 0 && ui_rolling(u) ? u->roll_points : h.points;
		const auto mm = std::minmax_element(u->data[k], u->data[k] + int(pts));
		double vdiv, off;

		frameScale(k, &vdiv, &off);
		if (statusWhen().isValid()) {
			putRight(col, 4, QLocale::c().toString(statusWhen(), "dd-MMM-yy"));
			putRight(col, 5, statusWhen().toString("hh:mm:ss"));
		}
		putRight(col, 8, lcEng(vdiv, "V"));
		putRight(col, 9, lcEng(off * vdiv, "V"));
		putRight(col, 10, lcCoupling(c.coupling, true));
		putRight(col, 11, c.bwl == WAVE_BWL_25M ? "25 MHz" : c.bwl == WAVE_BWL_200M ? "200 MHz" : "Off");
		if (*mm.second == INT8_MAX)
			putRight(col, 12, "OVERFLOW", StatusItem::WARN);
		else
			putRight(col, 12, lcEng((*mm.second / cpd - off) * vdiv, "V"));
		if (*mm.first == INT8_MIN)
			putRight(col, 13, "UNDERFLOW", StatusItem::WARN);
		else
			putRight(col, 13, lcEng((*mm.first / cpd - off) * vdiv, "V"));
		putRight(col, 16, lcEng(ui_tdiv_s(u), "s"));
		putRight(col, 17, QString("%1 div").arg(ui_trig_div(u), 0, 'f', 1));
		putRight(col, 18, lcEng(h.sample_ns * 1e-9, "s"));
		putRight(col, 19, h.sample_ns > 0 ? grouped(ui_tdiv_s(u) * 1e9 / h.sample_ns) : "");
		putRight(col, 21, h.status & WAVE_ST_SEQ ? "SEQUENCE" : h.status & WAVE_ST_RIS ? "RIS" : ui_rolling(u) ? "ROLL" :
		    h.status & WAVE_ST_PEAK ? "PEAK DETECT" : "SINGLE");
		putRight(col, 22, grouped(h.rec_points));
		putRight(col, 23, grouped(pts));
		putRight(col, 24, h.status & WAVE_ST_SEQ ? QString("%1 seg").arg(h.seg_done) : persisted(k) ? grouped(pSweeps) : "1");
	}
}

// --- Memory Used ---

void Scope::statusMemory()
{
	const QStringList mem = about("memory"), heap = about("heap");
	const unsigned in = ui_inputs(u), inputs = unsigned(__builtin_popcount(in));
	double row = 2, maps = 0;
	const auto used = [&](const QString &name, double part, double all, const QString &a, const QString &b) {
		put(kLabel, row, name);
		if (all > 0) {
			putBar(kValue, row, 12, part / all);
			putRight(kValue + 19, row, QString("%1 %").arg(100 * part / all, 0, 'f', part < 0.0995 * all ? 1 : 0));
			put(kValue + 21, row, a + " of " + b);
		} else {
			put(kValue, row, "not known", StatusItem::DIM);
		}
		row++;
	};

	put(27, 0, "MEMORY USED", StatusItem::HEAD);
	put(0, row++, "Acquisition memory of an input", StatusItem::HEAD);
	const double most = mem.size() >= 2 ? mem[1].toDouble() * 4 / inputs : ui_record_max(u);
	const double rec = mem.size() >= 2 ? mem[0].toDouble() : ui_samples(u);
	const double all = u->s.seq ? rec * u->s.seq_count : rec;
	used("Record", all, std::max(most, all), lcEng(all, "", 4).trimmed(), lcEng(std::max(most, all), "pts", 4));
	if (u->s.seq)
		put(kValue, row++, QString("%1 segments of %2 pts (%3 at most)").arg(u->s.seq_count).arg(grouped(rec)).arg(ui_seq_max(u)), StatusItem::DIM);

	row++;
	put(0, row, "Records of the screen", StatusItem::HEAD);
	putRight(kValue + 12, row, "points", StatusItem::HEAD);
	putRight(kValue + 26, row++, "bytes", StatusItem::HEAD);
	for (int k = 0; k < WM_SOURCES; k++) {
		const bool ch = k < WM_CHANNELS;
		const bool there = ch ? u->have_frame && (u->hdr.ch_mask & (1u << k)) : wm.out[k - WM_CHANNELS].n > 0;
		const double n = ch ? u->hdr.points : wm.out[k - WM_CHANNELS].n;

		if (!there)
			continue;
		char name[32];
		putSource(kLabel, row, k);
		put(kLabel + 3, row, ch ? "channel" : QString::fromLatin1(wm_name(&wm.def[k - WM_CHANNELS], name, sizeof(name))));
		putRight(kValue + 12, row, grouped(n));
		// the channels as they came and in volts; a trace's values, an envelope's twice
		putRight(kValue + 26, row, grouped(n * (ch ? 1 + sizeof(float) : sizeof(float) * (wm.out[k - WM_CHANNELS].envelope ? 2 : 1))));
		if (!sourceShown(k))
			put(kValue + 28, row, "inactive", StatusItem::DIM);
		row++;
	}
	for (const auto &m : pmap)
		maps += m != nullptr;
	if (maps > 0) {
		put(kLabel, row, "Persistence maps");
		putRight(kValue + 12, row, QString::number(maps));
		putRight(kValue + 26, row++, grouped(maps * sizeof(struct pm_map)));
	}

	const Host &h = host();
	row++;
	put(0, row++, "Computers", StatusItem::HEAD);
	used("Scope screen", h.own, h.memTotal, megabytes(h.own), megabytes(h.memTotal));
	used("  all programs", h.memTotal - h.memFree, h.memTotal, megabytes(h.memTotal - h.memFree), megabytes(h.memTotal));
	used("  disk", h.diskTotal - h.diskFree, h.diskTotal, megabytes(h.diskTotal - h.diskFree), megabytes(h.diskTotal));
	const double hf = heap.value(0).toDouble(), ht = heap.value(1).toDouble();
	used("Adapter", ht - hf, ht, megabytes(ht - hf), megabytes(ht));
}

// --- Adapter: how it and the two computers do ---

void Scope::statusAdapter()
{
	const QStringList board = about("board"), clock = about("clock"), dead = about("dead"), at = about("time");
	const QString temp = about("temperature").value(0);
	double row = 2;
	const auto line = [&](const QString &name, const QString &value, StatusItem::Kind kind = StatusItem::INK) {
		put(kLabel, row, name);
		put(kValue, row++, value, kind);
	};

	put(25, 0, "ADAPTER STATUS", StatusItem::HEAD);
	put(0, row++, "Adapter", StatusItem::HEAD);
	if (stAbout.isEmpty()) {
		line("State", !live ? "no link" : stAboutNone ? "its firmware is older than this page" : "asking...", StatusItem::DIM);
	} else {
		const qint64 up = about("uptime").value(0).toLongLong();
		const bool ready = board.value(1) == "ready";

		line("State", board.value(0) + (ready ? ", ready" : board.value(1) == "off" ? ": the bus is off" : ": waits for its start"),
		    ready ? StatusItem::INK : StatusItem::WARN);
		line("Running for", duration(up) + ", reset before it: " + about("reset").join(' '));
		if (at.size() >= 3) {		// UTC
			const QDateTime t = QDateTime::fromString(at[0] + "T" + at[1] + "Z", Qt::ISODate).toLocalTime();

			if (at[2] == "none")
				line("Clock", "not set: no battery, no network yet", StatusItem::WARN);
			else
				line("Clock", QString("%1 %2, %3").arg(date(t), t.toString("hh:mm:ss"),
				    at[2] == "chip" ? "from its clock chip" : "set by the network"));
		}
		if (!temp.isEmpty())
			line("Temperature", temp + " \u00b0C");
		if (clock.size() >= 3)
			line("Bus clocks", QString("BCK %1 MHz, HBCKC %2 MHz, %3 ns after it").arg(clock[0], clock[1])
			    .arg(clock[2].toDouble(), 0, 'f', 2));
		else
			line("Bus clocks", "16 MHz, from the adapter's oscillator");
		line("Buffer memory", QString("read %1, %2 ns between reads").arg(about("dma").value(0) == "1" ? "by DMA" : "by the processor",
		    about("gap").value(0)));
		line("Silent addresses", about("silent").value(0) + " since the start");
		if (dead.size() >= 2)
			line("Between segments", QString("%1 \u00b5s, %2 \u00b5s at most").arg(dead[0], dead[1]));
	}

	row++;
	put(0, row++, "Link", StatusItem::HEAD);
	line("Address", adapterHost.isEmpty() ? "none (simulated signals)" : adapterHost);
	if (live)
		line("Up since", QString("%1 %2, connection %3").arg(date(stLink.since), stLink.since.toString("hh:mm:ss")).arg(stLink.ups));
	if (!stLink.why.isEmpty())
		line(live ? "Lost before by" : "Lost by", stLink.why, live ? StatusItem::DIM : StatusItem::WARN);
	if (live) {
		line("Frames", QString("%1 /s, %2 kB/s, each after %3 ms").arg(double(u->fps), 0, 'f', u->fps < 10 ? 1 : 0)
		    .arg(stRate.byteRate / 1000, 0, 'f', 0).arg(stRate.answerMs, 0, 'f', 1));
		line("Sweeps", QString("%1 /s").arg(stRate.sweepRate, 0, 'f', stRate.sweepRate < 10 ? 1 : 0));
	}
	line("Failed commands", stLink.failed == 0 ? QString("none") : QString("%1, last %2").arg(stLink.failed).arg(stLink.error),
	    stLink.failed == 0 ? StatusItem::INK : StatusItem::WARN);
	line("Front panel", link.isEmpty() ? "no link" : link);

	const Host &h = host();
	row++;
	put(0, row++, "Display computer", StatusItem::HEAD);
	line("Running for", duration(qint64(h.up)));
	if (!std::isnan(h.busy))
		line("Processor use", QString("%1 % of %2 processors").arg(100 * h.busy, 0, 'f', 0).arg(h.cpus));
	if (!std::isnan(h.temp))
		line("Temperature", QString("%1 \u00b0C").arg(h.temp, 0, 'f', 1), h.temp > 90 ? StatusItem::WARN : StatusItem::INK);
	line("Network", h.addresses.isEmpty() ? "none" : h.addresses.join(", "));
}

// --- the page's life ---

void Scope::statusBuild()
{
	stItems.clear();
	switch (stPage) {
	case ST_ACQUISITION:
		statusAcquisition();
		break;
	case ST_SYSTEM:
		statusSystem();
		break;
	case ST_TIMES:
		statusTimes();
		break;
	case ST_WAVEFORM:
		statusWaveform();
		break;
	case ST_MEMORY:
		statusMemory();
		break;
	default:
		statusAdapter();
		break;
	}
}

// Text & Times is open and does not have the last sequence's times: the next one waits for them (requestNext()), as the adapter
// has the times of one only
bool Scope::statusWantsTimes() const
{
	return statusOn() && stPage == ST_TIMES && u->s.seq && stSeq.stamp != 0 &&
	    (stSeq.out > 0 || stSeq.asked != stSeq.stamp || stSeq.askedFirst != stFirst);
}

// While a page is open: ask the adapter, and make the page again
void Scope::statusTick()
{
	if (!statusOn()) {
		stBuilt.invalidate();
		return;
	}
	if (live && !stAboutOut && !stAboutNone && stPage != ST_TIMES && stPage != ST_WAVEFORM && (!stAsked.isValid() || stAsked.elapsed() >= kHostMs)) {
		stAboutOut = true;
		stAsked.start();
		wl.ask("about");
	}
	if (live && stSeq.out == 0 && statusWantsTimes()) {
		stFirst = std::clamp(stFirst, 1, std::max(1, int(stSeq.segments) - kTimesRows + 1));
		stSeq.out = 2;
		stSeq.asked = stSeq.stamp;
		stSeq.askedFirst = stFirst;
		// the page's segments with the one before them, and the last one
		wl.ask(QString("seq584 times %1 %2").arg(std::max(1, stFirst - 1)).arg(kTimesRows + (stFirst > 1 ? 1 : 0)));
		wl.ask(QString("seq584 times %1 1").arg(stSeq.segments));
	}
	if (stBuilt.isValid() && stBuilt.elapsed() < kPageMs)
		return;
	stBuilt.start();
	statusBuild();
}

// true: the answer to a question of statusTick()
bool Scope::statusAnswer(const QString &line, int rc, const QString &output)
{
	if (line == "about") {
		stAboutOut = false;
		stAboutNone = rc == 127;
		if (rc == 0) {
			stAbout.clear();
			for (const QString &l : output.split('\n', Qt::SkipEmptyParts)) {
				QStringList f = l.split(' ', Qt::SkipEmptyParts);

				if (f.size() >= 2)
					stAbout.insert(f.takeFirst(), f);
			}
		}
		stBuilt.invalidate();
		return true;
	}
	if (!line.startsWith("seq584 times"))
		return false;

	stSeq.out = std::max(0, stSeq.out - 1);
	static const QRegularExpression re("^(\\d+) (-?[\\d.]+) ms");
	const int from = line.section(' ', 2, 2).toInt(), n = line.section(' ', 3, 3).toInt();
	std::vector<double> t;

	for (const QString &l : output.split('\n', Qt::SkipEmptyParts))
		if (const auto m = re.match(l); m.hasMatch())
			t.push_back(m.captured(2).toDouble() * 1e-3);
	// fewer than there were: something else has been acquired since, and the page keeps what it has
	if (int(t.size()) != std::min(n, int(stSeq.segments) - from + 1))
		return true;
	if (n == 1 && from == int(stSeq.segments)) {
		stSeq.total = t[0];
	} else {
		stSeq.s = std::move(t);
		stSeq.first = stSeq.askedFirst;
	}
	return true;
}

// a frame with new data has come, of so many sweeps; again: of a sequence that was there already
void Scope::statusFrame(unsigned sweeps, bool again)
{
	const struct wave_hdr &h = u->hdr;

	if (again)
		return;
	stRate.sweeps += sweeps;
	if (h.status & WAVE_ST_ROLL)
		return;
	if (h.status & WAVE_ST_SEQ) {
		if (h.seg_done == 0)
			return;
		stRate.sweeps += h.seg_done - 1;
		stSeq.stamp++;
		stSeq.segments = h.seg_done;
		stSeq.end = QDateTime::currentDateTime();
		return;
	}
	stShots.push_back({ QDateTime::currentDateTime(), h.time_us, sweeps, (h.status & WAVE_ST_TRIGGERED) != 0 });
	while (stShots.size() > kShots)
		stShots.pop_front();
}
