/*
 * Backplane bus access through the rev C/D GPMC adapter (docs/12 §3-4, docs/14 §4, docs/17 §4.1).
 * Portable: the hardware is reached through struct bus_port, implemented by board/gpmc.c on the BBB
 * and by host/mock9304.c in the host tests.
 *
 * Addresses are full 68k bus addresses (BA31..0). The adapter shows a 128 KB window (BA16..1) on CS0;
 * BA31..17 come from the PAGE register, BA0 from the byte lane or CTRL.BA0F.
 */
#ifndef BUS_BUS_H
#define BUS_BUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* CTRL register (CS5 + 0x20000, write-only, docs/12 §4) */
#define CTRL_SDWA	(1u << 0)	/* serial data to the acquisition board */
#define CTRL_SCKA_N	(1u << 1)	/* serial clock, idle high, devices shift on the rising edge */
#define CTRL_STRA_N	(1u << 2)	/* serial strobe */
#define CTRL_SCBA_N	(1u << 3)	/* serial end of frame (the 0x..F000 access) */
#define CTRL_PP1	(1u << 4)	/* LC584 PP1; 9374/9314/9304: _CCPU level on C21 */
#define CTRL_PP2	(1u << 5)
#define CTRL_RESET_N	(1u << 6)	/* acquisition board _RESET */
#define CTRL_BA0F	(1u << 7)	/* force BA0 = 1: odd register of an 8-bit port on BD15..8 */
#define CTRL_SER_N	(1u << 8)	/* 0 = bit-serial mode: CS0 cycles only latch the address, no strobes */
#define CTRL_BERR_CLR_N	(1u << 9)	/* 0 = clear and hold the BERR latch */
#define CTRL_FPRT_N	(1u << 10)	/* front panel FPRT */
#define CTRL_FPRESET_N	(1u << 11)	/* front panel reset */
#define CTRL_SLED_N	(1u << 12)	/* front panel SLED */
#define CTRL_LED_N	(1u << 13)	/* board LED */
#define CTRL_BWTS_SHIFT	14		/* rev D: _BWT1 0/1/2 = 1/2/3 BCK after _BAS, 3 = off; rev C ignores it */
#define CTRL_BWTS_MASK	(3u << CTRL_BWTS_SHIFT)

/* STATUS register (CS5 + 0, read, AD7..0) */
#define STATUS_SDRA	(1u << 0)
#define STATUS_ITMB	(1u << 1)
#define STATUS_INT4	(1u << 2)
#define STATUS_FAST	(1u << 3)
#define STATUS_LINE	(1u << 4)
#define STATUS_FIN	(1u << 5)
#define STATUS_BERR	(1u << 6)
#define STATUS_FPBOOT_N	(1u << 7)

/* CTRL after bus_init: serial lines idle, parallel mode, BERR armed, panel and acq board in reset */
#define CTRL_SAFE	(CTRL_SCKA_N | CTRL_STRA_N | CTRL_SCBA_N | CTRL_SER_N | CTRL_BERR_CLR_N | \
			 CTRL_FPRT_N | CTRL_SLED_N | CTRL_LED_N)

#define BUS_WINDOW	0x20000u	/* CS0 window: BA16..0 */

struct bus_port {
	void (*page_write)(void *ctx, uint16_t page);		/* CS5 + 0x00000 */
	void (*ctrl_write)(void *ctx, uint16_t ctrl);		/* CS5 + 0x20000 */
	uint8_t (*status_read)(void *ctx);			/* CS5 + 0x00000 */
	uint8_t (*rd8)(void *ctx, uint32_t off);		/* CS0 + off, off < BUS_WINDOW */
	uint16_t (*rd16)(void *ctx, uint32_t off);
	void (*wr8)(void *ctx, uint32_t off, uint8_t val);
	void (*wr16)(void *ctx, uint32_t off, uint16_t val);
	void (*busen)(void *ctx, bool on);			/* backplane drivers (P9_15) */
	uint64_t (*now_ns)(void *ctx);				/* monotonic time */
	/*
	 * CS0 reads without WAIT, sampled ns into the cycle (0 = normal timing); the time used, or < 0. NULL if
	 * the port has no such mode.
	 */
	int (*read_fixed)(void *ctx, unsigned ns);
	/*
	 * 2, 4, 8 or 16 words from CS0 + off, a multiple of their size, by one instruction: the bus cycles follow each other
	 * without the processor in between. NULL if the port cannot.
	 */
	void (*rd16_words)(void *ctx, uint32_t off, uint16_t *buf, unsigned words);
	/*
	 * The high bytes (BD15..8) of n words at CS0 + off, off + stride, ..., all in the window, by a transfer without the
	 * processor. 0; -ENODEV if there is none, and nothing was read; another error if it failed, and from then on there is none.
	 * May be NULL.
	 */
	int (*rd_high)(void *ctx, uint32_t off, uint32_t stride, uint8_t *buf, size_t n);
	void *ctx;
};

enum bus_op {
	BUS_RD8, BUS_RD16, BUS_WR8, BUS_WR16, BUS_SER,
};

struct bus_trace_entry {
	uint64_t t_ns;
	uint32_t addr;
	uint32_t data;		/* BUS_SER: frame bits (last 32) */
	uint8_t op;		/* enum bus_op */
	uint8_t berr;
	uint8_t nbits;		/* BUS_SER */
	uint8_t flags;		/* BUS_SER: enum ser_flags */
};

#define BUS_TRACE_SIZE	4096

struct bus {
	const struct bus_port *port;
	uint32_t page;		/* BA31..17 currently in PAGE, UINT32_MAX = unknown */
	uint16_t ctrl;		/* shadow of the write-only CTRL register */
	uint32_t berr_count;
	bool held;		/* bus_hold() */
	bool trace_on;
	uint32_t trace_head;	/* entries written, the ring keeps the last BUS_TRACE_SIZE */
	struct bus_trace_entry trace[BUS_TRACE_SIZE];
};

