#include "panelboard.h"
#include "scope.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <iterator>
#include <map>
#include <utility>

#ifdef __linux__
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

extern "C" {
#include "ddcci.h"
}

static const uint8_t kCodes[PanelBoard::SETTINGS] = { DDC_BRIGHTNESS, DDC_CONTRAST, DDC_RED_GAIN, DDC_GREEN_GAIN, DDC_BLUE_GAIN,
	DDC_RED_BLACK, DDC_GREEN_BLACK, DDC_BLUE_BLACK, DDC_VOLUME, DDC_COLOR_PRESET, DDC_SHARPNESS, DDC_OSD, DDC_OSD_LANGUAGE };
static const int kTries = 3;
static const int kResetMs = 1500;

// --- the bus, in the thread ---

struct PanelBus : QObject {
	QString name;
	int fd = -1;
	std::map<uint8_t, std::pair<int, int>> sim;	// now, max; as our board answered

	explicit PanelBus(const QString &n) : name(n)
	{
		if (name == "sim")
			sim = { { DDC_BRIGHTNESS, { 50, 100 } }, { DDC_CONTRAST, { 84, 100 } }, { DDC_COLOR_PRESET, { 5, 11 } },
				{ DDC_RED_GAIN, { 50, 100 } }, { DDC_GREEN_GAIN, { 50, 100 } }, { DDC_BLUE_GAIN, { 50, 100 } },
				{ DDC_VOLUME, { 50, 100 } }, { DDC_RED_BLACK, { 80, 100 } }, { DDC_GREEN_BLACK, { 80, 100 } },
				{ DDC_BLUE_BLACK, { 80, 100 } }, { DDC_SHARPNESS, { 2, 4 } }, { DDC_OSD, { 1, 2 } },
				{ DDC_OSD_LANGUAGE, { 2, 13 } } };
	}

	~PanelBus() override { close(); }

#ifdef __linux__
	void close()
	{
		if (fd >= 0)
			::close(fd);
		fd = -1;
	}

