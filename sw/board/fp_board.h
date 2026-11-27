/*
 * Front-panel link on the adapter (docs/12 §5, docs/16 §2.1-2.2): McSPI0 master (mode 3, MSB first)
 * on P9_17/18/21/22, -CPFP out on P9_27, -FPCP in on P9_30, CK4M from ehrpwm1A on P9_14.
 * Panel reset lines are CTRL bits, so the link needs the bus.
 */
#ifndef BOARD_FP_BOARD_H
#define BOARD_FP_BOARD_H

#include <stdbool.h>

#include "bus.h"
#include "fp.h"

struct fp_board_stats {
	unsigned timeouts_ready;	/* -FPCP did not go low before a byte */
	unsigned timeouts_ack;		/* -FPCP did not go high after a byte */
};

/* CK4M on, McSPI0 set up, panel taken through reset (_FPRT). Needs adapter_init and bus_init. */
int fp_board_init(struct bus *bus);

/* _FPRT (68HC05 /RESET) and the panel _RESET input (PD7). */
void fp_board_reset(struct bus *bus, bool assert);

const struct fp_link *fp_board_link(void);
const struct fp_board_stats *fp_board_stats(void);

/* -FPCP level (true = high = panel busy) */
bool fp_board_fpcp(void);

#endif
