/*
 * The LC584 on the wave port (sw/ui/wave_proto.h): the waiting for the trigger, roll, Sequence, RIS, and the frames.
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <rtems.h>
#include <rtems/counter.h>
#include <rtems/thread.h>

#include "adapter.h"
#include "app.h"
#include "net.h"
#include "ui.h"
#include "wmeas.h"

unsigned l584_cross_bad;		/* frames whose level crossings failed (wave_cross_find) */
int8_t l584_src[100000];

#define L584_ROLL_IDLE_MS	1500u		/* no roll request for this long: stop */
#define L584_ROLL_WAIT_MS	200u		/* a request waits for new points this long at most */
#define L584_ROLL_MIN_PS	50000000u	/* 50 us a sample: a block every 3.2 ms, read each 1 ms tick */
#define L584_ROLL_STALE		8u		/* the first block's first reads (9.3.0 drops them) */

struct app_roll l584r;
static uint16_t l584r_blk[4][LC584_MAM_BLOCK];

/* the roll bits off, the acquisition stopped */
void l584_roll_halt(struct lc584_acq_info *ai)
{
	lc584_roll_off(&bus);
	lc584_acq_stop(&bus, &lregs, ai);
}

/*
 * Sequence on the wave port (WAVE_REQ_SEQ, docs/12 §11.25): seq_task takes each segment as it ends and starts the
 * next, woken by the MTB411's _ITMB (the tick is for a record whose end gives no edge). cmd_lock for each segment.
 */
#define L584_SEQ_IDLE_MS	1500u		/* no request for this long while it runs: stop */
#define L584_SEQ_SPIN_NS	50000u		/* polls for the next segment's end before it sleeps */
#define L584_SEQ_BURST		64u		/* segments without giving the lock away */
#define L584_EV_ITMB		RTEMS_EVENT_20	/* to the task in l584_hw_wait() */

struct app_seq l584s = { .auto_ms = 1000 };

/* no sequence or roll, and no segments that somebody may still ask for */
bool l584_acq_free(void)
{
	return l584s.state == SEQ_NONE && !l584r.on;
}

bool l584_seq_runs(void)
{
	return l584s.state == SEQ_RUN;
}

/* a roll or a sequence ends: before every other acquisition, buffer read and time base change */
void l584_bg_stop(void)
{
	struct lc584_acq_info ai;

	if (l584s.state == SEQ_RUN)
		lc584_acq_stop(&bus, &lregs, &ai);
	l584s.state = SEQ_NONE;
	if (l584r.on) {
		l584r.on = false;
		l584_roll_halt(&ai);
	}
}

static int l584_roll_start(uint32_t decim)
{
	l584_bg_stop();
	if (l584.ris != 0)
		return -ERANGE;
	/* roll reads each input from its own digitizer */
	if (lc584_period_ps(&lregs) < L584_ROLL_MIN_PS || decim == 0 || lregs.comb != 1)
		return -ERANGE;
	/* a trigger would end the acquisition: wave_frame_lc584() connects it again */
	if (lregs.trig.on && lc584_trig_off(&bus, &lregs, delay_ms, NULL) != 0)
		return -EIO;
	l584_zero_before();
	if (lc584_acq_arm(&bus, &lregs, L584_REC_TARGET) != 0 || lc584_roll_on(&bus) != 0) {
		struct lc584_acq_info ai;

		l584_roll_halt(&ai);
		return -EIO;
	}
	l584r.decim = decim;
	l584r.phase = 0;
	l584r.stale = L584_ROLL_STALE;
	l584r.block_ns = lc584_period_ps(&lregs) * LC584_MAM_BLOCK / 1000u;
	l584r.last_read_ns = rtems_clock_get_uptime_nanoseconds();
	l584r.blocks = l584r.lost = 0;
	l584r.starts++;
	l584r.on = true;
	return 0;
}

/* the waiting blocks: at most two (the one flagged and the one more the MAMs hold) */
static void l584_roll_poll(void)
{
	uint64_t now, gap;
	unsigned k, ch, i;
	uint8_t st;

	for (k = 0; k < 2; k++) {
		if (lc584_roll_st(&bus, 0, &st) != 0 || !(st & MAM_ST_BLOCK))
			return;
		now = rtems_clock_get_uptime_nanoseconds();
		gap = now - l584r.last_read_ns;
		if (k == 0 && gap > 3 * l584r.block_ns)
			l584r.lost += (uint32_t)(gap / l584r.block_ns - 2);
		l584r.last_read_ns = now;
		if (lc584_roll_ack(&bus, 0, st) != 0)
			return;
		for (ch = 0; ch < 4; ch++)
			if (lc584_roll_read(&bus, (int)ch, l584r_blk[ch], LC584_MAM_BLOCK, false) != 0)
				return;
		l584r.blocks++;
		for (i = 0; i < LC584_MAM_BLOCK; i++) {
			if (l584r.stale != 0) {
				l584r.stale--;
				continue;
			}
			if (l584r.phase == 0) {
				const uint32_t w = l584r.wr % L584_ROLL_RING;

				for (ch = 0; ch < 4; ch++)
					l584r.ring[ch][w] = (int8_t)(l584r_blk[ch][i] >> 8);
				l584r.wr++;
			}
			l584r.phase = l584r.phase + 1 < l584r.decim ? l584r.phase + 1 : 0;
		}
	}
}

rtems_task roll_task(rtems_task_argument arg)
{
	(void)arg;
	for (;;) {
		rtems_task_wake_after(1);
		if (!l584r.on)
			continue;
		rtems_recursive_mutex_lock(&cmd_lock);	/* (and on again under it) */
		if (l584r.on) {
			if (rtems_clock_get_uptime_nanoseconds() - l584r.last_req_ns > L584_ROLL_IDLE_MS * 1000000ull)
				l584_bg_stop();
			else
				l584_roll_poll();
		}
		rtems_recursive_mutex_unlock(&cmd_lock);
	}
}

#define L584_READ_NS(n, points)	(160ull * (n) + 1000ull * (points) + 100000u)
#define L584_HW_SPIN_NS		300000u		/* polls without a sleep: a fast signal does not wait for a tick */
#define L584_HW_END_NS		100000000u	/* a trigger has this long, besides the record, to complete */

/* the time a ring takes to fill at the present rate: no forced stop before it */
static uint64_t l584_fill_ns(void)
{
	return (uint64_t)lregs.seglen * LC584_MAM_BLOCK * lc584_period_ps(&lregs) * lregs.comb / 1000u;
}

/*
 * Waits for the end of an acquisition armed with lc584_acq_arm_trig(): 1 when it is complete, 0 without a trigger
 * by tmo_ns (but not before the ring could fill), -EIO, -ETIMEDOUT (triggered and never complete), or -EINTR when
 * something else armed or changed the set-up. With share the lock goes between polls. After L584_HW_SPIN_NS it sleeps
 * until _ITMB falls, a tick at most.
 */
