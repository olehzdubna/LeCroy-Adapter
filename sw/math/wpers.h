/*
 * Persistence maps as the LC series has them (operator's manual, chapter 11; docs/25): how often the trace went through
 * each place of the grid. One map a trace, shown as shades. Portable: no allocation, no Qt.
 */
#ifndef WPERS_H
#define WPERS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PM_COL_DIV	100			/* columns a horizontal division */
#define PM_ROW_DIV	32			/* rows a vertical one: a row for each code of the ADC */
#define PM_COLS		(10 * PM_COL_DIV)
#define PM_ROWS		(8 * PM_ROW_DIV + 1)	/* row 0 lies on the grid's top edge, the last one on its bottom edge */

struct pm_cell {
	float n;				/* hits; with a persistence time they fade */
	float at;				/* pm_map.now of the last one */
};

/* All zero is an empty map. About 2 MB; by columns, as traces go up and down in few of them. */
struct pm_map {
	double now;				/* s of pm_age() */
	float most;				/* the most hits a place has; while no sweep comes, had with the last one */
	bool added;				/* hits since pm_age() */
	uint16_t first[PM_COLS], end[PM_COLS];	/* the rows of a column with something in them; end 0: none */
	struct pm_cell cell[PM_COLS][PM_ROWS];
};

void pm_clear(struct pm_map *m);

/*
 * The points of a sweep. Point i is at x0 + i * dx divisions from the grid's left edge and y[i] * scale + pos divisions
 * above its centre; NaN is no point, and what is off the grid is left out. A point is a hit. join: the way to the next one
 * is, spread over the places on it, so that a fast edge is a closed line and as faint as that of an analog scope's beam;
 * points further apart than a column make a hit a column.
 */
void pm_points(struct pm_map *m, double x0, double dx, const float *y, uint32_t n, double scale, double pos, bool join);

/*
 * dt seconds go by with a persistence time of `persist` seconds. The hits fade, to a tenth in that time, as in the original
 * firmware (half every 0.3 of it), and a place without another one for that time is empty.
 */
void pm_age(struct pm_map *m, double dt, double persist);

/*
 * The shades of the map, PM_COLS columns of PM_ROWS: 0 = no hit, 1..255 = from few hits to `saturate` % of the most a place has, and
 * more. 0 %: every hit is 255. A place of `shade` keeps what it has when that is more. False: an empty map.
 */
bool pm_shade(const struct pm_map *m, double saturate, uint8_t *shade);

#ifdef __cplusplus
}
#endif
#endif
