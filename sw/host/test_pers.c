/* Host tests for the persistence maps (sw/math/wpers.c, docs/25) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wpers.h"

static int *nchecks, *nfail;

#define CHECK(cond) do { \
	(*nchecks)++; \
	if (!(cond)) { \
		(*nfail)++; \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

static struct pm_map map;
static uint8_t shade[PM_ROWS * PM_COLS];
static float y[8192];

/* all hits; -1: a column's rows do not hold all of them, or `most` is not the most */
static double total(void)
{
	double s = 0;
	float most = 0;
	int r, c;

	for (c = 0; c < PM_COLS; c++)
		for (r = 0; r < PM_ROWS; r++) {
			const float n = map.cell[c][r].n;

			s += n;
			most = n > most ? n : most;
			if (n > 0 && (r < map.first[c] || r >= map.end[c]))
				return -1;
		}
	return map.added && most != map.most ? -1 : s;
}

#define N(row, col)	((double)map.cell[col][row].n)
#define SHADE(col)	shade[(col) * PM_ROWS + 128]		/* on the centre line */

static void fill(float v)
{
	unsigned i;

	for (i = 0; i < sizeof(y) / sizeof(y[0]); i++)
		y[i] = v;
}

/* a code of the ADC has a row of its own, in the middle of the row's height on the screen */
static void test_rows(void)
{
	int c, r;

	for (c = -127; c <= 127; c++) {
		float v = (float)c;

		pm_clear(&map);
		pm_points(&map, 3, 0.01, &v, 1, 1 / 32.0, 0, true);
		CHECK(N(128 - c, 300) == 1);
		CHECK(map.first[300] == 128 - c && map.end[300] == 129 - c);
		CHECK(total() == 1);
	}
	/* the offset moves it, the scale stretches it, and what is off the grid is left out */
	y[0] = 1;
	pm_clear(&map);
	pm_points(&map, 0, 0.01, y, 1, 0.5, -2, true);
	CHECK(N(128 + 48, 0) == 1);
	for (r = 0; r < 4; r++) {
		static const float at[] = { 4.0f, 4.02f, -4.0f, -4.02f };

		pm_clear(&map);
		pm_points(&map, 0, 0.01, &at[r], 1, 1, 0, true);
		CHECK(total() == (r % 2 == 0));
		CHECK(N(r < 2 ? 0 : PM_ROWS - 1, 0) == (r % 2 == 0));
	}
	y[0] = NAN;
	y[1] = INFINITY;
	y[2] = -INFINITY;
	pm_clear(&map);
	pm_points(&map, 0, 0.01, y, 3, 1, 0, false);
	pm_points(&map, 0, 0.05, y, 3, 1, 0, true);
	CHECK(total() == 0);
}

/* a flat line gives every column the same, whatever the spacing of the points: no stripes */
static void test_columns(void)
{
	static const struct {
		double dx;		/* div */
		double hits;		/* in a column */
	} t[] = {
		{ 0.01, 1 }, { 0.005, 2 }, { 0.0025, 4 }, { 0.02, 1 }, { 0.05, 1 }, { 0.5, 1 }, { 1, 1 },
	};
	unsigned i;
	int c, k;

	fill(0.25f);
	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		for (k = 0; k < 10; k++) {		/* from left of the grid to right of it, at any place */
			const double x0 = -1 - k * 0.1 * t[i].dx;
			int bad = 0;

			pm_clear(&map);
			pm_points(&map, x0, t[i].dx, y, (uint32_t)(13 / t[i].dx), 1, 0, true);
			for (c = 0; c < PM_COLS; c++)
				bad += N(120, c) != t[i].hits;
			CHECK(bad == 0);
			CHECK(total() == PM_COLS * t[i].hits);
		}
	/* a spacing that does not fit the columns: two steps of 0.65 columns a point; none is left out, and at most two are in one */
	pm_clear(&map);
	pm_points(&map, -0.1, 0.013, y, 900, 1, 0, true);
	for (c = k = 0; c < PM_COLS; c++)
		k += N(120, c) < 0.649 || N(120, c) > 1.301;
	CHECK(k == 0);
	/* dots only: just the points */
	pm_clear(&map);
	pm_points(&map, 0, 0.05, y, 100, 1, 0, false);
	CHECK(total() == 100);
	CHECK(N(120, 0) == 1 && N(120, 5) == 1 && N(120, 3) == 0);
	/* the points end within the grid, and nothing is behind the last one */
	pm_clear(&map);
	pm_points(&map, 1, 0.05, y, 11, 1, 0, true);
	CHECK(total() == 51 && N(120, 100) == 1 && N(120, 150) == 1 && N(120, 151) == 0);
}

