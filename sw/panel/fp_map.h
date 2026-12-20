/*
 * Front-panel key and knob maps per instrument (docs/16 §2.6). The codes are matrix positions (§2.5) and the
 * layout differs between panel versions, so the table comes from the identified model.
 */
#ifndef PANEL_FP_MAP_H
#define PANEL_FP_MAP_H

#include <stdint.h>

struct fp_map {
	const char *model;
	const char *button[64];		/* by 6-bit button code, NULL = not fitted */
	const char *knob[20];		/* by knob code */
};

extern const struct fp_map fp_map_9304;
extern const struct fp_map fp_map_lc584;

/* Name of a button / knob, or NULL. */
const char *fp_map_button(const struct fp_map *m, uint8_t code);
const char *fp_map_knob(const struct fp_map *m, uint8_t code);

#endif
