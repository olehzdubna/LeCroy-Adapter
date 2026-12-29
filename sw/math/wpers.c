#include "wpers.h"

#include <math.h>
#include <string.h>

void pm_clear(struct pm_map *m)
{
	memset(m, 0, sizeof(*m));
}

/* x in columns, y in rows; the comparisons are false for a NaN */
static void hit(struct pm_map *m, double x, double y, float w)
{
	if (x >= 0 && x < PM_COLS && y >= -0.5 && y < PM_ROWS - 0.5) {
		const uint16_t c = (uint16_t)x, r = (uint16_t)(y + 0.5);
		struct pm_cell *n = &m->cell[c][r];

		n->n += w;
		n->at = (float)m->now;
		m->most = n->n > m->most ? n->n : m->most;
		if (m->end[c] == 0 || r < m->first[c])
			m->first[c] = r;
		if (r >= m->end[c])
			m->end[c] = r + 1;
	}
}

void pm_points(struct pm_map *m, double x0, double dx, const float *y, uint32_t n, double scale, double pos, bool join)
{
	const double dc = dx * PM_COL_DIV;
	/* points that lie on the columns' edges must not go left and right of them by the rounding of x */
	const double c0 = x0 * PM_COL_DIV + 1e-6;
	const double kr = -scale * PM_ROW_DIV, r0 = PM_ROWS / 2 - pos * PM_ROW_DIV;
	uint32_t i;

	m->added = true;
	for (i = 0; i < n; i++) {
		const double x = c0 + i * dc, r = r0 + kr * y[i];
		const double dr = i + 1 < n ? kr * (y[i + 1] - (double)y[i]) : NAN;
		double steps, from = 0, to, k;

		if (x >= PM_COLS)
			break;
		/* the last one, one beside a gap, or a way that is nonsense (and too long to count its steps) */
		if (!join || !(fabs(r) < 1e9) || !(fabs(dr) < 1e9)) {
			hit(m, x, r, 1);
			continue;
		}
		if (x + dc < 0)
			continue;
		if (dc <= 1 && fabs(dr) <= 1) {		/* one step, as most are */
			hit(m, x, r, 1);
			continue;
		}
		/* the way to the next point in steps of a row or a column at most, without its end; only those on the grid */
		steps = fmax(ceil(fmax(dc, fabs(dr)) - 1e-6), 1);
		to = steps - 1;
		if (dr != 0) {
			const double a = (-0.5 - r) / dr * steps, b = (PM_ROWS - 0.5 - r) / dr * steps;

			from = fmax(from, floor(fmin(a, b)));
			to = fmin(to, ceil(fmax(a, b)));
		}
		if (dc > 0) {
			from = fmax(from, floor(-x / dc * steps));
			to = fmin(to, ceil((PM_COLS - x) / dc * steps));
		}
		const double sx = dc / steps, sr = dr / steps;
		const float w = (float)(fmax(dc, 1) / steps);

		for (k = from; k <= to; k++)
			hit(m, x + k * sx, r + k * sr, w);
	}
}

void pm_age(struct pm_map *m, double dt, double persist)
{
	const float f = (float)pow(10, -dt / persist);
	float dead, most = 0;
	int r, c;

	m->now += dt;
	/* a little less, for the rounding of many steps */
	dead = (float)(m->now - persist * 0.9999);
	for (c = 0; c < PM_COLS; c++) {
		struct pm_cell *n = m->cell[c];
		int a = m->first[c], b = m->end[c];

		for (r = a; r < b; r++) {
			const float v = n[r].at > dead ? n[r].n * f : 0;

			n[r].n = v;
			most = v > most ? v : most;
		}
		while (b > a && n[b - 1].n == 0)
			b--;
		while (a < b && n[a].n == 0)
			a++;
		m->first[c] = (uint16_t)a;
		m->end[c] = (uint16_t)(b > a ? b : 0);
	}
	/* without new sweeps the picture gets darker: its brightest place no longer is the measure */
	if (m->added || most == 0)
		m->most = most;
	m->added = false;
}

bool pm_shade(const struct pm_map *m, double saturate, uint8_t *shade)
{
	const float k = saturate > 0 ? (float)(254 / (m->most * saturate / 100)) : 1e30f;
	int r, c;

	if (!(m->most > 0))
		return false;
	for (c = 0; c < PM_COLS; c++) {
		uint8_t *out = shade + (size_t)c * PM_ROWS;

		for (r = m->first[c]; r < m->end[c]; r++) {
			const float n = m->cell[c][r].n, s = n * k;
			const uint8_t v = n > 0 ? (uint8_t)(1 + (int)(s < 254 ? s : 254)) : 0;

			out[r] = v > out[r] ? v : out[r];
		}
	}
	return true;
}
