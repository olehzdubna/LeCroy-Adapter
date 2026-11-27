/*
 * Simulated 9304 main board (see mock9304.h).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mock9304.h"

#define DEV_STATUS	0x04	/* 0x0140_4000 -> BA16..12 */
#define DEV_OVERLOAD	0x05	/* 0x0140_5000, 1 bit on SDRA */
#define DEV_594		0x10	/* 0x0141_0000: FE ch1..4, trigger, TV/EXT */

static void violation(struct mock9304 *m, const char *what, uint32_t addr)
{
	m->violations++;
	fprintf(stderr, "mock9304: %s at 0x%08x\n", what, addr);
}

static uint32_t full_addr(struct mock9304 *m, uint32_t off, bool odd_lane)
{
	uint32_t a = ((uint32_t)m->page << 17) | (off & 0x1fffe);

	if (odd_lane || (m->ctrl & CTRL_BA0F))
		a |= 1;
	return a;
}

/* V/div of an FE word (the range bits of 6.7.0's ROM 0xF00BE), 0 if none */
static double word_vdiv(uint16_t w)
{
	static const struct { uint16_t w; double vdiv; } t[] = {
		{ 0x6044, 0.002 }, { 0x5044, 0.005 }, { 0x4840, 0.01 }, { 0x4480, 0.02 }, { 0x4280, 0.05 },
		{ 0x4180, 0.1 }, { 0x0840, 0.2 }, { 0x0480, 0.5 }, { 0x0280, 1 }, { 0x0180, 2 },
	};
	unsigned i;

	w &= (uint16_t)~(0x8003 | 0x0038);
	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		if (t[i].w == w)
			return t[i].vdiv;
	return 0;
}

static double chan_level(const struct mock9304 *m, int ch)
{
	double v = m->level[ch], vdiv = word_vdiv(m->reg594[ch]), vin = 0;

	if (m->vert && vdiv > 0) {
		if (!(m->reg594[ch] & 0x8000))
			vin = (0x7fff - (double)m->dac[0x14 >> 1]) / 13107.25 / ((m->reg594[4] & 0x8000) ? 10 : 1);
		v = m->zero[ch] + 25 * m->gerr[ch] * m->dac[2 * ch] / 32767.0 * vin / vdiv;
	}
	return v + ((double)m->dac[2 * ch + 1] - 0x7fff) * m->per_code;
}

/* path A comparator after a change of level or threshold (see mock9304.h) */
static void cmp_update(struct mock9304 *m)
{
	double center;
	uint8_t a = (uint8_t)(m->reg594[4] >> 8);
	int ch;

	for (ch = 0; ch < 4 && !(m->reg594[ch] & 0x10); ch++)
		;
	if (!m->cmp || ch == 4)
		return;
	center = m->cmp_c0 + m->cmp_slope *
	    ((m->reg594[ch] & 0x40) ? m->inv_zero - chan_level(m, ch) : chan_level(m, ch));
	if (!m->cmp_out && m->dac[0x12 >> 1] > center + m->cmp_hyst / 2) {
		m->cmp_out = true;
		if (m->mtb[0x01] == 1 && (a & 0x02))
			m->triggered = true;
	} else if (m->cmp_out && m->dac[0x12 >> 1] < center - m->cmp_hyst / 2) {
		m->cmp_out = false;
		if (m->mtb[0x01] == 1 && (a & 0x01))
			m->triggered = true;
	}
}

double chan_level_for_test(const struct mock9304 *m, int ch)
{
	return chan_level(m, ch);
}

/* Main-board decode. Returns false if no _DSACK (the adapter then latches BERR). */
/* MTB411 read-back: ST, EA, IT and RT as measured (docs/18 part 7), the other registers as written */
static uint8_t mtb_read(struct mock9304 *m, unsigned off)
{
	bool run = m->mtb[0x01] == 1;

	switch (off) {
	case 0x01:
		return !run ? 0x0a : m->triggered ? 0x92 : m->forced ? 0xfc : 0xfe;
	case 0x0a:
		return 0;
	case 0x0b:
		return m->ea;
	case 0x0c:
		return m->triggered ? 0x06 : 0;
	case 0x0d:
		return 0;
	case 0x14: case 0x15: case 0x16: case 0x17:
		return m->triggered ? (uint8_t)(m->rt >> (8 * (0x17 - off))) : 0;
	default:
		return m->mtb[off];
	}
}