static int hw_wait(uint64_t tmo_ns, bool share)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds(), fill = l584_fill_ns() + 1000000u;
	const uint64_t post = (uint64_t)lregs.post * LC584_MAM_BLOCK * lc584_period_ps(&lregs) * lregs.comb / 1000u;
	const unsigned gen = lregs.gen;
	uint64_t dt, end = 0;
	rtems_event_set ev;
	uint8_t st;

	tmo_ns = tmo_ns > fill ? tmo_ns : fill;
	for (;;) {
		if (lc584_acq_poll(&bus, &st) != 0)
			return -EIO;
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		if (lc584_acq_complete(&lregs, st, !gpio_get(PIN_ITMB), dt, &end))
			return 1;
		if ((st & LMTB_ST_WAIT) && dt > tmo_ns)
			return 0;
		if (dt > tmo_ns + fill + post + L584_HW_END_NS)
			return -ETIMEDOUT;
		if (dt < L584_HW_SPIN_NS)
			continue;
		if (share)
			rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_event_receive(L584_EV_ITMB, RTEMS_WAIT | RTEMS_EVENT_ANY, 1, &ev);
		if (share) {
			rtems_recursive_mutex_lock(&cmd_lock);
			if (gen != lregs.gen || !bus_ready || !lc584_ready)
				return -EINTR;
		}
	}
}

int l584_hw_wait(uint64_t tmo_ns, bool share)
{
	int rv;

	l584s.waiter = rtems_task_self();
	rv = hw_wait(tmo_ns, share);
	l584s.waiter = 0;
	return rv;
}

/* _ITMB fell, in interrupt context */
void seq_isr(void *arg)
{
	const rtems_id waiter = l584s.waiter;

	(void)arg;
	l584s.irq_ns = rtems_clock_get_uptime_nanoseconds();
	l584s.irqs++;
	if (l584s.state == SEQ_RUN)
		rtems_event_send(l584s.task, RTEMS_EVENT_0);
	if (waiter != 0)
		rtems_event_send(waiter, L584_EV_ITMB);
}

/* under cmd_lock: a sequence of the present time base and trigger, segments of `points` points */
static int seq_start(unsigned points, unsigned pct)
{
	int rv;

	l584_bg_stop();
	if (!l584.hw || l584s.task == 0 || l584.ris != 0)
		return -ENOTSUP;
	if (!lregs.trig.on && l584_trig_apply() != 0)
		return -EIO;
	l584_zero_before();
	l584s.points = points;
	l584s.pct = pct;
	l584s.decim = l584.rec / points;
	l584s.n = points * l584s.decim;
	if (l584s.n < LC584_ACQ_MIN)
		l584s.n = LC584_ACQ_MIN;
	l584s.done = 0;
	l584s.sent = false;
	l584s.dead_max = 0;
	l584s.dead_sum = 0;
	l584s.id++;
	rv = lc584_seq_arm(&bus, &lregs, l584s.n, l584.post > 0 ? -l584.post :
	    (int64_t)(points * pct / 100) * l584s.decim, l584s.count);
	if (rv != 0)
		return rv;
	l584s.gen = lregs.gen;
	l584s.arm_ns = l584s.req_ns = rtems_clock_get_uptime_nanoseconds();
	l584s.rec_ns = l584s.end_ns = 0;
	l584s.state = SEQ_RUN;
	rtems_event_send(l584s.task, RTEMS_EVENT_0);
	return 0;
}

/* under cmd_lock: the segments that have ended, and the reasons to stop */
static void seq_poll(void)
{
	const uint64_t fill = l584_fill_ns() + 1000000u;
	const uint64_t post = (uint64_t)lregs.post * LC584_MAM_BLOCK * lc584_period_ps(&lregs) * lregs.comb / 1000u;
	struct lc584_acq_info ai;
	uint64_t t = rtems_clock_get_uptime_nanoseconds(), end = t + L584_SEQ_SPIN_NS, irq;
	unsigned n = 0;
	uint32_t dead;
	uint8_t st;

	/* a setting changed: the segments so far do not go with the next ones */
	if (!bus_ready || !lc584_ready || l584s.gen != lregs.gen || t - l584s.req_ns > L584_SEQ_IDLE_MS * 1000000ull) {
		if (!bus_ready || !lc584_ready)
			l584s.state = SEQ_NONE;		/* nothing to stop any more */
		l584_bg_stop();
		return;
	}
	for (;;) {
		if (lc584_acq_poll(&bus, &st) != 0)
			goto fail;
		t = rtems_clock_get_uptime_nanoseconds();
		if (!lc584_acq_complete(&lregs, st, !gpio_get(PIN_ITMB), t - l584s.arm_ns, &l584s.end_ns)) {
			if (t < end)
				continue;
			break;
		}
		if (lc584_seq_next(&bus, &lregs, l584s.done, l584s.count, &l584s.info[l584s.done]) != 0)
			goto fail;
		irq = l584s.irq_ns;
		l584s.t_ns[l584s.done] = irq > l584s.arm_ns && irq < t ? irq : t;
		l584s.arm_ns = rtems_clock_get_uptime_nanoseconds();
		dead = (uint32_t)(l584s.arm_ns - l584s.t_ns[l584s.done]);
		l584s.dead_max = dead > l584s.dead_max ? dead : l584s.dead_max;
		l584s.dead_sum += dead;
		l584s.end_ns = 0;
		if (++l584s.done == l584s.count) {
			l584s.state = SEQ_DONE;
			return;
		}
		if (++n == L584_SEQ_BURST) {
			l584s.rec_ns = 0;
			rtems_event_send(l584s.task, RTEMS_EVENT_0);	/* on at once */
			return;
		}
		l584s.rec_ns = 0;
		end = l584s.arm_ns + L584_SEQ_SPIN_NS;
	}
	if (st & LMTB_ST_WAIT) {
		if (l584s.autom && l584s.done > 0 && t - l584s.arm_ns > l584s.auto_ms * 1000000ull + fill) {
			lc584_acq_stop(&bus, &lregs, &ai);
			l584s.state = SEQ_DONE;
		}
		return;
	}
	/* triggered: it has the record's time to end */
	if (l584s.rec_ns == 0)
		l584s.rec_ns = t;
	if (t - l584s.rec_ns < fill + post + L584_HW_END_NS)
		return;
fail:
	printf("seq584: segment %u failed\n", l584s.done + 1);
	l584_bg_stop();
}

rtems_task seq_task(rtems_task_argument arg)
{
	rtems_event_set ev;

	(void)arg;
	for (;;) {
		rtems_event_receive(RTEMS_EVENT_0, RTEMS_WAIT | RTEMS_EVENT_ANY,
		    l584s.state == SEQ_RUN ? 1 : RTEMS_NO_TIMEOUT, &ev);
		if (l584s.state != SEQ_RUN)
			continue;
		rtems_recursive_mutex_lock(&cmd_lock);
		if (l584s.state == SEQ_RUN)
			seq_poll();
		rtems_recursive_mutex_unlock(&cmd_lock);
	}
}

