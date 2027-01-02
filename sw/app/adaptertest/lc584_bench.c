/*
 * Measurements of the LC584 for the tools on the PC (tools/README.md), which judge them: records read in several ways, peak detect,
 * level crossings, transfers by words and DMA, trigger positions, level, interleave and delay corrections.
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <rtems.h>

#include "adapter.h"
#include "app.h"
#include "edma.h"
#include "net.h"

/* lc584 rec: a decimated read both ways, compared, with the time each took */
int lc584_rec_check(int ch, uint32_t first, unsigned n, unsigned decim)
{
	static int8_t b[WAVE_POINTS_MAX];
	uint64_t t0, t1, t2;
	unsigned i, same = 0;

	if (ch < 0 || ch > 3 || n == 0 || n > WAVE_POINTS_MAX || decim == 0) {
		printf("rec: <ch 1..4> <first> <points 1..%u> <decim> (decimal)\n", WAVE_POINTS_MAX);
		return 1;
	}
	t0 = rtems_clock_get_uptime_nanoseconds();
	if (lc584_rec_read(&bus, ch, first, l584_src, n, decim, false) != 0)
		return printf("rec: BERR or out of range\n"), 1;
	t1 = rtems_clock_get_uptime_nanoseconds();
	if (lc584_rec_read(&bus, ch, first, b, n, decim, true) != 0)
		return printf("rec: BERR or out of range\n"), 1;
	t2 = rtems_clock_get_uptime_nanoseconds();
	for (i = 0; i < n; i++)
		same += l584_src[i] == b[i];
	printf("blocks %llu us, stride %llu us; %u of %u points agree; first points:",
	    (unsigned long long)(t1 - t0) / 1000, (unsigned long long)(t2 - t1) / 1000, same, n);
	for (i = 0; i < n && i < 16; i++)
		printf(" %d/%d", l584_src[i], b[i]);
	printf("\n");
	return same != n;
}

/*
 * lc584 seam: a 2 M ring at 1 MS/s without a trigger, chips a and b of channel D, path d read round the two places
 * where the recording goes from one to the other (1.05 s and 2.10 s after the start). Every change of either status is
 * printed with the counters before and after it. It shows what a stop on such a block reads (stop_block()).
 */
int l584_seam(void)
{
	static struct { uint32_t us; uint8_t st[2]; uint16_t ea[2]; } log[24];
	const uint32_t div = lregs.div_n;
	struct lc584_acq_info ai;
	uint64_t t0, now, t_end;
	unsigned n = 0, k, i, pass;
	uint8_t hi, lo;
	int rv = 0;

	if (!lc584_ready || lc584_acq_max(&lregs) != LC584_ACQ_MAX) {
		printf("lc584 seam: after lc584 init, with four inputs and 256K MAM424s\n");
		return 1;
	}
	l584_bg_stop();
	lc584_rate_set(&lregs, lregs.s2edge ? 4000 : 2000);
	rv = lc584_acq_arm(&bus, &lregs, LC584_ACQ_MAX);
	t0 = rtems_clock_get_uptime_nanoseconds();
	for (pass = 1; rv == 0 && pass <= 2; pass++) {
		/* 16384 blocks of 64 us; the ring's second part ends lregs.seglen blocks after the start */
		const uint64_t at = (pass == 1 ? LC584_MAM_CHIP : lregs.seglen) * 64000ull;
		unsigned first = n;

		while (rtems_clock_get_uptime_nanoseconds() - t0 < at - 12000000u)
			rtems_task_wake_after(1);
		t_end = at + 3000000u;
		do {
			typeof(log[0]) s;

			now = rtems_clock_get_uptime_nanoseconds() - t0;
			s.us = (uint32_t)(now / 1000u);
			for (k = 0; k < 2; k++) {
				const uint32_t mam = LC584_MAM(3, 3, k);

				rv |= bus_read8(&bus, mam + MAM_SR, &s.st[k]);
				rv |= bus_read8(&bus, mam + MAM_EA, &hi) | bus_read8(&bus, mam + MAM_EA + 1, &lo);
				s.ea[k] = (uint16_t)(hi << 8 | lo);
			}
			/* every status change, and the counters of the blocks next to it */
			if (n < 24 && (n == first || s.st[0] != log[n - 1].st[0] || s.st[1] != log[n - 1].st[1] ||
			    (s.ea[0] <= 2 && s.ea[0] != log[n - 1].ea[0]) || (s.ea[1] <= 2 && s.ea[1] != log[n - 1].ea[1])))
				log[n++] = s;
		} while (rv == 0 && now < t_end);
	}
	lc584_acq_stop(&bus, &lregs, &ai);
	lregs.div_n = div;
	for (i = 0; i < n; i++)
		printf("%8u us: a st %02x ea %04x   b st %02x ea %04x\n", (unsigned)log[i].us, log[i].st[0], log[i].ea[0],
		    log[i].st[1], log[i].ea[1]);
	printf("lc584 seam: %s, ring %u blocks\n", rv == 0 ? "done" : "BERR", lregs.seglen);
	return rv != 0;
}

/* a checksum of cnt samples in their order, on from sum */
uint32_t l584_sum(uint32_t sum, const int8_t *s, uint32_t cnt)
{
	while (cnt-- != 0)
		sum = (sum ^ (uint8_t)*s++) * 16777619u;
	return sum;
}

/*
 * peak584 [<points> [<from> <to>]]: a record of the wave port's length, stopped by hand, into the buffer memory four
 * times: as it is, with the extremes of every column as a frame of so many points has them, with the histogram of points
 * from to to - 1, and with both. Then every word of it is read and what the MNX427s found compared; it is still the record of
 * the first time, so none of the stops lost a sample. Ends a sequence or roll; the lock is held.
 */
