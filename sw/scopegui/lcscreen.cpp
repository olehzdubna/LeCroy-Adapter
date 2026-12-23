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
#include "splash.h"

namespace {

// the canvas: the LC's 640 x 480 screen
const int W = 640, H = 480;
// the grid, 10 x 8 divisions
const int GX = 104, GY = 40, DIV = 40, GW = 10 * DIV, GH = 8 * DIV;
// the menu column: the seven boxes beside MENU 1..7, centred on the keys of the LC584's frame with the iPad 3
// panel (measured from a photo, docs/20 §7)
const int MX = 530, MW = 104;
const double SLOT_Y0 = 61, SLOT_PITCH = 49.4, SLOT_H = 41;
// bottom block: the acquisition summary's rows
const int ROW0 = 386, ROW = 16;

const QColor bg(0, 0, 0), ink(215, 215, 215), bright(255, 255, 255), dim(125, 125, 125), frameInk(170, 170, 170),
    warn(255, 170, 60);
const QColor chCol[UI_CHANNELS] = { QColor(255, 235, 60), QColor(255, 110, 200), QColor(80, 220, 255),
	QColor(90, 255, 110) };
// the traces A-D
const QColor mathCol[WM_TRACES] = { QColor(255, 150, 60), QColor(180, 140, 255), QColor(255, 90, 90),
	QColor(150, 255, 220) };
const char *const tcplNames[] = { "DC", "AC", "LFREJ", "HFREJ", "HF" };
const char *const modeNames[] = { "AUTO", "NORMAL", "SINGLE", "STOPPED" };

// demodulation (docs/23): the I/Q plane in the grid's middle 8 x 8 divisions, 1 (the ideal points' rms) = 100 px
const double IQ_CX = GX + GW / 2.0, IQ_CY = GY + GH / 2.0, IQ_UNIT = GH / 3.2;

QPen cosmetic(const QColor &c, double w)
{
	QPen p(c);

	p.setCosmetic(true);
	p.setWidthF(w);
	return p;
}

// the trigger status' mode: STOPPED, DEMOD, ROLL or the trigger mode
QString modeText(const Scope *scope)
{
	const struct ui &u = scope->engine();

	if (u.s.trig_mode == UI_TRIG_STOP)
		return modeNames[UI_TRIG_STOP];
	return scope->demodOn() ? "DEMOD" : ui_rolling(&u) ? "ROLL" : modeNames[u.s.trig_mode];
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
	if (scope->demodOn())
		drawDemod(p);
	else
		drawTraces(p);
	drawLive(p);
	drawPowerOff(p);
	if (splashT >= 0)
		drawSplash(p, org, s);
	lastMs = double(t.nsecsElapsed()) / 1e6;
}

void LcScreen::startSplash()
{
	splashT = 0;
	splashClock.invalidate();
	// a frame after each frame: the scope's own updates may be slow while the adapter is not there yet
	connect(this, &QOpenGLWindow::frameSwapped, this, [this] {
		if (splashT >= 0)
			update();
	});
	update();
}

void LcScreen::drawSplash(QPainter &p, const QPointF &org, double s)
{
	// at most 50 ms a frame: a stall while the board is still booting stops the scene, it does not skip a part
	if (splashClock.isValid())
		splashT += std::min(splashClock.elapsed(), qint64(50)) / 1e3;
	splashClock.start();
	if (splashT >= SPLASH_END) {
		splashT = -1;
		return;
	}
	splashDraw(p, splashT, QRectF(-org / s, QSizeF(size()) / s), QRectF(GX, GY, GW, GH));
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
	raw(scope->demodOn());
	raw(scope->demodSetup());
	raw(scope->demodSource());
	raw(scope->demodRate());
	// the traces A-D: their definitions, which are on, their scales, and from the results what the labels show
	const struct wm_engine &wm = scope->math();
	raw(wm.def);
	raw(wm.show);
	raw(scope->selectedTrace());
	for (int t = 0; t < WM_TRACES; t++) {
		const TraceView &v = scope->view(t);
		const struct wm_wave &o = wm.out[t];
		double left, xdiv;

		scope->traceAxis(t, &left, &xdiv);
		raw(v.ydiv);
		raw(v.ypos);
		raw(xdiv);
		raw(o.valid);
		raw(o.freq);
		k.append(o.unit);
		k.append(o.err != nullptr ? o.err : "");
	}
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
	if (scope->demodOn()) {
		drawIqGrid(lp);
	} else {
		drawGrid(lp);
		drawMarkers(lp);
		drawLabels(lp);
	}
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

// the I/Q plane: lines every 0.5, the axes with ticks every 0.1, the ideal points as circles
void LcScreen::drawIqGrid(QPainter &p)
{
	const int a = 30 + scope->gridPct * 160 / 100;
	const double h = GH / 2.0;
	float pi[16], pq[16];
	const unsigned np = dm_points(scope->demodSetup().mod, pi, pq);

	p.setRenderHint(QPainter::Antialiasing, false);
	p.setPen(cosmetic(QColor(a, a, a), 1));
	p.drawRect(QRectF(IQ_CX - h, GY, GH, GH));
	for (int i = -2; i <= 2; i++) {
		p.drawLine(QPointF(IQ_CX + i * IQ_UNIT / 2, GY), QPointF(IQ_CX + i * IQ_UNIT / 2, GY + GH));
		p.drawLine(QPointF(IQ_CX - h, IQ_CY + i * IQ_UNIT / 2), QPointF(IQ_CX + h, IQ_CY + i * IQ_UNIT / 2));
	}
	for (int i = -16; i <= 16; i++) {
		p.drawLine(QPointF(IQ_CX + i * IQ_UNIT / 10, IQ_CY - 3), QPointF(IQ_CX + i * IQ_UNIT / 10, IQ_CY + 3));
		p.drawLine(QPointF(IQ_CX - 3, IQ_CY + i * IQ_UNIT / 10), QPointF(IQ_CX + 3, IQ_CY + i * IQ_UNIT / 10));
	}
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setPen(cosmetic(frameInk, 1));
	for (unsigned k = 0; k < np; k++)
		p.drawEllipse(QPointF(IQ_CX + pi[k] * IQ_UNIT, IQ_CY - pq[k] * IQ_UNIT), 5, 5);
	p.setFont(small);
	p.setPen(dim);
	p.drawText(QPointF(IQ_CX + h - 10, IQ_CY - 6), "I");
	p.drawText(QPointF(IQ_CX + 5, GY + 11), "Q");
	p.setFont(font);
}

// the symbols of the last records, the older fainter, and the readouts in the label column
void LcScreen::drawDemod(QPainter &p)
{
	const struct dm_result &r = scope->demodResult();
	const auto &trail = scope->demodTrail();
	const QColor c = chCol[scope->demodSource()];
	const QFontMetricsF fm(small);
	const double x = 6, lh = fm.height() + 1;
	double y = GY + 12;
	// the dots into an image at the screen's own pixels, then one draw: the paint engine would stroke each point
	// as a path of its own (150 ms for 10 000 on a PC)
	const double sc = p.transform().m11();
	const int side = std::max(1, int(GH * sc + 0.5)), dot = std::max(2, int(1.6 * sc + 0.5));
	// a new record a few times a second, a paint every tick: the image (and its texture) kept in between
	const std::array<qint64, 5> key{ scope->demodCaptures(), qint64(trail.size()), side, dot, c.rgb() };
	size_t k = 0;

	if (key != iqKey || iq.isNull()) {
		iqKey = key;
		if (iq.width() != side)
			iq = QImage(side, side, QImage::Format_ARGB32_Premultiplied);
		iq.fill(Qt::transparent);
		for (const auto &v : trail) {
			const int a = int(50 + 205 * double(++k) / double(trail.size()));
			const QRgb px = qPremultiply(qRgba(c.red(), c.green(), c.blue(), a));

			for (size_t i = 0; i < v.size() / 2; i++) {
				const int x0 = int((GH / 2.0 + v[2 * i] * IQ_UNIT) * sc) - dot / 2;
				const int y0 = int((GH / 2.0 - v[2 * i + 1] * IQ_UNIT) * sc) - dot / 2;

				for (int y = std::max(0, y0); y < std::min(side, y0 + dot); y++) {
					QRgb *row = reinterpret_cast<QRgb *>(iq.scanLine(y));

					for (int x = std::max(0, x0); x < std::min(side, x0 + dot); x++)
						row[x] = px;
				}
			}
		}
	}
	p.drawImage(QRectF(IQ_CX - GH / 2.0, GY, GH, GH), iq);

	const auto line = [&](const QString &t, const QColor &col) {
		p.setPen(col);
		p.drawText(QRectF(x, y - fm.ascent(), 96, lh * 3), Qt::TextWordWrap, t, nullptr);
		y += lh * std::ceil(fm.horizontalAdvance(t) / 96.0 + 1e-9);
	};
	p.setFont(small);
	line(QString("%1 on %2").arg(dm_name(scope->demodSetup().mod)).arg(scope->demodSource() + 1), c);
	y += 4;
	if (!scope->demodNote().isEmpty() || r.n == 0) {
		line(scope->demodNote(), warn);
	} else {
		line(QString("EVM   %1 %").arg(r.evm_rms, 0, 'f', r.evm_rms < 10 ? 2 : 1), bright);
		line(QString(" peak %1 %").arg(r.evm_peak, 0, 'f', r.evm_peak < 10 ? 2 : 1), ink);
		line(QString("MER   %1 dB").arg(r.mer_db, 0, 'f', 1), ink);
		line(QString("phase %1°").arg(r.phase_err_deg, 0, 'f', 2), ink);
		line(QString("magn  %1 %").arg(r.mag_err, 0, 'f', 2), ink);
		line(r.origin_db > -99 ? QString("origin %1 dB").arg(r.origin_db, 0, 'f', 0) : QString("origin -"), ink);
		y += 4;
		line("fc " + lcEng(r.fc_hz, "Hz", 7), ink);
		line(lcEng(r.rs_hz, "Bd", 6), ink);
		line(QString("%1 symbols").arg(r.n), ink);
		line(QString("%1 rms").arg(lcEng(r.level_v, "V")), ink);
	}
	y += 4;
	if (scope->demodRate() > 0)
		line(QString("%1, %2 ms").arg(lcEng(scope->demodRate(), "S/s")).arg(scope->demodMs(), 0, 'f', 1), dim);
	if (scope->demodClipped() > 0)
		line(QString("overrange: %1 samples").arg(scope->demodClipped()), warn);
	p.setFont(font);
}

// samples per division below which the traces are interpolated: 10 ns/div and faster at 2 GS/s
static const double SINX_BELOW = 39;

void LcScreen::drawTraces(QPainter &p)
{
	const struct ui &u = scope->engine();
	const struct wave_hdr &h = u.hdr;
	const double cy = GY + GH / 2.0;
	double tp, step, x0;
	QPolygonF poly;

	if (!u.have_frame || h.points == 0)
		return;
	// the trigger at its sub-sample position (trig_pos), placed at trig_pct of the screen, as in sw/ui/ui.c; in
	// roll the newest point at the right edge (ui_trace_tp)
	tp = ui_trace_tp(&u);
	step = h.sample_ns * h.decim / (ui_tdiv_s(&u) * 1e9) * DIV;
	x0 = GX + u.s.trig_pct / 100.0 * GW - tp * step;
	// few samples a division: sin(x)/x between them, 100 points a division or so, over the samples on the grid and
	// one either side; as dots only the samples themselves
	const bool sparse = scope->dotJoin && !(h.status & WAVE_ST_ROLL) && DIV / step < SINX_BELOW && h.points > 1;
	const unsigned up = sparse ? unsigned(std::clamp(std::ceil(100 * step / DIV), 1.0, double(WM_INTERP_MAX))) : 1;
	const int i0 = std::clamp(int(std::floor((GX - x0) / step)) - 1, 0, std::max(0, h.points - 2));
	const int i1 = std::clamp(int(std::ceil((GX + GW - x0) / step)) + 1, i0 + 1, std::max(i0 + 1, h.points - 1));
	std::vector<float> fine;
	p.save();
	p.setClipRect(QRectF(GX, GY, GW, GH));
	// plain lines, as on the LC; antialiased ones with SCOPEGUI_AA=1 (4x multisampling)
	p.setRenderHint(QPainter::Antialiasing, qEnvironmentVariableIntValue("SCOPEGUI_AA") != 0);
	drawMath(p);
	for (int ch = UI_CHANNELS - 1; ch >= 0; ch--) {
		if (!u.s.ch[ch].on || !(h.ch_mask & (1u << ch)))
			continue;
		const float cpd = h.ch[ch].counts_per_div > 0 ? h.ch[ch].counts_per_div : UI_COUNTS_PER_DIV;

		if (up > 1) {
			fine.resize(size_t(i1 - i0) * up + 1);
			wm_interp(u.data[ch], h.points, uint32_t(i0), uint32_t(i1), up, fine.data());
			poly.resize(qsizetype(fine.size()));
			for (size_t i = 0; i < fine.size(); i++)
				poly[qsizetype(i)] = QPointF(x0 + (i0 + double(i) / up) * step, cy - fine[i] / cpd * DIV);
		} else {
			poly.resize(h.points);
			for (int i = 0; i < h.points; i++)
				poly[i] = QPointF(x0 + i * step, cy - u.data[ch][i] / cpd * DIV);
		}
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

// The traces A-D on their own scales, under the channels; a gap where a function has no value (NaN), an envelope
// as its roof and floor
void LcScreen::drawMath(QPainter &p)
{
	const struct wm_engine &wm = scope->math();
	const double cy = GY + GH / 2.0;
	QPolygonF poly;

	for (int t = WM_TRACES - 1; t >= 0; t--) {
		const struct wm_wave &o = wm.out[t];
		const TraceView &v = scope->view(t);
		double left, xdiv;

		if (!wm.show[t] || !o.valid || o.n == 0 || !(v.ydiv > 0))
			continue;
		scope->traceAxis(t, &left, &xdiv);
		// only the points on the grid, and one either side
		const double sx = DIV / xdiv;
		const long i0 = std::max(0L, long(std::floor((left - o.x0) / o.dx)) - 1);
		const long i1 = std::min(long(o.n), long(std::ceil((left + 10 * xdiv - o.x0) / o.dx)) + 2);
		const auto flush = [&p, &poly, this] {
			if (scope->dotJoin && poly.size() > 1)
				p.drawPolyline(poly);
			else if (!poly.isEmpty())
				p.drawPoints(poly);
			poly.clear();
		};

		p.setPen(cosmetic(mathCol[t], scope->dotJoin ? 1.4 : 2.2));
		for (const float *y : { o.y, o.envelope ? o.y2 : nullptr }) {
			for (long i = i0; y != nullptr && i < i1; i++) {
				if (!std::isfinite(y[i])) {
					flush();
					continue;
				}
				const double py = cy - (y[i] / v.ydiv + v.ypos) * DIV;

				poly.append(QPointF(GX + (o.x0 + i * o.dx - left) * sx, std::clamp(py, -1000.0, 1000.0)));
			}
			flush();
		}
	}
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
	// the traces A-D: their letter at their zero
	for (int t = 0; t < WM_TRACES; t++) {
		if (!scope->math().show[t])
			continue;
		y = cy - scope->view(t).ypos * DIV;
		if (y < GY || y > GY + GH)
			continue;
		p.setPen(mathCol[t]);
		p.drawText(QPointF(GX + GW + 13, y + 1), QString(QChar('A' + t)));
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

// The displayed trace labels: one framed box per trace, its number or letter on a tab, channels first. Up to five
// in full (the time and the vertical scale; for A-D the definition above them), more as two lines.
std::vector<LcScreen::Label> LcScreen::labels() const
{
	const struct ui &u = scope->engine();
	const struct wm_engine &wm = scope->math();
	std::vector<Label> l;

	for (int ch = 0; ch < UI_CHANNELS; ch++)
		if (u.s.ch[ch].on)
			l.push_back(Label{ ch, 0 });
	for (int t = 0; t < WM_TRACES; t++)
		if (wm.show[t])
			l.push_back(Label{ UI_CHANNELS + t, 0 });
	const double pitch = l.size() <= 5 ? 64 : std::min(64.0, 330.0 / double(l.size()));

	for (size_t i = 0; i < l.size(); i++)
		l[i].y0 = 46 + double(i) * pitch;
	return l;
}

void LcScreen::drawLabels(QPainter &p)
{
	const struct ui &u = scope->engine();
	const struct wm_engine &wm = scope->math();
	const QString tdiv = lcEng(ui_tdiv_s(&u), "s");
	const std::vector<Label> l = labels();
	const bool full = l.size() <= 5;
	char name[32];

	if (!scope->traceLabels)
		return;
	p.setRenderHint(QPainter::Antialiasing, true);
	for (const Label &b : l) {
		const bool math = b.trace >= UI_CHANNELS;
		const int t = b.trace - UI_CHANNELS;
		const QColor c = math ? mathCol[t] : chCol[b.trace];
		const QRectF box(6, b.y0, 90, full ? 54 : 31), tab(6, b.y0 - 7, 12, 15);
		QString l1, l2, l3;

		if (math) {
			const struct wm_wave &o = wm.out[t];
			double left, xdiv;

			scope->traceAxis(t, &left, &xdiv);
			l1 = QString::fromLatin1(wm_name(&wm.def[t], name, sizeof(name)));
			if (o.valid) {
				l2 = lcEng(xdiv, o.freq ? "Hz" : "s");
				l3 = lcEng(scope->view(t).ydiv, QString::fromLatin1(o.unit));
			} else {
				l2 = QString::fromLatin1(o.err != nullptr ? o.err : "");
			}
		} else {
			l2 = tdiv;
			l3 = lcEng(ui_vdiv(&u.s.ch[b.trace]), "V");
		}
		p.setPen(cosmetic(c, math && t == scope->selectedTrace() ? 2.2 : 1.2));
		p.drawRoundedRect(box, 4, 4);
		p.fillRect(tab, c);
		p.setPen(bg);
		p.drawText(tab, Qt::AlignCenter, math ? QString(QChar('A' + t)) : QString::number(b.trace + 1));
		p.setPen(c);
		if (full) {
			if (!l1.isEmpty())
				p.drawText(QPointF(26, b.y0 + 14), l1);
			p.setPen(math && !wm.out[t].valid ? warn : c);
			p.drawText(QPointF(math ? 12 : 26, b.y0 + (math ? 31 : 22)), l2);
			p.setPen(c);
			p.drawText(QPointF(math ? 12 : 26, b.y0 + (math ? 47 : 40)), l3);
		} else {	// the name (or the time) on the first line, the vertical scale on the second
			p.drawText(QPointF(24, b.y0 + 12), math ? l1 : l2);
			p.setFont(small);
			p.setPen(math && !wm.out[t].valid ? warn : c);
			// the horizontal scale too where it is not the time base's
			p.drawText(QPointF(12, b.y0 + 26), !math ? l3 : !wm.out[t].valid ? l2 :
			    l2 == tdiv ? l3 : l3 + " " + l2);
			p.setFont(font);
		}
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
	const QRectF r(MX, SLOT_Y0 + k * SLOT_PITCH - SLOT_H / 2, MW, SLOT_H);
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
		t = QString("%1 %2%3").arg(lcEng(ui_vdiv(&c), "V"), -8)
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
			.arg(lcEng(u.s.trig_level_div * ui_vdiv(&u.s.ch[ts]), "V")));
	}
	// trigger status: sample rate, the acquisition box, the mode
	ui_timebase(&u, &sample_ns, &rec);
	if (u.have_frame && u.hdr.sample_ns > 0)
		sample_ns = u.hdr.sample_ns;
	if (scope->demodOn() && scope->demodRate() > 0)
		sample_ns = 1e9 / scope->demodRate();
	t = lcEng(1e9 / sample_ns, "S/s");
	p.setPen(ink);
	p.drawText(QPointF(MX + MW - fm.horizontalAdvance(t), 438), t);
	t = modeText(scope);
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
	const QString mode = modeText(scope);
	const unsigned frames = scope->demodOn() ? scope->demodCaptures() : u.frames;
	QString t;

	p.setPen(ink);
	p.drawText(QPointF(6, 29), QTime::currentTime().toString("hh:mm:ss"));
	if (frames != frameSeen) {	// it flashes with the acquisitions
		frameSeen = frames;
		blink = !blink;
	}
	if (blink && u.s.trig_mode != UI_TRIG_STOP)
		p.fillRect(QRectF(MX + MW - fm.horizontalAdvance(mode) - 14, 449, 8, 8), ink);
	// the sweeps in each accumulating trace A-D, in its label (they change with every frame: not in the layer)
	p.setFont(small);
	if (scope->traceLabels) {
		const std::vector<Label> l = labels();

		for (const Label &b : l) {
			const int k = b.trace - UI_CHANNELS;
			const struct wm_wave &o = scope->math().out[std::max(k, 0)];
			const enum wm_type ty = scope->math().def[std::max(k, 0)].type;

			if (k < 0 || !o.valid || (ty != WM_AVERAGE && ty != WM_EXTREMA && ty != WM_FFTAVG))
				continue;
			t = o.sweeps >= 1000000 ? QString("%1M").arg(o.sweeps / 1000000) :
			    o.sweeps >= 10000 ? QString("%1k").arg(o.sweeps / 1000) : QString::number(o.sweeps);
			const double tw = QFontMetricsF(small).horizontalAdvance(t);
			char name[32];

			// two-line labels: on the name's line, where there is room beside it
			if (l.size() > 5 && 24 + fm.horizontalAdvance(QString::fromLatin1(wm_name(&scope->math().def[k], name,
			    sizeof(name)))) + 4 + tw > 93)
				continue;
			p.setPen(mathCol[k]);
			p.drawText(QPointF(93 - tw, b.y0 + (l.size() <= 5 ? 30 : 12)), t);
		}
	}
	// frames/s, render time and layer redraws/s, small, for tuning
	p.setPen(dim);
	t = QString("%1 fps  %2 ms  %3 layer/s").arg(double(u.fps), 0, 'f', 0).arg(lastMs, 0, 'f', 1).arg(layerRate);
	p.drawText(QPointF(MX + MW - QFontMetricsF(small).horizontalAdvance(t), H - 2), t);
	p.setFont(font);
}

// the POWER OFF banner over the grid: a line, the seconds left, what a key does
void LcScreen::drawPowerOff(QPainter &p)
{
	const QStringList t = scope->powerOffText();
	const QRectF r(GX + GW / 2.0 - 160, GY + GH / 2.0 - 70, 320, 140);
	QFont big = font;

	if (t.isEmpty())
		return;
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setPen(cosmetic(warn, 2));
	p.setBrush(bg);
	p.drawRoundedRect(r, 8, 8);
	p.setBrush(Qt::NoBrush);
	big.setPixelSize(24);
	p.setFont(big);
	p.setPen(bright);
	p.drawText(r.adjusted(0, 12, 0, -96), Qt::AlignCenter, t[0]);
	big.setPixelSize(44);
	p.setFont(big);
	p.setPen(warn);
	p.drawText(r.adjusted(0, 46, 0, -40), Qt::AlignCenter, t[1]);
	p.setFont(font);
	p.setPen(ink);
	p.drawText(r.adjusted(8, 98, -8, -4), Qt::AlignCenter | Qt::TextWordWrap, t[2]);
}

// a keyboard for the bench (and the desktop): the panel's controls on keys
void LcScreen::keyPressEvent(QKeyEvent *e)
{
	const int k = e->key();

	endSplash();
	if (k == Qt::Key_X && (e->modifiers() & Qt::ControlModifier))
		QGuiApplication::quit();
	else if (k >= Qt::Key_F1 && k <= Qt::Key_F7)
		scope->key(QString("MENU %1").arg(k - Qt::Key_F1 + 1));
	else if (k >= Qt::Key_1 && k <= Qt::Key_4)
		scope->key(QString("CHANNEL %1").arg(k - Qt::Key_1 + 1));
	else if (k >= Qt::Key_5 && k <= Qt::Key_8)
		scope->key(QString("ZOOM TRACE %1").arg(QChar('A' + k - Qt::Key_5)));
	else if (k == Qt::Key_M)
		scope->key("MATH SETUP");
	else if (k == Qt::Key_U)
		scope->key("UTILITIES");
	else if (k == Qt::Key_C)
		scope->key("CLEAR SWEEP");
	else if (k == Qt::Key_Tab)
		scope->key("SELECT A B C D");
	else if (k == Qt::Key_R)
		scope->key("RESET");
	else if (k == Qt::Key_Z || k == Qt::Key_X)
		scope->knob("ZOOM X", k == Qt::Key_X ? 1 : -1);
	else if (k == Qt::Key_BracketLeft || k == Qt::Key_BracketRight)
		scope->knob("ZOOM Y", k == Qt::Key_BracketRight ? 1 : -1);
	else if (k == Qt::Key_Comma || k == Qt::Key_Period)
		scope->knob("ZOOM POSITION X", k == Qt::Key_Period ? 1 : -1);
	else if (k == Qt::Key_Semicolon || k == Qt::Key_Apostrophe)
		scope->knob("ZOOM POSITION Y", k == Qt::Key_Apostrophe ? 1 : -1);
	else if (k == Qt::Key_Escape)
		scope->key("RETURN");
	else if (k == Qt::Key_Left || k == Qt::Key_Right)
		scope->knob("TIME/DIV", k == Qt::Key_Right ? 1 : -1);
	else if (k == Qt::Key_Up || k == Qt::Key_Down)
		scope->knob("VOLTS/DIV", k == Qt::Key_Up ? 1 : -1);
	else if (k == Qt::Key_V)
		scope->key("VAR");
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
	else
		QOpenGLWindow::keyPressEvent(e);
}
