/*
 * The LC584 as the screen and the tools set it: inputs, zeros, probes, time base, trigger, CAL BNC, calibration data.
 */
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <rtems.h>
#include <rtems/counter.h>
#include <rtems/thread.h>

#include "app.h"
#include "net.h"
#include "ui.h"

/* the LC584 acquisition board (lc584 init) */
struct lc584_regs lregs;
bool lc584_ready;
struct app_probes probes;

struct app_probus pb[4];
#define PROBUS_TRIES	10

struct app_zero zc;
#define ZERO_QUIET_NS	500000000u		/* not while a V/div knob turns */
/* an input with nothing on it needs this long after the clamp, a driven one no time (docs/12 §11.42) */
#define ZERO_HOLD_DC_MS	100u
#define ZERO_HOLD_AC_MS	150u

/* the offset DAC codes of a division at an input's V/div; 0: not known */
static float l584_zero_codes(unsigned k)
{
	static struct {
		float vdiv, codes;
		int cpl;
	} at[4];
	struct lc584_vcal v;
	int range;

	if (at[k].vdiv != lregs.vdiv[k] || at[k].cpl != (int)lregs.cpl[k]) {
		at[k].vdiv = lregs.vdiv[k];
		at[k].cpl = (int)lregs.cpl[k];
		at[k].codes = lc584_var_point(&lregs, (int)k, (double)lregs.vdiv[k], lregs.cpl[k], &range, &v) == 0 ? v.per_div : 0;
	}
	return at[k].codes;
}

double uptime_s(void)
{
	return (double)rtems_clock_get_uptime_nanoseconds() * 1e-9;
}

/*
 * The inputs' zeros again (lc584_zero_run): once an input has its V/div, on each path it is switched to, then as lc584_zero_plan has
 * it. Some 0.1 s, in which nothing is acquired. The caller has the lock.
 */
static unsigned l584_zero_due(void)
{
	const double now = uptime_s();
	unsigned k, in = 0, first = 0;
	bool due = false;

	if (!lc584_ready || !(probes.temp != 0))
		return 0;
	for (k = 0; k < 4; k++) {
		const unsigned p = lregs.fe[k] & LFE_HZ ? 0 : 1;
		struct lc584_zero_plan *z = &zc.plan[k][p];

		if (!(lregs.inputs & ~zc.raw & (1u << k)) || !(lregs.vdiv[k] > 0) || (p == 1 && !(lregs.lz[k].att[0] > 0)))
			continue;
		in |= 1u << k;
		if (!lregs.zset[k][p])
			z->set = false;			/* new tables */
		if (!lc584_zero_due(z, now, probes.temp, l584_zero_codes(k)))
			continue;
		if (z->set)
			due = true;
		else
			first |= 1u << k;
	}
	return due ? in : first;
}

/* no acquisitions for the next ms: an input settles, perhaps another one still longer */
static void l584_hold(unsigned ms)
{
	const uint64_t until = rtems_clock_get_uptime_nanoseconds() + ms * 1000000ull;

	if (ms > 0 && until > zc.hold_ns)
		zc.hold_ns = until;
}

static int l584_zero(unsigned inputs)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	unsigned k, done, hold = 0;
	int rv;

	rv = lc584_zero_run(&bus, &lregs, inputs, delay_ms, NULL, &done);
	if (rv == -ENODATA)
		return rv;
	for (k = 0; k < 4; k++) {
		const unsigned p = lregs.fe[k] & LFE_HZ ? 0 : 1;

		if (!(inputs & (1u << k)))
			continue;
		lc584_zero_took(&zc.plan[k][p], (double)t0 * 1e-9, probes.temp, done & (1u << k), lregs.zshift[k][p]);
		if (p == 0 && hold < ZERO_HOLD_AC_MS)
			hold = lregs.cpl[k] == CPL_AC1M ? ZERO_HOLD_AC_MS : ZERO_HOLD_DC_MS;
	}
	l584_hold(hold);
	zc.runs++;
	zc.fails += rv != 0;
	zc.rv = rv;
	zc.ms = (unsigned)((rtems_clock_get_uptime_nanoseconds() - t0) / 1000000u);
	return rv;
}

/* waits until the inputs have settled, without the lock, which the caller has: how long, for its own clock */
uint64_t l584_zero_hold(void)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds();

	if (t0 >= zc.hold_ns)
		return 0;
	while (rtems_clock_get_uptime_nanoseconds() < zc.hold_ns) {
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(5));
		rtems_recursive_mutex_lock(&cmd_lock);
	}
	return rtems_clock_get_uptime_nanoseconds() - t0;
}

static void l584_zero_check(void)
{
	const unsigned in = zc.off ? 0 : l584_zero_due();

	if (in != 0)
		l584_zero(in);
}

/* before a sequence or roll, which has no time for it once it runs */
void l584_zero_before(void)
{
	l584_zero_check();
	while (rtems_clock_get_uptime_nanoseconds() < zc.hold_ns)
		delay_ms(NULL, 5);		/* with the lock: nobody changes what the caller has checked */
}

static void l584_zero_watch(void)
{
	static unsigned waits;

	if (zc.off || !l584_acq_free() || rtems_clock_get_uptime_nanoseconds() - zc.set_ns < ZERO_QUIET_NS || l584_zero_due() == 0) {
		waits = 0;
		return;
	}
	if (++waits > 30)
		rtems_recursive_mutex_lock(&cmd_lock);
	else if (rtems_recursive_mutex_try_lock(&cmd_lock) != 0)
		return;
	waits = 0;
	if (l584_acq_free())
		l584_zero_check();
	rtems_recursive_mutex_unlock(&cmd_lock);
}

/*
 * zero584 [now | auto on|off | clear]: the inputs' zeros by the scope itself; now does it at once, clear goes back to the calibration
 * tables' zeros (from each input's next vert) and stops the automatic runs, for the tools that measure those tables.
 */
int cmd_zero584(int argc, char **argv)
{
	const double now = uptime_s();
	int rv = 0;
	unsigned k, p;

	/* the setting is taken with any scope: the screen sends it whatever it is on */
	if (argc == 3 && strcmp(argv[1], "auto") == 0 && (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0)) {
		zc.off = strcmp(argv[2], "off") == 0;
		return 0;
	}
	if (!lc584_ready) {
		printf("zero584: after lc584 init\n");
		return 1;
	}
	if (argc == 2 && strcmp(argv[1], "now") == 0) {
		if (!l584_acq_free())
			printf("zero584: a sequence or roll is running\n");
		else
			rv = l584_zero(0xf & ~zc.raw);
		if (rv != 0 || !l584_acq_free()) {
			if (rv != 0)
				printf("zero584: %s\n", rv == -ENODATA ? "no input with a V/div and VAR data" :
				    rv == -ERANGE ? "an input's zero was not found" : "bus error");
			return 1;
		}
	} else if (argc == 2 && strcmp(argv[1], "clear") == 0) {
		zc.off = true;
		lc584_zero_clear(&lregs);
		memset(zc.plan, 0, sizeof(zc.plan));
	} else if (argc != 1) {
		printf("usage: zero584 [now | auto on|off | clear]\n");
		return 1;
	}
	printf("zero584: automatic %s, %u runs, %u failed, the last %u ms; board %.1f C\n", zc.off ? "off" : "on", zc.runs, zc.fails, zc.ms,
	    (double)probes.temp);
	for (k = 0; k < 4; k++) {
		printf("ch%u:", k + 1);
		for (p = 0; p < 2; p++)
			if (lregs.zset[k][p])
				printf(" %s %+.1f codes, %.1f C, %lu s ago%s", p == 0 ? "1 Mohm" : "50 ohm and grounded",
				    (double)lregs.zshift[k][p], (double)zc.plan[k][p].temp,
				    (unsigned long)fmax(now - zc.plan[k][p].try_s, 0), p == 0 && lregs.zset[k][1] ? ";" : "");
		p = lregs.fe[k] & LFE_HZ ? 0 : 1;
		if (!lregs.zset[k][0] && !lregs.zset[k][1])
			printf(" the table's\n");
		else if (!lregs.zset[k][p])
			printf("\n");
		else
			printf("; %.2f codes a minute, again after %.0f s\n", 60 * (double)zc.plan[k][p].rate,
			    lc584_zero_wait(&zc.plan[k][p], l584_zero_codes(k)));
	}
	return 0;
}

