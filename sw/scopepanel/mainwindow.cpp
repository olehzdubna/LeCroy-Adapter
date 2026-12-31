#include "mainwindow.h"

#include <QHBoxLayout>
#include <algorithm>
#include <QKeyEvent>
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>

#include "panel.h"

// a sample period as tb9374 takes it: 4n, 20n, 1u, 200u, 1m ...
static QString period(double ns)
{
	if (ns < 1000)
		return QString("%1n").arg(qRound64(ns));
	if (ns < 1e6)
		return QString("%1u").arg(ns / 1e3, 0, 'g', 6);
	if (ns < 1e9)
		return QString("%1m").arg(ns / 1e6, 0, 'g', 6);
	return QString("%1s").arg(ns / 1e9, 0, 'g', 6);
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), u(new struct ui), sim(new struct wave_sim)
{
	struct ui_host host = {
		this,
		[](void *w, int ch, const struct ui_channel *c) { static_cast<MainWindow *>(w)->opVert(ch, *c); },
		[](void *w, double s, uint32_t n) { static_cast<MainWindow *>(w)->opTimebase(s, n); },
		[](void *w, int src, int slope, int cpl, float level) {
			static_cast<MainWindow *>(w)->opTrigger(src, slope, cpl, level);
		},
		nullptr, nullptr, nullptr, nullptr,
	};
	QSettings set("LeCroy-Rejuvinate", "scopepanel");

	std::fill(std::begin(sentBwl), std::end(sentBwl), -1);
	wave_sim_init(sim);
	ui_init(u, &host);
	setWindowTitle("93xx front panel (mock-up)");

	auto *central = new QWidget;
	auto *l = new QHBoxLayout(central);
	screen = new ScreenView(1024, 768);
	auto *soft = new Panel(Panel::SoftKeys);
	auto *ctl = new Panel(Panel::Controls);
	l->setContentsMargins(4, 4, 4, 4);
	l->addWidget(screen, 1);
	l->addWidget(soft);
	l->addWidget(ctl);
	setCentralWidget(central);
	resize(1640, 900);
	for (Panel *p : { soft, ctl }) {
		connect(p, &Panel::key, this, &MainWindow::key);
		connect(p, &Panel::knob, this, &MainWindow::knob);
	}
	if (!Panel::unknownNames().isEmpty())
		qWarning("panel names not in fp_map_9304: %s", qPrintable(Panel::unknownNames().join(", ")));

	auto *tb = addToolBar("link");
	tb->setMovable(false);
	tb->addWidget(new QLabel(" Adapter "));
	hostEdit = new QLineEdit(set.value("host", "192.168.1.42").toString());
	hostEdit->setFixedWidth(140);
	tb->addWidget(hostEdit);
	connectBtn = new QPushButton("Connect");
	tb->addWidget(connectBtn);
	initBtn = new QPushButton("Init 9374");
	initBtn->setToolTip("ad init, init9374 (loads the calibration), then all settings");
	tb->addWidget(initBtn);
	status = new QLabel;
	statusBar()->addWidget(status, 1);

	connect(connectBtn, &QPushButton::clicked, this, [this] { setLive(!live); });
	connect(initBtn, &QPushButton::clicked, this, [this] {
		link.command("ad init");
		link.command("init9374");
		ui_apply_all(u);
	});
	connect(&link, &ScopeLink::connectionChanged, this, [this](bool up, const QString &why) {
		if (up) {
			status->setText("connected to " + hostEdit->text());
			std::fill(std::begin(sentBwl), std::end(sentBwl), -1);
			ui_apply_all(u);
		} else if (live) {
			setLive(false);
			status->setText("link lost: " + why + " (simulating)");
		}
	});
	connect(&link, &ScopeLink::frameReceived, this, &MainWindow::onFrame);
	connect(&link, &ScopeLink::commandDone, this, [this](const QString &line, int rc, const QString &out) {
		if (rc != 0)
			status->setText(line + ": " + out.trimmed().section('\n', -1));
	});

	// one frame asked for and one render per tick: frames beyond the display rate would never be seen
	connect(&timer, &QTimer::timeout, this, &MainWindow::tick);
	timer.start(20);
	fpsClock.start();
	setLive(false);
	initBtn->setEnabled(false);
}

MainWindow::~MainWindow()
{
	QSettings("LeCroy-Rejuvinate", "scopepanel").setValue("host", hostEdit->text());
	// the sockets close after this body and would call back into the deleted ui
	disconnect(&link, nullptr, this, nullptr);
	timer.stop();
	delete u;
	delete sim;
}

