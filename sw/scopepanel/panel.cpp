#include "panel.h"

#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

extern "C" {
#include "fp_map.h"
}

QStringList Panel::used;

Knob::Knob(const QString &name, int size, QWidget *parent) : QDial(parent), n(name)
{
	setWrapping(true);
	setRange(0, 23);
	setNotchesVisible(true);
	setFixedSize(size, size);
	setToolTip(name);
	connect(this, &QDial::valueChanged, this, [this](int v) {
		int d = v - last;

		if (d > 12)
			d -= 24;
		else if (d < -12)
			d += 24;
		last = v;
		if (d != 0)
			emit turned(n, d);
	});
}

QWidget *Panel::button(const QString &name, const QString &label, int w)
{
	auto *b = new QPushButton(label.isEmpty() ? name : label);

	used << name;
	b->setToolTip(name);
	b->setFocusPolicy(Qt::NoFocus);
	if (w > 0)
		b->setFixedWidth(w);
	connect(b, &QPushButton::clicked, this, [this, name] { emit key(name); });
	return b;
}

QWidget *Panel::knobBox(const QString &name, const QString &label, int size)
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	auto *k = new Knob(name, size);
	auto *t = new QLabel(label);

	used << name;
	l->setContentsMargins(2, 2, 2, 2);
	l->setSpacing(1);
	t->setAlignment(Qt::AlignHCenter);
	l->addWidget(k, 0, Qt::AlignHCenter);
	l->addWidget(t);
	connect(k, &Knob::turned, this, &Panel::knob);
	return w;
}

Panel::Panel(Kind kind, QWidget *parent) : QWidget(parent)
{
	if (kind == SoftKeys) {
		// MENU 1..7 beside the screen's menu column, RETURN and the two menu knobs below
		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(4, 40, 4, 4);
		for (int i = 1; i <= 7; i++) {
			l->addWidget(button(QString("MENU %1").arg(i), QString("▶ %1").arg(i), 56));
			l->addStretch(1);
		}
		l->addWidget(button("RETURN", "RETURN", 56));
		l->addWidget(knobBox("MENU KNOB 1", "MENU 1", 44));
		l->addWidget(knobBox("MENU KNOB 2", "MENU 2", 44));
		return;
	}
	auto *g = new QGridLayout(this);
	g->setContentsMargins(6, 6, 6, 6);

	// top: set-up and display keys
	auto *top = new QGroupBox;
	auto *tl = new QGridLayout(top);
	const char *keys[] = { "AUTO SETUP", "SCREEN DUMP", "SHOW STATUS", "CLEAR SWEEP", "DISPLAY", "UTILITIES",
		"WAVEFORM STORE", "WAVEFORM RECALL", "CURSORS/MEASURE", "PANEL SETUPS", "MATH SETUP" };
	for (int i = 0; i < int(sizeof(keys) / sizeof(keys[0])); i++)
		tl->addWidget(button(keys[i]), i / 4, i % 4);
	g->addWidget(top, 0, 0, 1, 3);

	// zoom and math
	auto *zoom = new QGroupBox("ZOOM + MATH");
	auto *zl = new QGridLayout(zoom);
	const char *zt[] = { "A", "B", "C", "D" };
	for (int i = 0; i < 4; i++)
		zl->addWidget(button(QString("ZOOM TRACE %1").arg(zt[i]), zt[i], 34), 0, i);
	zl->addWidget(button("SELECT A B C D", "SELECT"), 1, 0, 1, 2);
	zl->addWidget(button("RESET"), 1, 2, 1, 2);
	zl->addWidget(knobBox("ZOOM POSITION X", "POS X", 44), 2, 0, 1, 2);
	zl->addWidget(knobBox("ZOOM X", "ZOOM X", 44), 2, 2, 1, 2);
	zl->addWidget(knobBox("ZOOM POSITION Y", "POS Y", 44), 3, 0, 1, 2);
	zl->addWidget(knobBox("ZOOM Y", "ZOOM Y", 44), 3, 2, 1, 2);
	g->addWidget(zoom, 1, 0, 2, 1);

	// timebase
	auto *tb = new QGroupBox("TIMEBASE");
	auto *bl = new QGridLayout(tb);
	bl->addWidget(knobBox("TIME/DIV", "TIME/DIV", 72), 0, 0, 1, 2);
	bl->addWidget(knobBox("DELAY", "DELAY", 44), 1, 0);
	bl->addWidget(button("TIMEBASE SETUP", "SETUP"), 1, 1);
	g->addWidget(tb, 1, 1);

	// trigger
	auto *tr = new QGroupBox("TRIGGER");
	auto *rl = new QGridLayout(tr);
	rl->addWidget(knobBox("LEVEL", "LEVEL", 56), 0, 0, 2, 1);
	rl->addWidget(button("TRIGGER SETUP", "SETUP"), 0, 1);
	rl->addWidget(button("STOP"), 1, 1);
	rl->addWidget(button("AUTO"), 2, 0);
	rl->addWidget(button("NORM"), 2, 1);
	rl->addWidget(button("SNGL"), 3, 0, 1, 2);
	g->addWidget(tr, 1, 2);

	// channels
	auto *ch = new QGroupBox("CHANNELS");
	auto *cl = new QGridLayout(ch);
	for (int i = 0; i < 4; i++)
		cl->addWidget(button(QString("CHANNEL %1").arg(i + 1), QString::number(i + 1), 40), 0, i);
	cl->addWidget(knobBox("VOLTS/DIV", "VOLTS/DIV", 60), 1, 0, 1, 2);
	cl->addWidget(knobBox("OFFSET", "OFFSET", 60), 1, 2, 1, 2);
	cl->addWidget(button("COUPLING"), 2, 0, 1, 2);
	cl->addWidget(button("VAR"), 2, 2, 1, 2);
	cl->addWidget(button("FIND"), 3, 0, 1, 2);
	cl->addWidget(button("ZERO"), 3, 2, 1, 2);
	g->addWidget(ch, 2, 1, 1, 2);

	// trace on/off
	auto *tro = new QGroupBox("TRACE ON/OFF");
	auto *ol = new QHBoxLayout(tro);
	for (int i = 0; i < 4; i++)
		ol->addWidget(button(QString("TRACE %1").arg(i + 1), QString::number(i + 1), 40));
	g->addWidget(tro, 3, 1, 1, 2);
	g->setRowStretch(4, 1);
}

QStringList Panel::unknownNames()
{
	QStringList bad;

	for (const QString &n : used) {
		bool found = false;

		for (int i = 0; i < 64 && !found; i++)
			found = fp_map_9304.button[i] != nullptr && n == fp_map_9304.button[i];
		for (int i = 0; i < 20 && !found; i++)
			found = fp_map_9304.knob[i] != nullptr && n == fp_map_9304.knob[i];
		if (!found)
			bad << n;
	}
	return bad;
}
