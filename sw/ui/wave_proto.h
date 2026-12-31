/*
 * Wave frames from the adapter to a display client (docs/20 §2): TCP port 5001, little-endian, every field at its
 * natural alignment so the structs have no padding on ARM or x86 (sizes checked below).
 *
 * The client asks for each frame:
 *   -> struct wave_req (16 bytes, version 2: 24)
 *   <- struct wave_hdr (128 bytes), then for each channel in hdr.ch_mask (ch1 first) hdr.points samples:
 *      int8 ADC counts. counts / ch[].counts_per_div is the trace position in divisions from the screen centre
 *      (the offset is analog, so it is already in the samples). INT8_MIN / INT8_MAX are clipped.
 * The next request goes out after the frame is in, which keeps the link from queueing frames.
 *
 * Roll (WAVE_REQ_ROLL, the LC584 from 50 us a sample): the adapter keeps acquiring between requests and a reply
 * carries only the points after roll_pos (WAVE_ST_ROLL; hdr.points of them, maybe 0, the first at hdr.roll_first),
 * at the spacing a frame of req.points would have. It waits up to timeout_ms for one. WAVE_ST_ROLL_START: the
 * acquisition started again (first request, new time base or points), the earlier points are not continued.
 *
 * Sequence (WAVE_REQ_SEQ, the LC584): segments with a trigger each, their number set by the adapter's seq584 command;
 * points and trig_pct are a segment's. roll_pos 0 starts one, or goes on with it, and answers within timeout_ms: with
 * WAVE_ST_TIMEOUT while it runs (hdr.seg_done), else with all segments; the next such request starts a new one. With
 * WAVE_REQ_AUTO a sequence also ends when no trigger comes for seq584's time; WAVE_REQ_FORCE ends it now. A finished
 * sequence stays until something else is acquired or set: roll_pos k gives its segment k (from 1) as a frame like any
 * other, WAVE_SEQ_ALL all of them again. WAVE_ST_RETRY: there is none (any more).
 * All segments: one after the other in equal shares of roll_first points, of which the first hdr.points are there; with
 * less than 16 for each, pairs of a segment's (or several segments') minimum and maximum; a segment with more points
 * than its share is evenly divided into pairs of extremes, in the order they come. A request of version 2 (without
 * WAVE_REQ_HIST) says with hist_from and hist_to which of a segment's points are the screen's, for the trigger at the point
 * asked for: only these are in it then, moved with each segment's trigger (wave_seq_part()).
 *
 * RIS (the LC584 after tb584 ... ris): a frame is put together from many triggers. Until it is complete an answer has
 * WAVE_ST_TIMEOUT, and the next request goes on with it; with WAVE_REQ_AUTO it comes after timeout_ms as far as it is.
 *
 * Peak detect (WAVE_REQ_PEAK, the LC584 with its hardware trigger): a frame with more than one record sample a point also
 * has the lowest and the highest of all samples, not only of those that are points. WAVE_ST_PEAK: after the points of all
 * channels come, again ch1 first, hdr.seg pairs for each channel, int8 minimum and maximum; a pair is over the samples of
 * hdr.seg_done points, the first pair from the first point on, the last one maybe over less. No effect on a roll, a
 * sequence, RIS, or a frame that has every sample.
 *
 * Histogram (WAVE_REQ_HIST in a request of version 2, the LC584 with its hardware trigger; the adapter knows version 2
 * when the version in its headers is 2 or more): how often each code came up in all samples from point hist_from to point
 * hist_to - 1, both of them in it. WAVE_ST_HIST: after the points, and the pairs if there are any, come hist_from and
 * hist_to as uint16 again, then 256 uint32 for each channel, ch1 first, code -128 first. No effect where WAVE_REQ_PEAK has
 * none, nor with less than two points.
 *
 * Level crossings (WAVE_REQ_CROSS beside WAVE_REQ_HIST, for the channels in cross_mask): where the signal crosses the middle
 * between its base and top, from all samples of the histogram's part. The adapter takes the two levels from the histogram.
 * WAVE_ST_CROSS: after the histograms comes a struct wave_cross for each channel of the frame, ch1 first; n WAVE_CROSS_NONE
 * where there is none. An adapter that does not know it sends the histograms alone. It takes some ms.
 * With edge_mask, channels that are in cross_mask too, the adapter also looks at the samples beside those crossings.
 * WAVE_ST_EDGES: after the crossings comes a struct wave_edges for each channel of the frame, the times of its edges.
 *
 * Burst (WAVE_REQ_BURST, the LC584 with its hardware trigger): more than one sweep in an answer, for a persistence display.
 * After the first trigger the adapter takes more, wave_req_burst()'s number at most, for as long as they and reading them
 * fit into its time. The frame is that of the last one, with all that was asked for. WAVE_ST_BURST: at its end come the
 * roll_first sweeps before it, oldest first, each its trig_pos (float) and then the points of all channels, ch1 first;
 * wave_sweep() makes a frame of each. No effect on a roll, a sequence, RIS, a frame without a trigger or one with pairs of
 * extremes; an adapter that does not know it sends the one sweep.
 *
 * Long records (the LC584; the demodulator, docs/23): a request for one channel may ask for up to
 * WAVE_POINTS_LONG points, so a record at the full rate (points = the record, decim 1) comes in one frame.
 */
