/*
 * 9304 front ends, trigger and TV/EXT registers (docs/18 part 5): 74HC594 chains on the serial bus, cleared by
 * _RESET. Words follow 6.7.0 (3d380, 3b9b6, 3bc42); bit names follow SCHEMA-9304A-3 (FE channel 1/3, FE trigger
 * 2/2).
 *
 * 50 ohm is refused unless the caller allowed it: the hardware overload sensor releases the input relay but not
 * the 50 ohm relay, so the overload watch must be running and must call m93xx_overload_action().
 */
#include <errno.h>
#include <stddef.h>

#include "model.h"

/* 6.7.0 ROM 0xF00BE (index 10..20 used) and 0xF00F6 */
static const uint16_t fe_range[M93_RANGE_MAX + 1] = {
	[10] = 0x6044, [11] = 0x5044, [12] = 0x4840, [13] = 0x4480, [14] = 0x4280, [15] = 0x4180,
	[16] = 0x0840, [17] = 0x0480, [18] = 0x0280, [19] = 0x0180, [20] = 0x0180,
};
static const uint16_t fe_coupling[5] = { 0x8003, 0x0002, 0x8002, 0x0002, 0x8000 };

/* 3b9b6: the mask whose change counts as a relay change */
#define FE_RELAY_MASK	(FE_INPUT | FE_ATT_OUT | FE_DC | FE_50OHM)

/* settling after a write, by 6.7.0's grade [inferred durations: FUN_3070 counts are not calibrated yet] */
#define FE_STEP_MS	10	/* between the two words of a sequenced change (3070(3000)) */
#define FE_SETTLE_MS	20	/* relay change */
#define FE_SETTLE_IN_MS	50	/* input or DC relay change */

int m93xx_fe_word(int range, int coupling)
{
	if (range < M93_RANGE_MIN || range > M93_RANGE_MAX || coupling < 0 || coupling > 4)
		return -EINVAL;
	return fe_range[range] | fe_coupling[coupling];
}

static int ser_write16(struct bus *bus, uint32_t dev, uint16_t w)
{
	uint8_t tx[2] = { (uint8_t)(w >> 8), (uint8_t)w };

	return bus_serial(bus, dev, tx, NULL, 16, SER_STROBE_AFTER | SER_END);
}

static void wait_ms(m93xx_delay_fn delay, void *arg, unsigned ms)
{
	if (delay != NULL)
		delay(arg, ms);
}

int m93xx_fe_write(struct bus *bus, struct m93xx_regs *r, int ch, uint16_t word, m93xx_delay_fn delay, void *arg)
{
	uint16_t old, mid;
	int grade = 0;

	if (ch < 0 || ch > 3)
		return -EINVAL;
	if ((word & FE_50OHM) && !r->allow_50ohm)
		return -EPERM;
	old = r->fe[ch];

	/* 3b9b6 grading */
	if ((old & FE_RELAY_MASK) != (word & FE_RELAY_MASK))
		grade = 3;
	if ((old & FE_DC) != (word & FE_DC) ||
	    ((word & FE_DC) == 0 && (old & (FE_INPUT | FE_ATT_OUT)) != (word & (FE_INPUT | FE_ATT_OUT))))
		grade = 5;

	/* 3b9b6 sequencing: input and DC never switch together, DC is on whenever the input relay moves */
	mid = word;
	if ((old & (FE_INPUT | FE_DC)) == (FE_INPUT | FE_DC) && (word & (FE_INPUT | FE_DC)) == 0)
		mid = word | FE_DC;
	else if ((word & (FE_INPUT | FE_DC)) == (FE_INPUT | FE_DC) && (old & (FE_INPUT | FE_DC)) == 0)
		mid = word & ~FE_DC;
	if (mid != word) {
		ser_write16(bus, M93_SER_FE(ch), mid);
		wait_ms(delay, arg, FE_STEP_MS);
	}
	ser_write16(bus, M93_SER_FE(ch), word);
	r->fe[ch] = word;
	if (grade == 5)
		wait_ms(delay, arg, FE_SETTLE_IN_MS);
	else if (grade == 3)
		wait_ms(delay, arg, FE_SETTLE_MS);
	return grade;
}

