/*
 * DDC/CI: the settings of a display ("VCP codes", VESA's MCCS) over its I2C bus. The messages for the host's side; the bus is
 * the caller's (sw/scopegui/panelboard.cpp). After a request the display needs DDC_ANSWER_MS until its answer can be read, and
 * DDC_PAUSE_MS from one message to the next.
 */
#ifndef DDCCI_H
#define DDCCI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DDC_ADDR	0x37	/* 7 bits */
#define DDC_ANSWER_MS	50
#define DDC_PAUSE_MS	50

enum {
	DDC_FACTORY_RESET = 0x04,
	DDC_BRIGHTNESS = 0x10,
	DDC_CONTRAST = 0x12,
	DDC_COLOR_PRESET = 0x14,
	DDC_RED_GAIN = 0x16,
	DDC_GREEN_GAIN = 0x18,
	DDC_BLUE_GAIN = 0x1a,
	DDC_VOLUME = 0x62,
	DDC_RED_BLACK = 0x6c,
	DDC_GREEN_BLACK = 0x6e,
	DDC_BLUE_BLACK = 0x70,
	DDC_SHARPNESS = 0x87,
	DDC_OSD = 0xca,
	DDC_OSD_LANGUAGE = 0xcc,
};

#define DDC_GET_LEN	5
#define DDC_SET_LEN	7
#define DDC_ANSWER_LEN	11

void ddc_get(uint8_t code, uint8_t msg[DDC_GET_LEN]);
void ddc_set(uint8_t code, uint16_t value, uint8_t msg[DDC_SET_LEN]);

/* The answer to ddc_get(code): 0; 1: the display does not have this setting; -1: not a whole answer, or to something else */
int ddc_answer(uint8_t code, const uint8_t msg[DDC_ANSWER_LEN], uint16_t *now, uint16_t *max);

#ifdef __cplusplus
}
#endif
#endif