int cmd_peak584(int argc, char **argv)
{
	static int8_t out[4 * 2 * WAVE_PEAKS_MAX];
	static uint32_t counts[2][4 * WAVE_HIST_CODES], want[WAVE_HIST_CODES];
	const unsigned points = argc >= 2 ? (unsigned)strtoul(argv[1], NULL, 10) : 1000;
	const unsigned from = argc == 4 ? (unsigned)strtoul(argv[2], NULL, 10) : points / 10 + 1;
	const unsigned to = argc == 4 ? (unsigned)strtoul(argv[3], NULL, 10) : points - points / 10;
	struct lc584_peaks pk = { 0xf, 0, 0, out };
	struct lc584_hist hs = { 0xf, 0, 0, counts[0] };
	struct lc584_acq_info ai, ap;
	unsigned decim, group, k, j, i, n = 0, bad = 0, reads = 0;
	uint64_t t0, took[4];
	uint32_t at, end, cnt, m, h0, h1, first[4], sum[4];
	uint8_t recs[4];

	if (!lc584_ready || points < 16 || points > WAVE_POINTS_MAX || (decim = l584.rec / points) < 2 || argc == 3 || to > points ||
	    from + 4 > to) {
		printf("usage: peak584 [<points 16..%u> [<from> <to>]] (after lc584 init, half the record's samples or less)\n",
		    WAVE_POINTS_MAX);
		return 1;
	}
	hs.first = from * decim;
	hs.n = (to - 1 - from) * decim + 1;
	l584_bg_stop();
	group = wave_peak_group(points, decim);
	pk.width = group * decim;
	pk.count = (points + group - 1) / group;
	if (lc584_acq(&bus, &lregs, points * decim < LC584_ACQ_MIN ? LC584_ACQ_MIN : points * decim, L584_WAIT_MS, l584_delay,
	    NULL, &ai) != 0) {
		printf("peak584: no record\n");
		return 1;
	}
	for (i = 0; i < 4; i++) {
		t0 = rtems_clock_get_uptime_nanoseconds();
		hs.out = counts[i == 3];
		ap = ai;
		if (lc584_acq_transfer_find(&bus, &lregs, i == 0 ? &ai : &ap, i & 1 ? &pk : NULL, i & 2 ? &hs : NULL) != 0)
			goto berr;
		took[i] = rtems_clock_get_uptime_nanoseconds() - t0;
		end = lc584_dig_at(&lregs, pk.count * pk.width);
		for (k = 0; i == 0 && k < 4; k++)
			for (first[k] = sum[k] = 2166136261u, at = 0; at < end; at += cnt) {
				cnt = end - at < sizeof(l584_src) ? end - at : sizeof(l584_src);
				if (lc584_rec_read(&bus, k, at, l584_src, cnt, 1, false) != 0)
					goto berr;
				first[k] = l584_sum(first[k], l584_src, cnt);
			}
	}
	h0 = lc584_dig_at(&lregs, hs.first);
	h1 = lc584_dig_at(&lregs, hs.first + hs.n);
	printf("%u points of %u samples, %.3f ns; %u columns of %u\n", points, decim, lc584_period_ps(&lregs) / 1000.0, pk.count,
	    (unsigned)pk.width);
	printf("transfer of %u samples a digitizer: %.2f ms (%.4f us a sample), with the columns %.2f, the histogram %.2f, both %.2f\n",
	    (unsigned)lregs.n, took[0] * 1e-6, took[0] * 1e-3 / lregs.n, took[1] * 1e-6, took[2] * 1e-6, took[3] * 1e-6);
	for (k = 0; k < 4; k++) {
		const unsigned c = lc584_in_recs(&lregs, (int)k, recs);
		const int8_t *p = out + 2 * n * pk.count;
		unsigned wrong = 0, wide = 0;
		uint32_t total = 0, differ = 0;
		int span = 0;

		if (c == 0)
			continue;
		memset(want, 0, sizeof(want));
		for (j = 0; j < pk.count; j++) {
			int lo = 127, hi = -128;

			end = lc584_dig_at(&lregs, (j + 1) * pk.width);
			for (i = 0; i < c; i++)
				for (at = lc584_dig_at(&lregs, j * pk.width); at < end; at += cnt) {
					cnt = end - at < sizeof(l584_src) ? end - at : sizeof(l584_src);
					if (lc584_rec_read(&bus, recs[i], at, l584_src, cnt, 1, false) != 0)
						goto berr;
					sum[recs[i]] = l584_sum(sum[recs[i]], l584_src, cnt);
					for (m = 0; m < cnt; m++) {
						lo = l584_src[m] < lo ? l584_src[m] : lo;
						hi = l584_src[m] > hi ? l584_src[m] : hi;
						if (at + m >= h0 && at + m < h1)
							want[l584_src[m] + 128]++;
					}
					reads += cnt;
				}
			if (p[2 * j] != lo || p[2 * j + 1] != hi) {
				if (wrong++ < 4)
					printf("  ch%u column %u: %d..%d, the memory has %d..%d\n", k + 1, j, p[2 * j], p[2 * j + 1], lo, hi);
			}
			span = hi - lo > span ? hi - lo : span;
			wide += hi - lo > 8;
		}
		for (i = 0; i < c; i++) {
			wrong += ap.min[recs[i]] != ai.min[recs[i]] || ap.max[recs[i]] != ai.max[recs[i]];
			if (sum[recs[i]] != first[recs[i]]) {
				printf("  ch%u: another record than without columns and histogram\n", k + 1);
				wrong++;
			}
		}
		for (i = 0; i < WAVE_HIST_CODES; i++) {
			total += want[i];
			differ += want[i] != counts[0][n * WAVE_HIST_CODES + i] || want[i] != counts[1][n * WAVE_HIST_CODES + i];
		}
		printf("ch%u: %u of %u columns wrong, up to %d codes high, %u more than 8; %u of 256 counts wrong, %u samples in them\n",
		    k + 1, wrong, pk.count, span, wide, (unsigned)differ, (unsigned)total);
		wrong += differ;
		bad += wrong;
		n++;
	}
	printf("peak584: %s, %u samples compared\n", bad == 0 ? "exact" : "WRONG", reads);
	return bad != 0;
berr:
	printf("peak584: bus error\n");
	return 1;
}