/* segment k's trigger, seconds after the first one's */
static double seq_time(unsigned k)
{
	return (double)(lc584_trig_time(&lregs, &l584s.info[k]) - lc584_trig_time(&lregs, &l584s.info[0])) * 1e-12;
}

/*
 * seq584 <segments> [<auto ms>] | off | times [<first> [<n>]]: the wave port's sequence. The time ends a sequence in AUTO
 * when no trigger comes. times lists the last one's: the triggers by the scope's clock, the ends by the
 * adapter's, and the MTB411's registers.
 */
int cmd_seq584(int argc, char **argv)
{
	static const char *const st[] = { "none", "running", "complete" };
	unsigned n = argc >= 2 ? (unsigned)strtoul(argv[1], NULL, 10) : 0, i, first, last;
	unsigned long ms = argc == 3 ? strtoul(argv[2], NULL, 10) : l584s.auto_ms;

	if (argc >= 2 && strcmp(argv[1], "times") == 0) {
		first = argc >= 3 ? (unsigned)strtoul(argv[2], NULL, 10) : 1;
		n = argc >= 4 ? (unsigned)strtoul(argv[3], NULL, 10) : 20;
		first = first < 1 ? 1 : first;
		last = l584s.state == SEQ_NONE ? 0 : l584s.done;
		if (n < last && first + n - 1 < last)
			last = first + n - 1;
		for (i = first; i <= last; i++) {
			const struct lc584_acq_info *a = &l584s.info[i - 1];

			printf("%u %.9f ms, adapter %.6f ms, ts %llu it %u rt %lu mrt %02x stop %u\n", i,
			    seq_time(i - 1) * 1e3, (double)(l584s.t_ns[i - 1] - l584s.t_ns[0]) * 1e-6, (unsigned long long)a->ts, a->it,
			    (unsigned long)a->rt, a->mrt, a->stop);
		}
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "off") == 0) {
		l584_bg_stop();
		l584s.count = 0;
	} else if (argc == 2 || argc == 3) {
		if (n < 2 || n > LC584_SEQ_MAX || ms < 1 || ms > 3600000) {
			printf("usage: seq584 [<segments 2..%u> [<auto ms>] | off | times [<first> [<n>]]]\n", LC584_SEQ_MAX);
			return 1;
		}
		if (n != l584s.count)
			l584_bg_stop();
		l584s.count = n;
		l584s.auto_ms = (uint32_t)ms;
	}
	if (l584s.count == 0) {
		printf("seq584: off\n");
		return 0;
	}
	printf("seq584: %u segments, AUTO ends after %lu ms; %s, %u done", l584s.count, (unsigned long)l584s.auto_ms,
	    st[l584s.state], l584s.done);
	if (l584s.done != 0)
		printf(", end to start %.1f us, at most %.1f", (double)l584s.dead_sum / l584s.done * 1e-3, l584s.dead_max * 1e-3);
	printf("; %s, %lu edges", l584s.irq_ok ? "_ITMB interrupt" : "polling", (unsigned long)l584s.irqs);
	if (lc584_ready)
		printf("; segments up to %lu samples", (unsigned long)lc584_seq_max(&lregs, l584s.count));
	printf("\n");
	return 0;
}

/* the channel part of an LC584 frame header */
static void wave_ch_lc584(struct wave_ch *c, int k)
{
	uint32_t bwl = lregs.fe[k] & (LFE_BWL_200M | LFE_BWL_25M);

	c->counts_per_div = LC584_COUNTS_PER_DIV;
	c->coupling = lregs.cpl[k] == CPL_AC1M ? WAVE_CPL_AC1M : lregs.cpl[k] == CPL_GND ? WAVE_CPL_GND :
	    lregs.cpl[k] == CPL_DC50 ? WAVE_CPL_DC50 : WAVE_CPL_DC1M;
	c->bwl = bwl & LFE_BWL_25M ? WAVE_BWL_25M : bwl ? WAVE_BWL_200M : WAVE_BWL_FULL;
	_Static_assert((int)WAVE_PR_X10 == LPR_X10 && (int)WAVE_PR_CODES == LPR_CODES, "probe codes");
	/* a ProBus probe once probe584 knows it */
	c->flags = (uint8_t)((lregs.overload & (1u << k) ? WAVE_CH_OVERLOAD : 0) |
	    (k == 0 && (lregs.overload & LC584_OVL_EXT) ? WAVE_CH_EXT_OVERLOAD : 0) |
	    (probes.known && (probes.code[k] != LPR_BUS || pb[k].done) ? WAVE_CH_PROBE | (unsigned)probes.code[k] << 4 : 0));
	if (lregs.range[k] == 0)
		return;
	c->volts_per_div = lregs.vdiv[k] > 0 ? lregs.vdiv[k] : (float)m93xx_range_vdiv(lregs.range[k]);
	c->offset_div = lregs.offset_div[k];
	if (pb[k].p.on && lregs.cpl[k] == CPL_DC50) {	/* the probe has them */
		c->coupling = pb[k].p.ac ? WAVE_CPL_AC1M : WAVE_CPL_DC1M;
		c->offset_div = pb[k].p.volts / c->volts_per_div;
	}
	c->range = lregs.range[k];
	c->flags |= WAVE_CH_SET;
}

/*
 * docs/20 §2 on the LC584. Each try acquires the record and as much again, reads the trigger source at the frame's
 * point spacing (every decim-th sample) and looks for the edge there with lc584_edge(): trig_pct of the frame from
 * the start of what was read and the rest of the frame from its end. Without one by timeout_ms: an untriggered frame
 * (the end of the last acquisition) with WAVE_REQ_AUTO, else WAVE_ST_TIMEOUT. WAVE_REQ_FORCE takes the first
 * acquisition. cmd_lock goes between tries.
 */
/*
 * lc584_acq()'s wait from arm to stop for the wave port. delay_ms() ends on a clock tick, so every record would end
 * on one, and a signal in step with the ticks (the CAL BNC's 1 kHz) would put its edge on the same place of every
 * record: outside the search window, try after try, until the timeout (docs/12 §11.18). A pseudo-random busy wait
 * of 0 to L584_DEPHASE_US past the tick takes the records out of step.
 */
void l584_delay(void *arg, unsigned ms)
{
	static uint32_t lcg = 1;

	delay_ms(arg, ms);
	lcg = lcg * 1664525u + 1013904223u;
	rtems_counter_delay_nanoseconds((lcg >> 8) % L584_DEPHASE_US * 1000u);
}

