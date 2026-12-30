/*
 * Polled master for the AM335x I2C controllers:
 *   I2C0  BBB: TDA19988 HDMI framer (0x70, CEC 0x34), TPS65217 PMIC (0x24), board EEPROM (0x50)
 *   I2C2  adapter (P9_19/20): DS3231 RTC (0x68), 24LC256 cape EEPROM (0x54), a clock generator (0x60, clkgen.h)
 * The BSP's DT-registered /dev/i2c-N buses are not used because the beagle BSP derives their numbers from
 * /aliases by node name, and every AM335x I2C node is "i2c@0".
 */
#ifndef BOARD_I2C_H
#define BOARD_I2C_H

#include <stddef.h>
#include <stdint.h>

#define I2C_NBUS	3

/* Module clock, soft reset, 100 kHz; for I2C2 also the P9_19/20 pin-mux. 0 or -errno. */
int i2c_init(int bus);

/* Write wlen bytes, then (if rlen > 0) repeated start and read rlen bytes. 0 or -errno (-EIO: NACK). */
int i2c_xfer(int bus, uint8_t addr, const uint8_t *wbuf, size_t wlen, uint8_t *rbuf, size_t rlen);

#endif
