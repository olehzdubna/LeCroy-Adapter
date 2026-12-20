#include "lcscreen.h"

#include <QGuiApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLocale>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLPaintDevice>
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <cmath>

#include "scope.h"

namespace {

// the canvas: the LC's 640 x 480 screen
const int W = 640, H = 480;
// the grid, 10 x 8 divisions
const int GX = 104, GY = 40, DIV = 40, GW = 10 * DIV, GH = 8 * DIV;
// the menu column: the seven boxes beside MENU 1..7
const int MX = 530, MW = 104, SLOT_Y0 = 58, SLOT_PITCH = 55, SLOT_H = 46;
// bottom block: the acquisition summary's rows
const int ROW0 = 386, ROW = 16;

const QColor bg(0, 0, 0), ink(215, 215, 215), bright(255, 255, 255), dim(125, 125, 125), frameInk(170, 170, 170),
    warn(255, 170, 60);
const QColor chCol[UI_CHANNELS] = { QColor(255, 235, 60), QColor(255, 110, 200), QColor(80, 220, 255),
	QColor(90, 255, 110) };
const char *const tcplNames[] = { "DC", "AC", "LFREJ", "HFREJ", "HF" };
const char *const modeNames[] = { "AUTO", "NORMAL", "SINGLE", "STOPPED" };

QPen cosmetic(const QColor &c, double w)
{
	QPen p(c);

	p.setCosmetic(true);
	p.setWidthF(w);
	return p;
}

}  // namespace

LcScreen::LcScreen(Scope *s) : QOpenGLWindow(QOpenGLWindow::NoPartialUpdate), scope(s)
{
	// antialiased lines in the OpenGL paint engine come from multisampling
	if (qEnvironmentVariableIntValue("SCOPEGUI_AA")) {
		QSurfaceFormat f = format();

		f.setSamples(4);
		setFormat(f);
	}
	setTitle("scopegui");
	font.setFamilies({ "Liberation Mono", "DejaVu Sans Mono" });
	font.setStyleHint(QFont::TypeWriter);
	font.setPixelSize(13);
	small = font;
	small.setPixelSize(10);
	connect(scope, &Scope::changed, this, [this] { update(); });
	layerClock.start();
}

LcScreen::~LcScreen()
{
	// the texture and the blitter belong to the window's GL context
	makeCurrent();
	layer.reset();
	blitter.destroy();
	doneCurrent();
}

// The static layer is drawn into its texture only when its key changes (a key, a knob turn, a new setting); each frame
// copies it to the screen and draws the traces and the live items over it. The time is the CPU's, for issuing the
// drawing; the GPU runs behind it.
void LcScreen::paintGL()
{
	QElapsedTimer t;
	const double s = std::min(width() / double(W), height() / double(H));
	const QPointF org((width() - W * s) / 2, (height() - H * s) / 2);

	t.start();
	drawLayer(org, s);

	QPainter p(this);
	QOpenGLFunctions *gl = context()->functions();
	const QSize px = size() * devicePixelRatio();

	p.beginNativePainting();
	gl->glViewport(0, 0, px.width(), px.height());
	gl->glDisable(GL_BLEND);
	blitter.bind();
	blitter.blit(layer->texture(), QMatrix4x4(), QOpenGLTextureBlitter::OriginBottomLeft);
	blitter.release();
	p.endNativePainting();
	p.translate(org);
	p.scale(s, s);
	p.setFont(font);
	drawTraces(p);
	drawLive(p);
	lastMs = double(t.nsecsElapsed()) / 1e6;
}

// Everything the static layer is drawn from (drawGrid, drawMarkers, drawLabels, drawMenus, drawBottom, drawTop): a
// change in any byte redraws it. A drawing function that reads something new must add it here. Comparing raw
// structs is safe: stray padding could only cause a redraw too many, never a missed one.
QByteArray LcScreen::layerKey() const
{
	const struct ui &u = scope->engine();
	const LcGroup g = scope->group();
	QByteArray k;
	const auto raw = [&k](const auto &v) { k.append(reinterpret_cast<const char *>(&v), qsizetype(sizeof v)); };
	const auto str = [&k, &raw](const QString &v) {
		raw(v.size());
		k.append(reinterpret_cast<const char *>(v.utf16()), v.size() * 2);
	};

	k.reserve(1024);
	raw(u.s);
	raw(u.active_ch);
	raw(u.have_frame);
	raw(u.hdr.sample_ns);
	raw(u.sample_min_ns);
	raw(scope->gridPct);
	raw(scope->traceLabels);
	str(g.name);
	for (const LcMenu &m : g.slot) {
		str(m.title);
		raw(m.items.size());
		for (const QString &i : m.items)
			str(i);
		raw(m.sel);
		str(m.action);
		str(m.value);
		raw(m.knob);
	}
	str(scope->message());
	str(scope->linkState());
	str(scope->adapterState());
	raw(scope->simulated());
	str(scope->keymapName());
	raw(QDate::currentDate().toJulianDay());
	return k;
}