/*
 * WAVE_REQ_ROLL (wave_proto.h): starts the roll when it is off or the time base or the point spacing changed, then
 * waits up to timeout_ms (at most L584_ROLL_WAIT_MS) for points after roll_pos and sends them, req.points at most
 * (the newest, when more came in). Every channel asked for; no trigger.
 */
static size_t wave_roll_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	const unsigned wait = req->timeout_ms < L584_ROLL_WAIT_MS ? req->timeout_ms : L584_ROLL_WAIT_MS;
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	uint32_t decim, wr, from;
	unsigned k, i, n = 0, m = 0;
	bool start = false;

	wave_hdr_init(h, seq, 0);
	h->trig_level_div = NAN;
	rtems_recursive_mutex_lock(&cmd_lock);
	if (!bus_ready || !lc584_ready || points < 16 || points > WAVE_POINTS_MAX || points > l584.rec ||
	    sizeof(*h) + wave_ch_count(req->ch_mask) * points > max)
		goto fail;
	decim = l584.rec / points;
	if (!l584r.on || l584r.decim != decim) {
		if (l584_roll_start(decim) != 0)
			goto fail;
		start = true;
	}
	l584r.last_req_ns = t0;
	wr = l584r.wr;
	from = start ? wr : wave_roll_from(wr, req->roll_pos);
	if (wr - from > L584_ROLL_RING)
		from = wr - points;
	rtems_recursive_mutex_unlock(&cmd_lock);
	while (l584r.wr == from && l584r.on && rtems_clock_get_uptime_nanoseconds() - t0 < wait * 1000000ull)
		rtems_task_wake_after(1);
	rtems_recursive_mutex_lock(&cmd_lock);
	wr = l584r.wr;
	n = wr - from < points ? wr - from : points;
	from = wr - n;
	for (k = 0; k < 4; k++) {
		if (!(req->ch_mask & (1u << k)))
			continue;
		for (i = 0; i < n; i++)
			data[m * n + i] = l584r.ring[k][(from + i) % L584_ROLL_RING];
		h->ch_mask |= (uint8_t)(1u << k);
		m++;
	}
	h->status = WAVE_ST_ROLL | (start ? WAVE_ST_ROLL_START : 0);
	h->points = (uint16_t)n;
	h->roll_first = from;
	h->decim = decim;
	h->rec_points = l584.rec;
	h->sample_ns = lc584_period_ps(&lregs) / 1000.0;
	for (k = 0; k < 4; k++)
		wave_ch_lc584(&h->ch[k], (int)k);
	goto out;
fail:
	h->status = WAVE_ST_ERROR;
	h->ch_mask = 0;
	n = m = 0;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return sizeof(*h) + (size_t)m * n;
}

/* segment k (from 0) of the finished sequence into the buffer memories */
static int seq_fetch(unsigned k, struct lc584_acq_info *ai)
{
	*ai = l584s.info[k];
	lc584_seq_select(&lregs, k);
	return lc584_acq_transfer(&bus, &lregs, ai);
}

/*
 * A sequence frame (wave_proto.h). The lock goes between two segments of an overview: thousands take longer than the
 * watch and the other commands can wait.
 */
static size_t wave_seq_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	const unsigned pct = req->trig_pct != 0 ? req->trig_pct : 50;
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	struct lc584_acq_info ai;
	static int8_t part[WAVE_POINTS_MAX];	/* cmd_lock */
	unsigned k, j, c, nch = 0, per, group, step, slots, id, chs[4], n, from;
	double ask;
	bool margins;
	uint8_t recs[4];

	wave_hdr_init(h, seq, 0);
	h->trig_level_div = NAN;
	h->status = WAVE_ST_ERROR;
	rtems_recursive_mutex_lock(&cmd_lock);
	if (!bus_ready || !lc584_ready || points < 16 || points > WAVE_POINTS_MAX || pct > 100 ||
	    sizeof(*h) + 4 * WAVE_POINTS_MAX > max)
		goto out;
	h->status = WAVE_ST_RETRY | WAVE_ST_SEQ;
	if (l584s.count == 0)
		goto out;			/* seq584 comes on the other connection */
	l584s.req_ns = t0;
	if (req->roll_pos == 0) {
		l584s.autom = req->flags & WAVE_REQ_AUTO;
		if (req->flags & WAVE_REQ_FORCE) {
			if (l584s.state == SEQ_RUN) {
				lc584_acq_stop(&bus, &lregs, &ai);
				l584s.state = l584s.done != 0 ? SEQ_DONE : SEQ_NONE;
			}
		} else if (l584s.state == SEQ_NONE || (l584s.state == SEQ_DONE && l584s.sent) ||
		    l584s.points != points || l584s.pct != pct) {
			if (points > l584.rec || seq_start(points, pct) != 0) {
				h->status = WAVE_ST_ERROR;
				goto out;
			}
		}
		while (l584s.state == SEQ_RUN &&
		    rtems_clock_get_uptime_nanoseconds() - t0 < req->timeout_ms * 1000000ull) {
			rtems_recursive_mutex_unlock(&cmd_lock);
			rtems_task_wake_after(1);
			rtems_recursive_mutex_lock(&cmd_lock);
			l584s.req_ns = rtems_clock_get_uptime_nanoseconds();
		}
		h->seg_done = (uint16_t)l584s.done;
		if (l584s.state == SEQ_RUN) {
			h->status = WAVE_ST_TIMEOUT | WAVE_ST_SEQ;
			goto out;
		}
	}
	if (l584s.state != SEQ_DONE || (req->roll_pos > l584s.done && req->roll_pos != WAVE_SEQ_ALL))
		goto out;
	h->seg_done = (uint16_t)l584s.done;
	h->decim = l584s.decim;
	h->rec_points = l584s.points * l584s.decim;
	h->sample_ns = lc584_period_ps(&lregs) / 1000.0;
	for (k = 0; k < 4; k++) {
		wave_ch_lc584(&h->ch[k], (int)k);
		if ((req->ch_mask & (1u << k)) && lc584_in_recs(&lregs, (int)k, recs) != 0)
			chs[nch++] = k;
	}
	l584_trig_hdr(h, l584.src);
	if (req->roll_pos != 0 && req->roll_pos != WAVE_SEQ_ALL) {
		k = req->roll_pos - 1u;
		if (seq_fetch(k, &ai) != 0)
			goto fail;
		for (c = 0; c < nch; c++)
			if (lc584_in_read(&bus, &lregs, (int)chs[c], 0, data + c * l584s.points, l584s.points, l584s.decim,
			    l584.stride && l584s.decim > 1) != 0)
				goto fail;
		h->points = (uint16_t)l584s.points;
		h->trig_pos = (float)(ai.pos / l584s.decim);
		h->seg = req->roll_pos;
		h->seg_time = (float)seq_time(k);
		goto good;
	}
	/* the points of a segment that are on the screen, which move with its trigger; the others are margins */
	ask = l584.post > 0 ? -(double)l584.post / l584s.decim : l584s.points * l584s.pct / 100;
	n = wave_seq_part(req, l584s.points, 0, &from);
	margins = (l584s.points - n) * 6 > n;		/* worth reading the points instead of the extremes of all samples */
	per = wave_seq_share(l584s.count, n, &group, &step);
	slots = (l584s.done + group - 1) / group;
	h->points = (uint16_t)(slots * per);
	h->roll_first = (l584s.count + group - 1) / group * per;
	id = l584s.id;
	for (k = 0; k < l584s.done; k++) {
		if (seq_fetch(k, &ai) != 0)
			goto fail;
		/* the trigger's place as the segment's own frame has it */
		wave_seq_part(req, l584s.points, (double)(float)(ai.pos / l584s.decim) - ask, &from);
		for (c = 0; c < nch; c++) {
			int8_t *d = data + c * h->points + k / group * per;

			if (per > 2) {
				const unsigned dec = step * l584s.decim;

				if (lc584_in_read(&bus, &lregs, (int)chs[c], from * l584s.decim, part, n / step, dec,
				    l584.stride && dec > 1) != 0)
					goto fail;
				wave_extremes(d, per, part, n / step);
				continue;
			}
			if (k % group == 0) {
				d[0] = INT8_MAX;
				d[1] = INT8_MIN;
			}
			if (margins) {
				if (lc584_in_read(&bus, &lregs, (int)chs[c], from * l584s.decim, part, n, l584s.decim,
				    l584.stride && l584s.decim > 1) != 0)
					goto fail;
				for (j = 0; j < n; j++) {
					d[0] = part[j] < d[0] ? part[j] : d[0];
					d[1] = part[j] > d[1] ? part[j] : d[1];
				}
				continue;
			}
			/* the MNX427s found them on the way */
			for (j = lc584_in_recs(&lregs, (int)chs[c], recs); j-- > 0; ) {
				d[0] = ai.min[recs[j]] < d[0] ? ai.min[recs[j]] : d[0];
				d[1] = ai.max[recs[j]] > d[1] ? ai.max[recs[j]] : d[1];
			}
		}
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_recursive_mutex_lock(&cmd_lock);
		if (l584s.state != SEQ_DONE || l584s.id != id) {
			h->status = WAVE_ST_RETRY | WAVE_ST_SEQ;
			h->points = 0;
			nch = 0;
			goto out;
		}
	}
	l584s.sent = true;