/*
 * Init order (docs/12 §4): CTRL (BERR_CLR_N 0 -> 1) and PAGE while BUSEN = 0, then BUSEN = 1.
 * The acquisition board stays in reset; release it with bus_acq_reset(bus, false).
 * extra_ctrl adds model bits (PP1 = _CCPU level on the 93xx).
 */
void bus_init(struct bus *bus, const struct bus_port *port, uint16_t extra_ctrl);

void bus_ctrl(struct bus *bus, uint16_t mask, uint16_t val);
void bus_acq_reset(struct bus *bus, bool assert);
uint8_t bus_status(struct bus *bus);

/*
 * Single accesses. Return 0, or -EIO when no _DSACK came (BERR; the latch is cleared again).
 * 8-bit accesses are for 8-bit ports, which answer on BD15..8 at every address: an odd address uses
 * BA0F and the even GPMC byte lane (docs/14 §4.2). 16-bit accesses need an even address.
 */
int bus_read8(struct bus *bus, uint32_t addr, uint8_t *val);
int bus_write8(struct bus *bus, uint32_t addr, uint8_t val);
int bus_read16(struct bus *bus, uint32_t addr, uint16_t *val);
int bus_write16(struct bus *bus, uint32_t addr, uint16_t val);

/*
 * For short runs of accesses that have to be quick: from bus_hold() on none of them looks for a BERR, all return 0, and what was
 * read may be worth nothing. bus_release() looks once for all of them: 0 or -EIO. No pairs within each other.
 */
void bus_hold(struct bus *bus);
int bus_release(struct bus *bus);

/*
 * n 8-bit reads from addr upwards, each sampled ns into the cycle instead of after _DSACK: for slaves whose data
 * comes after their _DSACK. On the 9304 PERSIL acknowledges from _BWT1, about 60 ns after _BAS, and the MTB411's
 * data follows only at 120-135 ns (docs/16 §3.3a). A silent address is not detected (no BERR). Falls back to
 * normal reads if the port has no fixed-timing mode. 0 or -EINVAL.
 */
int bus_read8_fixed(struct bus *bus, uint32_t addr, uint8_t *buf, size_t n, unsigned ns);

/* true if an 8-bit (width 1) or 16-bit (width 2) read at addr is answered */
bool bus_probe(struct bus *bus, uint32_t addr, int width);

/* n halfwords from addr upwards; BERR is checked once at the end */
int bus_read16_block(struct bus *bus, uint32_t addr, uint16_t *buf, size_t n);
/* n 16-bit reads from addr, addr + stride, ... (stride in bytes, even). 0, -EINVAL or -EIO. */
int bus_read16_stride(struct bus *bus, uint32_t addr, uint32_t stride, uint16_t *buf, size_t n);
/* bus_read16_block() by rd16_words, some 15 % faster: for memory that keeps up with cycles close to each other (docs/12 §11.39) */
int bus_read16_burst(struct bus *bus, uint32_t addr, uint16_t *buf, size_t n);
/*
 * The high bytes of n words from addr, addr + stride, ... (even): the samples of the LC584's buffer memory. By rd_high where that
 * is the faster way, else by words. 0, -EINVAL, -EIO, or -EAGAIN: rd_high failed on the way, and the next try does without it.
 */
int bus_read_high(struct bus *bus, uint32_t addr, uint32_t stride, uint8_t *buf, size_t n);
int bus_write16_block(struct bus *bus, uint32_t addr, const uint16_t *buf, size_t n);

/* read until (*val & mask) == want or timeout; 0, -EIO or -ETIMEDOUT */
int bus_poll8(struct bus *bus, uint32_t addr, uint8_t mask, uint8_t want, uint32_t timeout_us,
    uint8_t *val);

/*
 * Bit-serial engine (docs/12 §4.1). dev is the device address (e.g. 0x01404000 on the 93xx,
 * 0x34405000 on the LC584): its BA16..12 select the device, and BA11..10 are latched with them
 * (the LC584 DACs and DDS at 0x3441B000..BC00).
 */
enum ser_flags {
	SER_STROBE_BEFORE = 1 << 0,	/* pulse _STRA before shifting (read: load the device) */
	SER_STROBE_AFTER = 1 << 1,	/* pulse _STRA after shifting (write: latch the frame) */
	SER_LSB_FIRST = 1 << 2,
	SER_END = 1 << 3,		/* finish with the 0x..F000 deselect (_SCBA) */
};

/*
 * Shift nbits out of tx (may be NULL = zeros) and into rx (may be NULL). Bit i of the frame is
 * bit (7 - i % 8) of byte i / 8, i.e. the first bit on the wire is the MSB of tx[0] (also with
 * SER_LSB_FIRST, which only reverses the order of the frame bits on the wire).
 */
int bus_serial(struct bus *bus, uint32_t dev, const uint8_t *tx, uint8_t *rx, unsigned nbits,
    unsigned flags);

/*
 * 1-bit device (93xx devices 12, 13, 19): select it and sample SDRA, with no clock, strobe or deselect, as the
 * CPU card does when 6.7.0 reads bit 7 of the device address. Returns 0 or 1.
 */
int bus_serial_bit(struct bus *bus, uint32_t dev);

/* Trace of the last BUS_TRACE_SIZE accesses (oldest first). */
void bus_trace_enable(struct bus *bus, bool on);
size_t bus_trace_get(const struct bus *bus, size_t i, struct bus_trace_entry *e);
size_t bus_trace_count(const struct bus *bus);

#endif