/* a line for each input with a ProBus probe: probe <n> <name> <serial> <x> <highest V/div at the BNC> <dc|dc,ac> <offset> <its limit, V at the tip>;
 * probe <n> <name or -> for one that cannot be set */
int cmd_probe584(int argc, char **argv)
{
	unsigned k, i;

	if (argc == 2 && strcmp(argv[1], "again") == 0) {
		for (k = 0; k < 4; k++) {
			pb[k].done = pb[k].done && probes.code[k] != LPR_BUS;
			pb[k].tries = 0;
			pb[k].p.set = false;
		}
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "rom") == 0 && argv[2][0] >= '1' && argv[2][0] <= '4' && argv[2][1] == 0) {
		k = (unsigned)(argv[2][0] - '1');
		for (i = 0; pb[k].done && i < PROBUS_ROM; i++)
			printf("%02x%s", pb[k].rom[i], i % 16 == 15 ? "\n" : " ");
		return pb[k].done ? 0 : 1;
	}
	if (argc != 1) {
		printf("usage: probe584 [again | rom <1..4>]\n");
		return 1;
	}
	for (k = 0; k < 4; k++) {
		const struct probus *p = &pb[k].p;

		if (pb[k].done && p->on)
			printf("probe %u %s %s %g %g %s %.4f %g\n", k + 1, p->name, p->serial[0] != 0 ? p->serial : "-", (double)p->atten,
			    (double)p->vdiv_max, p->has_ac ? "dc,ac" : "dc", (double)(p->volts * p->atten),
			    (double)((p->hi < -p->lo ? p->hi : -p->lo) * p->atten));
		else if (pb[k].done)
			printf("probe %u %s\n", k + 1, p->name[0] != 0 ? p->name : "-");
	}
	return 0;
}

static void l584_delay_us(unsigned us);

/* the highest V/div with a FET probe */
static double l584_probe_vdiv(const struct probus *p)
{
	return p->vdiv_max > 0 && (double)p->vdiv_max < LC584_VDIV_MAX_50 ? (double)p->vdiv_max : LC584_VDIV_MAX_50;
}

/*
 * lc584_vert_var() with the probe that is on the input: a FET probe has the coupling and the offset, the input is at
 * 50 ohm with none. Grounded is the input's own. The caller has the lock. After a relay moved nothing is acquired until it
 * is quiet: the way of the trace to its new place would trigger.
 */
static int l584_vert(int k, double vdiv, enum m93xx_coupling cpl, float off, uint32_t bwl)
{
	const uint32_t was = lregs.fe[k];
	struct probus *p = &pb[k].p;
	int rv, ms;

	if (p->on) {	/* also what then fails: a probe being pulled off gets no answer, and the input has it afterwards */
		if (vdiv > l584_probe_vdiv(p) * 1.0001) {	/* the screen's first vert comes before it knows the probe */
			vdiv = l584_probe_vdiv(p);
			printf("ch%d: the %s goes up to %g V/div, set to that\n", k + 1, p->name, vdiv);
		}
		pb[k].known = true;
		pb[k].cpl = (uint8_t)cpl;
		pb[k].vdiv = vdiv;
		pb[k].off = off;
		pb[k].bwl = bwl;
	}
	if (!p->on || cpl == CPL_GND) {
		rv = lc584_vert_var(&bus, &lregs, k, vdiv, cpl, off, bwl, delay_ms, NULL);
	} else {
		ms = probus_set(&bus, k, p, cpl == CPL_AC1M && p->has_ac, off * vdiv, l584_delay_us);
		if (ms < 0) {
			printf("ch%d: the probe does not answer (%d)\n", k + 1, ms);
			return ms;
		}
		rv = lc584_vert_var(&bus, &lregs, k, vdiv, CPL_DC50, (float)((double)p->own / vdiv), bwl, delay_ms, NULL);
		l584_hold((unsigned)ms);
	}
	if (((was ^ lregs.fe[k]) & LFE_RELAYS) != 0)
		l584_hold(LFE_RELAY_MS);
	if (rv >= 0) {
		pb[k].known = true;
		pb[k].cpl = (uint8_t)cpl;
		pb[k].vdiv = vdiv;
		pb[k].off = off;
		pb[k].bwl = bwl;
	}
	return rv;
}

/* a probe on input k was put on, or taken off: with the lock, and no sequence or roll */
static void l584_probe_new(int k)
{
	const bool on = pb[k].p.on;
	enum m93xx_coupling cpl = (enum m93xx_coupling)pb[k].cpl;
	int rv;

	if (probes.code[k] != LPR_BUS) {
		pb[k].done = false;
		pb[k].tries = 0;
		memset(&pb[k].p, 0, sizeof(pb[k].p));
		if (!on)
			return;
		printf("ch%d: probe removed\n", k + 1);
	} else {
		rv = probus_read(&bus, k, pb[k].rom, l584_delay_us);
		if (rv == 0)
			rv = probus_parse(pb[k].rom, &pb[k].p);
		/* the contacts may still bounce */
		if (rv != 0 && rv != -ENOTSUP && ++pb[k].tries < PROBUS_TRIES)
			return;
		pb[k].done = true;
		if (!pb[k].p.on) {
			printf("ch%d: %s\n", k + 1, rv == -ENOTSUP ? pb[k].p.name : "the probe's EEPROM cannot be read");
			return;
		}
		printf("ch%d: probe %s, x%g\n", k + 1, pb[k].p.name, (double)pb[k].p.atten);
		if (cpl == CPL_DC50)
			cpl = CPL_DC1M;
	}
	/* not one that lc584 fe, gain or offset has set by hand */
	if (pb[k].known && !(zc.raw & (1u << k)))
		l584_vert(k, pb[k].vdiv, cpl, pb[k].off, pb[k].bwl);
	else if (pb[k].p.on)
		probus_set(&bus, k, &pb[k].p, false, 0, l584_delay_us);
}

/*
 * The LC584 every 30 ms: the overload of the inputs on 50 ohm, EXT's too, and twice a second the ADC0858 with the probes' rings
 * (about 1 ms), but not into a sequence. It waits up to a second for a moment when nobody has the bus.
 */
void lc_watch(void)
{
	static unsigned since, dead;
	unsigned hit, k, on = lregs.ext.ohm50;
	uint8_t v[8], c;

	for (k = 0; k < 4; k++)
		on |= lregs.fe[k] & LFE_LZ;
	if (on != 0) {
		rtems_recursive_mutex_lock(&cmd_lock);
		hit = lc584_overload_poll(&bus, &lregs);
		if (hit != 0)
			lc584_overload_ground(&bus, &lregs, hit, delay_ms, NULL);
		rtems_recursive_mutex_unlock(&cmd_lock);
		for (k = 0; k < 4; k++)
			if (hit & (1u << k))
				printf("OVERLOAD on ch%u: grounded\n", k + 1);
		if (hit & LC584_OVL_EXT)
			printf("OVERLOAD on EXT: 1 Mohm\n");
	}
	l584_zero_watch();
	if (++since < (dead < 3 ? 16 : 330) || l584_seq_runs())
		return;
	if (since > (dead < 3 ? 50 : 364))
		rtems_recursive_mutex_lock(&cmd_lock);
	else if (rtems_recursive_mutex_try_lock(&cmd_lock) != 0)
		return;
	since = 0;
	if (lc584_ready) {
		probes.scans++;
		if (m93xx_wdadc_scan(&bus, LC584_SER_WINDOW, v) != 0) {
			probes.fails++;
			if (++dead == 3)
				probes.known = false;
		} else {
			dead = 0;
			memcpy(probes.raw, v, sizeof(v));
			for (k = 0; k < 4; k++) {
				c = (uint8_t)lc584_probe_code(v[k]);
				if (c == probes.last[k])
					probes.code[k] = c;
				probes.last[k] = c;
			}
			probes.known = probes.scans > 1;
			for (k = 0; k < 4 && l584_acq_free(); k++)
				if ((probes.code[k] == LPR_BUS) != pb[k].done)
					l584_probe_new((int)k);
			if (v[7] > 0 && v[7] < 255) {
				const float t = (float)ntc_temp(v[7]);

				probes.temp = probes.temp != 0 ? probes.temp + (t - probes.temp) / 16 : t;
			}
		}
	}
	rtems_recursive_mutex_unlock(&cmd_lock);
}