	bool open()
	{
		QString dev = name;

		if (fd >= 0)
			return true;
		if (dev.isEmpty()) {
			for (const QString &b : QDir("/sys/bus/i2c/devices").entryList({ "i2c-*" })) {
				QFile f("/sys/bus/i2c/devices/" + b + "/name");

				if (f.open(QIODevice::ReadOnly) && f.readAll().trimmed().endsWith(".dp-bridge"))
					dev = "/dev/" + b;
			}
			if (dev.isEmpty())
				return false;
		}
		fd = ::open(dev.toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
		if (fd < 0 || ioctl(fd, I2C_SLAVE, DDC_ADDR) != 0) {
			qWarning("panel board: %s: %s", qPrintable(dev), strerror(errno));
			close();
			return false;
		}
		return true;
	}

	bool write(const uint8_t *msg, int n) { return ::write(fd, msg, size_t(n)) == n; }
	bool read(uint8_t *msg, int n) { return ::read(fd, msg, size_t(n)) == n; }
#else
	void close() {}
	bool open() { return false; }
	bool write(const uint8_t *, int) { return false; }
	bool read(uint8_t *, int) { return false; }
#endif

	int get(uint8_t code, int *now, int *max)	// ddc_answer()'s
	{
		uint8_t ask[DDC_GET_LEN], msg[DDC_ANSWER_LEN];
		uint16_t a = 0, b = 0;
		int rc = -1;

		if (name == "sim") {
			QThread::msleep(DDC_ANSWER_MS + DDC_PAUSE_MS);
			if (sim.count(code) == 0)
				return 1;
			*now = sim[code].first;
			*max = sim[code].second;
			return 0;
		}
		if (!open())
			return -1;
		ddc_get(code, ask);
		for (int t = 0; t < kTries && rc < 0; t++) {
			if (write(ask, DDC_GET_LEN)) {
				QThread::msleep(DDC_ANSWER_MS);
				if (read(msg, DDC_ANSWER_LEN))
					rc = ddc_answer(code, msg, &a, &b);
			}
			QThread::msleep(DDC_PAUSE_MS);
		}
		*now = a;
		*max = b;
		return rc;
	}

	int set(uint8_t code, int to)
	{
		uint8_t msg[DDC_SET_LEN];
		bool ok = false;

		if (name == "sim") {
			QThread::msleep(DDC_PAUSE_MS);
			if (code == DDC_FACTORY_RESET)
				sim = PanelBus("sim").sim;
			else
				sim[code].first = to;
			return 0;
		}
		if (!open())
			return -1;
		ddc_set(code, uint16_t(to), msg);
		for (int t = 0; t < kTries && !ok; t++) {
			ok = write(msg, DDC_SET_LEN);
			QThread::msleep(DDC_PAUSE_MS);
		}
		return ok ? 0 : -1;
	}
};

// --- the settings ---

PanelBoard::PanelBoard(const QString &name, QObject *parent) : QObject(parent), bus(new PanelBus(name))
{
	bus->moveToThread(&thread);
	connect(&thread, &QThread::finished, bus, &QObject::deleteLater);
	thread.setObjectName("panelboard");
	thread.start();
}

PanelBoard::~PanelBoard()
{
	thread.quit();
	thread.wait();
}

void PanelBoard::open()
{
	first = true;
	toRead = (1u << SETTINGS) - 1;
	next();
}

void PanelBoard::set(int s, int to)
{
	if (!v[s].known || to == v[s].now)
		return;
	v[s].now = to;
	toSet |= 1u << s;
	next();
}

void PanelBoard::factoryReset()
{
	toReset = true;
	toSet = 0;
	next();
}

// what is to be set goes before what is to be read
void PanelBoard::next()
{
	if (busy)
		return;
	if (!toReset && toSet == 0 && toRead == 0) {
		if (first) {
			first = false;
			for (Value &x : v)
				x.was = x.now;
			emit changed();
		}
		return;
	}
	const bool reset = std::exchange(toReset, false), wr = !reset && toSet != 0;
	const int s = reset ? int(SETTINGS) : __builtin_ctz(wr ? toSet : toRead);
	const int to = wr ? v[s].now : 0;

	busy = true;
	if (wr)
		toSet &= ~(1u << s);
	else if (!reset)
		toRead &= ~(1u << s);
	QMetaObject::invokeMethod(bus, [this, s, wr, to] {
		int rc, now = 0, max = 0;

		if (s == SETTINGS) {
			rc = bus->set(DDC_FACTORY_RESET, 1);
			QThread::msleep(kResetMs);
		} else if (wr) {
			rc = bus->set(kCodes[s], to);
		} else {
			rc = bus->get(kCodes[s], &now, &max);
		}
		QMetaObject::invokeMethod(this, [this, s, wr, rc, now, max] { done(s, wr, rc, now, max); }, Qt::QueuedConnection);
	}, Qt::QueuedConnection);
}

void PanelBoard::done(int s, bool wrote, int rc, int now, int max)
{
	const unsigned all = (1u << SETTINGS) - 1;

	busy = false;
	if (s == SETTINGS) {
		qInfo("panel board: factory reset %s", rc == 0 ? "sent" : "not sent");
		toRead = all;
	} else if (wrote) {
		// what it is now; the colours follow the preset, and the preset a gain
		toRead |= 1u << s;
		if (s == COLOR || (s >= RED && s <= BLUE))
			toRead |= 1u << RED | 1u << GREEN | 1u << BLUE | 1u << COLOR;
	} else {
		if (rc < 0 && s == 0) {		// nobody there: not twelve times more
			here = false;
			toSet = toRead = 0;
			for (Value &x : v)
				x.known = false;
		} else if (rc >= 0) {
			here = true;
		}
		if ((toSet & (1u << s)) == 0) {
			v[s].known = rc == 0;
			if (rc == 0) {
				v[s].now = now;
				v[s].max = max;
			}
		}
		if (rc < 0)
			qWarning("panel board: no answer for setting %02x", kCodes[s]);
	}
	emit changed();
	next();
}

// --- PANEL RTD2556, from Screen Setup ---

struct Choice {
	int value;
	const char *name;
};
static const Choice kColors[] = { { 1, "sRGB" }, { 2, "Native" }, { 4, "5000K" }, { 5, "6500K" }, { 6, "7500K" }, { 8, "9300K" },
	{ 11, "User" } };
static const Choice kLanguages[] = { { 2, "English" }, { 3, "French" }, { 4, "German" }, { 10, "Spanish" }, { 6, "Japanese" },
	{ 1, "Chinese Tr." }, { 13, "Chinese S." } };
static const Choice kOffOn[] = { { 1, "OFF" }, { 2, "On" } };
// what the knobs set: by a step, and no less than
static const struct {
	const char *name, *title;
	int step, least;
} kAdjust[] = { { "Bright", "Brightness", 5, 0 }, { "Contrast", "Contrast", 5, 10 }, { "Red", "Red gain", 1, 0 },
	{ "Green", "Green gain", 1, 0 }, { "Blue", "Blue gain", 1, 0 }, { "R black", "Red black", 1, 0 },
	{ "G black", "Green black", 1, 0 }, { "B black", "Blue black", 1, 0 }, { "Volume", "Volume", 5, 0 } };
static const int kAdjusts = int(std::size(kAdjust));
static const int kResetAskMs = 5000;

// Of what the board has, two are left out: its input and its power mode, which leave the screen dark
void Scope::boardMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "PANEL RTD2556";
	if (!board->answers()) {
		if (board->reading()) {
			m[0].title = "panel board";
			m[0].value = "reading ...";
		} else {
			m[0].action = "NO ANSWER\nTRY AGAIN";
			m[0].press = [this] { board->open(); };
		}
		return;
	}

