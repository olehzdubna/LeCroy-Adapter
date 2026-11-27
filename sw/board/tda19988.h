/*
 * NXP TDA19988 HDMI transmitter on the BBB (I2C0: HDMI core 0x70, CEC 0x34).
 * Register sequence after FreeBSD sys/arm/ti/am335x/tda19988.c (BSD-2-Clause).
 */
#ifndef BOARD_TDA19988_H
#define BOARD_TDA19988_H

#include <stdint.h>

#include "display.h"

/* Power up, reset and configure the transmitter; returns the version (0x0301) or -errno. */
int tda19988_start(void);

/* DVI output with timing generator set from the mode the LCDC drives. */
void tda19988_set_mode(const struct video_mode *m);

/* EDID block 0 via the DDC master. 0 or -errno. */
int tda19988_read_edid(uint8_t buf[128]);

#endif
