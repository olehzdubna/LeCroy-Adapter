/*
 * Simulated 9304 main board (see mock9304.h).
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mock9304.h"
#include "model.h"

#define DEV_STATUS	0x04	/* 0x0140_4000 -> BA16..12 */
#define DEV_OVERLOAD	0x05	/* 0x0140_5000, 1 bit on SDRA */
#define DEV_594		0x10	/* 0x0141_0000: FE ch1..4, trigger, TV/EXT */
/* LC584 */
#define DEV_SDROV	0x04	/* 0x3440_4000, 16 bits */
#define DEV_EOC		0x02	/* 0x3440_2000: the ADC0858's end of conversion */
#define DEV_WDADC	0x17	/* 0x3441_7000 */
#define DEV_TRAD	0x08	/* 0x3440_8000: digitizer trims, 4 x 80 bits */
#define DEV_TRFE	0x10	/* 0x3441_0000: front ends, 4 x 24 bits */
#define DEV_TRCTL	0x14	/* 0x3441_4000: trigger comparators, 80 bits */
#define DEV_TRTV	0x15	/* 0x3441_5000, 8 bits */
#define DEV_HSY		0x16	/* 0x3441_6000, 32 bits */
#define DEV_INSEL	0x18	/* 0x3441_8000, 8 bits */
#define DEV_DELAY	0x19	/* 0x3441_9000: delay trims, 2 x 16 bits */
#define DEV_LDAC	0x1b	/* 0x3441_B000: BA11..10 = DAC A/B, C/D, E (24 bits), AD9850 */
#define SUB_NCO		3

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

/*
 * A different span per channel. A readout that is off by one sample or one block shows, and so does one that is
 * off by a ring unless the ring is a multiple of 97 blocks.
 */
int8_t mock_lc584_code(int ch, uint64_t t)
{
	return (int8_t)((int)((t * 37u + (t >> 6) * 11u) % 97u) - 48 + 5 * ch);
}

/* a front end's level and a little noise, by its record */
static int8_t lc_level_code(const struct mock9304 *m, int rec, uint32_t p, uint64_t id)
{
	const int k = rec == 0 ? 0 : rec == 1 ? 2 : rec == 2 ? 1 : 3;		/* LC584_FE_REC() the other way */
	const uint32_t fe = m->lc_fe[k];
	const bool other = !(fe & LFE_HZ);
	const double att = other ? (fe & LFE_ATT50_NONE) == LFE_ATT50_10 ? 10 : 1 :
	    (fe & LFE_ATT1M) == LFE_ATT1M_1 ? 1 : (fe & LFE_ATT1M) == LFE_ATT1M_10 ? 10 : 100;
	const double c = m->lc_curve(m->lc_dac[k / 2][LDAC_GAIN(k)], fe & LFE_GAIN_X5 ? 5 : fe & LFE_GAIN_X2 ? 2 : 1);
	double v = (m->lc_dac[k / 2][LDAC_OFFSET(k)] - m->lc_zero[k][other]) * m->lc_kappa * (other ? -1 : 1);

	if (m->lc_wander != 0) {
		uint64_t x = id * 4 + (unsigned)k + 1;
		double g = -6;
		int i;

		for (i = 0; i < 12; i++) {
			x = (x ^ (x >> 31)) * 0x9e3779b97f4a7c15ull + 0x632be59bd9b4e019ull;
			g += (double)(x >> 32) / 4294967296.0;
		}
		v += g * m->lc_wander * m->lc_kappa;
	}
	if (other ? (fe & LFE_LZ) != 0 : !(fe & LFE_CLAMP))
		v += m->lc_volts[k] / att;
	v = v * c + (int)(p % 5) - 2;
	return (int8_t)(v < -128 ? -128 : v > 127 ? 127 : lround(v));
}

/* the code at sample p of the memory: the last one the acquisition that wrote the block put there */
static int8_t lc_ring_code(const struct mock9304 *m, int ch, uint32_t p)
{
	const unsigned k = m->lc_blk != NULL && p / 64 < 0x8000 ? m->lc_blk[p / 64] : 0;
	const struct mock_lcrec *q = k != 0 ? &m->lc_rec[k - 1] : NULL;

	if (q == NULL || p - q->base >= q->samples)
		return -128;					/* never written */
	p -= q->base;
	if (m->lc_curve != NULL)
		return lc_level_code(m, m->lc_sig[ch], p, k + ((uint64_t)q->off << 20));
	return mock_lc584_code(m->lc_sig[ch], (q->samples - 1 - (q->samples - 1 - p) % q->ring) * m->lc_comb +
	    m->lc_turn[ch] + q->off);
}

static unsigned mam_be16(const struct mock_mam *c, unsigned off)
{
	return (unsigned)c->reg[off] << 8 | c->reg[off + 1];
}

static void mam_load(struct mock_mam *c)
{
	c->cnt = (uint16_t)mam_be16(c, 0);
	c->left = (uint16_t)mam_be16(c, 2);
}

static uint32_t mam_blocks(const struct mock9304 *m)
{
	return m->lc_mam_256k ? 0x4000 : 0x800;
}

/* the ring once it has gone round: the start chip alone by its count, or all of chip a and chip b's count */
static uint32_t mam_ring(const struct mock9304 *m, const struct mock_mam *c)
{
	const unsigned s = c[0].reg[8] & 1 ? 0 : 1;
	const uint32_t md = mam_be16(&c[s], 2), size = mam_blocks(m);

	return s == 1 || mam_be16(&c[0], 0) + md <= size ? md : size - mam_be16(&c[0], 0) + mam_be16(&c[1], 2);
}

/*
 * A path's place after `blocks` more blocks. A chip that reaches its end hands over to the next one, a chip whose
 * count runs out to the one with SR bit 0; either starts again from its SA and MD.
 */
static void mam_advance(const struct mock9304 *m, struct mock_mam *c, uint8_t *act, uint64_t blocks)
{
	const uint32_t size = mam_blocks(m), ring = mam_ring(m, c);

	while (blocks != 0 && *act < 2) {
		struct mock_mam *p = &c[*act];
		const uint32_t room = p->left < size - p->cnt ? p->left : size - p->cnt;

		if (*act == (c[0].reg[8] & 1 ? 0 : 1) && p->cnt == mam_be16(p, 0) && p->left == mam_be16(p, 2) && ring != 0 && blocks >= ring) {
			blocks %= ring;
			continue;
		}
		if (blocks < room) {
			p->cnt += (uint16_t)blocks;
			p->left -= (uint16_t)blocks;
			return;
		}
		blocks -= room;
		*act = room == p->left ? (c[0].reg[8] & 1 ? 0 : 1) : (uint8_t)(*act + 1);
		mam_load(p);
	}
}

