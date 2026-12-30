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
 * (4 us adapter timeout, docs/12 §3.1; rev D has it), else every silent probe aborts the CPU. It did not end a cycle
 * that BCK's absence kept open (docs/12 §11.38).
 */
void adapter_gpmc_timeout(bool on);

/*
 * One write cycle at the page set, by hand: CS0 and WE as GPIOs, BUSY watched as an input. Without BCK no cycle ends, and
 * an access through the GPMC would stall the CPU for good; this one cannot. The page has to be silent (0: the CPU card's own
 * memory); the adapter then ends the cycle after 64 BCK (rev C: 128) and latches BERR. After bus_init().
 * The time BUSY was up in ns, by reads of the pin some 0.2 us apart; -ENODEV if it did not go up, -ETIMEDOUT if it stayed up.
 */
int adapter_silent_cycle(void);

/*
 * Diagnostic: CS0 reads without WAIT, data sampled a fixed ns (160..600, 20 ns steps) after the start of the
 * cycle, whatever _DSACK does; 0 restores the normal timing. Writes keep WAIT. Returns the time used or -EINVAL.
 */
int adapter_read_fixed(unsigned ns);

/*
 * The pause between two bus cycles, 70..150 ns in steps of 10 (100 at the start); 0 only asks. The adapter drives BD again as soon as the next
 * cycle starts, so the board must have let go of it by then: a shorter pause shows no wrong data, the two only work against
 * each other (docs/12 §3.1). Ends adapter_read_fixed(). Returns the pause used or -EINVAL.
 */
int adapter_gap(unsigned ns);
/* the samples of the LC584's buffer memory by the DMA controller, 1, or by the processor, 0 (< 0 asks); on from adapter_init(). What it is. */
int adapter_dma(int on);

/* GPMC error status after a bus timeout backstop (GPMC_ERR_TYPE), 0 = none; clears it. */
uint32_t adapter_gpmc_error(uint32_t *addr);

#endif