/* between two points the hit is spread over the places on the line; a gap (NaN) stays one */
static void test_join(void)
{
	static const float far[] = { -1e6f, 1e6f, -1e6f, 0, 1e30f, 0 };
	int c, r, bad = 0;

	y[0] = -1;
	y[1] = 1;
	pm_clear(&map);
	pm_points(&map, 2, 0.64, y, 2, 1, 0, true);
	CHECK(total() == 65);
	for (c = 0; c < 64; c++)
		bad += N(128 + 32 - c, 200 + c) != 1;
	CHECK(bad == 0);
	/* an edge within a column, up and down: closed, one hit in all */
	for (r = 0; r < 2; r++) {
		y[0] = r ? 2 : -2;
		y[1] = -y[0];
		pm_clear(&map);
		pm_points(&map, 2, 0.01, y, 2, 1, 0, true);
		CHECK(fabs(total() - 2) < 1e-4 && N(128 - 64 + 128 * r, 201) == 1);
		for (bad = 0, c = 65; c < 192; c++)
			bad += fabs(N(c, 200) - 1 / 128.0) > 1e-6;
		CHECK(bad == 0);
	}
	/* the same signal gives the same with twice the points: the time counts, not the points */
	y[0] = -1;
	y[1] = 0;
	y[2] = 1;
	pm_clear(&map);
	pm_points(&map, 2, 0.32, y, 3, 1, 0, true);
	CHECK(total() == 65 && N(128, 232) == 1);
	/* far off the grid and back: the way through it is closed, and it does not take long */
	pm_clear(&map);
	pm_points(&map, 5, 0.01, far, 6, 1, 0, true);
	for (bad = 0, r = 0; r < PM_ROWS; r++)
		bad += !(N(r, 500) > 0) || !(N(r, 501) > 0);
	CHECK(bad == 0);
	CHECK(total() < 3);
	/* wide steps (a zoom): the part on the grid is closed, too; it climbs from row 129 to 127 */
	y[0] = -4;
	y[1] = 4;
	pm_clear(&map);
	pm_points(&map, -495, 1000, y, 2, 1, 0, true);
	for (bad = 0, c = 0; c < PM_COLS; c++)
		bad += N(127, c) + N(128, c) + N(129, c) != 1;
	CHECK(bad == 0);
	y[0] = y[1] = y[3] = y[4] = 0;
	y[2] = NAN;
	pm_clear(&map);
	pm_points(&map, 0, 0.1, y, 5, 1, 0, true);
	CHECK(total() == 22);
	CHECK(N(128, 10) == 1 && N(128, 11) == 0 && N(128, 29) == 0 && N(128, 30) == 1);
}