/* vcal [ch|all] [range|all] [settle ms]: vertical calibration (m93xx_vcal_run), then the channel's range again */
/* vert <1..4|all> <V/div> [dc|ac] [offset div]: a calibrated range at 1 Mohm (9304: fe; 937x: m937x_vert_set) */
/*
 * vert on the LC584 (docs/12 §11.14): the gain calibration's table (vcal584, cal load) for its 1-2-5 values, and any
 * other V/div from 2 mV to 10 V through VAR (lc584_vert_var, vvar584; "0.62" or "620m"); dc50 up to 1 V, from the data of
 * lz584, as gnd, which keeps the BNC on 1 Mohm. A fifth argument sets the
 * bandwidth limit; without it the limit stays.
 */
int vert_lc584(int argc, char **argv, double vdiv, double off)
{
	static const struct { const char *arg, *name; enum m93xx_coupling cpl; } cpls[] = {
		{ "dc", "DC", CPL_DC1M }, { "ac", "AC", CPL_AC1M }, { "gnd", "Grounded", CPL_GND }, { "dc50", "DC 50 ohm", CPL_DC50 },
	};
	static const char *const names[] = { "full", "200m", "25m" };
	static const uint32_t bits[] = { 0, LFE_BWL_200M, LFE_BWL_25M };
	int k, k0, k1, b, c, rv = 0;
	uint32_t bwl;

	for (c = 0; argc > 3 && c < 4 && strcmp(argv[3], cpls[c].arg) != 0; c++)
		;
	for (b = 0; argc > 5 && b < 3 && strcmp(argv[5], names[b]) != 0; b++)
		;
	k0 = k1 = (int)strtol(argv[1], NULL, 10) - 1;
	if (strcmp(argv[1], "all") == 0) {
		k0 = 0;
		k1 = 3;
	}
	if (!lc584_ready || b == 3 || c == 4 || k0 < 0 || k1 > 3 || !(vdiv >= LC584_VDIV_MIN * 0.9999 &&
	    vdiv <= (cpls[c].cpl == CPL_DC50 ? LC584_VDIV_MAX_50 : LC584_VDIV_MAX) * 1.0001)) {
		printf("usage: vert <1..4|all> <V/div 2m..10, dc50 ..1> [dc|ac|gnd|dc50] [offset div] [full|200m|25m] (after lc584 init)\n");
		return 1;
	}
	zc.set_ns = rtems_clock_get_uptime_nanoseconds();
	for (k = k0; k <= k1 && rv >= 0; k++) {
		bwl = argc > 5 ? bits[b] : lregs.fe[k] & (LFE_BWL_200M | LFE_BWL_25M);
		rv = l584_vert(k, vdiv, cpls[c].cpl, (float)off, bwl);
		if (rv == 0)
			zc.raw &= (uint8_t)~(1u << k);
		if (rv == -ENODATA)
			printf("ch%d: %s V/div %s not calibrated (vcal584, vvar584, lz584, or cal load)\n", k + 1, argv[2],
			    cpls[c].name);
		else if (rv < 0)
			printf("ch%d: error %d\n", k + 1, rv);
		else
			printf("ch%d: %s/div %s %s, offset %+.2f div: front end %06x, gain %04x offset %04x\n", k + 1,
			    argv[2], cpls[c].name, names[bwl & LFE_BWL_25M ? 2 : bwl ? 1 : 0],
			    (double)lregs.offset_div[k], (unsigned)lregs.fe[k], lregs.gain[k], lregs.offset[k]);
	}
	return rv < 0;
}

/*
 * The record in the buffer memory, in ADC counts. The four ADCs of a channel take turns, so the mean is also
 * given for every fourth sample; which ADC comes first depends on where the record starts.
 */
static int lc584_print(const struct lc584_acq_info *ai, uint32_t n, bool dump)
{
	static uint16_t buf[256];
	double sum[4];
	uint32_t k, i, cnt;
	int ch, v, lo, hi;

	for (ch = 0; ch < 4; ch++) {
		sum[0] = sum[1] = sum[2] = sum[3] = 0;
		lo = 127;
		hi = -128;
		if (dump)
			printf("ch%d:", ch + 1);
		for (k = 0; k < n; k += cnt) {
			cnt = n - k < 256 ? n - k : 256;
			if (lc584_buf_read(&bus, ch, k, buf, cnt) != 0) {
				printf("ch%d: BERR\n", ch + 1);
				return 1;
			}
			for (i = 0; i < cnt; i++) {
				v = (int8_t)(buf[i] >> 8);
				sum[(k + i) % 4] += v;
				lo = v < lo ? v : lo;
				hi = v > hi ? v : hi;
				if (dump && k + i < 32)
					printf(" %d", v);
			}
		}
		if (dump)
			printf("\n");
		printf("ch%d: %d..%d (MNX427 %d..%d), mean %.2f, every fourth %.2f %.2f %.2f %.2f\n", ch + 1, lo, hi,
		    ai->min[ch], ai->max[ch], (sum[0] + sum[1] + sum[2] + sum[3]) / n, sum[0] / ((n + 3) / 4),
		    sum[1] / ((n + 2) / 4), sum[2] / ((n + 1) / 4), sum[3] / (n / 4));
	}
	return 0;
}

static void lc584_fe_print(void)
{
	int k;

	for (k = 0; k < 4; k++)
		printf("front end %d (record ch%d): %06x%s\n", k, LC584_FE_REC(k) + 1, (unsigned)lregs.fe[k],
		    lregs.fe[k] & LFE_CLAMP ? ", clamped" : "");
	printf("calibrator latch: %02x\n", lregs.calosc);
}

/* a code from the command line; one that is too long stays out of range */
static uint16_t code16(uint32_t v)
{
	return v > 0xffff ? 0xffff : (uint16_t)v;
}

/*
 * Front ends, trims and calibrator (docs/12 §11.4), codes in hex. A front-end frame is counted 0..3 as on the bus,
 * a digitizer as the record channel it fills. -EINVAL for a line that is not one of these or is out of range.
 */
