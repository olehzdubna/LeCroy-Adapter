/*
 * Backplane bus access through the rev C/D GPMC adapter (docs/12 §3-4, docs/17 §4.1).
 */
#include <errno.h>
#include <string.h>

#include "bus.h"

#define PAGE_OF(addr)	((addr) >> 17)
#define OFF_OF(addr)	((addr) & (BUS_WINDOW - 1))

static void ctrl_write(struct bus *bus, uint16_t ctrl)
{
	bus->ctrl = ctrl;
	bus->port->ctrl_write(bus->port->ctx, ctrl);
}

void bus_ctrl(struct bus *bus, uint16_t mask, uint16_t val)
{
	ctrl_write(bus, (bus->ctrl & ~mask) | (val & mask));
}

static void select_page(struct bus *bus, uint32_t addr)
{
	uint32_t page = PAGE_OF(addr);

	if (page != bus->page) {
		bus->page = page;
		bus->port->page_write(bus->port->ctx, (uint16_t)page);
	}
}

static void trace(struct bus *bus, enum bus_op op, uint32_t addr, uint32_t data, bool berr,
    unsigned nbits, unsigned flags)
{
	struct bus_trace_entry *e;

	if (!bus->trace_on)
		return;
	e = &bus->trace[bus->trace_head % BUS_TRACE_SIZE];
	e->t_ns = bus->port->now_ns(bus->port->ctx);
	e->addr = addr;
	e->data = data;
	e->op = op;
	e->berr = berr;
	e->nbits = nbits;
	e->flags = flags;
	bus->trace_head++;
}

/* Check and clear the BERR latch after an access. */
static bool berr_check(struct bus *bus)
{
	if (bus->held)
		return false;			/* it stays latched for bus_release() */
	if ((bus->port->status_read(bus->port->ctx) & STATUS_BERR) == 0)
		return false;
	bus->berr_count++;
	ctrl_write(bus, bus->ctrl & ~CTRL_BERR_CLR_N);
	ctrl_write(bus, bus->ctrl | CTRL_BERR_CLR_N);
	return true;
}

void bus_hold(struct bus *bus)
{
	bus->held = true;
}

int bus_release(struct bus *bus)
{
	bus->held = false;
	return berr_check(bus) ? -EIO : 0;
}

void bus_init(struct bus *bus, const struct bus_port *port, uint16_t extra_ctrl)
{
	memset(bus, 0, sizeof(*bus));
	bus->port = port;
	port->busen(port->ctx, false);
	ctrl_write(bus, (CTRL_SAFE | extra_ctrl) & ~CTRL_BERR_CLR_N);
	ctrl_write(bus, bus->ctrl | CTRL_BERR_CLR_N);
	bus->page = 0;
	port->page_write(port->ctx, 0);
	port->busen(port->ctx, true);
}

void bus_acq_reset(struct bus *bus, bool assert)
{
	bus_ctrl(bus, CTRL_RESET_N, assert ? 0 : CTRL_RESET_N);
}

uint8_t bus_status(struct bus *bus)
{
	return bus->port->status_read(bus->port->ctx);
}

/* BA0F for an odd 8-bit-port address; GPMC byte access on the even (BD15..8) lane. */
static uint32_t byte_lane(struct bus *bus, uint32_t addr)
{
	uint16_t ba0f = (addr & 1) ? CTRL_BA0F : 0;

	if ((bus->ctrl & CTRL_BA0F) != ba0f)
		ctrl_write(bus, (bus->ctrl & ~CTRL_BA0F) | ba0f);
	return OFF_OF(addr) & ~1u;
}

/*
 * 16-bit accesses: BA0F off. An 8-bit odd-address access leaves it set, and the main board does not decode a
 * word access at an odd address (BBB 2026-11-14: 0x02C0_0000 silent after the LC584 signature read).
 */
static void word_lane(struct bus *bus)
{
	if (bus->ctrl & CTRL_BA0F)
		ctrl_write(bus, bus->ctrl & ~CTRL_BA0F);
}

int bus_read8(struct bus *bus, uint32_t addr, uint8_t *val)
{
	uint32_t off;
	bool berr;

	select_page(bus, addr);
	off = byte_lane(bus, addr);
	*val = bus->port->rd8(bus->port->ctx, off);
	berr = berr_check(bus);
	trace(bus, BUS_RD8, addr, *val, berr, 0, 0);
	return berr ? -EIO : 0;
}

int bus_write8(struct bus *bus, uint32_t addr, uint8_t val)
{
	uint32_t off;
	bool berr;

	select_page(bus, addr);
	off = byte_lane(bus, addr);
	bus->port->wr8(bus->port->ctx, off, val);
	berr = berr_check(bus);
	trace(bus, BUS_WR8, addr, val, berr, 0, 0);
	return berr ? -EIO : 0;
}