static uint64_t lc_samples_now(const struct mock9304 *m)
{
	return (m->t_ns - m->lc_t0) * 1000u / m->lc_period_ps;
}

/* what each digitizer samples: the switchyard's units (hsy425_inputsel.md §2.5) and the interleave clock */
static void lc_route(struct mock9304 *m, uint64_t n)
{
	static const uint8_t turn2[4] = { 1, 0, 1, 0 }, turn4[4] = { 2, 0, 3, 1 };
	static const uint8_t native[4] = { 0, 2, 1, 3 };		/* the record of an input alone on a digitizer */
	const unsigned enpp = m->mcg[1] >> 4 & 3;
	unsigned ch, on[4] = { 0 }, comb = 0, k;
	const uint64_t t0 = m->lc_s2edge ? 250 : 500;

	for (ch = 0; ch < 4; ch++) {
		/* records 1 and 2 take unit 0 or 2, 3 and 4 unit 1 or 3; 10 = the unit of A and B */
		const unsigned sel = m->insel >> (2 * ch) & 3, unit = (sel == 1 ? 2 : 0) + ch / 2;
		const unsigned w = m->hsy >> (8 * unit) & 0xff, in = (unit < 2 ? 0 : 2) + ((w & 3) == 1);
		const uint32_t out = unit == 0 || unit == 2 ? 0x100000u : 0x400000u;

		if ((sel != 1 && sel != 2) || w == 0xff || (w & 3) == 0 || (w & 3) == 3)
			violation(m, "a digitizer without an input", 0x34418000);
		if ((m->lc_fe[in] & out) == 0)
			violation(m, "a front-end output that the switchyard takes is off", 0x34410000u + 0x1000u * in);
		m->lc_sig[ch] = native[in];
		on[in]++;
	}
	for (k = 0; k < 4; k++) {
		if (on[k] == 0 && (m->lc_fe[k] & 0x500000u))
			violation(m, "a front-end output on that nothing takes", 0x34410000u + 0x1000u * k);
		comb = on[k] > comb ? on[k] : comb;
	}
	for (k = 0; k < 4; k++)
		if (on[k] != 0 && on[k] != comb)
			violation(m, "inputs with different numbers of digitizers", 0x34416000);
	if (enpp == 3 || !((comb == 1 && enpp == 0) || (comb == 2 && enpp == 1) || (comb == 4 && (enpp == 2 ||
	    (enpp == 1 && n == 1)))))
		violation(m, "MCG426 ENPP does not fit the switchyard", 0x23440001);
	m->lc_comb = comb != 0 ? comb : 1;
	for (ch = 0; ch < 4; ch++)
		m->lc_turn[ch] = comb == 2 ? turn2[ch] : comb == 4 ? turn4[ch] : 0;
	m->lc_period_ps = (n << (enpp & 3)) * t0;
	m->lc_tick_ps = (uint32_t)(64 * n * t0);
	if (m->lc_period_ps < 500)
		violation(m, "a digitizer faster than 2 GS/s", 0x23440002);
	m->lc_in_ps = m->lc_period_ps / m->lc_comb;
}

static void lc_start(struct mock9304 *m)
{
	const struct mock_mam *ref = &m->mam[3][3][0];
	const unsigned s = ref->reg[8] & 1 ? 0 : 1;	/* the chip the ring starts on */
	unsigned ch, path;
	uint64_t n;

	if ((m->lmtb[0x01] & 1) == 0)
		violation(m, "MCG426 started with the MTB411 not armed", 0x23440000);
	for (ch = 0; ch < 4; ch++)
		for (path = 0; path < 4; path++) {
			const struct mock_mam *c = &m->mam[ch][path][s], *b = &m->mam[ch][path][1];
			const uint32_t size = mam_blocks(m);

			if ((c->reg[8] & 1) == 0 || (m->mam[ch][path][s ^ 1].reg[8] & 1) || c->cnt != mam_be16(c, 0) ||
			    c->left != mam_be16(c, 2) || c->left == 0 || memcmp(c->reg, ref[s].reg, 4) != 0 ||
			    m->mam_act[ch][path] != s || (s == 1 && size != 0x4000))
				violation(m, "MAM chips not set up alike at the start", 0x23000000u | (0x8000u >> ch) | (0x800u >> path));
			/* a ring stays on its chip, or takes all of chip a and goes on into b */
			if (c->cnt + c->left > size && (s != 0 || c->cnt != 0 || c->left != 0x7fff || b->cnt != 0 ||
			    b->left == 0 || b->left > size || memcmp(b->reg, ref[1].reg, 4) != 0))
				violation(m, "MAM ring over the end of a chip", 0x23000020u | (0x8000u >> ch) | (0x800u >> path));
		}
	switch (m->mcg[2]) {
	case 0x7d:					/* MCG / 100, then the MTB411's FD + 1 */
		n = 100 * ((uint64_t)m->lmtb[0x28] << 24 | (uint32_t)m->lmtb[0x29] << 16 | (uint32_t)m->lmtb[0x2a] << 8 |
		    m->lmtb[0x2b]) + 100;
		break;
	case 0xf6: n = 160; break;
	case 0x74: n = 80; break;
	case 0x72: n = 40; break;
	case 0x30: n = 20; break;
	case 0xef: n = 10; break;
	case 0x6c: n = 8; break;
	case 0x6d: n = 5; break;
	case 0x6a: n = 4; break;
	case 0x28: n = 2; break;
	case 0x01: n = 1; break;
	default: n = 0; break;
	}
	if (n == 0) {
		violation(m, "MCG426 FD code not known to the mock", 0x23440002);
		n = 40;
	}
	if (((m->mcg[1] & 0x08) != 0) != (m->mcg[2] == 0x7d))
		violation(m, "MCG426 CS.ENMTB and FD code 0x7D not together", 0x23440001);
	if ((m->mcg[1] & ~0x38) != 0x04)
		violation(m, "MCG426 CS changed besides ENMTB and ENPP", 0x23440001);
	lc_route(m, n);
	m->lc_ring = mam_ring(m, ref) * 64u;
	m->lc_t0 = m->t_ns;
	if (m->lc_step != 0)			/* the block clock runs on */
		m->lc_t0 -= m->lc_t0 % (64 * m->lc_period_ps / 1000);
	m->lc_run = true;
	m->lc_done = false;
}