int m93xx_trig_write(struct bus *bus, struct m93xx_regs *r, uint16_t word)
{
	if ((word & TRIG_EXT50) && !r->allow_50ohm)
		return -EPERM;
	r->trig = word;
	return ser_write16(bus, M93_SER_TRIG, word);
}

int m93xx_tvext_write(struct bus *bus, struct m93xx_regs *r, uint16_t word, m93xx_delay_fn delay, void *arg)
{
	bool relays = (r->tvext & TVEXT_RELAYS) != (word & TVEXT_RELAYS);

	r->tvext = word;
	ser_write16(bus, M93_SER_TVEXT, word);
	if (relays)
		wait_ms(delay, arg, FE_SETTLE_MS);
	return relays ? 3 : 0;
}

/* 6.7.0 ROM 0xEFE34: the coupling code, bits 6..3 of a path byte, by TRIG_COUPLING; second row with BWL */
static const uint8_t trig_coupling[2][TCPL_HF + 1] = {
	{ 0x01, 0x03, 0x05, 0x04, 0x03 },
	{ 0x08, 0x0a, 0x0c, 0x04, 0x03 },
};

int m93xx_trig_edge(struct bus *bus, struct m93xx_regs *r, int ch, bool falling, int coupling, uint16_t level,
    m93xx_delay_fn delay, void *arg)
{
	uint16_t w;
	uint8_t a;
	int i, rv;

	if (ch < 0 || ch > 3 || coupling < TCPL_DC || coupling > TCPL_HF)
		return -EINVAL;
	for (i = 0; i < 4; i++) {
		w = (uint16_t)((r->fe[i] & ~FE_TRIG2) | (i == ch ? FE_TRIG2 : 0));
		if (w != r->fe[i] && (rv = m93xx_fe_write(bus, r, i, w, delay, arg)) < 0)
			return rv;
	}
	/* 3c7c4: coupling code, channel source, slope against the channel's sign (HF: both) */
	a = (uint8_t)(TRIG_CAL40 | trig_coupling[(r->fe[ch] & FE_BWL) != 0][coupling] << 3 | TRIG_CHANNEL);
	if (coupling == TCPL_HF)
		a |= TRIG_RISE | TRIG_FALL;
	else
		a |= falling != ((r->fe[ch] & FE_INVERT) != 0) ? TRIG_FALL : TRIG_RISE;
	if ((rv = m93xx_trig_write(bus, r, (uint16_t)(a << 8 | (r->trig & TRIG_EXT50)))) != 0)
		return rv;
	if ((rv = m93xx_tvext_write(bus, r, TVEXT_EDGE, delay, arg)) < 0)
		return rv;
	r->thr[0] = level;
	return bus_write16(bus, M93_THR_A, level) != 0 ? -EIO : 0;
}

void m93xx_fe_reset(struct m93xx_regs *r)
{
	int ch;

	for (ch = 0; ch < 4; ch++)
		r->fe[ch] = 0;
	r->trig = 0;
	r->tvext = 0;
}

unsigned m93xx_overload_action(struct bus *bus, struct m93xx_regs *r, unsigned mask, m93xx_delay_fn delay,
    void *arg)
{
	unsigned done = 0;
	int ch;

	/* 3d3a8: the channel's coupling becomes 2 (DC 1 Mohm), then the front ends are applied again */
	for (ch = 0; ch < 4; ch++) {
		if ((mask & (1u << ch)) == 0)
			continue;
		if (m93xx_fe_write(bus, r, ch, (uint16_t)((r->fe[ch] & ~FE_COUPLING_MASK) | 0x8002), delay, arg) >= 0)
			done |= 1u << ch;
	}
	/* external trigger: the hardware already dropped RL5001; keep TRAC50 off from now on */
	if ((mask & (1u << M93_OVL_EXT)) && (r->trig & TRIG_EXT50)) {
		m93xx_trig_write(bus, r, r->trig & ~TRIG_EXT50);
		done |= 1u << M93_OVL_EXT;
	}
	return done;
}