good:
	h->status = WAVE_ST_TRIGGERED | WAVE_ST_SEQ;
	for (c = 0; c < nch; c++)
		h->ch_mask |= (uint8_t)(1u << chs[c]);
	goto out;
fail:
	h->status = WAVE_ST_ERROR;
	h->points = 0;
	nch = 0;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return sizeof(*h) + (size_t)nch * h->points;
}

/*
 * RIS (docs/12 §11.26): batches of triggered records as a sequence takes them, the best of each class read into the
 * frame. What is there is kept from one request to the next as long as nothing else was set or acquired.
 */
#define L584_RIS_BATCH		100u		/* records between two readouts, at most */
#define L584_RIS_EXTRA		2000u		/* triggers that brought nothing: it ends as it is (9.3.0) */
static struct {
	struct lc584_ris q;
	bool on;
	unsigned gen, tries;		/* tries: triggers since the last new class */
	unsigned long trigs;
	uint16_t gain[4], offset[4];	/* the DACs it was started with: these do not count in lregs.gen */
	int8_t out[4][WAVE_POINTS_MAX];
} l584x;

static bool ris_same_vert(void)
{
	return memcmp(l584x.gain, lregs.gain, sizeof(l584x.gain)) == 0 &&
	    memcmp(l584x.offset, lregs.offset, sizeof(l584x.offset)) == 0;
}

/* record k's points, when they are new or clearly nearer to the grid than those there */
static int ris_take(unsigned k)
{
	static int8_t part[WAVE_POINTS_MAX];
	struct lc584_acq_info ai = l584s.info[k];
	const double pos = lc584_trig_pos(&lregs, &ai);
	unsigned c, ch, j, js, is, m, n;
	uint32_t i;
	float err;

	c = lc584_ris_class(&l584x.q, pos, &err);
	l584x.trigs++;
	l584x.tries++;
	if (err > l584x.q.err[c] - 0.1f)
		return 0;			/* that includes a class not needed */
	n = lc584_ris_points(&l584x.q, pos, &j, &js, &i, &is);
	if (n == 0 || i + (n - 1) * is >= lregs.n)
		return -ERANGE;
	lc584_seq_select(&lregs, k);
	if (lc584_acq_transfer(&bus, &lregs, &ai) != 0)
		return -EIO;
	for (ch = 0; ch < 4; ch++) {
		if (lc584_in_read(&bus, &lregs, (int)ch, i, part, n, is, l584.stride && is > 1) != 0)
			return -EIO;
		for (m = 0; m < n; m++)
			l584x.out[ch][j + m * js] = part[m];
	}
	if (l584x.q.err[c] == 1) {
		l584x.q.have++;
		l584x.tries = 0;
	}
	l584x.q.err[c] = err;
	return 0;
}

/* the points of the classes that did not come, from the nearest point that did */
static void ris_fill(void)
{
	const struct lc584_ris *q = &l584x.q;
	static bool there[WAVE_POINTS_MAX];
	unsigned j, d, ch;

	for (j = 0; j < q->points; j++)
		there[j] = q->err[((q->q0 + (int64_t)j * q->decim) % q->bins + q->bins) % q->bins] < 0.9f;
	for (j = 0; j < q->points; j++) {
		if (there[j])
			continue;
		for (d = 1; d < q->points; d++)
			if ((j >= d && there[j - d]) || (j + d < q->points && there[j + d]))
				break;
		if (d == q->points)
			return;
		d = j >= d && there[j - d] ? j - d : j + d;
		for (ch = 0; ch < 4; ch++)
			l584x.out[ch][j] = l584x.out[ch][d];
	}
}

/* no trigger in AUTO: one record as it is, each point from the sample before it */
static int ris_untriggered(uint32_t n, int64_t delay)
{
	const struct lc584_ris *q = &l584x.q;
	struct lc584_acq_info ai;
	unsigned j, ch;

	if (lc584_acq(&bus, &lregs, n, L584_WAIT_MS, l584_delay, NULL, &ai) != 0)
		return -EIO;
	for (ch = 0; ch < 4; ch++) {
		if (lc584_in_read(&bus, &lregs, (int)ch, 0, l584_src, n, 1, false) != 0)
			return -EIO;
		for (j = 0; j < q->points; j++) {
			const int64_t i = delay + (q->q0 + (int64_t)j * q->decim + 1000ll * q->bins) / q->bins - 1000;

			l584x.out[ch][j] = l584_src[i < 0 ? 0 : i >= (int64_t)n ? n - 1 : (uint32_t)i];
		}
	}
	return 0;
}

