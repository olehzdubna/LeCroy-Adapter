#include "splash.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <cmath>

namespace {

const double PI = 3.14159265358979;
// the story, in s
const double T_WALK = 0.4, T_STOP = 2.0, T_POKE = 2.6, T_FRESH = 3.5, T_HOP = 3.3, T_TEXT = 3.8, T_ZOOM = 6.3,
    T_ZOOMED = 7.3;
const double FLOOR = 396;
const QRectF BODY(250, 126, 340, 258), CRT(276, 158, 200, 160);
const double CLAUDE_X = 176;		// where Claude stops: the arm reaches the scope

const QColor coral(217, 119, 87), coralDark(176, 88, 62);
const QColor traceCol[4] = { QColor(255, 235, 60), QColor(255, 110, 200), QColor(80, 220, 255), QColor(90, 255, 110) };

double ramp(double t, double a, double b)
{
	return std::clamp((t - a) / (b - a), 0.0, 1.0);
}

double smooth(double x)
{
	return x * x * (3 - 2 * x);
}

// a fixed "random" number 0..1 for item i
double rnd(int i, int k)
{
	const double v = std::sin(i * 127.1 + k * 311.7) * 43758.5453;

	return v - std::floor(v);
}

QColor alpha(QColor c, double a)
{
	c.setAlphaF(float(std::clamp(a, 0.0, 1.0)));
	return c;
}

// the scope's case and controls, before (old) and after
void drawCase(QPainter &p, bool old, double t)
{
	const QColor body = old ? QColor(92, 86, 74) : QColor(214, 210, 198);
	const QColor edge = old ? QColor(62, 58, 50) : QColor(150, 146, 136);
	const QColor part = old ? QColor(70, 66, 57) : QColor(82, 88, 104);

	p.setPen(QPen(edge, 3));
	p.setBrush(edge);
	p.drawRoundedRect(QRectF(BODY.left() + 30, BODY.bottom() - 4, 34, 15), 3, 3);
	p.drawRoundedRect(QRectF(BODY.right() - 64, BODY.bottom() - 4, 34, 15), 3, 3);
	p.setBrush(body);
	p.drawRoundedRect(BODY, 12, 12);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(28, 30, 34));
	p.drawRoundedRect(CRT.adjusted(-10, -10, 10, 10), 8, 8);

	// keys, lit one after the other, and knobs that turn while the scope wakes up
	for (int i = 0; i < 12; i++) {
		const QRectF r(498 + (i % 3) * 27, 150 + (i / 3) * 18, 20, 11);
		const bool lit = !old && t > T_FRESH + i * 0.07 && (i % 5 == 0 || std::sin(t * 7 + i * 2) > 0.5);

		p.setBrush(lit ? traceCol[i % 4] : part);
		p.drawRoundedRect(r, 2, 2);
	}
	for (int i = 0; i < 4; i++) {
		const QPointF c(515 + (i % 2) * 42, 246 + (i / 2) * 42);
		const double a = old ? 0.6 + i : 0.6 + i + 5 * smooth(ramp(t, T_POKE, T_TEXT)) * (i % 2 ? 1 : -1);

		p.setPen(Qt::NoPen);
		p.setBrush(part);
		p.drawEllipse(c, 14, 14);
		p.setPen(QPen(body, 2.5));
		p.drawLine(c, c + QPointF(std::cos(a), std::sin(a)) * 11);
	}
	for (int i = 0; i < 4; i++) {
		const QPointF c(301 + i * 50, 354);

		p.setPen(QPen(old ? part : traceCol[i], 3));
		p.setBrush(QColor(40, 42, 46));
		p.drawEllipse(c, 10, 10);
		p.setPen(Qt::NoPen);
		p.setBrush(old ? edge : QColor(230, 200, 110));
		p.drawEllipse(c, 3, 3);
	}
	if (old) {		// a cobweb in the corner, and a crack in the paint
		const QPointF o(BODY.right() - 4, BODY.top() + 4);

		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QColor(150, 146, 136), 1));
		for (int i = 0; i < 4; i++)
			p.drawLine(o, o + QPointF(-std::cos(i * PI / 6), std::sin(i * PI / 6)) * 40);
		for (int r = 12; r <= 36; r += 12)
			for (int i = 0; i < 3; i++)
				p.drawLine(o + QPointF(-std::cos(i * PI / 6), std::sin(i * PI / 6)) * r,
				    o + QPointF(-std::cos((i + 1) * PI / 6), std::sin((i + 1) * PI / 6)) * r);
		p.setPen(QPen(edge, 1.5));
		p.drawPolyline(QPolygonF({ { 262, 330 }, { 270, 340 }, { 266, 350 }, { 277, 362 } }));
	}
}