/*
 * cross584 [<hysteresis %> [<from %> <to %>]]: a record of the wave port's length, stopped by hand, and where each input
 * crosses the middle between its extremes, by the MNX427s and by a look at every sample of its first digitizer. The
 * hysteresis is of the height, the part of the record; 0 and an input without a signal fill the lists soonest. Ends a sequence
 * or roll; the lock is held.
 */
int cmd_cross584(int argc, char **argv)
{
	static struct lc584_cross x;
	const double hyst = argc >= 2 ? strtod(argv[1], NULL) : 20;
	const double from = argc == 4 ? strtod(argv[2], NULL) : 0, to = argc == 4 ? strtod(argv[3], NULL) : 100;
	struct lc584_acq_info ai;
	uint64_t t0, t1, t2;
	uint32_t at, cnt, m, h0, h1, last, reads = 0;
	unsigned k, bad = 0;
	uint8_t recs[4];
	int rv;

	if (!lc584_ready || argc == 3 || argc > 4 || !(hyst >= 0 && hyst <= 90) || !(from >= 0 && to <= 100 && to > from)) {
		printf("usage: cross584 [<hysteresis, %% of the height> [<from %%> <to %%>]] (after lc584 init)\n");
		return 1;
	}
	l584_bg_stop();
	if (lc584_acq(&bus, &lregs, l584.rec < LC584_ACQ_MIN ? LC584_ACQ_MIN : l584.rec, L584_WAIT_MS, l584_delay, NULL, &ai) != 0) {
		printf("cross584: no record\n");
		return 1;
	}
	t0 = rtems_clock_get_uptime_nanoseconds();
	if (lc584_acq_transfer(&bus, &lregs, &ai) != 0)
		goto berr;
	t1 = rtems_clock_get_uptime_nanoseconds();
	x.inputs = 0xf;
	x.first = (uint32_t)(l584.rec * from / 100);
	x.n = (uint32_t)(l584.rec * (to - from) / 100);
	x.max = LC584_CROSS_MAX;
	for (k = 0; k < 4; k++) {
		if (lc584_in_recs(&lregs, (int)k, recs) == 0)
			continue;
		x.level[k] = (ai.min[recs[0]] + ai.max[recs[0]]) / 2.0f;
		x.hyst[k] = (float)((ai.max[recs[0]] - ai.min[recs[0]]) * hyst / 100);
	}
	if ((rv = lc584_crossings(&bus, &lregs, &x)) != 0) {
		printf("cross584: %s after %u scans, again %u\n", strerror(-rv), x.scans, x.again);
		return 1;
	}
	t2 = rtems_clock_get_uptime_nanoseconds();
	h0 = lc584_dig_at(&lregs, x.first);
	h1 = lc584_dig_at(&lregs, x.first + x.n);
	printf("%u samples a digitizer, %.3f ns: transfer %.2f ms; crossings in %u of them %.2f ms, %u scans, again %u, at an end %u, "
	    "odd %u\n",
	    (unsigned)lregs.n, lc584_period_ps(&lregs) / 1000.0, (t1 - t0) * 1e-6, (unsigned)(h1 - h0), (t2 - t1) * 1e-6, x.scans,
	    x.again, x.ends, x.odd);
	bad = x.odd;
	for (k = 0; k < 4; k++) {
		const unsigned c = lc584_in_recs(&lregs, (int)k, recs);
		const float lv = x.level[k], half = x.hyst[k] / 2;
		unsigned n = 0, wrong = 0;
		int side = 0;
		float y1 = 0, a = 0;

		if (c == 0)
			continue;
		for (at = h0, last = 0; at < h1 && n < x.max; at += cnt) {
			cnt = h1 - at < sizeof(l584_src) ? h1 - at : sizeof(l584_src);
			if (lc584_rec_read(&bus, recs[0], at, l584_src, cnt, 1, false) != 0)
				goto berr;
			reads += cnt;
			for (m = 0; m < cnt && n < x.max; m++) {
				const float y = l584_src[m];
				const int s = y >= lv && y >= lv + half ? 1 : y < lv - half ? -1 : 0;

				if (at + m > h0 && (y >= lv) != (y1 >= lv)) {
					last = at + m;
					a = (lv - y1) / (y - y1);
				}
				y1 = y;
				if (s == 0 || s == side)
					continue;
				if (side != 0) {
					const uint32_t e = n < x.count[k] ? x.at[k][n] : 0, p = e & ~LC584_CROSS_UP;
					const uint32_t step = LC584_CROSS_FRAC * c;

					/* between the same two samples of the first digitizer; alone, at the same place */
					if (n >= x.count[k] || (e >> 31) != (s > 0) || p < (last - 1) * step || p > last * step ||
					    (c == 1 && fabsf((float)(p - (last - 1) * step) - a * step) > 1)) {
						if (wrong++ < 4)
							printf("  ch%u crossing %u: %.2f%c, the samples have %.2f%c\n", k + 1, n, (double)p / step,
							    e >> 31 ? '+' : '-', last - 1 + a, s > 0 ? '+' : '-');
					}
					n++;
				}
				side = s;
			}
		}
		wrong += n < x.count[k] ? x.count[k] - n : 0;
		printf("ch%u: level %.1f, hysteresis %.1f: %u crossings, by the samples %u, %u wrong", k + 1, lv, x.hyst[k], x.count[k],
		    n, wrong);
		if (x.count[k] > 2)
			printf("; the first %.2f us, every other %.4f us apart",
			    (x.at[k][0] & ~LC584_CROSS_UP) * (double)lc584_period_ps(&lregs) * 1e-6 / LC584_CROSS_FRAC,
			    ((x.at[k][(x.count[k] - 1) / 2 * 2] & ~LC584_CROSS_UP) - (double)(x.at[k][0] & ~LC584_CROSS_UP)) /
			    ((x.count[k] - 1) / 2) * lc584_period_ps(&lregs) * 1e-6 / LC584_CROSS_FRAC);
		printf("\n");
		bad += wrong;
	}
	printf("cross584: %s, %u samples looked at; %u frames without their crossings so far\n", bad == 0 ? "exact" : "WRONG",
	    (unsigned)reads, l584_cross_bad);
	return bad != 0;
berr:
	printf("cross584: bus error\n");
	return 1;
}