static size_t wave_ris_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	const unsigned pct = req->trig_pct != 0 ? req->trig_pct : 50;
	const uint64_t tmo = (uint64_t)(req->timeout_ms != 0 ? req->timeout_ms : 1) * 1000000u;
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	struct lc584_acq_info ai;
	unsigned decim, count, k, i, ch, nch = 0;
	int64_t q0, delay;
	uint32_t n;
	uint64_t dt;
	bool done = false;
	int rv;

	wave_hdr_init(h, seq, 0);
	h->trig_level_div = NAN;
	h->status = WAVE_ST_ERROR;
	rtems_recursive_mutex_lock(&cmd_lock);
again:
	t0 += l584_zero_hold();
	l584_bg_stop();
	if (!bus_ready || !lc584_ready || !l584.hw || l584.ris == 0 || points < 16 || points > WAVE_POINTS_MAX ||
	    points > l584.rec || pct > 100 || sizeof(*h) + 4 * points > max ||
	    (!lregs.trig.on && l584_trig_apply() != 0))
		goto out;
	decim = l584.rec / points;
	q0 = l584.post > 0 ? l584.post : -(int64_t)(points * pct / 100) * decim;
	if (!l584x.on || l584x.gen != lregs.gen || l584x.q.points != points || l584x.q.decim != decim ||
	    l584x.q.bins != l584.ris || l584x.q.q0 != q0 || !ris_same_vert()) {
		if (lc584_ris_init(&l584x.q, l584.ris, points, decim, q0) != 0)
			goto out;
		l584x.on = true;
		l584x.gen = lregs.gen;
		l584x.tries = 0;
		l584x.trigs = 0;
		memcpy(l584x.gain, lregs.gain, sizeof(l584x.gain));
		memcpy(l584x.offset, lregs.offset, sizeof(l584x.offset));
	}
	n = lc584_ris_rec(&l584x.q, &delay);
	/* as many as the memory holds, and not many more than are still missing */
	count = 4 * (l584x.q.need - l584x.q.have);
	count = count < 8 ? 8 : count > L584_RIS_BATCH ? L584_RIS_BATCH : count;
	while (count > 2 && lc584_seq_max(&lregs, count) < n)
		count--;
	while (!done) {
		rv = lc584_seq_arm(&bus, &lregs, n, delay, count);
		if (rv != 0)
			goto fail;
		l584x.gen = lregs.gen;
		for (k = 0; k < count; k++) {
			dt = rtems_clock_get_uptime_nanoseconds() - t0;
			rv = dt < tmo ? l584_hw_wait(tmo - dt, true) : 0;
			if (rv != 1)
				break;
			rv = lc584_seq_next(&bus, &lregs, k, count, &l584s.info[k]);
			if (rv != 0)
				goto fail;
			rv = 1;
		}
		if (k < count && rv != -EINTR && lc584_acq_stop(&bus, &lregs, &ai) == -EIO)
			goto fail;
		if (rv == -EINTR || (rv >= 0 && !ris_same_vert())) {	/* something was set: from the start */
			l584x.on = false;
			if (rtems_clock_get_uptime_nanoseconds() - t0 < tmo)
				goto again;
			h->status = WAVE_ST_TIMEOUT | WAVE_ST_RIS;
			goto out;
		}
		if (rv < 0)
			goto fail;
		for (i = 0; i < k; i++) {
			rv = ris_take(i);
			if (rv == -EIO)
				goto fail;
		}
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		done = l584x.q.have == l584x.q.need || l584x.tries > L584_RIS_EXTRA;
		if (!done && dt >= tmo)
			break;
	}
	h->status = WAVE_ST_RIS;
	h->seg_done = (uint16_t)l584x.q.have;
	h->seg = (uint16_t)l584x.q.need;
	h->roll_first = (uint32_t)l584x.trigs;
	if (!done && !(req->flags & WAVE_REQ_AUTO)) {
		h->status |= WAVE_ST_TIMEOUT;		/* goes on with the next request */
		goto out;
	}
	if (l584x.q.have != 0) {
		h->status |= WAVE_ST_TRIGGERED;
		ris_fill();
	} else {
		if (ris_untriggered(n, delay) != 0)
			goto fail;
		h->status |= WAVE_ST_AUTO;
	}
	l584x.on = false;				/* the next one is new */
	h->points = (uint16_t)points;
	h->decim = decim;
	h->rec_points = points * decim;
	h->sample_ns = 0.5 / l584x.q.bins;
	h->trig_pos = (float)(-(double)q0 / decim);
	l584_trig_hdr(h, l584.src);
	for (ch = 0; ch < 4; ch++) {
		wave_ch_lc584(&h->ch[ch], (int)ch);
		if (!(req->ch_mask & (1u << ch)))
			continue;
		memcpy(data + nch++ * points, l584x.out[ch], points);
		h->ch_mask |= (uint8_t)(1u << ch);
	}
	goto out;
fail:
	lc584_acq_stop(&bus, &lregs, &ai);
	l584x.on = false;
	h->status = WAVE_ST_ERROR;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return sizeof(*h) + (size_t)nch * h->points;
}

/*
 * The level crossings of the record in the buffer memory for a frame (WAVE_REQ_CROSS), between the levels that the
 * histograms of its channels give, ch1 first. The frame does without them when the search fails: x->inputs 0.
 */
static int l584_edge_read(void *ctx, uint32_t first, unsigned step, unsigned n, int8_t *out)
{
	return lc584_in_read(&bus, &lregs, *(const int *)ctx, first, out, n, step, l584.stride && step > 1);
}

/* and of the inputs in edge_mask, how long the edges there take: ed */
static void wave_cross_find(const struct wave_req *req, const struct lc584_hist *h, struct lc584_cross *x, struct wave_edges ed[4])
{
	const uint32_t *counts = h->out;
	uint8_t recs[4];
	double base[4], top[4];
	struct wp_edges e;
	unsigned k;

	x->inputs = 0;
	x->first = h->first;
	x->n = h->n;
	x->max = WAVE_CROSS_MAX;
	for (k = 0; k < 4; k++) {
		if (!(req->ch_mask & (1u << k)) || lc584_in_recs(&lregs, (int)k, recs) == 0)
			continue;
		x->level[k] = x->hyst[k] = 0;
		x->count[k] = 0;
		if ((req->cross_mask & (1u << k)) && wp_levels(counts, &base[k], &top[k])) {
			x->inputs |= (uint8_t)(1u << k);
			x->level[k] = (float)((base[k] + top[k]) / 2);
			x->hyst[k] = (float)(WP_HYST * (top[k] - base[k]));
		}
		counts += WAVE_HIST_CODES;
	}
	if (x->inputs != 0 && lc584_crossings(&bus, &lregs, x) != 0) {
		l584_cross_bad++;
		x->inputs = 0;
	}
	for (k = 0; k < 4; k++) {
		int in = (int)k;

		wave_edges_set(&ed[k], NULL, NULL, 0);
		if (!(x->inputs & req->edge_mask & (1u << k)))
			continue;
		if (wp_edges_find(x->at[k], x->count[k], LC584_CROSS_FRAC, x->count[k] == x->max, h->first, h->first + h->n, base[k],
		    top[k], l584_edge_read, &in, &e) == 0)
			wave_edges_set(&ed[k], e.mean, e.n, e.less);
		else
			l584_cross_bad++;
	}
}