void drawCrt(QPainter &p, double t)
{
	const double on = ramp(t, T_POKE + 0.2, T_FRESH);
	const double flick = on > 0 && on < 1 ? 0.55 + 0.45 * std::sin(t * 70) : 1;
	const double cy = CRT.center().y();

	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0));
	p.drawRect(CRT);
	p.save();
	p.setClipRect(CRT, Qt::IntersectClip);
	if (on > 0) {
		p.setPen(QPen(alpha(QColor(125, 125, 125), 0.6 * on * flick), 0.6));
		for (int i = 0; i <= 10; i++)
			p.drawLine(QPointF(CRT.left() + i * 20, CRT.top()), QPointF(CRT.left() + i * 20, CRT.bottom()));
		for (int i = 0; i <= 8; i++)
			p.drawLine(QPointF(CRT.left(), CRT.top() + i * 20), QPointF(CRT.right(), CRT.top() + i * 20));
	}
	if (on <= 0) {
		// asleep: a dim flat line
		p.setPen(QPen(alpha(QColor(90, 255, 110), 0.28 + 0.1 * std::sin(t * 3)), 1.5));
		p.drawLine(QPointF(CRT.left(), cy), QPointF(CRT.right(), cy));
	}
	for (int c = 0; c < 4 && on > 0; c++) {
		// each trace starts as the flat line, swings past its size and settles
		const double u = std::max(0.0, t - T_POKE - 0.3 - c * 0.15);
		const double grow = 1 - std::exp(-3.5 * u) * std::cos(9 * u);
		const double y0 = cy + (c - 1.5) * 40 * smooth(ramp(u, 0, 0.6));
		QPolygonF l;

		for (int i = 0; i <= 200; i += 2) {
			const double a = i * 2 * PI / 200 * (c + 2) - t * (3 + c);
			const double v = c == 1 ? std::tanh(6 * std::sin(a)) : c == 3 ?
			    std::sin(a * 3) * (0.55 + 0.45 * std::sin(a / 2)) : std::sin(a);

			l.append(QPointF(CRT.left() + i, y0 - 14 * grow * v));
		}
		p.setPen(QPen(alpha(traceCol[c], on * flick), 1.4));
		p.drawPolyline(l);
	}
	p.restore();
}

// Claude, on a grid of 7 px: a coral block with two arms and four legs. (x, y): the middle of the feet.
void drawClaude(QPainter &p, double x, double y, double walk, double reach, double cheer, bool blink, double squash)
{
	const double u = 7;
	const auto box = [&p](double l, double t, double w, double h) { p.drawRect(QRectF(l, t, w, h)); };

	p.save();
	p.translate(x, y);
	p.scale(1 + squash * 0.5, 1 - squash);
	p.setPen(Qt::NoPen);
	p.setBrush(coralDark);
	for (int i = 0; i < 4; i++) {
		const double lift = std::max(0.0, std::sin(walk + (i % 2) * PI)) * 6;

		box((i < 2 ? -4.5 + i * 2 : 1.5 + (i - 2) * 2) * u, -2.2 * u, u, 2.2 * u - lift);
	}
	p.setBrush(coral);
	box(-5 * u, -9 * u, 10 * u, 7 * u);
	// the arms: at the sides, up when cheering, the right one out to the scope when reaching
	const double up = cheer * 4 * u;

	box(-7 * u, -6 * u - up, 2 * u + 0.5, 2 * u);
	box(5 * u - 0.5, -6 * u - up, (2 + reach * 1.6) * u + 0.5, 2 * u);

	const QColor eye(30, 20, 18);

	if (cheer > 0.3) {		// ^ ^ and a smile
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(eye, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		for (double e : { -2.6 * u, 2.6 * u })
			p.drawPolyline(QPolygonF({ { e - 6, -6.1 * u }, { e, -7.2 * u }, { e + 6, -6.1 * u } }));
		p.drawArc(QRectF(-8, -5.8 * u, 16, 12), 200 * 16, 140 * 16);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 150, 130, 170));
		p.drawEllipse(QPointF(-4 * u, -4.6 * u), 4.5, 3);
		p.drawEllipse(QPointF(4 * u, -4.6 * u), 4.5, 3);
	} else {
		p.setBrush(eye);
		for (double e : { -2.2 * u, 3 * u })
			box(e - 3, blink ? -6 * u : -7 * u, 6, blink ? 2.5 : 1.7 * u);
	}
	p.restore();
}