/*
 * ad words: the buffer memory read with 1, 2, 4, 8 and 16 words an instruction, at the pause there is (ad gap): time a word and
 * whether they are right (lc584_buf_read() takes 16 where it can). Overwrites a block of each channel's buffer memory, as clock test does.
 */
#define WORDS_N		1024u
int words_test(unsigned passes)
{
	static uint16_t want[WORDS_N + 1], got[WORDS_N];
	static uint32_t seed = 1;
	const uint32_t at = 32 * 1024 - 1;	/* each read gives the word before: the one after it starts at an even 32 bytes */
	unsigned bad[5] = { 0 }, berr = 0, first = 0, p, ch, k, i;
	uint64_t ns[5] = { 0 }, t0;
	uint16_t stale;
	int rv;

	l584_bg_stop();
	for (p = 0; p < passes; p++)
		for (ch = 0; ch < 4; ch++) {
			const uint32_t a = LC584_BUF(ch) + 2 * at;

			for (i = 0; i <= WORDS_N; i++) {
				seed = seed * 1664525u + 1013904223u;
				want[i] = (uint16_t)(seed >> 16);
			}
			lc584_window(&bus, LC584_WIN_BUF);
			if (bus_write16_block(&bus, a, want, WORDS_N + 1) != 0)
				berr++;
			for (k = 0; k < 5; k++) {
				memset(got, 0, sizeof(got));
				if (bus_read16(&bus, a, &stale) != 0)
					berr++;
				t0 = rtems_clock_get_uptime_nanoseconds();
				rv = 0;
				if (k == 0)
					rv = bus_read16_block(&bus, a + 2, got, WORDS_N);
				else
					for (i = 0; i < WORDS_N; i += 1u << k)
						bus.port->rd16_words(bus.port->ctx, (a + 2 + 2 * i) & (BUS_WINDOW - 1), got + i, 1u << k);
				ns[k] += rtems_clock_get_uptime_nanoseconds() - t0;
				if (rv != 0 || bus_read16(&bus, a, &stale) != 0)	/* (finds a BERR of the block, too) */
					berr++;
				for (i = 0; i < WORDS_N; i++)
					if ((want[i] ^ got[i]) & 0xff00) {	/* the memory keeps a sample, the high byte */
						if (first++ == 0)
							printf("ch%u word %u, %u an instruction: %04x and not %04x\n", ch + 1, i,
							    1u << k, got[i], want[i]);
						bad[k]++;
					}
			}
			lc584_window(&bus, LC584_WIN_REGS);
		}
	printf("%d ns between two bus cycles, %u words each:\n", adapter_gap(0), passes * 4 * WORDS_N);
	for (k = 0; k < 5; k++)
		printf("%2u an instruction: %4u ns a word, %u wrong\n", 1u << k, (unsigned)(ns[k] / (passes * 4 * WORDS_N)), bad[k]);
	printf("%u cycles without an answer\n", berr);
	return berr != 0 || first != 0;
}

/*
 * ad dma: samples of the buffer memory, every one, every 2nd and every 10th, by the processor's reads and by the DMA
 * controller, as words and as bytes (the sample's half of the word alone, which come packed). Time a sample, with the set-up,
 * and whether they are right. Overwrites a block of each channel's buffer memory.
 */