void LcScreen::drawLayer(const QPointF &org, double s)
{
	const QSize px = size() * devicePixelRatio();
	const QByteArray key = layerKey();

	if (layerClock.elapsed() >= 1000) {
		layerRate = layerCount;
		layerCount = 0;
		layerClock.restart();
	}
	if (layer && layer->size() == px && key == layerRec)
		return;
	if (!layer || layer->size() != px)
		layer = std::make_unique<QOpenGLFramebufferObject>(px);
	if (!blitter.isCreated())
		blitter.create();

	QOpenGLPaintDevice dev(px);
	QPainter lp;

	dev.setDevicePixelRatio(devicePixelRatio());
	layer->bind();
	lp.begin(&dev);
	lp.fillRect(QRect(0, 0, width(), height()), bg);
	lp.translate(org);
	lp.scale(s, s);
	lp.setFont(font);
	drawGrid(lp);
	drawMarkers(lp);
	drawLabels(lp);
	drawMenus(lp);
	drawBottom(lp);
	drawTop(lp);
	lp.end();
	layer->release();
	layerRec = key;
	layerCount++;
}

void LcScreen::drawGrid(QPainter &p)
{
	const int a = 30 + scope->gridPct * 160 / 100;
	const double cx = GX + GW / 2.0, cy = GY + GH / 2.0;
	int i;

	p.setRenderHint(QPainter::Antialiasing, false);
	p.setPen(cosmetic(QColor(a, a, a), 1));
	p.drawRect(QRectF(GX, GY, GW, GH));
	for (i = 1; i < 10; i++)
		p.drawLine(QPointF(GX + i * DIV, GY), QPointF(GX + i * DIV, GY + GH));
	for (i = 1; i < 8; i++)
		p.drawLine(QPointF(GX, GY + i * DIV), QPointF(GX + GW, GY + i * DIV));
	// the centre axes carry five ticks per division
	for (i = 1; i < 50; i++)
		p.drawLine(QPointF(GX + i * DIV / 5.0, cy - 3), QPointF(GX + i * DIV / 5.0, cy + 3));
	for (i = 1; i < 40; i++)
		p.drawLine(QPointF(cx - 3, GY + i * DIV / 5.0), QPointF(cx + 3, GY + i * DIV / 5.0));
}

void LcScreen::drawTraces(QPainter &p)
{
	const struct ui &u = scope->engine();
	const struct wave_hdr &h = u.hdr;
	const double cy = GY + GH / 2.0;
	double tp, step, x0;
	QPolygonF poly;

	if (!u.have_frame || h.points == 0)
		return;
	// the trigger at its sub-sample position (trig_pos), placed at trig_pct of the screen, as in sw/ui/ui.c
	tp = (h.status & WAVE_ST_TRIGGERED) ? h.trig_pos : h.points * u.s.trig_pct / 100.0;
	step = h.sample_ns * h.decim / (ui_tdiv_s(&u) * 1e9) * DIV;
	x0 = GX + u.s.trig_pct / 100.0 * GW - tp * step;
	p.save();
	p.setClipRect(QRectF(GX, GY, GW, GH));
	// plain lines, as on the LC; antialiased ones with SCOPEGUI_AA=1 (4x multisampling)
	p.setRenderHint(QPainter::Antialiasing, qEnvironmentVariableIntValue("SCOPEGUI_AA") != 0);
	for (int ch = UI_CHANNELS - 1; ch >= 0; ch--) {
		if (!u.s.ch[ch].on || !(h.ch_mask & (1u << ch)))
			continue;
		const float cpd = h.ch[ch].counts_per_div > 0 ? h.ch[ch].counts_per_div : UI_COUNTS_PER_DIV;

		poly.resize(h.points);
		for (int i = 0; i < h.points; i++)
			poly[i] = QPointF(x0 + i * step, cy - u.data[ch][i] / cpd * DIV);
		if (scope->dotJoin) {
			p.setPen(cosmetic(chCol[ch], 1.4));
			p.drawPolyline(poly);
		} else {
			p.setPen(cosmetic(chCol[ch], 2.2));
			p.drawPoints(poly);
		}
	}
	p.restore();
}