#ifndef UI_WAVE_PROTO_H
#define UI_WAVE_PROTO_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define WAVE_PORT		5001
#define WAVE_REQ_MAGIC		0x5257434cu	/* "LCWR" */
#define WAVE_HDR_MAGIC		0x4657434cu	/* "LCWF" */
#define WAVE_VERSION		2	/* in the headers; a request is of version 1, or 2 with its last 8 bytes */
#define WAVE_POINTS_MAX		4096
#define WAVE_POINTS_LONG	65535u	/* one channel a request: points up to this (above) */
#define WAVE_POINTS_DEFAULT	1024

/* wave_req.flags */
#define WAVE_REQ_AUTO		0x0001u	/* no trigger within timeout_ms: an untriggered frame (else WAVE_ST_TIMEOUT) */
#define WAVE_REQ_FORCE		0x0002u	/* untriggered frame at once */
#define WAVE_REQ_ROLL		0x0004u	/* the points that came in since roll_pos (see above) */
#define WAVE_REQ_SEQ		0x0008u	/* sequence (see above) */
#define WAVE_REQ_PEAK		0x0010u	/* the extremes between the points, too (see above) */
#define WAVE_REQ_HIST		0x0020u	/* the histogram of a part of the record (see above); version 2 only */
#define WAVE_REQ_CROSS		0x0040u	/* and its level crossings (see above) */
#define WAVE_REQ_BURST		0x0080u	/* more sweeps with it (see above) */
#define WAVE_SEQ_ALL		0xffffu	/* WAVE_REQ_SEQ's roll_pos: all segments of the finished one */

struct wave_req {
	uint32_t magic;			/* WAVE_REQ_MAGIC */
	uint16_t version;		/* 1, or 2: the fields from hist_from on are there */
	uint16_t flags;			/* WAVE_REQ_* */
	uint16_t timeout_ms;		/* wait for a trigger, 1..60000 */
	uint16_t points;		/* points per channel, 16..wave_points_max(); 0 = WAVE_POINTS_DEFAULT */
	uint8_t ch_mask;		/* bit 0 = ch1 */
	uint8_t trig_pct;		/* trigger position in the record, percent from the start; 0 = 50 */
	uint16_t roll_pos;		/* roll: the low 16 bits of the next point wanted (hdr.roll_first + hdr.points);
					   sequence: the segment; burst: wave_req_burst() */
	uint16_t hist_from, hist_to;	/* histogram, or all segments of a sequence: the first point and the one after the last */
	uint8_t cross_mask;		/* level crossings: of these channels */
	uint8_t edge_mask;		/* and the times of the edges there: of these */
	uint8_t zero[2];
};
#define WAVE_REQ_V1		16u	/* the bytes of a request of version 1 */
static inline size_t wave_req_size(const struct wave_req *r)
{
	return r->version >= 2 ? sizeof(*r) : WAVE_REQ_V1;
}