static int lc584_set(int argc, char **argv)
{
	static const uint32_t dacs[3] = { LC584_SER_DAC(0), LC584_SER_DAC(2), LC584_SER_DAC_E };
	const char *what = argv[1];
	uint16_t gain[4], offset[4];
	uint32_t v[9] = { 0 };
	char *end;
	int i, k, rv;

	for (i = 2; i < argc && i < 11; i++)
		v[i - 2] = hex(argv[i]);
	k = v[0] < 4 ? (int)v[0] : -1;
	if (strcmp(what, "cal") == 0 && argc == 3) {
		if (strcmp(argv[2], "off") == 0) {
			v[0] = 0;
		} else {
			v[0] = (uint32_t)strtoul(argv[2], &end, 10);
			if (*end != 0 || v[0] == 0)
				return -EINVAL;
		}
		rv = lc584_cal(&bus, &lregs, v[0], delay_ms, NULL);
		if (rv == 0 && v[0] != 0)
			printf("cal: %u Hz, tuning word %08x\n", (unsigned)v[0], (unsigned)lc584_nco_word(v[0]));
		return rv;
	}
	if (strcmp(what, "calosc") == 0 && argc == 3 && v[0] <= 0xff)
		return lc584_calosc(&bus, &lregs, (uint8_t)v[0]);
	if (strcmp(what, "fe") == 0 && argc == 4 && k >= 0) {
		if (strcmp(argv[3], "normal") == 0) {
			v[1] = LFE_NORMAL(k);
		} else if (strcmp(argv[3], "cal") == 0) {
			v[1] = LFE_CAL(k);
		} else {
			/* a word switches relays: nothing that is not a number */
			v[1] = (uint32_t)strtoul(argv[3], &end, 16);
			if (*end != 0 || end == argv[3])
				return -EINVAL;
		}
		zc.raw |= (uint8_t)(1u << k);
		return lc584_fe_set(&bus, &lregs, k, v[1], delay_ms, NULL);
	}
	if ((strcmp(what, "gain") == 0 || strcmp(what, "offset") == 0) && argc == 4 && k >= 0 && k < 4) {
		zc.raw |= (uint8_t)(1u << k);
		return lc584_dac(&bus, LC584_SER_DAC(k), what[0] == 'g' ? LDAC_GAIN(k) : LDAC_OFFSET(k), code16(v[1]));
	}
	if (strcmp(what, "dac") == 0 && argc == 5 && v[0] < 3)
		return lc584_dac(&bus, dacs[v[0]], v[1], code16(v[2]));
	if (strcmp(what, "trim") == 0 && (argc == 5 || argc == 11)) {
		struct lc584_trim *t = v[0] >= 1 && v[0] <= 4 ? &lregs.trim[v[0] - 1] : NULL;
		int rv;

		for (i = 0; i < 4; i++) {
			gain[i] = code16(v[argc == 5 ? 1 : 1 + 2 * i]);
			offset[i] = code16(v[argc == 5 ? 2 : 2 + 2 * i]);
		}
		rv = lc584_di_trim(&bus, (int)v[0] - 1, gain, offset);
		if (rv == 0 && t != NULL) {		/* what cal save keeps */
			memcpy(t->gain, gain, sizeof(gain));
			memcpy(t->offset, offset, sizeof(offset));
			t->valid = true;
		}
		return rv;
	}
	if (strcmp(what, "delay") == 0 && argc == 5 && v[1] < 4 && v[2] <= 0xff)
		return lc584_di_delay(&bus, (int)v[0] - 1, (int)v[1], (uint8_t)v[2]);
	return -EINVAL;
}

struct app_trace l584 = { .rec = 1072, .upper = 2 * LC584_COUNTS_PER_DIV, .cpl = LTC_DC, .stride = true };

/* the edge trigger's slope as wave_hdr.trig_slope has it */
static uint8_t l584_slope(void)
{
	return l584.window > 0 && l584.hw && lregs.smart.type == LSM_EDGE ? WAVE_SLOPE_WINDOW : l584.falling;
}

/* the trigger part of a frame header; src: the source the frame was taken with */
void l584_trig_hdr(struct wave_hdr *h, int src)
{
	h->trig_src = (uint8_t)(src + 1);
	h->trig_slope = l584_slope();
	h->trig_level_div = src < 4 ? l584.level / LC584_COUNTS_PER_DIV : NAN;
}

/* lc584_init(), and what the wave port and the card add to it; log NULL: only what went wrong. Its result. */
int l584_init(model_log_fn log)
{
	/* the MAM type shows after _RESET only: a second init keeps what the first one read */
	const uint8_t mam_st = lregs.mam_st;
	int ch, rv;

	l584_bg_stop();
	/* init writes the front-end frames as after _RESET: a clamped one goes back in three frames first */
	for (ch = 0; lc584_ready && ch < 4; ch++)
		if (lregs.fe[ch] & LFE_CLAMP)
			lc584_fe_set(&bus, &lregs, ch, LFE_NORMAL(ch), delay_ms, NULL);
	rv = lc584_init(&bus, &mi, &lregs, delay_ms, NULL, log, NULL);
	lregs.mam_st |= mam_st & MAM_ST_256K;
	lc584_ready = rv == 0 || rv == -EIO;
	if (log != NULL || rv != 0)
		printf("lc584 init: %s\n", rv == 0 ? "done" : rv == -EIO ? "done, with failed steps" :
		    "no LC584 acquisition board");
	zc.raw = 0;
	memset(zc.plan, 0, sizeof(zc.plan));
	memset(pb, 0, sizeof(pb));	/* the probes again, by the next scan */
	l584.rec = 1072;		/* lc584_init: 100 MS/s */
	l584.ris = 0;
	l584.std_tried = false;
	l584.post = 0;
	memset(lregs.trim, 0, sizeof(lregs.trim));	/* and the trims mid-scale */
	if (lc584_ready && cal_file(false, true) == 0 && lc584_trims_apply(&bus, &lregs) != 0)
		printf("lc584 init: an ADC trim of the file is out of range\n");
	l584.hw = lc584_ready && l584_trig_apply() == 0;	/* init leaves no trigger set */
	if (lc584_ready && !l584.hw)
		printf("lc584 init: the hardware trigger failed, software trigger\n");
	return rv;
}

/*
 * LC584 9614-3 board (docs/12 §11.2):
 *   lc584 init			set-up of docs/04 §6: chips idle, 4 channels, front ends 1 Mohm DC
 *   lc584 seam	the MAM registers where the ring changes chips
 *   lc584 acq [n] [dump]	n samples per channel at the tb584 rate, stopped by hand after 30 ms (decimal)
 *   lc584 buf <ch 1..4> [first word] [n words], hex
 *   lc584 rec <ch 1..4> <first> <points> <decim>	the record decimated, by blocks and with stride (decimal)
 *   lc584 cal <Hz>|off		the calibration square wave into all four channels (decimal, up to 31250000)
 *   lc584 fe [...]		front-end frames, and the other lines of lc584_set()
 */
int cmd_lc584(int argc, char **argv)
{
	static uint16_t buf[256];
	struct lc584_acq_info ai;
	uint32_t first;
	unsigned n, i;
	int ch, rv;

	if (!need_bus())
		return 1;
	if (argc == 2 && strcmp(argv[1], "init") == 0)
		return l584_init(log_printf) != 0;
	if (argc == 2 && strcmp(argv[1], "seam") == 0)
		return l584_seam();
	if (argc >= 2 && strcmp(argv[1], "acq") == 0) {
		n = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 10000;
		if (!lc584_ready || n < LC584_ACQ_MIN || n > lc584_acq_max(&lregs)) {
			printf("acq: after lc584 init; n %u..%u\n", LC584_ACQ_MIN, LC584_ACQ_MAX);
			return 1;
		}
		l584_bg_stop();
		rv = lc584_acq(&bus, &lregs, n, 0, delay_ms, NULL, &ai);
		if (rv != 0) {
			printf("acq: %s\n", rv == -ERANGE ? "stop block outside the ring" :
			    rv == -ETIMEDOUT ? "the MTC428 stays busy" : "BERR");
			return 1;
		}
		printf("%u samples of %.2f ns, trigger point at %u: MTB411 %02x, ring %u blocks, stop %u, read from "
		    "%u, skip %u\n", n, lc584_period_ps(&lregs) / 1000.0, (unsigned)(lregs.delay * lregs.comb), ai.mtb_st,
		    lregs.seglen, ai.stop, ai.rs, ai.skip);
		return lc584_print(&ai, n, argc > 3 && strcmp(argv[3], "dump") == 0);
	}
	if (argc == 6 && strcmp(argv[1], "rec") == 0) {
		l584_bg_stop();
		return lc584_rec_check((int)strtol(argv[2], NULL, 10) - 1, (uint32_t)strtoul(argv[3], NULL, 10),
		    (unsigned)strtoul(argv[4], NULL, 10), (unsigned)strtoul(argv[5], NULL, 10));
	}
	if (argc >= 3 && strcmp(argv[1], "buf") == 0) {
		l584_bg_stop();
		ch = (int)hex(argv[2]) - 1;
		first = argc > 3 ? hex(argv[3]) : 0;
		n = argc > 4 ? hex(argv[4]) : 0x20;
		if (n == 0 || n > sizeof(buf) / sizeof(buf[0]) || lc584_buf_read(&bus, ch, first, buf, n) != 0) {
			printf("buf: ch 1..4, first + n within the channel, n <= %x; BERR?\n",
			    (unsigned)(sizeof(buf) / sizeof(buf[0])));
			return 1;
		}
		for (i = 0; i < n; i++)
			printf("%s%04x", i % 16 == 0 ? (i ? "\n" : "") : " ", buf[i]);
		printf("\n");
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "fe") == 0 && lc584_ready) {
		lc584_fe_print();
		return 0;
	}
	if (argc >= 3 && lc584_ready) {
		rv = lc584_set(argc, argv);
		if (rv == 0) {
			printf("lc584 %s: done\n", argv[1]);
			return 0;
		}
		if (rv == -EIO) {
			printf("lc584 %s: BERR\n", argv[1]);
			return 1;
		}
	}
	printf("usage: lc584 init | acq [n] [dump] | buf <1..4> [first] [n] | rec <1..4> <first> <points> <decim>\n"
	    "  lc584 seam: the MAM chips' registers where a 2 M ring goes from chip a to chip b and back (3 s)\n"
	    "after init, codes in hex, front-end frame 0..3 = record ch 1, 3, 2, 4:\n"
	    "  lc584 cal <Hz>|off | calosc <byte, bit 0 clear>\n"
	    "  lc584 fe [<0..3> normal|cal|<word, bit 8 clear>]\n"
	    "  lc584 gain|offset <0..3> <code 0..3fff> | dac <0 A/B, 1 C/D, 2 E> <1..8> <code>\n"
	    "  lc584 trim <ch 1..4> <gain> <offset> (or gain, offset of ADC a, b, c, d; 0..3ff)\n"
	    "  lc584 delay <ch 1..4> <ADC 0..3> <00..ff>\n");
	return 1;
}