#define DMA_N		1024u
#define DMA_STEP	10u
int dma_test(unsigned passes)
{
	static const unsigned step[] = { 1, 2, DMA_STEP }, count[] = { DMA_N, 104 };
	static uint16_t want[DMA_N * DMA_STEP + 1], got[DMA_N];
	static uint16_t *dma;
	static uint32_t seed = 1;
	const uint32_t at = 32 * 1024 - 1;		/* all of it in one page: 128 KB */
	unsigned bad[2][3][3] = { { { 0 } } }, berr = 0, first = 0, p, ch, c, s, m, i;
	uint64_t ns[2][3][3] = { { { 0 } } }, t0;
	uint16_t stale;
	uint8_t v;
	int rv;

	rv = edma_init();
	if (rv != 0) {
		printf("ad dma: no DMA controller: %s\n", strerror(-rv));
		return 1;
	}
	if (dma == NULL && (dma = rtems_cache_coherent_allocate(DMA_N * sizeof(*dma), 64, 0)) == NULL) {
		printf("ad dma: no memory\n");
		return 1;
	}
	l584_bg_stop();
	for (p = 0; p < passes; p++)
		for (ch = 0; ch < 4; ch++) {
			const uint32_t a = LC584_BUF(ch) + 2 * at;

			for (i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
				seed = seed * 1664525u + 1013904223u;
				want[i] = (uint16_t)(seed >> 16);
			}
			lc584_window(&bus, LC584_WIN_BUF);
			if (bus_write16_block(&bus, a, want, sizeof(want) / sizeof(want[0])) != 0)
				berr++;
			for (c = 0; c < 2; c++)
				for (s = 0; s < 3; s++)
					for (m = 0; m < 3; m++) {
						const uint32_t from = a + 2 * step[s];	/* each read gives the word of the one before */
						const uintptr_t cs0 = ADAPTER_CS0 + (from & (BUS_WINDOW - 1));

						memset(dma, 0, DMA_N * sizeof(*dma));
						memset(got, 0, sizeof(got));
						if (bus_read16(&bus, a, &stale) != 0)
							berr++;
						t0 = rtems_clock_get_uptime_nanoseconds();
						if (m == 0)
							rv = step[s] == 1 ? bus_read16_burst(&bus, from, got, count[c]) :
							    bus_read16_stride(&bus, from, 2 * step[s], got, count[c]);
						else
							rv = edma_read(cs0, dma, m == 1 ? 2 : 1, (int)(2 * step[s]), count[c]);
						ns[c][s][m] += rtems_clock_get_uptime_nanoseconds() - t0;
						if (rv != 0 && m != 0) {
							lc584_window(&bus, LC584_WIN_REGS);
							printf("ad dma: ch%u, %u samples, every %u.: %s; no more DMA until the next start\n",
							    ch + 1, count[c], step[s], strerror(-rv));
							return 1;
						}
						if (rv != 0 || bus_read16(&bus, a, &stale) != 0)	/* (finds a BERR of the DMA, too) */
							berr++;
						for (i = 0; i < count[c]; i++) {
							/* the high byte of the board's word is the low one of the GPMC's */
							v = m == 0 ? (uint8_t)(got[i] >> 8) : m == 1 ? (uint8_t)dma[i] : ((uint8_t *)dma)[i];
							if (v == want[i * step[s]] >> 8)
								continue;
							if (first++ == 0)
								printf("ch%u, every %u., %s, sample %u: %02x and not %02x\n", ch + 1, step[s],
								    m == 0 ? "processor" : m == 1 ? "DMA words" : "DMA bytes", i, v,
								    want[i * step[s]] >> 8);
							bad[c][s][m]++;
						}
					}
			lc584_window(&bus, LC584_WIN_REGS);
		}
	printf("%d ns between two bus cycles, %u times each; ns a sample by the processor, by DMA in words, in bytes; wrong ones\n",
	    adapter_gap(0), passes * 4);
	for (c = 0; c < 2; c++)
		for (s = 0; s < 3; s++) {
			printf("%4u samples, every %2u.: ", count[c], step[s]);
			for (m = 0; m < 3; m++)
				printf(" %4u", (unsigned)(ns[c][s][m] / (passes * 4 * count[c])));
			printf(";  %u %u %u\n", bad[c][s][0], bad[c][s][1], bad[c][s][2]);
		}
	printf("%u cycles without an answer; traces %s\n", berr, adapter_dma(-1) ? "by DMA" : "by the processor");
	return berr != 0 || first != 0;
}

/*
 * trig584 probe <shots> [<points>]: triggered records at the present rate, the trigger in the middle. For each the
 * status, the stop block, the time registers, the position from them and the edge lc584_edge() finds next to it on
 * the source. The lock is held, so the wave port waits; it ends at the first shot without a trigger (1 s).
 */