static void lc_stop_at(struct mock9304 *m, uint64_t samples)
{
	unsigned ch, path;

	m->lc_samples = samples;
	if (m->lc_blk == NULL) {
		m->lc_blk = calloc(0x8000, sizeof(*m->lc_blk));
		m->lc_rec = calloc(0x8000, sizeof(*m->lc_rec));
	}
	{
		/* full after 32767 acquisitions: the last entry is used again */
		const unsigned i = m->lc_nrec < 0x7fff ? m->lc_nrec++ : 0x7ffe;
		const struct mock_mam *ref = m->mam[3][3];
		const unsigned s = ref[0].reg[8] & 1 ? 0 : 1;
		struct mock_lcrec *q = &m->lc_rec[i];
		uint32_t b;

		q->base = (s * mam_blocks(m) + mam_be16(&ref[s], 0)) * 64u;
		q->ring = m->lc_ring;
		q->samples = samples;
		q->off = m->lc_step * i;
		for (b = 0; b < m->lc_ring / 64 && q->base / 64 + b < 0x8000; b++)
			if (b * 64ull < samples)	/* a block not written keeps what it had */
				m->lc_blk[q->base / 64 + b] = (uint16_t)(i + 1);
	}
	for (ch = 0; ch < 4; ch++)
		for (path = 0; path < 4; path++)
			mam_advance(m, m->mam[ch][path], &m->mam_act[ch][path], m->lc_samples / 64);
	m->lc_run = false;
}

static void lc_stop(struct mock9304 *m)
{
	if (!m->lc_done)
		lc_stop_at(m, lc_samples_now(m));
	m->lc_run = false;
}

/*
 * The MTB411's status with the trigger, and its time registers and the MCG426's: what 9.3.0's formula turns back
 * into the event (docs/chips/lc584/mtb411.md §3.6). The latency it takes off is 22, 30 or 46 samples of the input for
 * 1, 2, 4 digitizers, and 60 at 8 GS/s.
 */
static uint8_t lc_mtb_status(struct mock9304 *m)
{
	const uint64_t now = (m->t_ns - m->lc_t0) * 1000u, blk = 64 * m->lc_period_ps;
	const uint64_t pre = ((uint64_t)m->lmtb[2] << 8 | m->lmtb[3]) + 1;
	const uint64_t post = ((uint64_t)m->lmtb[0x10] << 24 | (uint32_t)m->lmtb[0x11] << 16 |
	    (uint32_t)m->lmtb[0x12] << 8 | m->lmtb[0x13]) + 2;
	uint64_t ev = m->lc_trig_ps, late, end;
	const unsigned lat = m->lc_in_ps == 125 ? 60 : m->lc_comb == 4 ? 46 : m->lc_comb == 2 ? 30 : 22;
	uint32_t coarse;

	if (!(m->lmtb[1] & 1))
		return 0x0e;
	if (m->lc_done)
		return 0x8e;
	if (m->lc_run && m->lc_step != 0 && m->lc_nrec != 0 && now < blk)
		return 0x8e;
	if (m->lc_run && now < 2 * blk)
		return 0x8a;			/* armed, not recording yet: seen at 20 MS/s and slower */
	if (!m->lc_run || (m->lmst[0x18] | m->lmst[0x19]) == 0 || ev == 0)
		return 0xfa;
	if (ev < pre * blk) {
		if (m->lc_trig_per_ps == 0)
			return 0xfa;
		ev += (pre * blk - ev + m->lc_trig_per_ps - 1) / m->lc_trig_per_ps * m->lc_trig_per_ps;
	}
	if (now < ev)
		return 0xfa;
	end = ((ev + blk - 1) / blk + post) * blk;
	if (now < end)			/* the end shows a block early */
		return m->lc_step != 0 && now + blk >= end ? 0x8e : 0xf2;
	m->lc_trig_at = (double)ev / (double)m->lc_in_ps;
	late = end - post * blk - ev + lat * m->lc_in_ps;		/* = IT x 10 - 2000 + coarse x 2000 */
	coarse = (uint32_t)((late + 2000) / 2000);
	m->lc_it = (uint16_t)((late + 2000) % 2000 / 10);
	m->lc_rt = (coarse + 7) / 8;
	m->lc_mrt = (uint8_t)((m->lc_rt * 8 - coarse) << 5);
	m->lc_ts = (m->lc_t0 * 1000u + end - post * blk) / m->lc_tick_ps;
	lc_stop_at(m, end / m->lc_period_ps);
	m->lc_done = true;
	return 0x8e;
}

/* the PCD8584 as pcd8584_read() and pcd8584_read_stop() use it: bytes are done at once and acknowledged */
static bool iic_access(struct mock9304 *m, unsigned reg, bool write, uint16_t *data)
{
	const uint8_t v = (uint8_t)*data;

	if (reg == 2 && !write) {
		/* PIN, bus free; or a byte done, and whether it was acknowledged */
		*data = m->iic_state == 0 && !m->iic_nack ? 0x81 : m->iic_nack ? 0x08 : 0x00;
	} else if (reg == 2) {
		m->iic_ctl = v;
		m->iic_nack = false;
		if (v == 0xc5 && m->iic_bus >= 0 && (m->pb_rom[m->iic_bus][0] == 0 ||
		    ((m->iic_out & 0xfe) != 0xa0 && m->iic_out != 0x46 && m->iic_out != 0x42)))
			m->iic_nack = true;
		else if (v == 0xc5 && m->iic_bus >= 0 && (m->iic_out & 0xf0) != 0xa0)
			m->iic_state = 6;
		else if (v == 0xc5)
			m->iic_state = (m->iic_out & 0xf0) != 0xa0 ? 0 : (m->iic_out & 1) ? 4 : 1;
		else if (v == 0xc3)
			m->iic_state = 0;
	} else if (reg != 0) {
		return false;
	} else if (!write) {
		if (m->iic_ctl == 0x80)
			*data = m->iic_own;
		else if (m->iic_state == 4)
			m->iic_state = m->iic_quirk ? 5 : 3;	/* the dummy read starts the first byte */
		else if (m->iic_state == 5)
			*data = (uint8_t)m->iic_out, m->iic_state = 3;
		else
			*data = m->iic_bus >= 0 ? m->pb_rom[m->iic_bus][m->iic_off & 0xff] : m->lc_ee[m->iic_off & 0x7ff],
			m->iic_off = (m->iic_off + 1) & 0x7ff;
	} else if (m->iic_ctl == 0x80) {
		m->iic_own = v;
	} else if (m->iic_ctl == 0xa0) {
		m->iic_clk = v;
	} else if (m->iic_ctl == 0x45) {
		m->iic_state = v == (m->iic_out | 1) ? 4 : 0;
	} else if (m->iic_state == 1) {
		if (!m->iic_quirk)
			m->iic_off = (unsigned)(m->iic_out & 0x0e) << 7 | v;
		m->iic_state = 2;
	} else if (m->iic_state == 2 && m->iic_ctl != 0xc3) {
		violation(m, "data written into an I2C EEPROM", 0x23410000u);
	} else if (m->iic_state == 6) {
		m->pb_port[m->iic_bus][m->iic_out == 0x42] = v;
		m->pb_writes++;
		if (m->pb_port[m->iic_bus][1] & 1)
			m->pb_high[m->iic_bus] = m->pb_port[m->iic_bus][0];
	} else {
		m->iic_out = v;
	}
	return true;
}