/* the acquired inputs as tb584 takes them */
static const char *l584_inputs(void)
{
	static char t[5];
	unsigned k, n = 0;

	for (k = 0; k < 4; k++)
		if (lregs.inputs & (1u << k))
			t[n++] = (char)('1' + k);
	t[n] = 0;
	return t;
}

/*
 * tb584 <sample ns> <points>: the LC584's sample period for the wave port. The hardware runs at the longest of its
 * periods that divides the one asked for (lc584_rate_best) and is no longer than 10 ns or, if longer, than a record
 * of L584_REC_TARGET samples allows: at 100 points a division 100 MS/s up to 10 us/div, then 50 MS/s at 20 us/div,
 * 20 MS/s at 50 us/div, 1 MS/s at 1 ms/div, as on an LC584 with a 10 k record. The record is points samples of the
 * period asked for, so every decim-th sample of the hardware's. Decimal numbers.
 *
 * tb584 <sample ns> <samples> exact [<post>]: that sample period itself, a record of that many samples, and the
 * record starting post samples after the trigger (the scope screen's "record up to" picks the rate, docs/20 §7).
 * With inputs 1234 ris: RIS, a period of 500 ps divided by 2 .. 25, put together from many triggers.
 */
int cmd_tb584(int argc, char **argv)
{
	const bool ris = argc == 7 && strcmp(argv[6], "ris") == 0;
	const bool exact = argc >= 4 && (argc <= 6 || ris) && strcmp(argv[3], "exact") == 0;
	unsigned bins = 0;
	unsigned in = 0xf;
	uint32_t rec_max;
	const unsigned long long post = argc >= 5 ? strtoull(argv[4], NULL, 10) : 0;
	double ns = argc == 3 || exact ? strtod(argv[1], NULL) : 0;
	unsigned long pts = argc == 3 || exact ? strtoul(argv[2], NULL, 10) : 0;
	uint64_t rec, ps, max_ps;
	uint32_t n;

	if (argc == 3 && strcmp(argv[1], "stride") == 0 && (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0))
		l584.stride = strcmp(argv[2], "on") == 0;
	if ((argc == 1 || strcmp(argv[1], "stride") == 0) && lc584_ready) {
		printf("tb584: %.3f ns per sample, record %u samples, inputs %s, decimated reads %s\n",
		    lc584_period_ps(&lregs) / 1000.0, (unsigned)l584.rec, l584_inputs(), l584.stride ? "with stride" : "by blocks");
		return 0;
	}
	if (argc == 6 || ris) {
		const char *p = argv[5];

		for (in = 0; *p >= '1' && *p <= '4'; p++)
			in |= 1u << (*p - '1');
		if (*p != 0)
			in = 0;
	}
	if (ris) {
		bins = ns > 0 ? (unsigned)(0.5 / ns + 0.5) : 0;
		if (bins < 2 || bins > LC584_RIS_BINS || fabs(ns * bins - 0.5) > 1e-6 || in != 0xf)
			in = 0;
		else
			ns = 0.5;		/* what the hardware does; pts and post are in steps */
	}
	/* what the channel use allows */
	n = in == 0xf ? 1 : __builtin_popcount(in) == 2 ? 2 : __builtin_popcount(in) == 1 ? 4 : 0;
	rec_max = (lregs.mam_st & MAM_ST_256K ? LC584_ACQ_MAX : LC584_ACQ_MAX_32K) * (n != 0 ? n : 1) - L584_SEARCH_MIN - 4;
	if (!lc584_ready || n == 0 || !(ns >= 0.125 && ns <= 1e8) || pts < 16 || pts > rec_max || post > LC584_POST_MAX ||
	    post * ns > 1e14) {
		printf("usage: tb584 [<sample ns> <points> | <sample ns> <samples> exact [<post> [<inputs> [ris]]] | stride on|off]\n"
		    "(after lc584 init; samples 16..%u; inputs 1234, or two or one of them)\n", (unsigned)rec_max);
		return 1;
	}
	ps = (uint64_t)(ns * 1000 + 0.5);
	max_ps = (ps * pts + L584_REC_TARGET - 1) / L584_REC_TARGET;
	l584_bg_stop();		/* the next roll request starts again at the new rate */
	if (lc584_use(&bus, &lregs, in, delay_ms, NULL) != 0) {
		printf("tb584: bus error\n");
		return 1;
	}
	l584.ris = bins;
	n = exact ? 0 : lc584_rate_best(&lregs, ps, max_ps > LC584_SAMPLE_PS ? max_ps : LC584_SAMPLE_PS);
	if (exact ? lc584_period_set(&lregs, ps) != 0 : n == 0 || lc584_rate_set(&lregs, n) != 0) {
		printf("tb584: no sample period of the LC584 divides %llu ps\n", (unsigned long long)ps);
		return 1;
	}
	n = lregs.div_n;
	rec = pts * (ps / lc584_period_ps(&lregs));
	l584.rec = rec < rec_max ? (uint32_t)rec : rec_max;
	l584.post = (int64_t)post;
	printf("tb584: %.3f ns per sample (divider %u%s), inputs %s, record %u samples%s\n",
	    lc584_period_ps(&lregs) / 1000.0, (unsigned)n, n >= 200 && n % 100 == 0 ? ", through the MTB411" : "",
	    l584_inputs(), (unsigned)l584.rec,
	    rec > rec_max ? ", the longest (the trace is shorter than asked for)" : "");
	if (bins != 0)
		printf("tb584: RIS, %u steps of %.0f ps to a sample\n", bins, 500.0 / bins);
	if (post != 0)
		printf("tb584: the record starts %llu samples after the trigger%s\n", post,
		    l584.hw ? "" : " (not with the software trigger)");
	return 0;
}