int l584_probe(unsigned shots, uint32_t n)
{
	struct lc584_acq_info ai;
	unsigned i, good = 0;
	uint64_t t0, dt, sum_ns = 0;
	double x, d, sum = 0, sq = 0;
	uint32_t from, to;
	uint8_t st0, st1;
	unsigned itmb;
	int rv;

	printf("source ch%d %s, code %04x, %u samples of %.2f ns\n", l584.src + 1, l584.falling ? "falling" : "rising",
	    lregs.trig.code, (unsigned)n, lc584_period_ps(&lregs) / 1000.0);
	for (i = 0; i < shots; i++) {
		if (lc584_acq_arm_trig(&bus, &lregs, n, n / 2) != 0 || lc584_acq_poll(&bus, &st0) != 0) {
			printf("arm failed\n");
			return 1;
		}
		t0 = rtems_clock_get_uptime_nanoseconds();
		rv = l584_hw_wait(1000000000u, false);
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		itmb = bus_status(&bus) & STATUS_ITMB;
		if (rv != 1) {
			lc584_acq_poll(&bus, &st1);
			lc584_acq_stop(&bus, &lregs, &ai);
			printf("%u: %s; status %02x at the arm, %02x now, _ITMB %u, stop %u of %u\n", i,
			    rv == 0 ? "no trigger" : rv == -ETIMEDOUT ? "triggered, never complete" : "BERR", st0, st1,
			    itmb != 0, ai.stop, lregs.seglen);
			return 1;
		}
		if ((rv = lc584_acq_take(&bus, &lregs, &ai)) != 0 || (rv = lc584_acq_transfer(&bus, &lregs, &ai)) != 0 ||
		    (rv = lc584_in_read(&bus, &lregs, l584.src, 0, l584_src, n, 1, false)) != 0) {
			printf("%u: readout error %d; status %02x, stop %u of %u, IT %u, RT %lu, MCG %02x\n", i, rv, ai.mtb_st,
			    ai.stop, lregs.seglen, ai.it, (unsigned long)ai.rt, ai.mrt);
			return 1;
		}
		sum_ns += dt;
		/* the edge nearest to the position: from half a record's quarter before it on */
		from = ai.pos > n / 8 ? (uint32_t)ai.pos - n / 8 : 0;
		to = (uint32_t)ai.pos + n / 8 < n ? (uint32_t)ai.pos + n / 8 : n;
		d = NAN;
		while (lc584_edge(l584_src, from, to, l584.level, L584_HYST, l584.falling, &x)) {
			if (isnan(d) || fabs(x - ai.pos) < fabs(d))
				d = x - ai.pos;
			from = (uint32_t)x + 1;
		}
		if (!isnan(d)) {
			good++;
			sum += d;
			sq += d * d;
		}
		if (i < 24)
			printf("%2u: st %02x>%02x itmb %u %5lu us stop %3u IT %4u RT %3lu MCG %02x pos %8.3f edge %+8.3f (%d..%d)\n",
			    i, st0, ai.mtb_st, itmb != 0, (unsigned long)(dt / 1000), ai.stop, ai.it, (unsigned long)ai.rt,
			    ai.mrt, ai.pos, d, ai.min[LC584_FE_REC(l584.src)], ai.max[LC584_FE_REC(l584.src)]);
	}
	printf("%u of %u with the edge; less the position: mean %.3f samples (%.3f ns), rms about it %.3f; wait %.0f us\n",
	    good, shots, good ? sum / good : 0, good ? sum / good * lc584_period_ps(&lregs) / 1000.0 : 0,
	    good ? sqrt(fmax(0, sq / good - sum / good * sum / good)) : 0, (double)sum_ns / 1000 / shots);
	return 0;
}

/*
 * calbnc [default | <cal|off|passfail|trigout|trigrdy|dc> [square|pulse] [<Hz>] [<mV>]]: the CAL BNC as UTILITIES,
 * CAL BNC Setup sets it (lc584_calbnc). What is left out stays as it was; Hz 500 .. 2000000 in 1-2-5 steps, mV
 * 50 .. 1000 into 1 Mohm. Alone it shows the set-up.
 */
/*
 * roll584 <us a sample> <blocks> [word|byte]: the roll probe (docs/12 §11.21). Arms a free-running acquisition at
 * that sample period with roll on, polls letter a's reference chip every tick for a block (ST bit 7), acknowledges
 * it and reads its 64 samples of each channel from the data ports (the first block's first 8 dropped, as 9.3.0),
 * then stops. Prints the block times, the status bytes and the samples of BNC 1.
 */
#define ROLL_PROBE_MAX	400u
static uint16_t roll_probe[4][ROLL_PROBE_MAX * LC584_MAM_BLOCK];

