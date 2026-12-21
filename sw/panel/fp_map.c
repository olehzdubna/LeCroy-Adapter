/*
 * Front-panel maps. 9304: measured on the BBB, 2026-11-14 (docs/16 §2.6): every key pressed and every knob
 * turned with its name given. 43 keys, 11 knobs (K10 and K32 not fitted).
 */
#include <stddef.h>

#include "fp_map.h"

#define K(s, d)		[(s) * 8 + (d)]		/* scan line A..H = 0..7, data line 0..7 */
#define A 0
#define B 1
#define C 2
#define D 3
#define E 4
#define F 5
#define G 6

const struct fp_map fp_map_9304 = {
	.model = "9304",
	.button = {
		K(G, 7) = "AUTO SETUP",
		K(G, 6) = "MENU 1", K(G, 5) = "MENU 2", K(G, 4) = "MENU 3", K(G, 3) = "MENU 4",
		K(F, 3) = "MENU 5", K(F, 2) = "MENU 6", K(G, 2) = "MENU 7",
		K(G, 1) = "RETURN", K(G, 0) = "SCREEN DUMP", K(F, 0) = "SHOW STATUS", K(E, 1) = "CLEAR SWEEP",
		K(F, 5) = "DISPLAY", K(E, 6) = "UTILITIES", K(F, 4) = "WAVEFORM STORE",
		K(E, 5) = "WAVEFORM RECALL", K(F, 1) = "CURSORS/MEASURE", K(E, 3) = "PANEL SETUPS",
		K(E, 0) = "MATH SETUP",
		K(D, 7) = "STOP", K(D, 4) = "AUTO", K(D, 5) = "NORM", K(D, 6) = "SNGL",
		K(F, 6) = "TIMEBASE SETUP", K(E, 7) = "TRIGGER SETUP",
		K(B, 2) = "TRACE 1", K(B, 1) = "TRACE 2", K(B, 0) = "TRACE 3", K(D, 0) = "TRACE 4",
		K(D, 2) = "CHANNEL 1", K(D, 3) = "CHANNEL 2", K(C, 5) = "CHANNEL 3", K(C, 7) = "CHANNEL 4",
		K(D, 1) = "FIND", K(C, 1) = "VAR", K(C, 2) = "COUPLING", K(F, 7) = "ZERO",
		K(C, 6) = "ZOOM TRACE A", K(C, 4) = "ZOOM TRACE B", K(C, 3) = "ZOOM TRACE C", K(C, 0) = "ZOOM TRACE D",
		K(E, 4) = "SELECT A B C D", K(E, 2) = "RESET",
	},
	.knob = {
		[0] = "LEVEL",			/* J10 */
		[3] = "DELAY",			/* J76 */
		[7] = "TIME/DIV",		/* K76 */
		[8] = "ZOOM POSITION Y",	/* L10 */
		[9] = "ZOOM Y",			/* L32 */
		[11] = "MENU KNOB 1",		/* L76 */
		[12] = "ZOOM POSITION X",	/* M10 */
		[13] = "ZOOM X",		/* M32 */
		[15] = "MENU KNOB 2",		/* M76 */
		[16] = "VOLTS/DIV",		/* N10 */
		[17] = "OFFSET",		/* N32 */
	},
};

/*
 * LC584: measured through the panel port and the AI-64's scopegui, 2026-12-20 (docs/20 §7): every key pressed and
 * every knob turned in the order of the LC operator's manual's front panel drawing. 45 keys, 11 knobs. The matrix
 * is the 9304's: the keys both panels have sit at the same positions, and the LC's own keys fill gaps (ANALOG
 * PERSIST, FULL SCREEN) or take a 9304 key's place (ZERO DELAY at the 9304's ZERO). The names are the 9304 map's
 * where the function is the same. No CUSTOM key (LC684 only).
 */