/* MAM424 at one position; all registers are bytes on BD15..8 */
static void mam_access(struct mock9304 *m, unsigned ch, unsigned path, unsigned chip, unsigned reg, bool write,
    uint16_t *data, uint32_t a)
{
	struct mock_mam *c = &m->mam[ch][path][chip], now[2];
	uint8_t act = m->mam_act[ch][path];

	if (write) {
		switch (reg) {
		case 0x0: case 0x2:
			c->reg[reg] = *data & 0x7f;			/* 15-bit registers */
			break;
		case 0x4:
			if (*data == 0x10) {
				mam_load(c);
				if (c->reg[8] & 1)
					m->mam_act[ch][path] = (uint8_t)chip;
			}
			/* fall through */
		case 0x1: case 0x3: case 0x8: case 0x9: case 0xf:
			c->reg[reg] = (uint8_t)*data;
			break;
		default:
			violation(m, "MAM register that 9.3.0 never writes", a);
		}
		return;
	}
	memcpy(now, m->mam[ch][path], sizeof(now));
	if (m->lc_run)
		mam_advance(m, now, &act, lc_samples_now(m) / 64);
	switch (reg) {
	case 0x4: *data = now[chip].cnt >> 8; break;
	case 0x5: *data = now[chip].cnt & 0xff; break;
	case 0x6: *data = now[chip].left >> 8; break;
	case 0x7: *data = now[chip].left & 0xff; break;
	case 0x8:
		/*
		 * the chip that finished shows as the recording one until the next has its first block: what 9.3.0's rule
		 * for a counter on its start address (a0688) takes for granted; not seen on the instrument yet
		 */
		if (act < 2 && mam_be16(&now[0], 2) == 0x7fff && now[act].cnt == mam_be16(&now[act], 0) &&
		    (m->lc_run ? lc_samples_now(m) : m->lc_samples) >= 64)
			act ^= 1;
		*data = c->reg[8] | (act == chip && (now[0].reg[8] & 1) ? 0x40 : 0);
		break;
	case 0xa: case 0xb: case 0xe: *data = 0xff; break;
	default: *data = c->reg[reg];
	}
}

/* 0x2300_0000..0x231F_FFFF: channel in BA15..12, path in BA11..8, chip in BA6..5 */
static bool mam_decode(struct mock9304 *m, uint32_t r, int width, bool write, uint16_t *data, uint32_t a)
{
	unsigned chs = (r >> 12) & 0xf, paths = (r >> 8) & 0xf, chip = (r >> 5) & 3, ch, path;

	if ((r & 0x1ff90u) == 0x1f300u && chip < 2) {		/* the one address that reaches all of them */
		if (!write || width != 1) {
			violation(m, "MAM write-all address: byte writes only", a);
			return true;
		}
		for (ch = 0; ch < 4; ch++)
			for (path = 0; path < 4; path++)
				if ((m->lc_mam_absent >> (ch * 8 + path * 2 + chip) & 1) == 0)
					mam_access(m, ch, path, chip, r & 0xf, true, data, a);
		return true;
	}
	if ((r & 0x10000u) || (chs & (chs - 1)) || (paths & (paths - 1)) || chs == 0 || paths == 0 || chip > 1) {
		if (!write)
			*data = 0xffff;				/* answers the 93xx DAC probe */
		return true;
	}
	for (ch = 0; (0x8u >> ch) != chs; ch++)
		;
	for (path = 0; (0x8u >> path) != paths; path++)
		;
	if (m->lc_mam_absent >> (ch * 8 + path * 2 + chip) & 1)
		return false;
	if (width != 1)
		violation(m, "16-bit access to an 8-bit port", a);
	mam_access(m, ch, path, chip, r & 0xf, write, data, a);
	return true;
}

