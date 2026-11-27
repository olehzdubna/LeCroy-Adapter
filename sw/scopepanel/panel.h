// The 93xx front panel as widgets: keys and knobs named as in panel/fp_map.c (fp_map_9304), so the same names reach
// the screen core from this mock-up and from the real panel.
#pragma once

#include <QDial>
#include <QWidget>

class Knob : public QDial {
	Q_OBJECT
public:
	Knob(const QString &name, int size, QWidget *parent = nullptr);

signals:
	void turned(const QString &name, int delta);

private:
	QString n;
	int last = 0;
};

class Panel : public QWidget {
	Q_OBJECT
public:
	enum Kind { SoftKeys, Controls };
	explicit Panel(Kind kind, QWidget *parent = nullptr);
	// names used here that fp_map_9304 does not have (should be none)
	static QStringList unknownNames();

signals:
	void key(const QString &name);
	void knob(const QString &name, int delta);

private:
	QWidget *button(const QString &name, const QString &label = QString(), int w = 0);
	QWidget *knobBox(const QString &name, const QString &label, int size);
	static QStringList used;
};