/* wave_hdr.status */
#define WAVE_ST_TRIGGERED	0x0001u	/* trig_pos is valid */
#define WAVE_ST_AUTO		0x0002u	/* untriggered (WAVE_REQ_AUTO timeout or WAVE_REQ_FORCE) */
#define WAVE_ST_TIMEOUT		0x0004u	/* no trigger and no data */
#define WAVE_ST_ERROR		0x0008u	/* no data: board not initialised, bus error, bad request */
#define WAVE_ST_RETRY		0x0010u	/* no data: another acquisition, or a new record or time base, came in between */
#define WAVE_ST_ROLL		0x0020u	/* roll: the new points, the first at roll_first */
#define WAVE_ST_ROLL_START	0x0040u	/* roll: started again, nothing before these points continues */
#define WAVE_ST_SEQ		0x0080u	/* sequence: seg_done, seg and seg_time are valid */
#define WAVE_ST_RIS		0x0100u	/* RIS: seg_done of seg sets of points are there, roll_first triggers so far */
#define WAVE_ST_PEAK		0x0200u	/* peak detect: seg pairs a channel after the points, each over seg_done points */
#define WAVE_ST_HIST		0x0400u	/* the histograms of the channels at the end */
#define WAVE_ST_CROSS		0x0800u	/* and a struct wave_cross of each after them */
#define WAVE_ST_EDGES		0x1000u	/* and a struct wave_edges of each after those */
#define WAVE_ST_BURST		0x2000u	/* and after everything roll_first sweeps from before this one */
#define WAVE_HIST_CODES		256u

#define WAVE_CROSS_MAX		201u	/* 100 periods */
#define WAVE_CROSS_NONE		0xffffffffu
#define WAVE_CROSS_UP		0x80000000u
#define WAVE_CROSS_FRAC		128u
struct wave_cross {
	uint32_t n;			/* the first so many crossings, or WAVE_CROSS_NONE */
	float level, hyst;		/* ADC counts: one counts when the signal has left the band of hyst around the level */
	uint32_t at[WAVE_CROSS_MAX];	/* its place, 1/WAVE_CROSS_FRAC record samples after the first point; bit 31: upwards */
};

#define WAVE_EDGES_NONE		0xffffu
struct wave_edges {			/* rising 10 to 90 %, falling 90 to 10 %, rising 20 to 80 %, falling 80 to 20 % */
	float mean[4];			/* the mean time, record samples (wp_edges_find() in sw/math/wmeas.c) */
	uint16_t n[4];			/* of so many edges; n[0] WAVE_EDGES_NONE: not looked for */
	uint16_t less;			/* bit k: an edge of kind k had fewer than two samples between the two levels */
	uint16_t zero;
};

/* wave_ch.coupling */
enum { WAVE_CPL_DC1M, WAVE_CPL_AC1M, WAVE_CPL_GND, WAVE_CPL_DC50 };
/* wave_ch.bwl */
enum { WAVE_BWL_FULL, WAVE_BWL_200M, WAVE_BWL_25M };
#define WAVE_SLOPE_WINDOW	2	/* wave_hdr.trig_slope: either way out of a range around trig_level_div */
/* wave_ch.flags */
#define WAVE_CH_SET		0x01u	/* range, offset and coupling are known (set through vert) */
#define WAVE_CH_OVERLOAD	0x02u	/* too much for the 50 ohm input: grounded, until its next vert */
#define WAVE_CH_PROBE		0x04u	/* the probe's code is known: */
#define WAVE_CH_EXT_OVERLOAD	0x08u	/* in ch[0]: too much for the external trigger input on 50 ohm: on 1 Mohm, until it is set again */
#define WAVE_CH_PROBE_CODE(f)	((unsigned)(f) >> 4)	/* WAVE_PR_* */
/* what the ring on the probe's connector says, as the LC584's firmware tells the resistors apart; _A: an active one */
enum { WAVE_PR_NONE, WAVE_PR_X1, WAVE_PR_X10, WAVE_PR_X100, WAVE_PR_X1A, WAVE_PR_X2, WAVE_PR_X5, WAVE_PR_X20, WAVE_PR_X50,
	WAVE_PR_X200, WAVE_PR_X500, WAVE_PR_X1000, WAVE_PR_X10A, WAVE_PR_BUS, WAVE_PR_BUSINT, WAVE_PR_SHORT, WAVE_PR_CODES };