int cmd_roll584(int argc, char **argv)
{
	static uint32_t t_us[ROLL_PROBE_MAX];
	static uint8_t st_seen[ROLL_PROBE_MAX], st_after[ROLL_PROBE_MAX];
	static uint16_t polls[ROLL_PROBE_MAX];
	struct lc584_acq_info ai;
	unsigned blocks, nb = 0, i, ch, keep, idle = 0;
	double us;
	uint64_t ps, t0 = rtems_clock_get_uptime_nanoseconds(), limit_ns;
	uint32_t n;
	bool bytes;
	uint8_t st, st0, st1;
	int rv = 0;

	if (argc == 1) {
		printf("roll: %s, %u samples a point, points written %lu, blocks %lu, lost %lu, starts %lu\n",
		    l584r.on ? "on" : "off", (unsigned)l584r.decim, (unsigned long)l584r.wr,
		    (unsigned long)l584r.blocks, (unsigned long)l584r.lost, (unsigned long)l584r.starts);
		return 0;
	}
	if (argc < 3 || (us = strtod(argv[1], NULL)) < 0.01 || us > 100000 || (blocks = strtoul(argv[2], NULL, 0)) < 1 ||
	    blocks > ROLL_PROBE_MAX || (argc > 3 && strcmp(argv[3], "word") != 0 && strcmp(argv[3], "byte") != 0)) {
		printf("usage: roll584 [<us a sample> <blocks 1..%u> [word|byte]] (none: the wave port's roll)\n",
		    ROLL_PROBE_MAX);
		return 1;
	}
	if (!lc584_ready) {
		printf("roll584: after lc584 init\n");
		return 1;
	}
	bytes = argc > 3 && strcmp(argv[3], "byte") == 0;
	l584_bg_stop();
	ps = (uint64_t)(us * 1e6 + 0.5);
	n = lc584_rate_best(&lregs, ps, ps);
	if (n == 0 || lc584_rate_set(&lregs, n) != 0 || lc584_period_ps(&lregs) != ps) {
		printf("roll584: %.3f us is not a sample period of the LC584\n", us);
		return 1;
	}
	printf("roll584: %.3f us a sample, a block of 64 every %.3f ms, %s reads\n", us, us * 64 / 1000,
	    bytes ? "two byte" : "word");
	if (lc584_acq_arm(&bus, &lregs, 10000) != 0 || lc584_roll_st(&bus, 0, &st0) != 0 ||
	    lc584_roll_st(&bus, 1, &st1) != 0) {
		printf("roll584: arm failed\n");
		return 1;
	}
	printf("ST after the arm: a %02x b %02x\n", st0, st1);
	if (lc584_roll_on(&bus) != 0 || lc584_roll_st(&bus, 0, &st0) != 0 || lc584_roll_st(&bus, 1, &st1) != 0) {
		printf("roll584: roll on failed\n");
		rv = 1;
		goto stop;
	}
	printf("ST after roll on: a %02x b %02x\n", st0, st1);
	t0 = rtems_clock_get_uptime_nanoseconds();
	limit_ns = (uint64_t)(us * 1000 * 64 * (blocks + 4)) + 500000000u;
	while (nb < blocks && rtems_clock_get_uptime_nanoseconds() - t0 < limit_ns) {
		if (lc584_roll_st(&bus, 0, &st) != 0) {
			rv = 1;
			break;
		}
		if (!(st & MAM_ST_BLOCK)) {
			idle++;
			rtems_task_wake_after(1);
			continue;
		}
		t_us[nb] = (uint32_t)((rtems_clock_get_uptime_nanoseconds() - t0) / 1000);
		st_seen[nb] = st;
		polls[nb] = (uint16_t)(idle < 65535 ? idle : 65535);
		idle = 0;
		if (lc584_roll_ack(&bus, 0, st) != 0) {
			rv = 1;
			break;
		}
		for (ch = 0; ch < 4 && rv == 0; ch++)
			rv = lc584_roll_read(&bus, (int)ch, &roll_probe[ch][nb * LC584_MAM_BLOCK], LC584_MAM_BLOCK, bytes);
		if (rv != 0 || lc584_roll_st(&bus, 0, &st_after[nb]) != 0) {
			rv = 1;
			break;
		}
		nb++;
	}
stop:
	l584_roll_halt(&ai);
	printf("%u blocks in %.1f ms (asked %u); MTB status at the stop %02x\n", nb,
	    (rtems_clock_get_uptime_nanoseconds() - t0) / 1e6, blocks, ai.mtb_st);
	if (nb == 0)
		return 1;
	printf("block   t us  dt us  ST  ST after  idle polls\n");
	for (i = 0; i < nb; i++)
		if (i < 12 || i + 3 >= nb)
			printf("%5u %7lu %6ld  %02x  %02x  %u\n", i, (unsigned long)t_us[i],
			    i ? (long)(t_us[i] - t_us[i - 1]) : 0L, st_seen[i], st_after[i], polls[i]);
	if (nb > 2)
		printf("mean interval %.1f us (expected %.1f)\n", (t_us[nb - 1] - t_us[0]) / (double)(nb - 1), us * 64);
	for (ch = 0; ch < 4; ch++) {
		const uint16_t *d = roll_probe[ch];
		unsigned hmin = 255, hmax = 0, lmin = 255, lmax = 0;
		int8_t h;

		keep = nb * LC584_MAM_BLOCK;
		for (i = 8; i < keep; i++) {
			h = (int8_t)(d[i] >> 8);
			hmin = (unsigned)(h + 128) < hmin ? (unsigned)(h + 128) : hmin;
			hmax = (unsigned)(h + 128) > hmax ? (unsigned)(h + 128) : hmax;
			lmin = (d[i] & 0xff) < lmin ? (d[i] & 0xff) : lmin;
			lmax = (d[i] & 0xff) > lmax ? (d[i] & 0xff) : lmax;
		}
		printf("BNC %u: high byte %d..%d (signed), low byte %02x..%02x\n", ch + 1, (int)hmin - 128,
		    (int)hmax - 128, lmin, lmax);
	}
	printf("BNC 1, the first 32 words:");
	for (i = 0; i < 32 && i < nb * LC584_MAM_BLOCK; i++)
		printf("%s%04x", i % 16 ? " " : "\n  ", roll_probe[0][i]);
	printf("\nBNC 1, the mean of the high byte (signed) a block:");
	for (i = 0; i < nb && i < 64; i++) {
		long sum = 0;
		unsigned j;

		for (j = i ? 0 : 8; j < LC584_MAM_BLOCK; j++)
			sum += (int8_t)(roll_probe[0][i * LC584_MAM_BLOCK + j] >> 8);
		printf("%s%4ld", i % 16 ? " " : "\n  ", sum / (long)(LC584_MAM_BLOCK - (i ? 0 : 8)));
	}
	printf("\n");
	return rv;
}

/*
 * ilv584 <set> <1..4> <gain x4> <offset x4> <delay x4>: a digitizer's ADCs a..d in an interleave set (4f, 2, 2f, 1, 1f,
 * 1ff; struct lc584_ilv), all decimal, gains and offsets as steps to add to its trims;
 * ilv584 ref <1..4> <gain> <offset>: a digitizer's level against digitizer 1's, in steps;
 * ilv584 default; ilv584 alone shows them. cal save keeps them. From tools/ilvcal584.py.
 */