int bus_read8_fixed(struct bus *bus, uint32_t addr, uint8_t *buf, size_t n, unsigned ns)
{
	const struct bus_port *p = bus->port;
	bool fixed;
	size_t i;

	fixed = p->read_fixed != NULL;
	if (fixed && p->read_fixed(p->ctx, ns) < 0)
		return -EINVAL;
	for (i = 0; i < n; i++, addr++) {
		select_page(bus, addr);
		buf[i] = p->rd8(p->ctx, byte_lane(bus, addr));
		trace(bus, BUS_RD8, addr, buf[i], false, 0, 0);
	}
	if (fixed)
		p->read_fixed(p->ctx, 0);
	berr_check(bus);
	return 0;
}

int bus_read16(struct bus *bus, uint32_t addr, uint16_t *val)
{
	bool berr;

	if (addr & 1)
		return -EINVAL;
	word_lane(bus);
	select_page(bus, addr);
	*val = bus->port->rd16(bus->port->ctx, OFF_OF(addr));
	berr = berr_check(bus);
	trace(bus, BUS_RD16, addr, *val, berr, 0, 0);
	return berr ? -EIO : 0;
}

int bus_write16(struct bus *bus, uint32_t addr, uint16_t val)
{
	bool berr;

	if (addr & 1)
		return -EINVAL;
	word_lane(bus);
	select_page(bus, addr);
	bus->port->wr16(bus->port->ctx, OFF_OF(addr), val);
	berr = berr_check(bus);
	trace(bus, BUS_WR16, addr, val, berr, 0, 0);
	return berr ? -EIO : 0;
}

bool bus_probe(struct bus *bus, uint32_t addr, int width)
{
	uint8_t b;
	uint16_t w;

	return (width == 2 ? bus_read16(bus, addr, &w) : bus_read8(bus, addr, &b)) == 0;
}

int bus_read16_block(struct bus *bus, uint32_t addr, uint16_t *buf, size_t n)
{
	return bus_read16_stride(bus, addr, 2, buf, n);
}

int bus_read16_burst(struct bus *bus, uint32_t addr, uint16_t *buf, size_t n)
{
	uint32_t a;
	unsigned w;
	size_t i;
	bool berr;

	if (bus->port->rd16_words == NULL)
		return bus_read16_block(bus, addr, buf, n);
	if (addr & 1)
		return -EINVAL;
	word_lane(bus);
	for (i = 0; i < n; i += w) {
		a = addr + 2 * (uint32_t)i;
		for (w = 16; w > 1 && (a % (2 * w) != 0 || w > n - i); w /= 2)
			;
		select_page(bus, a);
		if (w > 1)
			bus->port->rd16_words(bus->port->ctx, OFF_OF(a), buf + i, w);
		else
			buf[i] = bus->port->rd16(bus->port->ctx, OFF_OF(a));
	}
	berr = berr_check(bus);
	trace(bus, BUS_RD16, addr, (uint32_t)n, berr, 0, 0);
	return berr ? -EIO : 0;
}

/* from here on rd_high is faster than words, its set-up included: 2.2 us against 124 ns a word, 22 where bursts do (docs/12 §11.40) */
#define HIGH_MIN	20u
#define HIGH_MIN_BURST	100u

int bus_read_high(struct bus *bus, uint32_t addr, uint32_t stride, uint8_t *buf, size_t n)
{
	const size_t min = stride == 2 ? HIGH_MIN_BURST : HIGH_MIN;
	uint16_t w[128];
	uint32_t a;
	size_t i, k, run;
	bool berr;
	int rv;

	if (((addr | stride) & 1) || stride == 0)
		return -EINVAL;
	for (i = 0; i < n; i += run) {
		a = addr + stride * (uint32_t)i;
		run = (BUS_WINDOW - 1 - OFF_OF(a)) / stride + 1;	/* to the end of the page */
		run = run < n - i ? run : n - i;
		rv = -ENODEV;
		if (bus->port->rd_high != NULL && run >= min) {
			word_lane(bus);
			select_page(bus, a);
			rv = bus->port->rd_high(bus->port->ctx, OFF_OF(a), stride, buf + i, run);
			berr = rv != -ENODEV && berr_check(bus);
			if (rv != 0 && rv != -ENODEV)
				return -EAGAIN;
			if (rv == 0) {
				trace(bus, BUS_RD16, a, (uint32_t)run, berr, 0, 0);
				if (berr)
					return -EIO;
				continue;
			}
		}
		run = run < sizeof(w) / sizeof(w[0]) ? run : sizeof(w) / sizeof(w[0]);
		rv = stride == 2 ? bus_read16_burst(bus, a, w, run) : bus_read16_stride(bus, a, stride, w, run);
		if (rv != 0)
			return rv;
		for (k = 0; k < run; k++)
			buf[i + k] = (uint8_t)(w[k] >> 8);
	}
	return 0;
}

int bus_read16_stride(struct bus *bus, uint32_t addr, uint32_t stride, uint16_t *buf, size_t n)
{
	uint32_t a = addr;
	size_t i;
	bool berr;

	if ((addr | stride) & 1)
		return -EINVAL;
	word_lane(bus);
	for (i = 0; i < n; i++, a += stride) {
		select_page(bus, a);
		buf[i] = bus->port->rd16(bus->port->ctx, OFF_OF(a));
	}
	berr = berr_check(bus);
	trace(bus, BUS_RD16, addr, (uint32_t)n, berr, 0, 0);
	return berr ? -EIO : 0;
}