/*
 * WAVE_REQ_BURST: the record that has just ended is segment 0 of a sequence; takes it and more of them, count in all at most,
 * for as long as they and reading them (read_ns each) fit into ns. How many, all ended, or < 0 with none on its way.
 */
static int burst_take(unsigned count, uint64_t ns, uint64_t read_ns)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds(), next = l584_fill_ns() + read_ns;
	struct lc584_acq_info ai;
	uint64_t used;
	unsigned k;
	bool more;
	int rv;

	for (k = 0;; k++) {
		used = rtems_clock_get_uptime_nanoseconds() - t0 + k * read_ns;
		more = k + 1 < count && used + next < ns;
		rv = lc584_seq_next(&bus, &lregs, k, more ? count : k + 1, &l584s.info[k]);
		if (rv != 0) {
			lc584_acq_stop(&bus, &lregs, &ai);
			return rv;
		}
		if (!more)
			return (int)k + 1;
		rv = l584_hw_wait(ns - used - read_ns, true);
		if (rv != 1) {
			if (rv == -EIO || lc584_acq_stop(&bus, &lregs, &ai) == -EIO)
				return -EIO;
			return rv == -EINTR ? rv : (int)k + 1;	/* no trigger any more: those there are */
		}
	}
}

/* the first n segments behind the frame h of the one after them, as many as max has room for */
static int burst_read(struct wave_hdr *h, unsigned n, size_t max)
{
	uint8_t *to = (uint8_t *)h + wave_burst_at(h);
	const size_t size = wave_sweep_size(h);
	struct lc584_acq_info ai;
	unsigned i, k;
	float pos;
	int rv;

	for (i = 0; i < n && wave_burst_at(h) + (h->roll_first + 1) * size <= max; i++) {
		rv = seq_fetch(i, &ai);
		if (rv == -ERANGE)
			continue;
		if (rv != 0)
			return rv;
		pos = (float)(ai.pos / h->decim);
		memcpy(to, &pos, sizeof(pos));
		to += sizeof(pos);
		for (k = 0; k < 4; k++) {
			if (!(h->ch_mask & (1u << k)))
				continue;
			rv = lc584_in_read(&bus, &lregs, (int)k, 0, (int8_t *)to, h->points, h->decim, l584.stride && h->decim > 1);
			if (rv != 0)
				return rv;
			to += h->points;
		}
		h->roll_first++;
		h->status |= WAVE_ST_BURST;
	}
	return 0;
}