/* the trig584 setting to the hardware, the level by the input's line and, for an edge, its hysteresis (level584) */
int l584_trig_apply(void)
{
	const bool window = l584_slope() == WAVE_SLOPE_WINDOW;
	const int cpl = (l584.cpl == LTC_HF && lregs.smart.type != LSM_EDGE ? LTC_AC : l584.cpl) |	/* as 9.3.0 */
	    (window ? LTC_WINDOW : 0);
	const uint16_t code = lc584_two_levels(&lregs, l584.src, l584.falling, cpl,
	    (window ? l584.level - l584.window : l584.level) / LC584_COUNTS_PER_DIV,
	    (window ? l584.level + l584.window : l584.upper) / LC584_COUNTS_PER_DIV);

	return lc584_trig_set(&bus, &lregs, l584.src, l584.falling, cpl, code, delay_ms, NULL);
}

/*
 * trig584 [<1..4> <pos|neg> <level div> [dc|ac|lfrej|hfrej|hf]]: the LC584's edge trigger. In software (lc584_edge(), which
 * takes no coupling), or in hardware (DC if none is given; HF only rising, and AC with a SMART trigger):
 *   trig584 <1..4> win <level div> dc|ac|lfrej|hfrej <div>	(hardware, edge) when the signal leaves the level +- div (docs/12 §11.49)
 *   trig584 ext|ext5 pos|neg|win <level V> ...	(hardware) the external input, 1.2 V or through its divider 6 V: every level that the
 *				channels have in div is in volts; trig584 ext50 on|off: on 50 ohm
 *   trig584 line pos|neg	(hardware) the mains, an edge trigger whatever the type is (docs/12 §11.50)
 *   trig584 hw on|off		(on after lc584 init; off disconnects the trigger's sources)
 *   trig584 cpl dc|ac|lfrej|hfrej|hf, trig584 code <threshold DAC, hex>, trig584 skew <ps>	(hardware only)
 *   trig584 probe <shots> [<points>]	l584_probe()
 *   trig584 edge | width|interval [lt <ns>] [gt <ns>] | dropout gt <ns>	the SMART triggers (lc584_smart_set); slope neg: negative pulses,
 *				falling edges
 *   trig584 runt [lt <ns>] [gt <ns>], trig584 upper <div>	pulses that cross the level but not the upper one; neg: the other way
 *   trig584 slew [lt <ns>] [gt <ns>]	edges by their time from the level to the upper one; neg: from the upper one down
 *   trig584 std		the delay lines' factory curves from the board's EEPROM
 */