/* MNX427 0x2348_0000: channel in BA15..12, BA0 ignored */
static bool mnx_decode(struct mock9304 *m, uint32_t r, int width, bool write, uint16_t *data, uint32_t a)
{
	unsigned chs = (r >> 12) & 0xf, reg = r & 0x1e, ch;

	if ((r & 0xfe0u) != 0 || chs == 0)
		return false;
	if ((width != 1) != (write ? reg == 8 || reg == 0xa : reg >= 0x1c))
		violation(m, "MNX427 access of the wrong width", a);
	if (write) {
		if ((r & 1) || (reg > 0xa && reg != 0x14 && reg != 0x16)) {
			violation(m, "MNX427 register that 9.3.0 never writes", a);
			return true;
		}
		for (ch = 0; ch < 4; ch++) {
			if (((0x8u >> ch) & chs) == 0)
				continue;
			/* 256 clocks of 16 MHz */
			if (m->mnx_clear_ns[ch] != 0 && m->t_ns - m->mnx_clear_ns[ch] < 16000)
				violation(m, "MNX427 write while it clears its counters", a);
			m->mnx_clear_ns[ch] = 0;
			if (reg == 8 || reg == 0xa) {
				const unsigned n = m->mnx[ch][6] & 3;

				if (n == 0 || m->mnx[ch][0] != 0x06)
					violation(m, "MNX427 level without mode 6 or its number", a);
				else if (reg == 0xa)
					m->mnx_lv[ch][n - 1][1] = (int8_t)(*data >> 8);
				else
					m->mnx_lv[ch][n - 1][m->mnx[ch][6] & 4 ? 2 : 0] = (int8_t)(*data >> 8);
			} else if (reg == 0x14) {
				m->mnx_trans[ch] = (uint8_t)*data;
			} else if (reg == 0x16) {
				if (m->mnx[ch][4] != 0x0b && m->mnx[ch][4] != 0x03)
					violation(m, "MNX427 counter address without format 0x0B or 0x03", a);
				m->mnx_adr[ch] = (uint8_t)*data;
			} else if (reg == 0 && (*data == 0x03 || (*data & 0x80))) {
				memset(m->mnx[ch], 0, sizeof(m->mnx[ch]));
				if (*data == 0x03) {
					memset(m->mnx_hist[ch], 0, sizeof(m->mnx_hist[ch]));
					memset(m->mnx_list[ch], 0, sizeof(m->mnx_list[ch]));
					m->mnx_adr[ch] = m->mnx_zone[ch] = m->mnx_old[ch] = 0;
					m->mnx_num[ch] = m->mnx_at[ch] = 0;
					m->mnx_clear_ns[ch] = m->t_ns;
				}
			} else {
				m->mnx[ch][reg] = (uint8_t)*data;
			}
			if (reg == 6)
				m->mnx_any[ch] = false;
		}
		return true;
	}
	if (chs & (chs - 1)) {
		violation(m, "MNX427 read with several channels selected", a);
		return true;
	}
	for (ch = 0; (0x8u >> ch) != chs; ch++)
		;
	if (reg == 0x16) {
		*data = m->mnx_adr[ch];
		return true;
	}
	if (reg >= 0x1c) {
		const uint32_t n = m->mnx[ch][4] == 0x03 ? m->mnx_list[ch][m->mnx_adr[ch]] :
		    m->mnx_hist[ch][(uint8_t)(m->mnx_adr[ch] + 0x80)];

		if (m->mnx[ch][4] != 0x0b && m->mnx[ch][4] != 0x03)
			violation(m, "MNX427 counter read without format 0x0B or 0x03", a);
		*data = (uint16_t)(reg == 0x1c ? n >> 16 : n);
		if (reg == 0x1e)
			m->mnx_adr[ch]++;
		return true;
	}
	if (m->mnx[ch][0] == 0x06 && (reg == 8 || reg == 0xa))
		violation(m, "MNX427 extremes read in a search for level crossings", a);
	if (reg < 8)
		*data = m->mnx[ch][reg];
	else if (!m->mnx_any[ch])
		*data = 0;
	else
		*data = (uint8_t)(reg == 8 ? m->mnx_min[ch] : reg == 0xa ? m->mnx_max[ch] : 0);
	if (reg == 8)
		m->mnx_new[ch] = true;
	return true;
}

/* a sample on its way to the search for level crossings (mnx427.md §5.2); true: the list is full */
static bool mnx_cross(struct mock9304 *m, unsigned ch, int8_t code)
{
	int8_t (*lv)[3] = m->mnx_lv[ch];
	uint8_t z = 0, *old = &m->mnx_old[ch];
	unsigned n;

	if (m->mnx_num[ch]++ == 0 && m->lc_mnx_null)
		m->mnx_list[ch][m->mnx_adr[ch]++] = 0;
	for (n = 0; n < 3; n++)
		z += code > lv[n][1];
	if (z != m->mnx_zone[ch])
		m->mnx_at[ch] = m->mnx_num[ch];
	m->mnx_zone[ch] = z;
	if ((z > *old && code >= lv[*old][0]) || (z < *old && code < lv[*old - 1][2])) {
		m->mnx_list[ch][m->mnx_adr[ch]++] = (z > *old ? 0x80000000u : 0) | (uint32_t)*old << 29 | (uint32_t)z << 27 |
		    m->mnx_at[ch];
		*old = z;
	}
	return m->mnx_adr[ch] == 255;
}

/*
 * Command 2: the stored record once more through the MNX427s, from the word written last. The last one of a count is left
 * out. A full list stops it; when it goes on, two words are gone.
 */
static void mtc_rescan(struct mock9304 *m, unsigned count)
{
	bool full = false;
	unsigned ch;

	if (m->lc_run)
		violation(m, "MTC428 scan while the acquisition runs", 0x23490004);
	for (; count > 1 && !full; count--, m->lc_dram++)
		for (ch = 0; ch < 4; ch++) {
			if ((m->mtc[1] & (0x80u >> ch)) == 0)
				continue;
			if ((m->mnx[ch][2] & 0x20) == 0)
				violation(m, "MNX427 gate closed in a scan", 0x23490004);
			if (m->mnx[ch][0] != 0x06)
				continue;
			if (m->mnx_trans[ch] != 3 || m->mnx[ch][4] != 3)
				violation(m, "MNX427 level crossings without their set-up", 0x23490004);
			full |= mnx_cross(m, ch, (int8_t)(m->lbuf[ch][m->lc_dram % MOCK_LBUF_WORDS] >> 8));
		}
	m->mtc_left = full ? count : 0;
	m->lc_dram += !full;
}

/*
 * The count as it reads after a full list has stopped the MTC428: bit 6 of +4 is set as long as it has not run out. A list that
 * fills up with the last word leaves a count of 0 with bit 6 (seen on the scope 2026-12-28).
 */
static void mtc_show(struct mock9304 *m)
{
	const unsigned n = m->mtc_left != 0 ? m->mtc_left - 1 : 0;

	m->mtc[4] = (uint8_t)((m->mtc_left != 0 ? 0x40 : 0) | n >> 8);
	m->mtc[5] = (uint8_t)n;
}