void MainWindow::setLive(bool on)
{
	live = on;
	connectBtn->setText(on ? "Disconnect" : "Connect");
	initBtn->setEnabled(on);
	u->have_frame = false;
	u->frames = 0;
	if (on) {
		status->setText("connecting to " + hostEdit->text() + " ...");
		link.connectTo(hostEdit->text());
	} else {
		link.disconnectFrom();
		ui_apply_all(u);	// the simulator gets every setting
		status->setText("simulating (not connected)");
	}
}

void MainWindow::opVert(int ch, const struct ui_channel &c)
{
	wave_sim_vert(sim, ch, &c);
	if (!live)
		return;
	static const char *const cpl[] = { "dc", "ac", "gnd", "dc50" };	// WAVE_CPL_*
	QString n = QString::number(ch + 1);
	link.command(QString("vert %1 %2 %3 %4").arg(n, ui_range_names[c.range], cpl[c.coupling & 3])
	    .arg(c.offset_div, 0, 'f', 2), "vert" + n);
	if (sentBwl[ch] != c.bwl) {	// vert keeps the limit
		sentBwl[ch] = c.bwl;
		link.command(QString("bwl9374 %1 %2").arg(n, c.bwl == WAVE_BWL_25M ? "25m" : c.bwl == WAVE_BWL_200M ? "200m" :
		    "full"), "bwl" + n);
	}
}

void MainWindow::opTimebase(double sample_ns, uint32_t rec)
{
	wave_sim_timebase(sim, sample_ns, rec);
	if (!live)
		return;
	link.command("tb9374 " + period(sample_ns), "tb");
	link.command(QString("rec %1").arg(rec), "rec");
}

void MainWindow::opTrigger(int src, int slope, int cpl, float level_div)
{
	static const char *const cpls[] = { "dc", "ac", "lfrej", "hfrej", "hf" };

	wave_sim_trigger(sim, src, slope, cpl, level_div);
	if (!live)
		return;
	link.command(QString("trig9374 %1 %2 %3c %4").arg(src + 1).arg(slope ? "neg" : "pos")
	    .arg(level_div * UI_COUNTS_PER_DIV, 0, 'f', 1).arg(cpls[cpl]), "trig");
}

// the next frame: from the adapter when connected (one in flight), else from the simulator
void MainWindow::requestFrame()
{
	static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];
	static uint32_t seq;
	struct wave_req req;

	u->busy = live && link.commandsOut();
	if ((live && (!link.isConnected() || link.waiting())) || !ui_next_request(u, &req))
		return;
	if (live) {
		link.request(req);
		return;
	}
	wave_sim_frame(sim, &req, seq++, frame, sizeof(frame));
	ui_frame(u, reinterpret_cast<const struct wave_hdr *>(frame),
	    reinterpret_cast<const int8_t *>(frame + sizeof(struct wave_hdr)));
	fpsFrames++;
}

void MainWindow::onFrame(const QByteArray &f)
{
	ui_frame(u, reinterpret_cast<const struct wave_hdr *>(f.constData()),
	    reinterpret_cast<const int8_t *>(f.constData() + sizeof(struct wave_hdr)));
	fpsFrames++;
}

void MainWindow::tick()
{
	requestFrame();
	if (fpsClock.elapsed() >= 1000) {
		u->fps = float(fpsFrames * 1000.0 / fpsClock.restart());
		fpsFrames = 0;
	}
	screen->render(u);
}

// keyboard: arrows = TIME/DIV and VOLTS/DIV, PgUp/PgDn = OFFSET, +/- = LEVEL, 1..4 = CHANNEL, Space = STOP/AUTO
void MainWindow::keyPressEvent(QKeyEvent *e)
{
	switch (e->key()) {
	case Qt::Key_Left: ui_knob(u, "TIME/DIV", -1); break;
	case Qt::Key_Right: ui_knob(u, "TIME/DIV", 1); break;
	case Qt::Key_Up: ui_knob(u, "VOLTS/DIV", 1); break;
	case Qt::Key_Down: ui_knob(u, "VOLTS/DIV", -1); break;
	case Qt::Key_PageUp: ui_knob(u, "OFFSET", 5); break;
	case Qt::Key_PageDown: ui_knob(u, "OFFSET", -5); break;
	case Qt::Key_Plus: case Qt::Key_Equal: ui_knob(u, "LEVEL", 1); break;
	case Qt::Key_Minus: ui_knob(u, "LEVEL", -1); break;
	case Qt::Key_1: case Qt::Key_2: case Qt::Key_3: case Qt::Key_4:
		ui_key(u, QString("CHANNEL %1").arg(e->key() - Qt::Key_0).toUtf8().constData());
		break;
	case Qt::Key_Space:
		ui_key(u, u->s.trig_mode == UI_TRIG_STOP ? "AUTO" : "STOP");
		break;
	case Qt::Key_Escape: ui_key(u, "RETURN"); break;
	default: QMainWindow::keyPressEvent(e); return;
	}
}
