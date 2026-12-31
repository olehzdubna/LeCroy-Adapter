// The settings of the panel's controller board (RTD2556VD), by DDC/CI over the DisplayPort link (docs/20 §7). A setting takes
// the board about 0.1 s, so a thread does it, one at a time; a value that a knob turns further meanwhile is sent once.
#pragma once

#include <QObject>
#include <QString>
#include <QThread>

struct PanelBus;

class PanelBoard : public QObject {
	Q_OBJECT
public:
	enum Setting { BRIGHTNESS, CONTRAST, RED, GREEN, BLUE, RED_BLACK, GREEN_BLACK, BLUE_BLACK, VOLUME, COLOR, SHARPNESS, OSD,
		LANGUAGE, SETTINGS };
	struct Value {
		bool known = false;	// the board has it and said so
		int now = 0, max = 0;
		int was = 0;		// when open() was called
	};

	// the I2C bus: "" for the DisplayPort bridge's, "sim" for a simulated board, or a device's name
	explicit PanelBoard(const QString &bus, QObject *parent = nullptr);
	~PanelBoard() override;

	void open();			// ask for them all
	bool reading() const { return first; }
	bool answers() const { return here; }
	const Value &value(int s) const { return v[s]; }
	void set(int s, int to);
	void factoryReset();

signals:
	void changed();

private:
	void next();
	void done(int s, bool wrote, int rc, int now, int max);

	QThread thread;
	PanelBus *bus;			// lives in the thread
	Value v[SETTINGS];
	unsigned toSet = 0, toRead = 0;	// a bit a setting
	bool toReset = false;
	bool busy = false, first = false, here = false;
};