struct wave_ch {
	float volts_per_div;		/* at the BNC, probe 1:1 */
	float offset_div;		/* the ground level, divisions from the centre */
	float counts_per_div;		/* ADC counts per division (25 on the 93xx) */
	uint8_t coupling;		/* WAVE_CPL_* */
	uint8_t bwl;			/* WAVE_BWL_* */
	uint8_t range;			/* model range index, 0 = unknown */
	uint8_t flags;			/* WAVE_CH_* */
};

struct wave_hdr {
	uint32_t magic;			/* WAVE_HDR_MAGIC */
	uint16_t version;		/* WAVE_VERSION */
	uint16_t hdr_bytes;		/* sizeof(struct wave_hdr): data start */
	uint32_t seq;			/* frame number, from 0 per connection */
	uint16_t status;		/* WAVE_ST_* */
	uint16_t points;		/* per channel */
	uint8_t ch_mask;		/* channels in the data, bit 0 = ch1 */
	uint8_t bits;			/* 8 */
	uint8_t trig_src;		/* 0 none, 1..4 channel, 5 EXT, 6 the mains */
	uint8_t trig_slope;		/* 0 rising, 1 falling, WAVE_SLOPE_WINDOW */
	uint32_t decim;			/* record samples per point */
	uint32_t rec_points;		/* record length */
	uint32_t roll_first;		/* roll: the number of the first point, counted on the adapter; sequence, all
					   segments: the points when every segment is there; burst: the sweeps at the end */
	double sample_ns;		/* record sample period */
	float trig_pos;			/* trigger, in points from the first point (fractional; may be outside) */
	float trig_level_div;		/* trigger level, divisions on the source's trace (NaN unknown) */
	uint64_t time_us;		/* adapter uptime at the end of the acquisition */
	uint16_t seg_done;		/* sequence: segments complete, */
	uint16_t seg;			/* the one in this frame, from 1 (0 = all), */
	float seg_time;			/* and its trigger, seconds after the first segment's (0 for all) */
	struct wave_ch ch[4];
};

/* the most points a channel for a request's ch_mask: WAVE_POINTS_LONG for one channel; the largest frame */
static inline unsigned wave_points_max(uint8_t ch_mask)
{
	return ch_mask != 0 && (ch_mask & (ch_mask - 1)) == 0 ? WAVE_POINTS_LONG : WAVE_POINTS_MAX;
}
#define WAVE_FRAME_MAX		(sizeof(struct wave_hdr) + WAVE_POINTS_LONG)	/* > 4 x WAVE_POINTS_MAX too */

/* the channels in a ch_mask */
static inline unsigned wave_ch_count(uint8_t ch_mask)
{
	return (unsigned)__builtin_popcount(ch_mask);
}

/* where the histogram part of a frame starts, or would, and the crossings; all of its bytes: header, points, pairs, these */
static inline size_t wave_hist_at(const struct wave_hdr *h)
{
	return sizeof(*h) + wave_ch_count(h->ch_mask) *
	    (size_t)(h->points + (h->status & WAVE_ST_PEAK ? 2u * h->seg : 0));
}
static inline size_t wave_cross_at(const struct wave_hdr *h)
{
	return wave_hist_at(h) + (h->status & WAVE_ST_HIST ? 2 * sizeof(uint16_t) +
	    wave_ch_count(h->ch_mask) * WAVE_HIST_CODES * sizeof(uint32_t) : 0);
}
static inline size_t wave_edges_at(const struct wave_hdr *h)
{
	return wave_cross_at(h) + (h->status & WAVE_ST_CROSS ? wave_ch_count(h->ch_mask) * sizeof(struct wave_cross) : 0);
}
static inline size_t wave_burst_at(const struct wave_hdr *h)
{
	return wave_edges_at(h) + (h->status & WAVE_ST_EDGES ? wave_ch_count(h->ch_mask) * sizeof(struct wave_edges) : 0);
}
static inline size_t wave_sweep_size(const struct wave_hdr *h)
{
	return sizeof(float) + wave_ch_count(h->ch_mask) * (size_t)h->points;
}
static inline size_t wave_frame_size(const struct wave_hdr *h)
{
	return wave_burst_at(h) + (h->status & WAVE_ST_BURST ? h->roll_first * wave_sweep_size(h) : 0);
}