	const auto choice = [this](LcMenu &q, const char *title, int s, const Choice *c, int n) {
		const PanelBoard::Value &x = board->value(s);

		if (!x.known)
			return;
		q.title = title;
		for (int i = 0; i < n; i++) {
			q.items << c[i].name;
			if (c[i].value == x.now)
				q.sel = i;
		}
		q.press = [this, s, to = c[(q.sel + 1) % n].value] { board->set(s, to); };
	};

	choice(m[0], "Color", PanelBoard::COLOR, kColors, int(std::size(kColors)));
	if (const PanelBoard::Value &x = board->value(PanelBoard::SHARPNESS); x.known) {
		m[1].title = "Sharpness";
		for (int i = 0; i <= x.max; i++)
			m[1].items << QString::number(i);
		m[1].sel = x.now;
		m[1].press = [this, x] { board->set(PanelBoard::SHARPNESS, (x.now + 1) % (x.max + 1)); };
	}
	choice(m[2], "Board Menu", PanelBoard::OSD, kOffOn, 2);
	choice(m[3], "its Language", PanelBoard::LANGUAGE, kLanguages, int(std::size(kLanguages)));
	m[4].action = "FACTORY\nSETTINGS";
	m[4].press = [this] {
		if (boardAsk.isValid() && boardAsk.elapsed() < kResetAskMs) {
			boardAsk.invalidate();
			board->factoryReset();
			notice("panel board: back to its factory settings");
		} else {
			boardAsk.start();
			notice("FACTORY SETTINGS of the panel board: press again to confirm");
		}
	};

	const auto step = [this](int d) { boardAt = ((boardAt + d) % kAdjusts + kAdjusts) % kAdjusts; };
	const PanelBoard::Value &x = board->value(boardAt);
	const auto &a = kAdjust[boardAt];

	m[5].title = "Adjust";
	for (const auto &k : kAdjust)
		m[5].items << k.name;
	m[5].sel = boardAt;
	m[5].press = [step] { step(1); };
	m[5].turn = step;
	m[6].title = a.title;
	if (!x.known) {
		m[6].value = "not there";
		return;
	}
	m[6].value = QString("%1 of %2\nkey: %3").arg(x.now).arg(x.max).arg(x.was);
	m[6].press = [this, was = x.was] { board->set(boardAt, was); };
	m[6].turn = [this, &a](int d) {
		const PanelBoard::Value &y = board->value(boardAt);
		const int on = (d > 0 ? y.now / a.step : (y.now + a.step - 1) / a.step) + d;	// whole steps

		board->set(boardAt, std::clamp(on * a.step, std::min(a.least, y.max), y.max));
	};
}
