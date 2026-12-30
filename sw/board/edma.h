/*
 * One channel of the AM335x's DMA controller (EDMA3, TRM ch. 11) for reads of the adapter's bus window without the processor.
 */
#ifndef BOARD_EDMA_H
#define BOARD_EDMA_H

#include <stdint.h>

/* clocks on, the channel set up; 0 or < 0. Call it again as often as you like. */
int edma_init(void);

/*
 * n (1..65535) elements of size bytes (1 or 2) from `from`, each `stride` bytes (-32768..32767) after the one before, packed
 * into `to`, which has to be uncached memory. Returns when all are there: 0, -EINVAL, -EIO (the controller reports an error)
 * or -ETIMEDOUT after 200 ms. After these two, as a transfer may still be on its way, and before edma_init(), -ENODEV.
 */
int edma_read(uintptr_t from, void *to, unsigned size, int stride, unsigned n);

#endif