/* scan count written: move count samples of every selected channel */
static void mtc_scan(struct mock9304 *m, unsigned count)
{
	bool store = m->mtc[0] == 0x30;
	unsigned ch, path, i;

	if (m->lc_run)
		violation(m, "MTC428 transfer while the acquisition runs", 0x23490004);
	if (count == 0)
		violation(m, "MTC428 scan count 0", 0x23490004);
	if (m->mtc[0] != 0x10 && m->mtc[0] != 0x30)
		violation(m, "MTC428 transfer without a readout command", 0x23490004);
	for (ch = 0; ch < 4; ch++) {
		if ((m->mtc[1] & (0x80u >> ch)) == 0)
			continue;
		if (((m->mnx[ch][2] & 0x20) != 0) != store)
			violation(m, "MNX427 gate does not fit the MTC428 command", 0x23490004);
		for (i = 0; i < count; i++) {
			const unsigned act = m->mam_act[ch][0] & 1;
			int8_t code = lc_ring_code(m, (int)ch, (act * mam_blocks(m) + m->mam[ch][0][act].cnt) * 64u +
			    m->lc_sub[ch]);

			if (store) {
				m->lbuf[ch][(m->lc_dram + i) % MOCK_LBUF_WORDS] = (uint16_t)((uint8_t)code << 8);
				if (!m->mnx_any[ch] || m->mnx_new[ch] || code < m->mnx_min[ch])
					m->mnx_min[ch] = code;
				if (!m->mnx_any[ch] || m->mnx_new[ch] || code > m->mnx_max[ch])
					m->mnx_max[ch] = code;
				m->mnx_any[ch] = true;
				m->mnx_new[ch] = false;
				if (m->mnx[ch][0] == 0x0c && m->mnx[ch][2] == 0x73)
					m->mnx_hist[ch][(uint8_t)(code + 128)]++;
			}
			if (++m->lc_sub[ch] == 64) {
				m->lc_sub[ch] = 0;
				for (path = 0; path < 4; path++)
					mam_advance(m, m->mam[ch][path], &m->mam_act[ch][path], 1);
			}
		}
	}
	if (store)
		m->lc_dram += count;
}

/* readout command 1: the selected channels read from where their MAMs were loaded */
static void mtc_command(struct mock9304 *m)
{
	unsigned ch, path;

	for (ch = 0; ch < 4; ch++) {
		if ((m->mtc[1] & (0x80u >> ch)) == 0)
			continue;
		for (path = 1; path < 4; path++)
			if (m->mam[ch][path][0].cnt != m->mam[ch][0][0].cnt || m->mam_act[ch][path] != m->mam_act[ch][0] ||
			    m->mam[ch][path][0].left != m->mam[ch][0][0].left ||
			    m->mam[ch][path][1].cnt != m->mam[ch][0][1].cnt ||
			    m->mam[ch][path][1].left != m->mam[ch][0][1].left)
				violation(m, "MAM paths of a channel loaded differently", 0x23490000);
		m->lc_sub[ch] = 0;
	}
}

/*
 * LC584: the AD9850 with calibrator bit 4 clear. On the instrument it keeps its word for 0.2 s and has lost it after
 * 0.5 s; here it forgets at once, and it takes no clock and no strobe until the bit is set.
 */
static void nco_off(struct mock9304 *m)
{
	m->nco_serial = false;
	m->nco_clocks = 0;
	m->nco_sr = 0;
	m->nco_word = 0;
	m->nco_ctrl = 0;
}

/*
 * LC584: MTC428-1 sees BA25..0 only. PP1 = 1 selects the register window, PP1 = PP2 = 1 the buffer memory, whose
 * reads come one access late (BBB 2026-12-12). The MAM chips at 0x2300_0000 answer the 93xx DAC probe.
 */
static bool lc584_access(struct mock9304 *m, uint32_t a, int width, bool write, uint16_t *data)
{
	uint32_t r = 0x20000000u | (a & 0x03ffffffu);
	unsigned reg, chs;
	uint16_t *w;

	if ((m->ctrl & CTRL_PP1) == 0)
		return false;
	if (m->ctrl & CTRL_PP2) {
		if (r >= 0x22000000u || (width != 2 && write) || m->mtc_left != 0)
			return false;
		if (!write && m->lc_fail != 0 && --m->lc_fail == 0)
			return false;
		w = &m->lbuf[(r >> 23) & 3][((r & 0x7fffffu) >> 1) % MOCK_LBUF_WORDS];
		if (write) {
			*w = *data;
			m->latch = *data;
			m->lc_dram = (r & 0x7fffffu) >> 1;
		} else {
			*data = m->latch;
			m->latch = *w;
			if (m->lc_flip != 0 && --m->lc_flip == 0)
				*data ^= 0x1000;
			if (width == 1)			/* BD15..8 */
				*data >>= 8;
		}
		return true;
	}
	if (r >= 0x23000000u && r < 0x23200000u) {
		if (!write && m->mtc[0] == 0x20) {		/* as seen on the scope after a search that failed */
			*data = width == 1 ? 0xff : 0xffff;
			return true;
		}
		return mam_decode(m, r, width, write, data, a);
	}
	if ((r & ~0xffffu) == 0x23480000u && !write && m->lc_fail != 0 && --m->lc_fail == 0)
		return false;
	if ((r & ~0xffffu) == 0x23480000u)
		return mnx_decode(m, r, width, write, data, a);
	reg = r & 0x3f;
	switch (r & ~0x3fu) {
	case 0x23490000u:						/* MTC428 */
		if (reg > 0xf)
			return false;
		if (!write) {
			/* it stands as long as an address is at the end of a list, whatever the mode is now */
			for (chs = 0; chs < 4; chs++)
				if (m->mnx_adr[chs] == 255 && m->mtc_lag != 0)
					m->mtc_lag++;
			if (reg == 4 && m->mtc_lag != 0 && --m->mtc_lag == 0) {
				const unsigned lost = m->mtc_left < 3 ? m->mtc_left - 1 : 2;

				m->lc_dram += lost;
				mtc_rescan(m, m->mtc_left - lost);
				mtc_show(m);
				m->mtc_busy = 2;
			}
			if (reg == 4 && m->mtc_busy != 0) {
				m->mtc_busy--;
				*data = 0x80;
			} else if (reg >= 0xc) {
				*data = (uint8_t)((m->lc_dram * 2) >> (8 * (0xf - reg)));
			} else {
				*data = m->mtc[reg];
			}
			break;
		}
		m->mtc[reg] = (uint8_t)*data;
		if (reg == 0 && *data == 0x10)
			mtc_command(m);
		if (reg == 5) {
			const unsigned count = (m->mtc[4] & 0x3fu) << 8 | m->mtc[5];

			if (m->mtc_left != 0)
				violation(m, "MTC428 scan count while a stopped one waits", a);
			if (m->mtc[0] == 0x20)
				mtc_rescan(m, count);
			else
				mtc_scan(m, count);
		} else if (reg == 0) {
			m->mtc_lag = *data == 0x20 && m->mtc_left != 0 ? 5 : 0;
		}
		if (reg == 5 || reg == 0)
			mtc_show(m);
		if ((reg == 0 && m->mtc_left == 0) || reg == 5)
			m->mtc_busy = 2;
		break;
	case 0x23440000u:						/* MCG426 */
		if (reg > 3)
			return false;
		if (!write) {
			*data = reg == 0 ? (m->lc_s2edge ? 0x12 : 0x02) | (m->lc_run ? 0x09 : 0) :
			    reg == 3 ? m->lc_mrt : m->mcg[reg];
			break;
		}
		if (reg == 2 && *data != 0xee && !m->mcg_fd_first)
			violation(m, "MCG426 FD written without 0xEE first", a);
		if (reg == 2)
			m->mcg_fd_first = *data == 0xee;
		if (reg == 0 && (*data & 1) && !m->lc_run)
			lc_start(m);
		if (reg == 0 && (*data & 1) == 0 && m->lc_run)
			lc_stop(m);
		m->mcg[reg] = (uint8_t)*data;
		if (m->mcg[2] == 0x01 && (m->mcg[1] & 0x30) == 0)
			violation(m, "MCG426 undivided without the interleave: 4 GS/s on a digitizer", a);
		break;
	case 0x23460000u:						/* calibrator latch: nothing to read */
		if (!write)
			break;
		if (*data & 0x01)
			violation(m, "power shut-down bit written", a);
		m->calosc = (uint8_t)*data;
		if (!(m->calosc & 0x10))
			nco_off(m);
		break;
	case 0x23410000u: case 0x23410100u: case 0x23410200u: case 0x23410300u:	/* PCD8584, the probes' buses */
		m->iic_bus = (int)(a >> 8 & 3);
		return iic_access(m, reg, write, data);
	case 0x23410600u:						/* bus 6 */
		m->iic_bus = -1;
		return iic_access(m, reg, write, data);
	case 0x23420000u:						/* MST429, write only */
		if (reg > 0x1f)
			return false;
		if (write)
			m->lmst[reg] = (uint8_t)*data;
		break;
	case 0x23430000u:						/* MTB411 */
		if (write)
			m->lmtb[reg] = (uint8_t)*data;
		else if (reg == 0)
			*data = m->lc_mtb_a ? m->lmtb[0] : m->lmtb[0] & 0x7f;
		else if (reg == 1)
			*data = lc_mtb_status(m);
		else if (reg == 0x0c || reg == 0x0d)
			*data = (uint8_t)(m->lc_it >> (8 * (0x0d - reg)));
		else if (reg >= 0x14 && reg <= 0x17)
			*data = (uint8_t)(m->lc_rt >> (8 * (0x17 - reg)));
		else if (reg >= 0x1a && reg <= 0x1f)
			*data = (uint8_t)(m->lc_ts >> (8 * (0x1f - reg)));
		else
			*data = m->lmtb[reg];
		break;
	default:
		return false;
	}
	if (width != 1)
		violation(m, "16-bit access to an 8-bit port", a);
	return true;
}