/* a place is empty the persistence time after its last hit, whatever the steps and the hits; until then they fade */
static void test_age(void)
{
	static const double persist[] = { 0.5, 2, 20 }, step[] = { 0.01, 0.05, 0.0777 };	/* of persist */
	int i, k, n;

	fill(0);
	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++) {
			const double dt = persist[i] * step[k];
			double t;

			for (n = 1; n <= 100; n *= 100) {
				int j;

				pm_clear(&map);
				for (j = 0; j < n; j++)
					pm_points(&map, 5, 0.01, y, 1, 1, 0, false);
				for (t = 0; t < persist[i] / 2; t += dt)
					pm_age(&map, dt, persist[i]);
				CHECK(fabs(N(128, 500) - n * pow(10, -t / persist[i])) < 1e-3 * n);
				CHECK(map.first[500] == 128 && map.end[500] == 129);
				for (; map.most > 0 && t < 10 * persist[i]; t += dt)
					pm_age(&map, dt, persist[i]);
				CHECK(t > persist[i] * 0.999 && t < persist[i] * (1.001 + step[k]));
				CHECK(map.end[500] == 0 && total() == 0);
			}
			/* another hit starts the time again, but only at its place */
			pm_clear(&map);
			pm_points(&map, 5, 0.01, y, 2, 1, 0, false);
			for (t = 0; t < persist[i] / 2; t += dt)
				pm_age(&map, dt, persist[i]);
			pm_points(&map, 5, 0.01, y, 1, 1, 0, false);
			for (; t < persist[i] * 1.2; t += dt)
				pm_age(&map, dt, persist[i]);
			CHECK(N(128, 500) > 0 && N(128, 501) == 0);
		}
	/* the brightness: with sweeps the most hits of now, without them the picture gets darker */
	pm_clear(&map);
	pm_points(&map, 5, 0.01, y, 1, 1, 0, false);
	for (i = 0; i < 5; i++) {
		pm_age(&map, 0.1, 1);
		pm_points(&map, 2, 0.01, y, 1, 1, 0, false);
		total();
	}
	pm_age(&map, 0.1, 1);
	CHECK(fabs(map.most - N(128, 200)) < 1e-6);
	for (i = 0; i < 5; i++)
		pm_age(&map, 0.1, 1);
	CHECK(fabs(N(128, 200) / map.most - pow(10, -0.5)) < 1e-3);
	memset(shade, 0, sizeof(shade));
	CHECK(pm_shade(&map, 100, shade));
	CHECK(abs(SHADE(200) - 81) <= 1);
}

static void test_shade(void)
{
	int i, bad = 0;

	fill(0);
	pm_clear(&map);
	memset(shade, 0, sizeof(shade));
	CHECK(!pm_shade(&map, 50, shade));
	/* column c has c + 1 hits, 200 at most */
	for (i = 0; i < 200; i++)
		pm_points(&map, i * 0.01, 0.01, y, 200 - (uint32_t)i, 1, 0, false);
	CHECK(N(128, 0) == 1 && N(128, 199) == 200);
	CHECK(pm_shade(&map, 100, shade));
	CHECK(SHADE(0) >= 1 && SHADE(0) <= 3);
	CHECK(SHADE(199) == 255 && SHADE(198) < 255);
	CHECK(SHADE(200) == 0 && shade[127] == 0);
	for (i = 1; i < 200; i++)
		bad += SHADE(i) < SHADE(i - 1);
	CHECK(bad == 0);
	CHECK(abs(SHADE(99) - 128) <= 1);
	/* 50 %: from half of the most on all are the brightest, those below take all the shades */
	memset(shade, 0, sizeof(shade));
	pm_shade(&map, 50, shade);
	CHECK(SHADE(99) == 255 && SHADE(98) < 255);
	CHECK(abs(SHADE(49) - 128) <= 1);
	/* 0 %: every hit */
	memset(shade, 0, sizeof(shade));
	pm_shade(&map, 0, shade);
	for (i = bad = 0; i < PM_COLS; i++)
		bad += SHADE(i) != (i < 200 ? 255 : 0);
	CHECK(bad == 0);
	/* on a place that has more already: it stays */
	memset(shade, 100, sizeof(shade));
	pm_shade(&map, 100, shade);
	CHECK(SHADE(0) == 100 && SHADE(199) == 255 && SHADE(500) == 100);
	/* a single sweep is bright */
	pm_clear(&map);
	CHECK(total() == 0);
	pm_points(&map, 0, 0.01, y, 1000, 1, 0, true);
	memset(shade, 0, sizeof(shade));
	pm_shade(&map, 100, shade);
	CHECK(SHADE(7) == 255);
}

void test_pers(int *checks, int *failures)
{
	nchecks = checks;
	nfail = failures;
	test_rows();
	test_columns();
	test_join();
	test_age();
	test_shade();
}
