// The opening scene at boot (docs/20 §7): Claude wakes an old scope up, and the view goes into its screen until that
// screen's grid lies on the real one. A function of the time alone, on the 640 x 480 canvas of lcscreen.cpp.
#pragma once

class QPainter;
class QRectF;

const double SPLASH_FADE = 7.3;		// s: from here on the real screen shows through
const double SPLASH_END = 7.9;

// The scene at t s. area: all of the window, in canvas units; grid: the real screen's grid, where the zoom ends.
void splashDraw(QPainter &p, double t, const QRectF &area, const QRectF &grid);