/* the sweeps in a frame, and sweep k of them, oldest first, as one of its own: the header, and where its points are */
static inline unsigned wave_sweeps(const struct wave_hdr *h)
{
	return h->status & WAVE_ST_BURST ? h->roll_first + 1 : 1;
}
static inline const int8_t *wave_sweep(const struct wave_hdr *h, const int8_t *points, unsigned k, struct wave_hdr *one)
{
	*one = *h;
	if (k + 1 >= wave_sweeps(h))
		return points;
	points += wave_burst_at(h) - sizeof(*h) + k * wave_sweep_size(h);
	memcpy(&one->trig_pos, points, sizeof(float));
	one->status = WAVE_ST_TRIGGERED;
	one->roll_first = one->seg = one->seg_done = 0;
	return points + sizeof(float);
}

/*
 * Peak detect: the points that a pair is over. 1000 to 2000 pairs a frame, more would not be seen; no pairs over fewer
 * than 4 samples: there are as many of them as points then, and every input that is on 4 digitizers has a sample of each.
 */
#define WAVE_PEAKS_MAX		2000u
static inline unsigned wave_peak_group(unsigned points, uint32_t decim)
{
	const unsigned g = points < 2000 ? 1 : points / 1000;

	return g * decim < 4 ? (decim + 3) / decim : g;
}

/* roll: the number of the first point after the client's, from its roll_pos (low 16 bits) and the points so far */
static inline uint32_t wave_roll_from(uint32_t wr, uint16_t roll_pos)
{
	return wr - (uint16_t)(wr - roll_pos);
}

/*
 * All segments of a sequence: the points of a segment that are the screen's, and *from, the first of them, in the segment
 * whose trigger lies late points after the one asked for.
 */
static inline unsigned wave_seq_part(const struct wave_req *r, unsigned points, double late, unsigned *from)
{
	unsigned n;
	double at;

	*from = 0;
	if (r->version < 2 || r->hist_to > points || r->hist_to < r->hist_from + 2u)
		return points;
	n = r->hist_to - r->hist_from;
	at = r->hist_from + late + 0.5;
	*from = !(at >= 1) ? 0 : at >= points - n ? points - n : (unsigned)at;
	return n;
}

/*
 * All segments of a sequence: count of them with points each share WAVE_POINTS_MAX. The points each gets (2: the
 * minimum and maximum of group segments); *step: every so-many-th of its points is read, enough for the extremes and
 * few enough that many segments do not take seconds.
 */
#define WAVE_SEQ_READ		8u
static inline unsigned wave_seq_share(unsigned count, unsigned points, unsigned *group, unsigned *step)
{
	unsigned per = WAVE_POINTS_MAX / count;

	*group = *step = 1;
	if (per >= points)
		return points;
	if (per < 16) {
		*group = (count + WAVE_POINTS_MAX / 2 - 1) / (WAVE_POINTS_MAX / 2);
		return 2;
	}
	per &= ~1u;
	*step = (points + WAVE_SEQ_READ * per - 1) / (WAVE_SEQ_READ * per);
	return per;
}