static bool access(struct mock9304 *m, uint32_t a, int width, bool write, uint16_t *data)
{
	uint32_t ch, idx;

	if (!m->busen || (m->ctrl & CTRL_RESET_N) == 0 || (m->ctrl & CTRL_SER_N) == 0)
		return false;
	if (a & 0x80000000u)
		violation(m, "BA31 (MNXE) set", a);
	if (m->lc584)
		return lc584_access(m, a, width, write, data);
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

/* LC584: the end of a strobe. The device that is selected takes its frame. */
static void lc_ser_strobe(struct mock9304 *m)
{
	const unsigned dev = m->ser_dev;
	unsigned want, addr;

	if (dev == DEV_LDAC && m->ser_sub == SUB_NCO) {			/* the AD9850's FQ_UD */
		if (!(m->calosc & 0x10))
			return;
		if (m->nco_serial) {
			m->nco_word = (uint32_t)m->nco_sr;
			m->nco_ctrl = (uint8_t)(m->nco_sr >> 32);
		} else if (m->nco_clocks != 0) {
			m->nco_serial = true;
			m->nco_sr = ((uint64_t)1 << 40) - 1;		/* whatever it held */
		}
		m->nco_clocks = 0;
		return;
	}
	if ((dev >= DEV_TRAD && dev < DEV_TRAD + 4) || dev == DEV_TRCTL)
		want = 80;
	else if ((dev >= DEV_TRFE && dev < DEV_TRFE + 4) || dev == DEV_LDAC)
		want = 24;
	else if (dev == DEV_HSY)
		want = 32;
	else if (dev == DEV_DELAY || dev == DEV_DELAY + 1)
		want = 16;
	else if (dev == DEV_INSEL || dev == DEV_TRTV)
		want = 8;
	else
		return;
	if (m->ser_frame != want)
		violation(m, "serial frame of the wrong length", (uint32_t)dev << 12);
	if (dev == DEV_HSY) {
		m->hsy = m->ser_in;
	} else if (dev == DEV_TRCTL) {
		memcpy(m->lc_trctl, m->ser_buf, sizeof(m->lc_trctl));
	} else if (dev == DEV_TRTV) {
		m->lc_trtv = (uint8_t)m->ser_in;
	} else if (dev == DEV_INSEL) {
		m->insel = (uint8_t)m->ser_in;
	} else if (dev >= DEV_TRAD && dev < DEV_TRAD + 4) {
		memcpy(m->lc_di[dev - DEV_TRAD], m->ser_buf, sizeof(m->lc_di[0]));
	} else if (dev >= DEV_TRFE && dev < DEV_TRFE + 4) {
		m->lc_fe[dev - DEV_TRFE] = m->ser_in & 0xffffffu;
		if (m->nframes < sizeof(m->frames) / sizeof(m->frames[0])) {
			m->frames[m->nframes].dev = (uint8_t)dev;
			m->frames[m->nframes].val = m->ser_in & 0xffffffu;
		}
		m->nframes++;
	} else if (dev == DEV_LDAC) {
		addr = (m->ser_in >> 14) & 0xf;
		if (addr < 1 || addr > 8)
			violation(m, "precision DAC address", (uint32_t)dev << 12 | (uint32_t)m->ser_sub << 10);
		else
			m->lc_dac[m->ser_sub][addr] = m->ser_in & 0x3fff;
	} else {
		addr = (m->ser_in >> 8) & 0xff;
		if (addr > 7)
			violation(m, "delay trim sub-address", (uint32_t)dev << 12);
		else
			m->lc_delay[dev - DEV_DELAY][addr] = (uint8_t)m->ser_in;
	}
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
	if ((ctrl & CTRL_RESET_N) == 0) {		/* _RESET clears every 74HC594 */
		memset(m->reg594, 0, sizeof(m->reg594));
		memset(m->lc_fe, 0, sizeof(m->lc_fe));
		m->calosc = 0;
		nco_off(m);
	}
	if ((ctrl & CTRL_SER_N) == 0 && m->lc584) {
		if ((fall & CTRL_STRA_N) && m->ser_dev == DEV_SDROV)
			m->ser_shift = (uint16_t)(m->lc_sdrov_hi << 8 | m->lc_sdrov_lo);
		if ((fall & CTRL_STRA_N) && m->ser_dev == DEV_EOC) {
			m->ser_shift = m->t_ns < m->lc_adc_end || m->lc_adc_dead ? 0 : 0x8000;
		}
		if ((fall & CTRL_STRA_N) && m->ser_dev == DEV_WDADC) {
			unsigned b;

			m->lc_adc_early = m->t_ns < m->lc_adc_end;	/* a new mode may come then, a result not */
			/* a bit for the start, then the result from its lowest bit on */
			for (m->lc_adc_out = 0, b = 0; b < 8; b++)
				if (m->lc_adc[m->lc_adc_ch] & (1u << b))
					m->lc_adc_out |= 0x40000000u >> b;
		}
		if (rise & CTRL_STRA_N)
			lc_ser_strobe(m);
		if ((rise & CTRL_SCKA_N) && m->ser_dev == DEV_LDAC && m->ser_sub == SUB_NCO && (m->calosc & 0x10)) {
			m->nco_clocks++;
			if (m->nco_serial)
				m->nco_sr = m->nco_sr >> 1 | (uint64_t)((ctrl & CTRL_SDWA) != 0) << 39;
		}
	} else if ((ctrl & CTRL_SER_N) == 0) {
		if ((fall & CTRL_STRA_N) && m->ser_dev == DEV_STATUS)
			m->ser_shift = (uint16_t)(m->status_reg << 8);	/* strobe loads the device */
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
	}
	if ((ctrl & CTRL_SER_N) == 0 && (rise & CTRL_SCKA_N)) {
		if ((ctrl & CTRL_SDWA) && m->ser_frame < 8 * sizeof(m->ser_buf))
			m->ser_buf[m->ser_frame / 8] |= 0x80u >> (m->ser_frame % 8);
		m->ser_in = (m->ser_in << 1) | ((ctrl & CTRL_SDWA) ? 1 : 0);
		m->ser_shift <<= 1;
		m->lc_adc_out <<= 1;
		m->ser_clocks++;
		m->ser_frame++;
	}
	m->ctrl = ctrl;
}

static uint8_t status_read(void *ctx)
{
	struct mock9304 *m = ctx;
	uint8_t st = STATUS_FPBOOT_N;

	m->status_reads++;
	if (m->berr)
		st |= STATUS_BERR;
	/* _ITMB: the MTB411's INT at the end of a triggered acquisition, OR the roll flip-flop A431 (RMIE) */
	if (!(m->mtb[0x01] == 1 && (m->triggered || (m->mst[6] & 0x01))))
		st |= STATUS_ITMB;
	if ((m->ctrl & CTRL_SER_N) == 0 && m->lc584 && m->ser_dev == DEV_WDADC) {
		if (m->lc_adc_out & 0x80000000u)
			st |= STATUS_SDRA;
	} else if ((m->ctrl & CTRL_SER_N) == 0 &&
	    (m->ser_dev == DEV_OVERLOAD && !m->lc584 ? m->overload : (m->ser_shift & 0x8000) != 0))
		st |= STATUS_SDRA;
	return st;
}

static void cs0(struct mock9304 *m, uint32_t off, int width, bool write, uint16_t *data)
{
	uint32_t a;

	m->t_ns += 400;
	if ((m->ctrl & CTRL_SER_N) == 0) {			/* serial mode: latch the device address only */
		if (!write)
			violation(m, "read in serial mode", off);
		if (m->lc584 && m->ser_dev == DEV_WDADC && m->ser_frame != 0) {	/* the ADC's _CS goes high */
			if (m->ser_frame == 16) {
				m->lc_adc_auto = (m->ser_in & 0xffff) == 0xe000;
				m->lc_adc_ch = 0;
				m->lc_adc_scans++;
			} else if (m->lc_adc_auto) {
				if (m->lc_adc_early)
					violation(m, "ADC read during a conversion", 0);
				m->lc_adc_ch = (m->lc_adc_ch + 1) & 7;
			}
			m->lc_adc_end = m->lc_adc_auto ? m->t_ns + 18000 : 0;
		}
		m->ser_dev = (off >> 12) & 0x1f;
		m->ser_sub = (off >> 10) & 3;
		m->ser_frame = 0;
		memset(m->ser_buf, 0, sizeof(m->ser_buf));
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

static void rd16_words(void *ctx, uint32_t off, uint16_t *buf, unsigned words)
{
	struct mock9304 *m = ctx;
	unsigned i;

	if (words < 2 || words > 16 || (words & (words - 1)) != 0 || off % (2 * words) != 0 || off + 2 * words > BUS_WINDOW)
		m->violations++;
	for (i = 0; i < words; i++)
		buf[i] = rd16(ctx, off + 2 * i);
	m->multi += words;
}

static int rd_high(void *ctx, uint32_t off, uint32_t stride, uint8_t *buf, size_t n)
{
	struct mock9304 *m = ctx;
	size_t i;

	if (m->no_dma)
		return -ENODEV;
	if (n == 0 || (off & 1) || (stride & 1) || off + stride * (n - 1) >= BUS_WINDOW)
		m->violations++;
	for (i = 0; i < n; i++) {
		if (m->dma_fail != 0 && --m->dma_fail == 0) {
			m->no_dma = true;
			return -EIO;
		}
		buf[i] = rd8(ctx, off + stride * (uint32_t)i);
	}
	m->dma += (unsigned)n;
	return 0;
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
	page_write, ctrl_write, status_read, rd8, rd16, wr8, wr16, busen, now_ns, read_fixed, rd16_words, rd_high, NULL,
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
	m->lc_s2edge = true;
	m->lc_mtb_a = true;
	m->lc_sdrov_hi = 0x80;
	m->lc_sdrov_lo = 0xff;
	for (ch = 0; ch < 4; ch++) {
		m->mem[ch] = calloc(m->mem_halfwords, 1);
		m->lbuf[ch] = calloc(MOCK_LBUF_WORDS, sizeof(uint16_t));
	}
}

void mock9304_free(struct mock9304 *m)
{
	int ch;

	for (ch = 0; ch < 4; ch++) {
		free(m->mem[ch]);
		free(m->lbuf[ch]);
	}
	free(m->lc_blk);
	free(m->lc_rec);
}