int bus_write16_block(struct bus *bus, uint32_t addr, const uint16_t *buf, size_t n)
{
	size_t i;
	bool berr;

	if (addr & 1)
		return -EINVAL;
	word_lane(bus);
	for (i = 0; i < n; i++, addr += 2) {
		select_page(bus, addr);
		bus->port->wr16(bus->port->ctx, OFF_OF(addr), buf[i]);
	}
	berr = berr_check(bus);
	trace(bus, BUS_WR16, addr - 2 * n, (uint32_t)n, berr, 0, 0);
	return berr ? -EIO : 0;
}

int bus_poll8(struct bus *bus, uint32_t addr, uint8_t mask, uint8_t want, uint32_t timeout_us,
    uint8_t *val)
{
	uint64_t end = bus->port->now_ns(bus->port->ctx) + (uint64_t)timeout_us * 1000u;
	uint8_t v;
	int rv;

	for (;;) {
		rv = bus_read8(bus, addr, &v);
		if (rv != 0)
			return rv;
		if ((v & mask) == want)
			break;
		if (bus->port->now_ns(bus->port->ctx) > end)
			return -ETIMEDOUT;
	}
	if (val != NULL)
		*val = v;
	return 0;
}

/*
 * Latch BA16..10 of a serial device address: a CS0 write in serial mode, no bus strobes. BA16..12 select the device;
 * the LC584 splits 0x3441_B000 four ways on BA11..10.
 */
static void ser_latch(struct bus *bus, uint32_t dev)
{
	select_page(bus, dev);
	bus->port->wr8(bus->port->ctx, OFF_OF(dev) & 0x1fc00u, 0);
}

static void ser_pulse(struct bus *bus, uint16_t line)
{
	ctrl_write(bus, bus->ctrl & ~line);
	ctrl_write(bus, bus->ctrl | line);
}

int bus_serial(struct bus *bus, uint32_t dev, const uint8_t *tx, uint8_t *rx, unsigned nbits,
    unsigned flags)
{
	unsigned i, bit, pos;
	uint32_t last = 0;
	uint16_t base;
	bool in;

	if (rx != NULL)
		memset(rx, 0, (nbits + 7) / 8);
	word_lane(bus);
	ctrl_write(bus, (bus->ctrl & ~(CTRL_SER_N | CTRL_SDWA)) |
	    CTRL_SCKA_N | CTRL_STRA_N | CTRL_SCBA_N);
	ser_latch(bus, dev);

	if (flags & SER_STROBE_BEFORE)
		ser_pulse(bus, CTRL_STRA_N);

	base = bus->ctrl & ~(CTRL_SDWA | CTRL_SCKA_N);
	for (i = 0; i < nbits; i++) {
		pos = (flags & SER_LSB_FIRST) ? nbits - 1 - i : i;
		bit = tx != NULL ? (tx[pos / 8] >> (7 - pos % 8)) & 1 : 0;
		/* clock low with the data bit; sample SDRA; rising edge shifts */
		ctrl_write(bus, base | (bit ? CTRL_SDWA : 0));
		in = (bus->port->status_read(bus->port->ctx) & STATUS_SDRA) != 0;
		ctrl_write(bus, base | (bit ? CTRL_SDWA : 0) | CTRL_SCKA_N);
		if (rx != NULL && in)
			rx[pos / 8] |= 0x80u >> (pos % 8);
		last = (last << 1) | bit;
	}

	if (flags & SER_STROBE_AFTER)
		ser_pulse(bus, CTRL_STRA_N);
	if (flags & SER_END) {
		ser_latch(bus, (dev & ~0x1ffffu) | 0xf000u);
		ser_pulse(bus, CTRL_SCBA_N);
	}
	ctrl_write(bus, bus->ctrl | CTRL_SER_N);
	trace(bus, BUS_SER, dev, last, false, nbits, flags);
	return 0;
}

int bus_serial_bit(struct bus *bus, uint32_t dev)
{
	bool in;

	word_lane(bus);
	ctrl_write(bus, (bus->ctrl & ~(CTRL_SER_N | CTRL_SDWA)) |
	    CTRL_SCKA_N | CTRL_STRA_N | CTRL_SCBA_N);
	ser_latch(bus, dev);
	in = (bus->port->status_read(bus->port->ctx) & STATUS_SDRA) != 0;
	ctrl_write(bus, bus->ctrl | CTRL_SER_N);
	trace(bus, BUS_SER, dev, in, false, 0, 0);
	return in;
}

void bus_trace_enable(struct bus *bus, bool on)
{
	bus->trace_on = on;
}

size_t bus_trace_count(const struct bus *bus)
{
	return bus->trace_head < BUS_TRACE_SIZE ? bus->trace_head : BUS_TRACE_SIZE;
}

size_t bus_trace_get(const struct bus *bus, size_t i, struct bus_trace_entry *e)
{
	size_t n = bus_trace_count(bus);

	if (i >= n)
		return 0;
	*e = bus->trace[(bus->trace_head - n + i) % BUS_TRACE_SIZE];
	return 1;
}