void LcScreen::drawMarkers(QPainter &p)
{
	const struct ui &u = scope->engine();
	const double cy = GY + GH / 2.0;
	const QColor tc = chCol[u.s.trig_src];
	double y, x;

	p.setRenderHint(QPainter::Antialiasing, true);
	// each trace's number and ground level at the grid's right edge
	for (int ch = 0; ch < UI_CHANNELS; ch++) {
		if (!u.s.ch[ch].on)
			continue;
		y = cy - u.s.ch[ch].offset_div * DIV;
		if (y < GY || y > GY + GH)
			continue;
		p.setPen(chCol[ch]);
		p.drawText(QPointF(GX + GW + 13, y + 1), QString::number(ch + 1));
		p.drawLine(QPointF(GX + GW + 21, y), QPointF(GX + GW + 25, y));
	}
	// the trigger level: arrows on both sides of the grid
	y = cy - u.s.trig_level_div * DIV;
	if (y >= GY && y <= GY + GH) {
		p.setPen(Qt::NoPen);
		p.setBrush(tc);
		p.drawPolygon(QPolygonF{ QPointF(GX - 8, y - 4), QPointF(GX - 1, y), QPointF(GX - 8, y + 4) });
		p.drawPolygon(QPolygonF{ QPointF(GX + GW + 9, y - 4), QPointF(GX + GW + 2, y),
			QPointF(GX + GW + 9, y + 4) });
		p.setBrush(Qt::NoBrush);
	}
	// the trigger time: an arrow under the grid
	x = GX + u.s.trig_pct / 100.0 * GW;
	p.setPen(Qt::NoPen);
	p.setBrush(ink);
	p.drawPolygon(QPolygonF{ QPointF(x - 4, GY + GH + 10), QPointF(x, GY + GH + 3), QPointF(x + 4, GY + GH + 10) });
	p.setBrush(Qt::NoBrush);
}

// the displayed trace labels: one framed box per trace, its number on a tab
void LcScreen::drawLabels(QPainter &p)
{
	const struct ui &u = scope->engine();
	const QString tdiv = lcEng(ui_tdiv_s(&u), "s");
	int k = 0;

	if (!scope->traceLabels)
		return;
	p.setRenderHint(QPainter::Antialiasing, true);
	for (int ch = 0; ch < UI_CHANNELS; ch++) {
		if (!u.s.ch[ch].on)
			continue;
		const double y0 = 46 + k++ * 64;
		const QRectF box(6, y0, 90, 54), tab(6, y0 - 7, 12, 15);

		p.setPen(cosmetic(chCol[ch], 1.2));
		p.drawRoundedRect(box, 4, 4);
		p.fillRect(tab, chCol[ch]);
		p.setPen(bg);
		p.drawText(tab, Qt::AlignCenter, QString::number(ch + 1));
		p.setPen(chCol[ch]);
		p.drawText(QPointF(26, y0 + 22), tdiv);
		p.drawText(QPointF(26, y0 + 40), lcEng(ui_ranges[u.s.ch[ch].range], "V"));
	}
}

void LcScreen::drawMenus(QPainter &p)
{
	const LcGroup g = scope->group();
	const QFontMetricsF fm(font);

	if (g.name.isEmpty())
		return;
	p.setPen(ink);
	p.drawText(QPointF(MX + MW - fm.horizontalAdvance(g.name), 22), g.name);
	for (int k = 0; k < LC_SLOTS; k++)
		if (!g.slot[k].empty())
			drawMenu(p, g.slot[k], k);
}

