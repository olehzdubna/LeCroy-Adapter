/*
 * Rev C/D GPMC adapter board (docs/12): pins, GPMC chip selects, the bus_port for the bus layer.
 *
 * Address map (docs/17 §3): CS0 backplane window at 0x0100_0000, CS5 PAGE/CTRL/STATUS at 0x0200_0000,
 * both 16 MB GPMC regions, mapped as Device memory by board/mmu.c.
 */
#ifndef BOARD_ADAPTER_H
#define BOARD_ADAPTER_H

#include <stdbool.h>
#include <stdint.h>

#include "bus.h"
#include "gpio.h"

#define ADAPTER_CS0		0x01000000u
#define ADAPTER_CS5		0x02000000u
#define ADAPTER_CS5_RS1		0x00020000u	/* RS = gpmc_a1 = word address bit A16 */

#define PIN_BUSEN		GPIO_PIN(1, 16)	/* P9_15, 10k pull-down on the board */
#define PIN_ITMB		GPIO_PIN(0, 15)	/* P9_24 */
#define PIN_INT4		GPIO_PIN(0, 14)	/* P9_26 */
#define PIN_CPFP_N		GPIO_PIN(3, 19)	/* P9_27, out to the panel */
#define PIN_FPCP_N		GPIO_PIN(3, 16)	/* P9_30, in from the panel */

/*
 * Pin-mux (docs/12 §5), GPIO clocks, GPMC CS0/CS5 timing (docs/12 §3.1). Leaves BUSEN = 0: call
 * bus_init() with adapter_bus_port() next. 0 or -errno.
 */
int adapter_init(void);

const struct bus_port *adapter_bus_port(void);

/*
 * GPMC time-out backstop (511 GPMC_FCLK = 5.11 us). Off by default: only enable it with the U12 Q6 bodge
 * (4 us adapter timeout, docs/12 §3.1), else every silent probe aborts the CPU.
 */
void adapter_gpmc_timeout(bool on);

/*
 * Diagnostic: CS0 reads without WAIT, data sampled a fixed ns (160..600, 20 ns steps) after the start of the
 * cycle, whatever _DSACK does; 0 restores the normal timing. Writes keep WAIT. Returns the time used or -EINVAL.
 */
int adapter_read_fixed(unsigned ns);

/* GPMC error status after a bus timeout backstop (GPMC_ERR_TYPE), 0 = none; clears it. */
uint32_t adapter_gpmc_error(uint32_t *addr);

#endif
