/*
 * DS3231 clock chip: its time registers 0-6 and seconds since 1970, UTC. Portable; the I2C transfers are the caller's.
 */
#ifndef DS3231_H
#define DS3231_H

#include <stdint.h>

#define DS3231_ADDR		0x68
#define DS3231_STATUS		0x0f	/* register */
#define DS3231_OSF		0x80	/* in it: the oscillator has stopped since this was cleared, the time is wrong */

/* the time in registers 0-6; -1: not a time of 2000-2099 */
int64_t ds3231_seconds(const uint8_t r[7]);

/* registers 0-6 for a time of 2000-2099, 24 h, weekday 1 = Monday */
void ds3231_registers(int64_t t, uint8_t r[7]);

/* "yymmddhhmmss", 20yy; -1: no such time */
int64_t ds3231_parse(const char *s);

#endif