const struct fp_map fp_map_lc584 = {
	.model = "lc584",
	.button = {
		K(G, 7) = "AUTO SETUP", K(B, 5) = "ANALOG PERSIST", K(B, 3) = "FULL SCREEN",
		K(G, 6) = "MENU 1", K(G, 5) = "MENU 2", K(G, 4) = "MENU 3", K(G, 3) = "MENU 4",
		K(F, 3) = "MENU 5", K(F, 2) = "MENU 6", K(G, 2) = "MENU 7",
		K(G, 1) = "RETURN", K(G, 0) = "SCREEN DUMP", K(F, 0) = "SHOW STATUS", K(E, 1) = "CLEAR SWEEP",
		K(F, 5) = "DISPLAY", K(E, 6) = "UTILITIES", K(F, 4) = "WAVEFORM STORE",
		K(E, 5) = "WAVEFORM RECALL", K(F, 1) = "CURSORS/MEASURE", K(E, 3) = "PANEL SETUPS",
		K(E, 0) = "MATH SETUP",
		K(D, 7) = "STOP", K(D, 4) = "AUTO", K(D, 5) = "NORM", K(D, 6) = "SNGL", K(F, 7) = "ZERO DELAY",
		K(F, 6) = "TIMEBASE SETUP", K(E, 7) = "TRIGGER SETUP",
		K(B, 2) = "TRACE 1", K(B, 1) = "TRACE 2", K(B, 0) = "TRACE 3", K(D, 0) = "TRACE 4",
		K(D, 2) = "CHANNEL 1", K(D, 3) = "CHANNEL 2", K(C, 5) = "CHANNEL 3", K(C, 7) = "CHANNEL 4",
		K(D, 1) = "FIND", K(C, 1) = "VAR", K(C, 2) = "COUPLING",
		K(C, 6) = "ZOOM TRACE A", K(C, 4) = "ZOOM TRACE B", K(C, 3) = "ZOOM TRACE C", K(C, 0) = "ZOOM TRACE D",
		K(E, 4) = "SELECT A B C D", K(E, 2) = "RESET",
	},
	.knob = {
		[0] = "LEVEL",			/* TRIGGER LEVEL */
		[3] = "DELAY",
		[7] = "TIME/DIV",
		[8] = "ZOOM POSITION Y",	/* the right POSITION */
		[9] = "ZOOM Y",			/* the right ZOOM */
		[11] = "MENU KNOB 1",		/* the upper one, joined to MENU 6 */
		[12] = "ZOOM POSITION X",	/* the left POSITION */
		[13] = "ZOOM X",		/* the left ZOOM */
		[15] = "MENU KNOB 2",		/* the lower one, joined to MENU 7 */
		[16] = "VOLTS/DIV",
		[17] = "OFFSET",
	},
};

const char *fp_map_button(const struct fp_map *m, uint8_t code)
{
	return code < 64 ? m->button[code] : NULL;
}

#define FP_COUNTS	4				/* a step */
#define FP_DETENT_KNOBS	(1u << 4 | 1u << 7 | 1u << 13 | 1u << 16)

int fp_knob_steps(struct fp_knob_acc *a, uint8_t code, int delta)
{
	int v, n;

	if (code >= FP_KNOBS || delta == 0)
		return 0;
	if (!(FP_DETENT_KNOBS & (1u << code))) {
		v = a->rest[code] + delta;
		n = v / FP_COUNTS;			/* toward zero */
		a->rest[code] = (int16_t)(v - n * FP_COUNTS);
		return n;
	}
	if (delta > 0 && a->dir[code] < 0)
		a->rest[code]++;
	else if (delta < 0 && a->dir[code] > 0)
		a->rest[code]--;
	a->dir[code] = delta > 0 ? 1 : -1;
	v = a->rest[code] + delta;
	n = v > 0 ? (v + 2) / FP_COUNTS : (v - 1) / FP_COUNTS;
	v -= n * FP_COUNTS;
	if (n != 0)
		v = v > 1 ? 1 : v < -1 ? -1 : v;
	a->rest[code] = (int16_t)v;
	return n;
}

const char *fp_map_knob(const struct fp_map *m, uint8_t code)
{
	return code < 20 ? m->knob[code] : NULL;
}