static bool access(struct mock9304 *m, uint32_t a, int width, bool write, uint16_t *data)
{
	uint32_t ch, idx;

	if (!m->busen || (m->ctrl & CTRL_RESET_N) == 0 || (m->ctrl & CTRL_SER_N) == 0)
		return false;
	if (a & 0x80000000u)
		violation(m, "BA31 (MNXE) set", a);
	if (((m->ctrl & CTRL_PP1) != 0) != m->ccpu_pp1)
		return false;
	if (width == 2 && (a & 1)) {
		violation(m, "16-bit access with BA0F set", a);
		return false;			/* not decoded */
	}

	if (a >= 0x02000000u && a < 0x02d00000u) {	/* ch4 limited below the class probe */
		ch = (a - 0x02000000u) >> 22;
		if (width != 2) {
			violation(m, "byte access to buffer memory", a);
			return true;
		}
		idx = ((a & 0x3fffffu) >> 1) % m->mem_halfwords;
		if (write)
			m->mem[ch][idx] = *data >> 8;
		else
			*data = (uint16_t)(m->mem[ch][idx] << 8) | 0xff;	/* D7..0 floats */
		return true;
	}
	if (a == 0x02d00000u) {				/* class probe: low byte reads 0 */
		if (!write)
			*data = 0x5500;
		return true;
	}
	if ((a & ~0x1fu) == 0x03000000u) {		/* MCL404 DAC, 16 S/H outputs, write-only */
		if (width != 2 || m->no_dac || !write)
			return false;
		m->dac[(a & 0x1f) >> 1] = *data;
		cmp_update(m);
		return true;
	}
	if (a >= 0x03200000u && a < 0x03200008u) {	/* MST412 + _SWREG (A439): 8-bit, write-only */
		if (width != 1)
			violation(m, "16-bit access to an 8-bit port", a);
		if (!write)
			return false;			/* reads are not acknowledged (BBB 2026-11-14) */
		m->mst[a & 7] = (uint8_t)*data;
		return true;
	}
	if (a >= 0x03300000u && a < 0x03300040u) {	/* MTB411: 8-bit port */
		if (width != 1)
			violation(m, "16-bit access to an 8-bit port", a);
		if (write) {
			m->mtb[a & 0x3f] = (uint8_t)*data;
			if ((a & 0x3f) == 0x01) {	/* arm or stop; a trigger source fires at once */
				m->forced = false;
				m->triggered = *data == 1 && m->trig_fires;
				if (*data == 0 && (m->cmp || m->vert))	/* dithered: 16 samples average to the level */
					for (ch = 0; ch < 4; ch++)
						for (idx = 0; idx < m->mem_halfwords; idx++)
							m->mem[ch][idx] = (uint8_t)(int8_t)floor(chan_level(m,
							    (int)ch) + (idx % 16 + 0.5) / 16);
			}
			if ((a & 0x3f) == 0x0d && m->mtb[0x01] == 1)
				m->forced = true;	/* forced trigger, low byte of the 16-bit write */
		} else {
			/* data only 120-135 ns after _BAS, after PERSIL's _DSACK (docs/16 §3.3a) */
			*data = m->read_ns >= MOCK_MTB_DATA_NS ? mtb_read(m, a & 0x3f) : 0xff;
		}
		return true;
	}
	if (a >= 0x03100000u && a < 0x03200000u) {	/* acquisition control blocks */
		if (a < 0x03100010u && width == 2) {
			if (write)
				m->mmc[(a & 0xf) >> 1] = *data;
			else
				*data = m->mmc[(a & 0xf) >> 1];
		} else if (!write) {
			*data = 0;
		}
		return true;
	}
	if (a == 0x03080003u) {				/* 8-bit option register, odd address */
		if (width != 1 || (m->ctrl & CTRL_BA0F) == 0)
			violation(m, "odd 8-bit register without BA0F", a);
		if (write)
			m->opt_odd = (uint8_t)*data;
		else
			*data = m->opt_odd;
		return true;
	}
	return false;					/* 0x0370_0000 and everything else */
}

static void page_write(void *ctx, uint16_t page)
{
	struct mock9304 *m = ctx;

	m->page = page;
	m->page_writes++;
}