int cmd_ilv584(int argc, char **argv)
{
	const int dig = argc >= 3 ? (int)strtol(argv[2], NULL, 10) - 1 : -1;
	int v[12], i, d, set;

	if (argc == 1) {
		for (set = 0; set < LC584_ILVS; set++)
			for (d = 0; d < 4; d++) {
				const struct lc584_ilv *l = &lregs.ilv[set];

				printf("%-3s %d: gain %d %d %d %d  offset %d %d %d %d  delay %u %u %u %u\n", lc584_ilv_names[set],
				    d + 1, l->gain[d][0], l->gain[d][1], l->gain[d][2], l->gain[d][3], l->offset[d][0],
				    l->offset[d][1], l->offset[d][2], l->offset[d][3], l->delay[d][0], l->delay[d][1],
				    l->delay[d][2], l->delay[d][3]);
			}
		for (d = 0; d < 4; d++)
			printf("ref %d: gain %d offset %d\n", d + 1, lregs.ref_gain[d], lregs.ref_offset[d]);
		return 0;
	}
	for (i = 0; i < 12 && i + 3 < argc; i++) {
		char *end;

		v[i] = (int)strtol(argv[i + 3], &end, 10);
		if (*end != 0 || v[i] < (i < 8 ? -0x3ff : 0) || v[i] > (i < 8 ? 0x3ff : 0xff))
			goto usage;
	}
	for (set = 0; set < LC584_ILVS && strcmp(argv[1], lc584_ilv_names[set]) != 0; set++)
		;
	if (argc == 2 && strcmp(argv[1], "default") == 0) {
		lc584_ilv_default(&lregs);
	} else if (argc == 5 && strcmp(argv[1], "ref") == 0 && dig >= 0 && dig <= 3) {
		lregs.ref_gain[dig] = (int16_t)v[0];
		lregs.ref_offset[dig] = (int16_t)v[1];
	} else if (argc == 15 && set < LC584_ILVS && dig >= 0 && dig <= 3) {
		for (i = 0; i < 4; i++) {
			lregs.ilv[set].gain[dig][i] = (int16_t)v[i];
			lregs.ilv[set].offset[dig][i] = (int16_t)v[4 + i];
			lregs.ilv[set].delay[dig][i] = (uint8_t)v[8 + i];
		}
	} else {
		goto usage;
	}
	lregs.gen++;
	lregs.trims_known = false;		/* the next acquisition sets them */
	return 0;
usage:
	printf("usage: ilv584 [4f|2|2f|1|1f|1ff <1..4> <gain x4> <offset x4> <delay x4> | ref <1..4> <gain> <offset> | default]\n");
	return 1;
}

/*
 * level584 <1..4> <scale> <centre div> [<half hysteresis div>]: an input's trigger level line: the level that acts, of
 * the nominal codes, is scale x the level set + centre, and half the hysteresis more on a rising edge, less on a falling
 * one; without that it stays as it is. level584 default: the nominal codes; level584 alone shows them. cal save keeps
 * them. From tools/level584.py (scale and centre) and tools/lag584.py (centre and hysteresis).
 */
int cmd_level584(int argc, char **argv)
{
	const int k = argc >= 4 ? (int)strtol(argv[1], NULL, 10) - 1 : -1;
	char *e1 = NULL, *e2 = NULL, *e3 = NULL;
	int i, rv = 0;

	if (argc == 4 || argc == 5) {
		const float scale = strtof(argv[2], &e1), centre = strtof(argv[3], &e2);
		const float hyst = argc == 5 ? strtof(argv[4], &e3) : lc584_level_hyst(&lregs, k);

		if (*e1 != 0 || *e2 != 0 || (e3 != NULL && *e3 != 0) || lc584_level_set(&lregs, k, scale, centre, hyst) != 0)
			goto usage;
	} else if (argc == 2 && strcmp(argv[1], "default") == 0) {
		memset(lregs.level, 0, sizeof(lregs.level));
	} else if (argc != 1) {
		goto usage;
	}
	if (argc != 1 && lc584_ready && l584.hw)
		rv = l584_trig_apply();
	for (i = 0; i < 4; i++)
		if (lregs.level[i].scale != 0)
			printf("ch%d: level x %.4f %+.4f div, hysteresis %.3f either way\n", i + 1, (double)lregs.level[i].scale,
			    (double)lregs.level[i].centre, (double)lc584_level_hyst(&lregs, i));
		else
			printf("ch%d: nominal, hysteresis %.3f either way\n", i + 1, (double)lc584_level_hyst(&lregs, i));
	if (rv != 0)
		printf("level584: error %d\n", rv);
	return rv != 0;
usage:
	printf("usage: level584 [<1..4> <scale 0.8..1.25> <centre -1..1 div> [<half hysteresis 0..1 div>] | default]\n");
	return 1;
}

/*
 * late584 <1..4> <4f|4|2|2f|1|1f|1ff> <ps>: with the trigger on this input, its mark is that much later in the record; by
 * the set of the channel use and rate as in ilv584, 4 four inputs below 2 GS/s. late584 default: none; late584 alone
 * shows them. cal save keeps them. From tools/late584.py.
 */
int cmd_late584(int argc, char **argv)
{
	unsigned set = 0;
	char *end;
	int i;

	if (argc == 4) {
		const int k = (int)strtol(argv[1], NULL, 10) - 1, ps = (int)strtol(argv[3], &end, 10);

		while (set <= LC584_ILVS && strcmp(argv[2], lc584_ilv_names[set]) != 0)
			set++;
		if (*end != 0 || end == argv[3] || lc584_late_set(&lregs, k, set, ps) != 0)
			goto usage;
	} else if (argc == 2 && strcmp(argv[1], "default") == 0) {
		memset(lregs.late, 0, sizeof(lregs.late));
	} else if (argc != 1) {
		goto usage;
	}
	if (argc != 1)
		lregs.gen++;		/* an unfinished RIS frame starts again */
	for (i = 0; i < 4; i++) {
		printf("ch%d:", i + 1);
		for (set = 0; set <= LC584_ILVS; set++)
			printf(" %s %d", lc584_ilv_names[set], lregs.late[i][set]);
		printf(" ps\n");
	}
	return 0;
usage:
	printf("usage: late584 [<1..4> <4f|4|2|2f|1|1f|1ff> <-%d..%d ps> | default]\n", LC584_LATE_MAX_PS, LC584_LATE_MAX_PS);
	return 1;
}
