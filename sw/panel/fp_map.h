/*
 * Front-panel key and knob maps per instrument (docs/16 §2.6). The codes are matrix positions (§2.5) and the
 * layout differs between panel versions, so the table comes from the identified model.
 */
#ifndef PANEL_FP_MAP_H
#define PANEL_FP_MAP_H

#include <stdint.h>

#define FP_KNOBS	20

struct fp_map {
	const char *model;
	const char *button[64];		/* by 6-bit button code, NULL = not fitted */
	const char *knob[FP_KNOBS];	/* by knob code */
};

extern const struct fp_map fp_map_9304;
extern const struct fp_map fp_map_lc584;

/* Name of a button / knob, or NULL. */
const char *fp_map_button(const struct fp_map *m, uint8_t code);
const char *fp_map_knob(const struct fp_map *m, uint8_t code);

/*
 * A knob message carries the panel's counts since the last poll; 6.7.0 and 9.3.0 make a step of about four
 * (docs/16 §2.7). Most knobs step when four counts are full, the rest waits for the next message. The knobs at
 * codes 4, 7, 13 and 16 (TIME/DIV, ZOOM X, VOLTS/DIV) round instead: a step from 2 counts up or 3 down, at most
 * one count kept after a step, one count given back when the turn reverses. A step every 3 counts when the
 * messages carry one count, every 4 when they carry two or four.
 */
struct fp_knob_acc {
	int16_t rest[FP_KNOBS];		/* counts not yet a step */
	int8_t dir[FP_KNOBS];		/* the sign of the last message */
};

/* The steps of a knob message (signed, often 0); a zeroed fp_knob_acc to start. */
int fp_knob_steps(struct fp_knob_acc *a, uint8_t code, int delta);

#endif