size_t wave_frame_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	unsigned pct = req->trig_pct != 0 ? req->trig_pct : 50, k, n = 0, nch = 0;
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	uint64_t tmo = (uint64_t)(req->timeout_ms != 0 ? req->timeout_ms : 1) * 1000000u;
	bool force = req->flags & WAVE_REQ_FORCE, found, hw;
	struct lc584_acq_info ai;
	uint32_t rec, decim, nacq, ns, pre, first;
	double pos = 0;
	int src, rv = 0;
	uint8_t recs[4];
	static uint32_t counts[4 * WAVE_HIST_CODES];
	struct lc584_peaks pk = { 0, 0, 0, NULL };
	struct lc584_hist hs = { 0, 0, 0, NULL };
	static struct lc584_cross cr;
	static struct wave_edges edges[4];
	const uint16_t gate[2] = { req->hist_from, req->hist_to };
	unsigned group = 0, sweeps = 1;

	if (req->flags & WAVE_REQ_ROLL)
		return wave_roll_lc584(req, seq, out, max);
	if (req->flags & WAVE_REQ_SEQ)
		return wave_seq_lc584(req, seq, out, max);
	if (l584.ris != 0 && !(req->flags & WAVE_REQ_FORCE))
		return wave_ris_lc584(req, seq, out, max);
	wave_hdr_init(h, seq, points);
	h->trig_level_div = NAN;
	nch = wave_ch_count(req->ch_mask);
	rtems_recursive_mutex_lock(&cmd_lock);
	l584_bg_stop();
	rtems_recursive_mutex_unlock(&cmd_lock);
	for (;;) {
		rtems_recursive_mutex_lock(&cmd_lock);
		t0 += l584_zero_hold();
		if (!bus_ready || !lc584_ready || points < 16 || points > wave_points_max(req->ch_mask) ||
		    points > l584.rec || pct > 100 || sizeof(*h) + nch * points > max)
			goto fail;
		decim = l584.rec / points;
		rec = points * decim;
		/* FORCE: the record only, no search (the demodulator's full-rate records) */
		nacq = force ? rec : rec + (rec > L584_SEARCH_MIN ? rec : L584_SEARCH_MIN);
		nacq = nacq < LC584_ACQ_MIN ? LC584_ACQ_MIN : nacq < lc584_acq_max(&lregs) ? nacq : lc584_acq_max(&lregs);
		ns = nacq / decim;			/* source points read */
		ns = ns < sizeof(l584_src) ? ns : sizeof(l584_src);
		pre = points * pct / 100;
		src = l584.src;
		hw = l584.hw && !force;
		if (hw) {
			uint64_t dt = rtems_clock_get_uptime_nanoseconds() - t0;

			if (l584r.on || (!lregs.trig.on && l584_trig_apply() != 0))
				goto fail;
			nacq = rec < LC584_ACQ_MIN ? LC584_ACQ_MIN : rec;
			ns = nacq / decim;
			if (lc584_acq_arm_trig(&bus, &lregs, nacq, l584.post > 0 ? -l584.post :
			    (int64_t)pre * decim) != 0)
				goto fail;
			rv = l584_hw_wait(tmo > dt ? tmo - dt : 0, true);
			/* pairs of extremes take several ms a sweep: no burst with them */
			sweeps = decim > 1 && (req->flags & WAVE_REQ_PEAK) ? 1 : 1 + wave_burst_more(req);
			while (sweeps > 1 && lc584_seq_max(&lregs, sweeps) < nacq)
				sweeps--;
			if (rv == 1 && sweeps > 1) {
				rv = burst_take(sweeps, wave_burst_ms(req) * 1000000ull, L584_READ_NS(lregs.n, nch * points));
				if (rv < 0 && rv != -EINTR)
					goto fail;
				sweeps = rv > 0 ? (unsigned)rv : 1;
				if (rv > 0) {
					ai = l584s.info[sweeps - 1];
					lc584_seq_select(&lregs, sweeps - 1);
				}
				found = rv > 0;
			} else {
				sweeps = 1;
				found = rv == 1;
				if (rv == -EIO || (found ? lc584_acq_take(&bus, &lregs, &ai) :
				    lc584_acq_stop(&bus, &lregs, &ai)) != 0)
					goto fail;
			}
			if (rv == -EINTR && rtems_clock_get_uptime_nanoseconds() - t0 < tmo) {
				rtems_recursive_mutex_unlock(&cmd_lock);	/* set up anew */
				continue;
			}
			if (rv == -EINTR || (!found && !(req->flags & WAVE_REQ_AUTO)))
				break;			/* no record: WAVE_ST_TIMEOUT below */
			if ((req->flags & WAVE_REQ_HIST) && decim > 1 && points <= WAVE_POINTS_MAX && nacq == rec &&
			    gate[0] < gate[1] && gate[1] <= points) {
				hs = (struct lc584_hist) { req->ch_mask, gate[0] * decim, (gate[1] - 1u - gate[0]) * decim + 1, counts };
				if (lc584_dig_at(&lregs, hs.first) == lc584_dig_at(&lregs, hs.first + hs.n))
					hs.n = 0;
			}
			if ((req->flags & WAVE_REQ_PEAK) && decim > 1 && points <= WAVE_POINTS_MAX && nacq == rec) {
				for (k = nch = 0; k < 4; k++)
					if ((req->ch_mask & (1u << k)) && lc584_in_recs(&lregs, (int)k, recs) != 0)
						nch++;
				group = wave_peak_group(points, decim);
				pk = (struct lc584_peaks) { req->ch_mask, group * decim, (points + group - 1) / group,
				    data + nch * points };
				if (sizeof(*h) + nch * (points + 2 * pk.count) > max)
					goto fail;
			}
			if (lc584_acq_transfer_find(&bus, &lregs, &ai, &pk, hs.n != 0 ? &hs : NULL) != 0)
				goto fail;
			if (hs.n != 0 && (req->flags & WAVE_REQ_CROSS))
				wave_cross_find(req, &hs, &cr, edges);
			pos = found ? ai.pos / decim : 0;
			break;
		}
		/* the software search needs the source's own record */
		if (!force && lc584_in_recs(&lregs, src, recs) == 0)
			force = true;
		if (lc584_acq(&bus, &lregs, nacq, L584_WAIT_MS, l584_delay, NULL, &ai) != 0 || (!force &&
		    lc584_in_read(&bus, &lregs, src, 0, l584_src, ns, decim, l584.stride && decim > 1) != 0))
			goto fail;
		found = !force &&
		    lc584_edge(l584_src, pre, ns - (points - pre), l584.level, L584_HYST, l584.falling, &pos);
		if (found || force || rtems_clock_get_uptime_nanoseconds() - t0 >= tmo)
			break;
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(1));
	}
	h->decim = decim;
	h->rec_points = rec;
	h->sample_ns = lc584_period_ps(&lregs) / 1000.0;
	for (k = 0; k < 4; k++)
		wave_ch_lc584(&h->ch[k], (int)k);
	l584_trig_hdr(h, src);
	if (hw && rv == -EINTR) {
		h->status = WAVE_ST_TIMEOUT;		/* the set-up kept changing: nothing to show */
		goto out;
	}
	if (found) {
		/* in points; pos >= pre, and the frame ends before ns. The hardware puts the trigger there itself. */
		first = hw ? 0 : (uint32_t)pos - pre;
		h->status = WAVE_ST_TRIGGERED;
		h->trig_pos = (float)(pos - first);
	} else if (req->flags & (WAVE_REQ_AUTO | WAVE_REQ_FORCE)) {
		first = ns - points;
		h->status = WAVE_ST_AUTO;
	} else {
		h->status = WAVE_ST_TIMEOUT;
		goto out;
	}
	for (k = 0; k < 4; k++) {
		/* an input that is not acquired has no samples: it is left out of the frame */
		if (!(req->ch_mask & (1u << k)) || lc584_in_recs(&lregs, (int)k, recs) == 0)
			continue;
		if ((int)k == src && !force && !hw)
			memcpy(data + n * points, l584_src + first, points);
		else if (lc584_in_read(&bus, &lregs, (int)k, first * decim, data + n * points, points, decim,
		    l584.stride && decim > 1) != 0)
			goto fail;
		h->ch_mask |= (uint8_t)(1u << k);
		n++;
	}
	if (pk.count != 0) {
		h->status |= WAVE_ST_PEAK;
		h->seg = (uint16_t)pk.count;
		h->seg_done = (uint16_t)group;
	}
	if (hs.n != 0) {
		const size_t at = wave_hist_at(h);

		h->status |= WAVE_ST_HIST;
		if (wave_frame_size(h) > max)
			goto fail;
		memcpy(out + at, gate, sizeof(gate));
		memcpy(out + at + sizeof(gate), counts, n * WAVE_HIST_CODES * sizeof(counts[0]));
	}
	if (hs.n != 0 && (req->flags & WAVE_REQ_CROSS)) {
		uint8_t *to = out + wave_cross_at(h);

		_Static_assert(WAVE_CROSS_FRAC == LC584_CROSS_FRAC && WAVE_CROSS_UP == LC584_CROSS_UP &&
		    WAVE_CROSS_MAX <= LC584_CROSS_MAX, "crossings");
		h->status |= WAVE_ST_CROSS | (req->edge_mask != 0 ? WAVE_ST_EDGES : 0);
		if (wave_frame_size(h) > max)
			goto fail;
		for (k = 0; k < 4; k++) {
			static struct wave_cross wc;

			if (!(h->ch_mask & (1u << k)))
				continue;
			memset(&wc, 0, sizeof(wc));
			wc.n = WAVE_CROSS_NONE;
			if (cr.inputs & (1u << k)) {
				wc.n = cr.count[k];
				wc.level = cr.level[k];
				wc.hyst = cr.hyst[k];
				memcpy(wc.at, cr.at[k], wc.n * sizeof(wc.at[0]));
			}
			memcpy(to, &wc, sizeof(wc));
			to += sizeof(wc);
		}
		for (k = 0; req->edge_mask != 0 && k < 4; k++)
			if (h->ch_mask & (1u << k)) {
				memcpy(to, &edges[k], sizeof(edges[k]));
				to += sizeof(edges[k]);
			}
	}
	if (sweeps > 1 && burst_read(h, sweeps - 1, max) != 0)
		goto fail;
	goto out;
fail:
	h->status = WAVE_ST_ERROR;
	h->ch_mask = 0;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return wave_frame_size(h);
}