static void l584_log(void *arg, const char *fmt, ...)
{
	va_list ap;

	(void)arg;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static void l584_delay_us(unsigned us)
{
	rtems_counter_delay_nanoseconds(us * 1000u);
}

/* the delay lines' factory curves; with log also all of the EEPROM's bytes, 32 a line: a copy for a new chip */
static int l584_std_load(model_log_fn log)
{
	static uint8_t ee[LC584_EE_SIZE];
	unsigned i, k;
	int rv = lc584_ee_read(&bus, ee, l584_delay_us, log, NULL);

	if (log != NULL && rv != 0)
		log(NULL, "   EEPROM: error %d\n", rv);
	if (rv != 0)
		return rv;
	for (i = 0; log != NULL && i < LC584_EE_SIZE; i += 32) {
		log(NULL, "ee %03x ", i);
		for (k = 0; k < 32; k++)
			log(NULL, "%02x", ee[i + k]);
		log(NULL, "\n");
	}
	return lc584_std_parse(&lregs, ee, log, NULL);
}

/* once: without them the times are some ns off, and there are none below 100 ns */
static void l584_std_try(void)
{
	if (lregs.std_valid || l584.std_tried)
		return;
	l584.std_tried = true;
	if (l584_std_load(NULL) != 0)
		printf("trig584: no factory curves of the delay lines\n");
}

/* "1" .. "4", "ext", "ext5", "line", or -1 */
static int l584_src_of(const char *s)
{
	return s[0] >= '1' && s[0] <= '4' && s[1] == 0 ? s[0] - '1' : strcmp(s, "ext") == 0 || strcmp(s, "ext5") == 0 ? LC584_SRC_EXT :
	    strcmp(s, "line") == 0 ? LC584_SRC_LINE : -1;
}

static const char *l584_src_name(void)
{
	static const char *const names[] = { "ch1", "ch2", "ch3", "ch4", "EXT", "line" };

	return l584.src == LC584_SRC_EXT && lregs.ext.div5 ? "EXT/5" : names[l584.src];
}

int cmd_trig584(int argc, char **argv)
{
	static const char *const tests[] = { ">=", "<=", "inside", "outside", "any time" };
	static const char *const types[] = { "edge", "width", "interval", "dropout", "runt", "slew" };
	static const struct { const char *name; uint8_t cpl; } cpls[] = {
		{ "dc", LTC_DC }, { "ac", LTC_AC }, { "lfrej", LTC_LFREJ }, { "hfrej", LTC_HFREJ },
		{ "hf", LTC_HF },
	};
	const unsigned ncpl = sizeof(cpls) / sizeof(cpls[0]);
	const bool win = argc == 6 && strcmp(argv[2], "win") == 0;
	const double size = win ? strtod(argv[5], NULL) : 0;
	const int src = argc >= 3 ? l584_src_of(argv[1]) : -1;
	const bool ext = src == LC584_SRC_EXT, ext5 = ext && argv[1][3] == '5';
	const double least = ext ? 0.05 : 0.1, most = !ext ? 8 : ext5 ? 2 * (double)LC584_EXT5_MAX_V : 2 * (double)LC584_EXT_MAX_V;
	double lvl = argc >= 4 ? strtod(argv[3], NULL) * LC584_COUNTS_PER_DIV : 0;
	const bool set = src == LC584_SRC_LINE ? argc == 3 : src >= 0 && (argc == 4 || argc == 5 || win);
	unsigned i, n;
	int rv = 0;

	if (set && (win || strcmp(argv[2], "pos") == 0 || strcmp(argv[2], "neg") == 0)) {
		for (i = 0; argc >= 5 && i < ncpl && strcmp(argv[4], cpls[i].name) != 0; i++)
			;
		if (i == ncpl || (cpls[i].cpl == LTC_HF && argv[2][0] != 'p') || (win && !(l584.hw && size >= least && size <= most)) ||
		    (src > 3 && !l584.hw) || (ext && !(fabs(lvl) <= most / 2 * 1.001 * LC584_COUNTS_PER_DIV)))
			goto usage;
		if (ext) {
			l584_std_try();
			lregs.ext.div5 = ext5;		/* lc584_trig_set() writes it */
		}
		l584.window = (float)(size * LC584_COUNTS_PER_DIV);
		l584.cpl = cpls[i].cpl;
		l584.src = src;
		l584.falling = argv[2][0] == 'n';
		l584.level = (float)(ext ? lvl : lvl < -127 ? -127 : lvl > 127 ? 127 : lvl);
		rv = l584.hw ? l584_trig_apply() : 0;
	} else if (argc >= 3 && lc584_ready && strcmp(argv[1], "hw") == 0) {
		l584_bg_stop();
		l584.hw = strcmp(argv[2], "on") == 0;
		if (!l584.hw && l584.src > 3) {		/* the software trigger has the four records alone */
			l584.src = 0;
			l584.level = 0;
		}
		rv = l584.hw ? l584_trig_apply() : lc584_trig_off(&bus, &lregs, delay_ms, NULL);
	} else if (argc == 3 && lc584_ready && strcmp(argv[1], "ext50") == 0) {
		rv = lc584_ext_set(&bus, &lregs, lregs.ext.div5, strcmp(argv[2], "on") == 0);
		if (rv == 0 && l584.hw && l584.src == LC584_SRC_EXT)
			rv = l584_trig_apply();		/* waits for the relay */
		printf("trig584: EXT on %s\n", lregs.ext.ohm50 ? "50 ohm" : "1 Mohm");
		return rv != 0;
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "cpl") == 0) {
		for (i = 0; i < ncpl && strcmp(argv[2], cpls[i].name) != 0; i++)
			;
		if (i == ncpl || (cpls[i].cpl == LTC_HF && (l584.falling || l584.window > 0)))
			goto usage;
		l584.cpl = cpls[i].cpl;
		rv = l584_trig_apply();
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "code") == 0) {
		rv = lc584_trig_set(&bus, &lregs, l584.src, l584.falling, lregs.trig.cpl, (uint16_t)hex(argv[2]), delay_ms, NULL);
	} else if (argc == 2 && lc584_ready && strcmp(argv[1], "std") == 0) {
		rv = l584_std_load(l584_log);
	} else if (argc >= 2 && l584.hw && (strcmp(argv[1], "edge") == 0 || strcmp(argv[1], "width") == 0 ||
	    strcmp(argv[1], "interval") == 0 || strcmp(argv[1], "dropout") == 0 || strcmp(argv[1], "runt") == 0 ||
	    strcmp(argv[1], "slew") == 0)) {
		const int type = argv[1][0] == 'e' ? LSM_EDGE : argv[1][0] == 'w' ? LSM_WIDTH :
		    argv[1][0] == 'i' ? LSM_INTERVAL : argv[1][0] == 'd' ? LSM_DROPOUT :
		    argv[1][0] == 'r' ? LSM_RUNT : LSM_SLEW;
		uint64_t lim[2] = { 0, 0 };

		for (i = 2; i + 1 < (unsigned)argc && (strcmp(argv[i], "lt") == 0 || strcmp(argv[i], "gt") == 0); i += 2) {
			const double ns = strtod(argv[i + 1], NULL);

			lim[argv[i][0] == 'g'] = ns >= 0.1 && ns <= 20e9 ? (uint64_t)(ns * 1000 + 0.5) : 1;
		}
		if (i != (unsigned)argc || (type == LSM_EDGE && argc != 2) ||
		    (type != LSM_EDGE && type < LSM_RUNT && argc == 2))
			goto usage;
		if (type != LSM_EDGE)
			l584_std_try();
		rv = lc584_smart_set(&lregs, type, lim[0], lim[1]);
		if (rv == -ENOENT) {
			printf("trig584: below 100 ns only with the factory curves (trig584 std)\n");
			return 1;
		}
		if (rv != 0)
			goto usage;
		rv = l584_trig_apply();
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "holdoff") == 0) {
		const struct lc584_hold was = lregs.hold;
		const double v = argc == 4 ? strtod(argv[3], NULL) : 0;

		if (argc == 3 && strcmp(argv[2], "off") == 0) {
			rv = lc584_hold_set(&lregs, 0, 0);
		} else if (argc == 4 && strcmp(argv[2], "time") == 0 && v >= 1 && v <= 21e9) {
			l584_std_try();
			rv = lc584_hold_set(&lregs, (uint64_t)(v * 1000 + 0.5), 0);
		} else if (argc == 4 && strcmp(argv[2], "events") == 0 && v >= 1 && v <= LC584_HOLD_EVENTS_MAX) {
			l584_std_try();
			rv = lc584_hold_set(&lregs, 0, (uint32_t)v);
		} else {
			goto usage;
		}
		if (rv == -ENOENT) {
			printf("trig584: below 100 ns only with the factory curves (trig584 std)\n");
			return 1;
		}
		if (rv != 0)
			goto usage;
		if (lregs.hold.ps != was.ps || lregs.hold.events != was.events)		/* the same: the count goes on */
			rv = l584_trig_apply();
	} else if (argc == 3 && l584.hw && strcmp(argv[1], "upper") == 0) {
		char *end;

		lvl = strtod(argv[2], &end) * LC584_COUNTS_PER_DIV;
		if (*end != 0 || !(lvl >= -8 * LC584_COUNTS_PER_DIV && lvl <= 8 * LC584_COUNTS_PER_DIV))
			goto usage;
		l584.upper = (float)lvl;
		rv = l584_trig_apply();
	} else if (argc >= 3 && strcmp(argv[1], "skew") == 0) {
		lregs.trig_skew_ps = (int32_t)strtol(argv[2], NULL, 10);
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "probe") == 0) {
		i = (unsigned)strtoul(argv[2], NULL, 10);
		n = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 10) : 1072;
		if (i < 1 || i > 1000 || n < LC584_ACQ_MIN || n > 20000 || l584.src > 3)
			goto usage;
		l584_bg_stop();
		if (!lregs.trig.on && l584_trig_apply() != 0)
			return 1;
		return l584_probe(i, n);
	} else if (argc != 1) {
		goto usage;
	}
	printf("trig584: %s %s, ", l584_src_name(), l584_slope() == WAVE_SLOPE_WINDOW ? "window" : l584.falling ? "falling" : "rising");
	if (l584.src < 4)
		printf("%.1f counts (%.2f div), ", (double)l584.level, (double)l584.level / LC584_COUNTS_PER_DIV);
	else if (l584.src == LC584_SRC_EXT)
		printf("%.3f V, %s, ", (double)l584.level / LC584_COUNTS_PER_DIV, lregs.ext.ohm50 ? "50 ohm" : "1 Mohm");
	if (!l584.hw)
		printf("software\n");
	else {
		for (i = 0; i < ncpl - 1 && cpls[i].cpl != (lregs.trig.cpl & ~LTC_WINDOW); i++)
			;
		printf("hardware, code %04x, coupling %s, skew %ld ps\n", lregs.trig.code, cpls[i].name, (long)lregs.trig_skew_ps);
	}
	if (l584.hw && lregs.smart.type != LSM_EDGE)
		printf("trig584: %s %s %.3f%s%.3f ns\n", types[lregs.smart.type],
		    tests[lregs.smart.test], lregs.smart.ps[0] / 1000.0,
		    lregs.smart.test == LSL_IN || lregs.smart.test == LSL_OUT ? " .. " : ", ",
		    lregs.smart.ps[1] / 1000.0);
	if (l584_slope() == WAVE_SLOPE_WINDOW)
		printf("trig584: leaving %.2f .. %.2f %s, second code %04x\n", (double)(l584.level - l584.window) / LC584_COUNTS_PER_DIV,
		    (double)(l584.level + l584.window) / LC584_COUNTS_PER_DIV, l584.src == LC584_SRC_EXT ? "V" : "div", lregs.second);
	if (l584.hw && lregs.smart.type == LSM_EDGE && lregs.hold.ps != 0)
		printf("trig584: hold-off %.3f ns\n", lregs.hold.ps / 1000.0);
	if (l584.hw && lregs.smart.type == LSM_EDGE && lregs.hold.events != 0)
		printf("trig584: hold-off %lu events\n", (unsigned long)lregs.hold.events);
	if (l584.hw && lregs.smart.type >= LSM_RUNT)
		printf("trig584: between %.2f and %.2f div%s, second code %04x\n", (double)l584.level / LC584_COUNTS_PER_DIV,
		    (double)l584.upper / LC584_COUNTS_PER_DIV, l584.upper > l584.level ? "" : " (the upper level is not above the lower)",
		    lregs.second);
	if (rv != 0)
		printf("trig584: error %d\n", rv);
	return rv != 0;
usage:
	printf("usage: trig584 [<1..4> <pos|neg> <level div> [dc|ac|lfrej|hfrej|hf] | hw on|off | skew <ps>]	(hf: pos)\n"
	    "       with hw on: trig584 ext|ext5 as the channels, all levels in V (1.2 V, 6 V) | ext50 on|off | line pos|neg |\n"
	    "       with hw on: trig584 <1..4> win <level div> dc|ac|lfrej|hfrej <div> (0.1 .. 8 each way) |\n"
	    "       cpl dc|ac|lfrej|hfrej|hf | code <hex> | probe <shots 1..1000> [<points>] |\n"
	    "       edge | width|interval [lt <ns>] [gt <ns>] | dropout gt <ns> (2 ns, widths 0.6 ns, .. 20 s) | std |\n"
	    "       runt|slew [lt <ns>] [gt <ns>] | upper <div>	(the level is the lower one) |\n"
	    "       holdoff off | time <ns> (2 ns .. 20 s) | events <1..%u>	(with edge)\n", LC584_HOLD_EVENTS_MAX);
	return 1;
}