void LcScreen::drawMenu(QPainter &p, const LcMenu &m, int k)
{
	const QFontMetricsF fm(font);
	const QRectF r(MX, SLOT_Y0 + k * SLOT_PITCH - SLOT_H / 2.0, MW, SLOT_H);
	const QRectF c = r.adjusted(5, 9, -5, -3);
	const double lh = fm.height(), sp = fm.horizontalAdvance(' ');

	p.setRenderHint(QPainter::Antialiasing, true);
	p.setPen(cosmetic(frameInk, 1.2));
	p.drawRoundedRect(r, 5, 5);
	if (!m.title.isEmpty()) {	// the name, set into the top edge
		const double tw = fm.horizontalAdvance(m.title);
		const QRectF tr(r.center().x() - tw / 2 - 3, r.top() - lh / 2, tw + 6, lh);

		p.fillRect(tr, bg);
		p.setPen(ink);
		p.drawText(tr, Qt::AlignCenter, m.title);
	}
	if (m.knob != 0) {		// a knob works this menu: a small knob on the frame's right edge
		p.setPen(cosmetic(frameInk, 1.2));
		p.setBrush(bg);
		p.drawEllipse(QPointF(r.right(), r.center().y()), 4, 4);
		p.setBrush(Qt::NoBrush);
	}
	if (!m.items.isEmpty()) {	// the options, flowed into lines, the selected one inverse
		double x = c.left(), y = c.top();

		for (int i = 0; i < m.items.size(); i++) {
			const double w = fm.horizontalAdvance(m.items[i]);

			if (x > c.left() && x + w > c.right()) {
				x = c.left();
				y += lh;
			}
			const QRectF ir(x - 1, y, w + 2, lh);

			if (i == m.sel) {
				p.fillRect(ir, ink);
				p.setPen(bg);
			} else {
				p.setPen(ink);
			}
			p.drawText(ir, Qt::AlignCenter, m.items[i]);
			x += w + sp;
		}
	} else if (!m.action.isEmpty()) {
		p.setPen(ink);
		p.drawText(c.adjusted(0, -4, 0, 0), Qt::AlignCenter | Qt::TextWordWrap, m.action);
	} else {
		p.setPen(bright);
		p.drawText(c, Qt::AlignHCenter | Qt::AlignTop, m.value);
	}
}

void LcScreen::drawBottom(QPainter &p)
{
	const struct ui &u = scope->engine();
	const QFontMetricsF fm(font);
	const int ts = u.s.trig_src;
	double base, sample_ns;
	uint32_t rec;
	QString t;

	p.setRenderHint(QPainter::Antialiasing, true);
	// the acquisition summary: time/div, then each channel with its number inverse, the active one bright
	p.setPen(ink);
	p.drawText(QPointF(8, ROW0), lcEng(ui_tdiv_s(&u), "s"));
	for (int ch = 0; ch < UI_CHANNELS; ch++) {
		const struct ui_channel &c = u.s.ch[ch];
		const QRectF num(8, ROW0 + (ch + 1) * ROW - 12, 11, 14);

		base = ROW0 + (ch + 1) * ROW;
		p.fillRect(num, c.on ? chCol[ch] : dim);
		p.setPen(bg);
		p.drawText(num, Qt::AlignCenter, QString::number(ch + 1));
		t = QString("%1 %2%3").arg(lcEng(ui_ranges[c.range], "V"), -8)
			.arg(c.coupling == WAVE_CPL_AC1M ? "AC" : "DC")
			.arg(c.bwl == WAVE_BWL_25M ? " 25M" : c.bwl == WAVE_BWL_200M ? " 200M" : "");
		p.setPen(!c.on ? dim : ch == u.active_ch ? bright : ink);
		p.drawText(QPointF(24, base), t);
	}
	// the trigger configuration: an edge icon, source, coupling, level
	base = ROW0 + 3 * ROW;
	{
		const double x = 160, hi = base - 11, lo = base - 1;
		const bool pos = u.s.trig_slope == 0;

		p.setPen(cosmetic(ink, 1.2));
		p.drawPolyline(QPolygonF{ QPointF(x, pos ? lo : hi), QPointF(x + 10, pos ? lo : hi),
			QPointF(x + 10, pos ? hi : lo), QPointF(x + 22, pos ? hi : lo) });
		p.setPen(chCol[ts]);
		p.drawText(QPointF(x + 32, base), QString::number(ts + 1));
		p.setPen(ink);
		p.drawText(QPointF(x + 46, base), QString("%1 %2").arg(tcplNames[u.s.trig_cpl])
			.arg(lcEng(u.s.trig_level_div * ui_ranges[u.s.ch[ts].range], "V")));
	}
	// trigger status: sample rate, the acquisition box, the mode
	ui_timebase(&u, &sample_ns, &rec);
	if (u.have_frame && u.hdr.sample_ns > 0)
		sample_ns = u.hdr.sample_ns;
	t = lcEng(1e9 / sample_ns, "S/s");
	p.setPen(ink);
	p.drawText(QPointF(MX + MW - fm.horizontalAdvance(t), 438), t);
	t = modeNames[u.s.trig_mode];
	p.drawText(QPointF(MX + MW - fm.horizontalAdvance(t), 458), t);
}