void drawText(QPainter &p, const QString &s, double y, int px, double t, double t0, const QColor &c, bool bold)
{
	QFont f({ "Liberation Mono", "DejaVu Sans Mono" });

	f.setStyleHint(QFont::TypeWriter);
	f.setPixelSize(px);
	f.setBold(bold);
	p.setFont(f);

	const double w = QFontMetricsF(f).horizontalAdvance('0');

	for (int i = 0; i < s.size(); i++) {	// letter by letter, each dropping into its place
		const double k = ramp(t, t0 + i * 0.045, t0 + i * 0.045 + 0.25);

		if (k <= 0)
			break;
		p.setPen(alpha(c, k));
		p.drawText(QPointF(320 + (i - s.size() / 2.0) * w, y - 14 * (1 - smooth(k))), QString(s[i]));
	}
}

}  // namespace

void splashDraw(QPainter &p, double t, const QRectF &area, const QRectF &grid)
{
	const double z = smooth(ramp(t, T_ZOOM, T_ZOOMED));
	const double fresh = smooth(ramp(t, T_POKE, T_FRESH));

	p.save();
	p.setOpacity(1 - ramp(t, SPLASH_FADE, SPLASH_END));
	p.fillRect(area, QColor(0, 0, 0));
	p.setRenderHint(QPainter::Antialiasing, true);

	// into the CRT: its rectangle moves onto the real grid
	const double s = 1 + z * (grid.width() / CRT.width() - 1);
	const QPointF at = CRT.topLeft() * (1 - z) + grid.topLeft() * z;

	p.translate(at);
	p.scale(s, s);
	p.translate(-CRT.topLeft());

	p.setPen(QPen(QColor(70, 66, 60), 2));
	p.drawLine(QPointF(area.left(), FLOOR), QPointF(area.right(), FLOOR));

	// the scope: old, and the new one uncovered from the poked side on; it shivers when it wakes up
	const double shake = std::sin(t * 60) * 2.5 * (1 - ramp(t, T_POKE, T_POKE + 0.6)) * (t > T_POKE);
	const double edge = BODY.left() - 8 + (BODY.width() + 16) * fresh;
	const QRectF all = BODY.adjusted(-8, -8, 8, 20);

	p.save();
	p.translate(shake, 0);
	if (fresh < 1) {
		p.save();
		p.setClipRect(QRectF(QPointF(edge, all.top()), all.bottomRight()));
		drawCase(p, true, t);
		p.restore();
	}
	if (fresh > 0) {
		p.save();
		p.setClipRect(QRectF(all.topLeft(), QPointF(edge, all.bottom())));
		drawCase(p, false, t);
		p.restore();
	}
	drawCrt(p, t);
	if (fresh > 0 && fresh < 1)
		p.fillRect(QRectF(edge - 3, BODY.top() - 4, 6, BODY.height() + 8), QColor(255, 250, 220, 200));
	p.restore();

	// asleep: z z z
	for (int i = 0; i < 3 && t < T_POKE; i++) {
		const double k = std::fmod(t * 0.6 + i / 3.0, 1.0);
		QFont f({ "Liberation Mono", "DejaVu Sans Mono" });

		f.setPixelSize(12 + int(k * 12));
		p.setFont(f);
		p.setPen(alpha(QColor(160, 160, 170), std::sin(k * PI) * ramp(t, 0, 0.4)));
		p.drawText(QPointF(430 + 40 * k + 5 * std::sin(k * 9), 120 - 60 * k), "z");
	}

	// the dust falls off
	p.setPen(Qt::NoPen);
	for (int i = 0; i < 46 && t > T_POKE && t < T_POKE + 2.6; i++) {
		const double u = t - T_POKE - 0.8 * rnd(i, 0) - 0.5 * rnd(i, 8);
		const double x = BODY.left() + BODY.width() * rnd(i, 0);
		const double y = BODY.top() - 4 - 30 * u + 170 * u * u;

		if (u <= 0 || y > FLOOR)
			continue;
		p.setBrush(QColor(150, 140, 120, 150));
		p.drawEllipse(QPointF(x + 30 * (rnd(i, 1) - 0.5) * u, y), 1.5 + 2 * rnd(i, 2), 1.5 + 2 * rnd(i, 2));
	}

	// Claude: walks in, pokes the scope, and is happy
	const double walkIn = ramp(t, T_WALK, T_STOP);
	const double x0 = std::min(area.left(), 0.0) - 60;
	const double reach = t < T_HOP ? smooth(ramp(t, T_POKE - 0.25, T_POKE)) : 1 - ramp(t, T_HOP, T_HOP + 0.15);
	const double cheer = smooth(ramp(t, T_HOP, T_HOP + 0.2));
	const double hop = t > T_HOP ? std::fmod((t - T_HOP) / 0.55, 1.0) : 0;
	const double height = t > T_HOP ? 34 * 4 * hop * (1 - hop) : 0;
	const double squash = t > T_HOP ? 0.14 * std::max(0.0, 1 - std::min(hop, 1 - hop) / 0.12) : 0;
	const double bob = walkIn > 0 && walkIn < 1 ? 2.5 * std::fabs(std::sin(t * 11)) : 0;

	drawClaude(p, x0 + (CLAUDE_X - x0) * walkIn, FLOOR - 1 - height - bob, walkIn < 1 ? t * 11 : 0, reach, cheer,
	    t > 2.15 && t < 2.28, squash);

	// the spark of the poke
	if (t > T_POKE && t < T_POKE + 0.4) {
		const double k = (t - T_POKE) / 0.4;
		const QPointF c(BODY.left(), FLOOR - 36);

		p.setPen(QPen(alpha(QColor(255, 240, 140), 1 - k), 3, Qt::SolidLine, Qt::RoundCap));
		for (int i = 0; i < 10; i++) {
			const QPointF d(std::cos(i * PI / 5), std::sin(i * PI / 5));

			p.drawLine(c + d * (6 + 26 * k), c + d * (14 + 40 * k));
		}
	}

	// confetti in the traces' colours
	p.setPen(Qt::NoPen);
	for (int i = 0; i < 70 && t > T_HOP; i++) {
		const double u = t - T_HOP - 0.8 * rnd(i, 3);
		const double y = 110 - (150 + 110 * rnd(i, 4)) * u + 130 * u * u;

		if (u <= 0 || y > FLOOR)
			continue;
		p.save();
		p.translate(320 + 330 * (rnd(i, 5) - 0.5) * (0.5 + u), y);
		p.rotate(360 * (rnd(i, 6) + u * (rnd(i, 7) - 0.3)));
		p.setBrush(i % 5 == 4 ? coral : traceCol[i % 5]);
		p.drawRect(QRectF(-3.5, -2, 7, 4));
		p.restore();
	}
	const double textFade = 1 - ramp(t, T_ZOOM, T_ZOOM + 0.4);

	if (t > T_TEXT && textFade > 0) {
		p.setOpacity(textFade);
		drawText(p, "LC584 REJUVENATED", 74, 40, t, T_TEXT, QColor(255, 255, 255), true);
		drawText(p, "a happy scope and a happy Claude", 440, 17, t, T_TEXT + 0.3, coral, false);
	}
	p.restore();
}