/* n points to per / 2 pairs of extremes, each pair in the order it has them; n > per, or per = n: as they are */
static inline void wave_extremes(int8_t *out, unsigned per, const int8_t *in, unsigned n)
{
	unsigned i, j, lo, hi;

	if (per == n) {
		memcpy(out, in, n);
		return;
	}
	for (i = 0; i < per / 2; i++) {
		lo = hi = i * n / (per / 2);
		for (j = lo + 1; j < (i + 1) * n / (per / 2); j++) {
			lo = in[j] < in[lo] ? j : lo;
			hi = in[j] > in[hi] ? j : hi;
		}
		out[2 * i] = in[lo < hi ? lo : hi];
		out[2 * i + 1] = in[lo < hi ? hi : lo];
	}
}

/* a request's fixed part; the rest zero */
static inline void wave_req_init(struct wave_req *r)
{
	memset(r, 0, sizeof(*r));
	r->magic = WAVE_REQ_MAGIC;
	r->version = 1;
}
/* and a histogram of the points from..to - 1 with it */
static inline void wave_req_hist(struct wave_req *r, unsigned from, unsigned to)
{
	r->version = 2;
	r->flags |= WAVE_REQ_HIST;
	r->hist_from = (uint16_t)from;
	r->hist_to = (uint16_t)to;
}

/* and with that the level crossings of the channels in mask, and the edges of those in edges */
static inline void wave_req_cross(struct wave_req *r, uint8_t mask, uint8_t edges)
{
	r->flags |= WAVE_REQ_CROSS;
	r->cross_mask = mask | edges;
	r->edge_mask = edges;
}

/* and up to `more` sweeps with it (1..255), taken and read in about ms milliseconds (1..255) */
static inline void wave_req_burst(struct wave_req *r, unsigned more, unsigned ms)
{
	r->flags |= WAVE_REQ_BURST;
	r->roll_pos = (uint16_t)(ms << 8 | more);
}
static inline unsigned wave_burst_more(const struct wave_req *r)
{
	return r->flags & WAVE_REQ_BURST ? r->roll_pos & 0xffu : 0;
}
static inline unsigned wave_burst_ms(const struct wave_req *r)
{
	return r->roll_pos >> 8;
}

/* the edges of a channel (struct wp_edges); n NULL: not looked for */
static inline void wave_edges_set(struct wave_edges *e, const double *mean, const unsigned *n, unsigned less)
{
	unsigned k;

	memset(e, 0, sizeof(*e));
	e->n[0] = WAVE_EDGES_NONE;
	for (k = 0; n != NULL && k < 4; k++) {
		e->mean[k] = (float)mean[k];
		e->n[k] = (uint16_t)n[k];
	}
	e->less = (uint16_t)less;
}

/* the fixed part of a frame header; the rest zero (trig_level_div NaN unknown is the caller's) */
static inline void wave_hdr_init(struct wave_hdr *h, uint32_t seq, unsigned points)
{
	memset(h, 0, sizeof(*h));
	h->magic = WAVE_HDR_MAGIC;
	h->version = WAVE_VERSION;
	h->hdr_bytes = sizeof(*h);
	h->seq = seq;
	h->points = (uint16_t)points;
	h->bits = 8;
}

#ifdef __cplusplus
static_assert(sizeof(struct wave_req) == 24 && offsetof(struct wave_req, hist_from) == WAVE_REQ_V1, "wave_req");
static_assert(sizeof(struct wave_ch) == 16, "wave_ch");
static_assert(sizeof(struct wave_cross) == 12 + 4 * WAVE_CROSS_MAX, "wave_cross");
static_assert(sizeof(struct wave_edges) == 28, "wave_edges");
static_assert(sizeof(struct wave_hdr) == 128, "wave_hdr");
#else
_Static_assert(sizeof(struct wave_req) == 24 && offsetof(struct wave_req, hist_from) == WAVE_REQ_V1, "wave_req");
_Static_assert(sizeof(struct wave_ch) == 16, "wave_ch");
_Static_assert(sizeof(struct wave_cross) == 12 + 4 * WAVE_CROSS_MAX, "wave_cross");
_Static_assert(sizeof(struct wave_edges) == 28, "wave_edges");
_Static_assert(sizeof(struct wave_hdr) == 128, "wave_hdr");
#endif

#endif