void LcScreen::drawTop(QPainter &p)
{
	const QDateTime now = QDateTime::currentDateTime();
	const QString m = scope->message();

	p.setPen(ink);
	p.drawText(QPointF(6, 14), QLocale::c().toString(now, "dd-MMM-yy"));
	// the message line above the grid; when quiet, where the signals and the keys come from
	if (!m.isEmpty()) {
		p.setPen(warn);
		p.drawText(QPointF(GX, 30), m);
	} else {
		p.setFont(small);
		p.setPen(dim);
		p.drawText(QPointF(GX, 30), QString("%1%2 \u00b7 %3 \u00b7 keys: %4")
			.arg(scope->simulated() ? "simulated signals \u00b7 " : "")
			.arg(scope->adapterState().isEmpty() ? "no adapter link" : scope->adapterState())
			.arg(scope->linkState().isEmpty() ? "no panel link" : scope->linkState()).arg(scope->keymapName()));
		p.setFont(font);
	}
}

// what changes from frame to frame, over the layer: the clock, the acquisition box, the frame rate
void LcScreen::drawLive(QPainter &p)
{
	const struct ui &u = scope->engine();
	const QFontMetricsF fm(font);
	const QString mode = modeNames[u.s.trig_mode];
	QString t;

	p.setPen(ink);
	p.drawText(QPointF(6, 29), QTime::currentTime().toString("hh:mm:ss"));
	if (u.frames != frameSeen) {	// it flashes with the acquisitions
		frameSeen = u.frames;
		blink = !blink;
	}
	if (blink && u.s.trig_mode != UI_TRIG_STOP)
		p.fillRect(QRectF(MX + MW - fm.horizontalAdvance(mode) - 14, 449, 8, 8), ink);
	// frames/s, render time and layer redraws/s, small, for tuning
	p.setFont(small);
	p.setPen(dim);
	t = QString("%1 fps  %2 ms  %3 layer/s").arg(double(u.fps), 0, 'f', 0).arg(lastMs, 0, 'f', 1).arg(layerRate);
	p.drawText(QPointF(MX + MW - QFontMetricsF(small).horizontalAdvance(t), H - 2), t);
	p.setFont(font);
}

// a keyboard for the bench (and the desktop): the panel's controls on keys
void LcScreen::keyPressEvent(QKeyEvent *e)
{
	const int k = e->key();

	if (k >= Qt::Key_F1 && k <= Qt::Key_F7)
		scope->key(QString("MENU %1").arg(k - Qt::Key_F1 + 1));
	else if (k >= Qt::Key_1 && k <= Qt::Key_4)
		scope->key(QString("CHANNEL %1").arg(k - Qt::Key_1 + 1));
	else if (k == Qt::Key_Escape)
		scope->key("RETURN");
	else if (k == Qt::Key_Left || k == Qt::Key_Right)
		scope->knob("TIME/DIV", k == Qt::Key_Right ? 1 : -1);
	else if (k == Qt::Key_Up || k == Qt::Key_Down)
		scope->knob("VOLTS/DIV", k == Qt::Key_Up ? 1 : -1);
	else if (k == Qt::Key_PageUp || k == Qt::Key_PageDown)
		scope->knob("OFFSET", k == Qt::Key_PageUp ? 5 : -5);
	else if (k == Qt::Key_Plus || k == Qt::Key_Equal || k == Qt::Key_Minus)
		scope->knob("LEVEL", k == Qt::Key_Minus ? -1 : 1);
	else if (k == Qt::Key_Q || k == Qt::Key_W)
		scope->knob("MENU KNOB 1", k == Qt::Key_W ? 1 : -1);
	else if (k == Qt::Key_A || k == Qt::Key_S)
		scope->knob("MENU KNOB 2", k == Qt::Key_S ? 1 : -1);
	else if (k == Qt::Key_T)
		scope->key("TRIGGER SETUP");
	else if (k == Qt::Key_B)
		scope->key("TIMEBASE SETUP");
	else if (k == Qt::Key_D)
		scope->key("DISPLAY");
	else if (k == Qt::Key_F)
		scope->key("FIND");
	else if (k == Qt::Key_N)
		scope->key("NORM");
	else if (k == Qt::Key_G)
		scope->key("SNGL");
	else if (k == Qt::Key_Space)
		scope->key(scope->engine().s.trig_mode == UI_TRIG_STOP ? "AUTO" : "STOP");
	else if (k == Qt::Key_X && (e->modifiers() & Qt::ControlModifier))
		QGuiApplication::quit();
	else
		QOpenGLWindow::keyPressEvent(e);
}
