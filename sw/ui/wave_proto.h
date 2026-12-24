/*
 * Wave frames from the adapter to a display client (docs/20 §2): TCP port 5001, little-endian, every field at its
 * natural alignment so the structs have no padding on ARM or x86 (sizes checked below).
 *
 * The client asks for each frame:
 *   -> struct wave_req (16 bytes)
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
 * less than 16 for each, pairs of a segment's (or several segments') minimum and maximum.
 *
 * RIS (the LC584 after tb584 ... ris): a frame is put together from many triggers. Until it is complete an answer has
 * WAVE_ST_TIMEOUT, and the next request goes on with it; with WAVE_REQ_AUTO it comes after timeout_ms as far as it is.
 *
 * Long records (the LC584; the demodulator, docs/23): a request for one channel may ask for up to
 * WAVE_POINTS_LONG points, so a record at the full rate (points = the record, decim 1) comes in one frame.
 */
#ifndef UI_WAVE_PROTO_H
#define UI_WAVE_PROTO_H

#include <stdint.h>
#include <string.h>

#define WAVE_PORT		5001
#define WAVE_REQ_MAGIC		0x5257434cu	/* "LCWR" */
#define WAVE_HDR_MAGIC		0x4657434cu	/* "LCWF" */
#define WAVE_VERSION		1
#define WAVE_POINTS_MAX		4096
#define WAVE_POINTS_LONG	65535u	/* one channel a request: points up to this (above) */
#define WAVE_POINTS_DEFAULT	1024

/* wave_req.flags */
#define WAVE_REQ_AUTO		0x0001u	/* no trigger within timeout_ms: an untriggered frame (else WAVE_ST_TIMEOUT) */
#define WAVE_REQ_FORCE		0x0002u	/* untriggered frame at once */
#define WAVE_REQ_ROLL		0x0004u	/* the points that came in since roll_pos (see above) */
#define WAVE_REQ_SEQ		0x0008u	/* sequence (see above) */
#define WAVE_SEQ_ALL		0xffffu	/* its roll_pos: all segments of the finished one */

struct wave_req {
	uint32_t magic;			/* WAVE_REQ_MAGIC */
	uint16_t version;		/* WAVE_VERSION */
	uint16_t flags;			/* WAVE_REQ_* */
	uint16_t timeout_ms;		/* wait for a trigger, 1..60000 */
	uint16_t points;		/* points per channel, 16..wave_points_max(); 0 = WAVE_POINTS_DEFAULT */
	uint8_t ch_mask;		/* bit 0 = ch1 */
	uint8_t trig_pct;		/* trigger position in the record, percent from the start; 0 = 50 */
	uint16_t roll_pos;		/* roll: the low 16 bits of the next point wanted (hdr.roll_first + hdr.points);
					   sequence: the segment */
};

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

/* wave_ch.coupling */
enum { WAVE_CPL_DC1M, WAVE_CPL_AC1M, WAVE_CPL_GND, WAVE_CPL_DC50 };
/* wave_ch.bwl */
enum { WAVE_BWL_FULL, WAVE_BWL_200M, WAVE_BWL_25M };
/* wave_ch.flags */
#define WAVE_CH_SET		0x01u	/* range, offset and coupling are known (set through vert) */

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
	uint8_t trig_src;		/* 0 none, 1..4 channel, 5 EXT */
	uint8_t trig_slope;		/* 0 rising, 1 falling */
	uint32_t decim;			/* record samples per point */
	uint32_t rec_points;		/* record length */
	uint32_t roll_first;		/* roll: the number of the first point, counted on the adapter; sequence, all
					   segments: the points when every segment is there */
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

/* roll: the number of the first point after the client's, from its roll_pos (low 16 bits) and the points so far */
static inline uint32_t wave_roll_from(uint32_t wr, uint16_t roll_pos)
{
	return wr - (uint16_t)(wr - roll_pos);
}

/* a request's fixed part; the rest zero */
static inline void wave_req_init(struct wave_req *r)
{
	memset(r, 0, sizeof(*r));
	r->magic = WAVE_REQ_MAGIC;
	r->version = WAVE_VERSION;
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
static_assert(sizeof(struct wave_req) == 16, "wave_req");
static_assert(sizeof(struct wave_ch) == 16, "wave_ch");
static_assert(sizeof(struct wave_hdr) == 128, "wave_hdr");
#else
_Static_assert(sizeof(struct wave_req) == 16, "wave_req");
_Static_assert(sizeof(struct wave_ch) == 16, "wave_ch");
_Static_assert(sizeof(struct wave_hdr) == 128, "wave_hdr");
#endif

#endif