int cmd_calbnc(int argc, char **argv)
{
	const struct lc584_calbnc *c = &lregs.calbnc;
	unsigned long hz = c->hz, mv = c->mv;
	int i = 2, mode = c->mode, rv;
	bool pulse = c->pulse;
	char *end;

	if (!lc584_ready) {
		printf("calbnc: after lc584 init\n");
		return 1;
	}
	if (argc == 2 && strcmp(argv[1], "default") == 0) {
		mode = LCB_CAL;
		pulse = false;
		hz = LCB_HZ_DEFAULT;
		mv = LCB_MV_DEFAULT;
	} else if (argc >= 2) {
		for (mode = 0; mode < LCB_MODES && strcmp(argv[1], lc584_calbnc_names[mode]) != 0; mode++)
			;
		if (i < argc && (strcmp(argv[i], "square") == 0 || strcmp(argv[i], "pulse") == 0))
			pulse = argv[i++][0] == 'p';
		if (i < argc) {
			hz = strtoul(argv[i], &end, 10);
			i += *end == '\0';
		}
		if (i < argc) {
			mv = strtoul(argv[i], &end, 10);
			i += *end == '\0';
		}
	}
	rv = argc < 2 ? 0 : i < argc || hz > UINT32_MAX || mv > LCB_MV_MAX ? -EINVAL :
	    lc584_calbnc(&bus, &lregs, mode, pulse, (uint32_t)hz, (unsigned)mv);
	if (rv == -EINVAL) {
		printf("usage: calbnc [default | <cal|off|passfail|trigout|trigrdy|dc> [square|pulse] [<Hz 500..2000000, "
		    "1-2-5>] [<mV 50..1000>]]\n");
		return 1;
	}
	if (rv != 0) {
		printf("calbnc: bus error\n");
		return 1;
	}
	printf("calbnc: %s%s, %u Hz, %u mV (latch %02x)\n", lc584_calbnc_names[c->mode],
	    c->mode == LCB_CAL ? (c->pulse ? " pulse" : " square") : "", (unsigned)c->hz, (unsigned)c->mv,
	    lregs.calosc);
	return 0;
}

/*
 * vcal584 <1..4> <range> <gain> <zero> <codes per div>: one entry of the LC584's V/div table, DAC codes in hex, the
 * offset slope decimal with its sign. cal save keeps the table with the ADC trims lc584 trim set last, and lc584
 * init sets those again from the file. tools/lc584_proto/gaincal/vcal584.py sends both from cal_frame*.json.
 * vcal584 alone shows the table.
 */
int cmd_vcal584(int argc, char **argv)
{
	int k = argc == 6 ? (int)strtol(argv[1], NULL, 10) - 1 : -1, range = argc == 6 ? fe_range(argv[2]) : -1;
	struct lc584_vcal *v;
	char *end;
	double pd;

	if (argc == 1) {
		cal_show();
		return 0;
	}
	pd = argc == 6 ? strtod(argv[5], &end) : 0;
	if (k < 0 || k > 3 || range < M93_RANGE_MIN || hex(argv[3]) > LDAC_CODE_MAX || hex(argv[4]) > LDAC_CODE_MAX ||
	    *end != 0 || pd == 0) {
		printf("usage: vcal584 [<1..4> <2m..5> <gain hex> <zero hex> <offset codes per div>]\n");
		return 1;
	}
	v = &lregs.vcal[k][range - M93_RANGE_MIN];
	v->gain = (uint16_t)hex(argv[3]);
	v->zero = (uint16_t)hex(argv[4]);
	v->per_div = (float)pd;
	v->valid = true;
	return 0;
}

/*
 * vvar584 <1..4> att <÷10> <÷100>: the attenuator factors of an input's VAR data (the knots go);
 * vvar584 <1..4> <1|2|5> <code hex> <counts/V> <zero code> <kappa>: one knot of a gain step, codes rising;
 * vvar584 alone: the knots of each input. From cal_frame*.json by tools/lc584_proto/gaincal/vcal584.py; cal save
 * keeps them (lc584_var_att, lc584_var_add, docs/12 §11.20).
 */
int cmd_vvar584(int argc, char **argv)
{
	int k = argc >= 2 ? (int)strtol(argv[1], NULL, 10) - 1 : -1, rv = -EINVAL, i;
	char *end = NULL;

	if (argc == 1) {
		for (k = 0; k < 4; k++) {
			const struct lc584_var *v = &lregs.var[k];

			printf("ch%d: att %.4f %.3f, knots x1 %u x2 %u x5 %u", k + 1, (double)v->att[0], (double)v->att[1],
			    v->n[0], v->n[1], v->n[2]);
			for (i = 0; i < 3; i++)
				if (v->n[i] != 0)
					printf("; x%d %04x..%04x %.1f..%.1f", i == 0 ? 1 : i == 1 ? 2 : 5, v->k[i][0].code,
					    v->k[i][v->n[i] - 1].code, exp((double)v->k[i][0].ln_s),
					    exp((double)v->k[i][v->n[i] - 1].ln_s));
			printf("\n");
		}
		return 0;
	}
	if (argc == 5 && strcmp(argv[2], "att") == 0)
		rv = lc584_var_att(&lregs, k, strtod(argv[3], NULL), strtod(argv[4], NULL));
	else if (argc == 7)
		rv = lc584_var_add(&lregs, k, (int)strtol(argv[2], &end, 10), hex(argv[3]), strtod(argv[4], NULL),
		    strtod(argv[5], NULL), strtod(argv[6], NULL));
	if (rv != 0) {
		printf("%s\nusage: vvar584 [<1..4> att <÷10> <÷100> | <1..4> <1|2|5> <code hex> <counts/V> <zero> <kappa>]\n",
		    rv == -ENOSPC ? "vvar584: no room for another knot" : "vvar584: refused (order, or a value)");
		return 1;
	}
	return 0;
}

/*
 * lz584 <1..4> <att /1> <att /10> <kappa> <zero x1 x2 x5> <slope x1 x2 x5> <shift /10> <shift gnd>: an input's 50 ohm path
 * against its 1 Mohm one (struct lc584_lz), from tools/lz584.py; lz584 alone shows them. cal save keeps them.
 */
int cmd_lz584(int argc, char **argv)
{
	struct lc584_lz z;
	float v[11];
	char *end;
	int k, i;

	if (argc == 13) {
		for (i = 0; i < 11; i++) {
			v[i] = strtof(argv[i + 2], &end);
			if (*end != 0)
				break;
		}
		z = (struct lc584_lz){ .att = { v[0], v[1] }, .kappa = v[2], .zero = { v[3], v[4], v[5] },
			.slope = { v[6], v[7], v[8] }, .shift = { v[9], v[10] } };
		if (i == 11 && lc584_lz_set(&lregs, (int)strtol(argv[1], NULL, 10) - 1, &z) == 0)
			argc = 1;
	}
	if (argc != 1) {
		printf("usage: lz584 [<1..4> <att /1> <att /10> <kappa> <zero x1 x2 x5> <slope x1 x2 x5> <shift /10> <shift gnd>]\n");
		return 1;
	}
	for (k = 0; k < 4; k++) {
		const struct lc584_lz *l = &lregs.lz[k];

		if (l->att[0] > 0)
			printf("ch%d: att %.4f %.4f, kappa %.4f, zero %.1f %.1f %.1f, slope %.4f %.4f %.4f, shift %.1f %.1f\n", k + 1,
			    (double)l->att[0], (double)l->att[1], (double)l->kappa, (double)l->zero[0], (double)l->zero[1],
			    (double)l->zero[2], (double)l->slope[0], (double)l->slope[1], (double)l->slope[2], (double)l->shift[0],
			    (double)l->shift[1]);
		else
			printf("ch%d: not measured\n", k + 1);
	}
	return 0;
}