static void ctrl_write(void *ctx, uint16_t ctrl)
{
	struct mock9304 *m = ctx;
	uint16_t rise = ctrl & ~m->ctrl, fall = m->ctrl & ~ctrl;

	m->ctrl_writes++;
	if (fall & CTRL_BERR_CLR_N)
		m->berr = false;
	if ((ctrl & CTRL_RESET_N) == 0)			/* _RESET clears every 74HC594 */
		memset(m->reg594, 0, sizeof(m->reg594));
	if ((ctrl & CTRL_SER_N) == 0) {
		if ((fall & CTRL_STRA_N) && m->ser_dev == DEV_STATUS)
			m->ser_shift = m->status_reg;		/* strobe loads the device */
		/* 74HC594 chains of devices 4..8, 10 (0x0141_0000..5000) latch at the end of the strobe */
		if ((rise & CTRL_STRA_N) && m->ser_dev >= DEV_594 && m->ser_dev < DEV_594 + 6) {
			m->reg594[m->ser_dev - DEV_594] = (uint16_t)m->ser_in;
			cmp_update(m);
			if (m->nframes < sizeof(m->frames) / sizeof(m->frames[0])) {
				m->frames[m->nframes].dev = m->ser_dev;
				m->frames[m->nframes].val = (uint16_t)m->ser_in;
			}
			m->nframes++;
		}
		if (rise & CTRL_SCKA_N) {
			m->ser_in = (m->ser_in << 1) | ((ctrl & CTRL_SDWA) ? 1 : 0);
			m->ser_shift <<= 1;
			m->ser_clocks++;
		}
	}
	m->ctrl = ctrl;
}

static uint8_t status_read(void *ctx)
{
	struct mock9304 *m = ctx;
	uint8_t st = STATUS_FPBOOT_N;

	if (m->berr)
		st |= STATUS_BERR;
	/* _ITMB: the MTB411's INT at the end of a triggered acquisition, OR the roll flip-flop A431 (RMIE) */
	if (!(m->mtb[0x01] == 1 && (m->triggered || (m->mst[6] & 0x01))))
		st |= STATUS_ITMB;
	if ((m->ctrl & CTRL_SER_N) == 0 &&
	    (m->ser_dev == DEV_OVERLOAD ? m->overload : (m->ser_shift & 0x80) != 0))
		st |= STATUS_SDRA;
	return st;
}

static void cs0(struct mock9304 *m, uint32_t off, int width, bool write, uint16_t *data)
{
	uint32_t a;

	m->t_ns += 400;
	if ((m->ctrl & CTRL_SER_N) == 0) {			/* serial mode: latch BA16..12 only */
		if (!write)
			violation(m, "read in serial mode", off);
		m->ser_dev = (off >> 12) & 0x1f;
		return;
	}
	a = full_addr(m, off, width == 1 && (off & 1));
	if (width == 1 && (off & 1))
		violation(m, "byte on the odd (BD7..0) lane", a);
	if (!access(m, a, width, write, data))
		m->berr = true;					/* 8 us timeout, BERR latched */
}

static uint8_t rd8(void *ctx, uint32_t off)
{
	uint16_t d = 0xff;

	cs0(ctx, off, 1, false, &d);
	return (uint8_t)d;
}

static uint16_t rd16(void *ctx, uint32_t off)
{
	uint16_t d = 0xffff;

	cs0(ctx, off, 2, false, &d);
	return d;
}

static void wr8(void *ctx, uint32_t off, uint8_t val)
{
	uint16_t d = val;

	cs0(ctx, off, 1, true, &d);
}

static void wr16(void *ctx, uint32_t off, uint16_t val)
{
	cs0(ctx, off, 2, true, &val);
}

static void busen(void *ctx, bool on)
{
	((struct mock9304 *)ctx)->busen = on;
}

static uint64_t now_ns(void *ctx)
{
	return ((struct mock9304 *)ctx)->t_ns;
}

static int read_fixed(void *ctx, unsigned ns)
{
	if (ns != 0 && (ns < 160 || ns > 600))
		return -1;
	((struct mock9304 *)ctx)->read_ns = ns;
	return (int)ns;
}

const struct bus_port mock9304_port_template = {
	page_write, ctrl_write, status_read, rd8, rd16, wr8, wr16, busen, now_ns, read_fixed, NULL,
};

void mock9304_port(struct mock9304 *m, struct bus_port *port)
{
	*port = mock9304_port_template;
	port->ctx = m;
}

void mock9304_init(struct mock9304 *m)
{
	int ch;

	memset(m, 0, sizeof(*m));
	m->ccpu_pp1 = false;
	m->mem_halfwords = 50 * 1024;
	m->status_reg = 0xc5;
	for (ch = 0; ch < 4; ch++)
		m->mem[ch] = calloc(m->mem_halfwords, 1);
}

void mock9304_free(struct mock9304 *m)
{
	int ch;

	for (ch = 0; ch < 4; ch++)
		free(m->mem[ch]);
}
