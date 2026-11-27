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
#define WAVE_POINTS_DEFAULT	1024

/* wave_req.flags */
#define WAVE_REQ_AUTO		0x0001u	/* no trigger within timeout_ms: an untriggered frame (else WAVE_ST_TIMEOUT) */
#define WAVE_REQ_FORCE		0x0002u	/* untriggered frame at once */

struct wave_req {
	uint32_t magic;			/* WAVE_REQ_MAGIC */
	uint16_t version;		/* WAVE_VERSION */
	uint16_t flags;			/* WAVE_REQ_* */
	uint16_t timeout_ms;		/* wait for a trigger, 1..60000 */
	uint16_t points;		/* points per channel, 16..WAVE_POINTS_MAX; 0 = WAVE_POINTS_DEFAULT */
	uint8_t ch_mask;		/* bit 0 = ch1 */
	uint8_t trig_pct;		/* trigger position in the record, percent from the start; 0 = 50 */
	uint8_t reserved[2];
};

/* wave_hdr.status */
#define WAVE_ST_TRIGGERED	0x0001u	/* trig_pos is valid */
#define WAVE_ST_AUTO		0x0002u	/* untriggered (WAVE_REQ_AUTO timeout or WAVE_REQ_FORCE) */
#define WAVE_ST_TIMEOUT		0x0004u	/* no trigger and no data */
#define WAVE_ST_ERROR		0x0008u	/* no data: board not initialised, bus error, bad request */
#define WAVE_ST_RETRY		0x0010u	/* no data: another acquisition, or a new record or time base, came in between */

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
	uint32_t reserved0;
	double sample_ns;		/* record sample period */
	float trig_pos;			/* trigger, in points from the first point (fractional; may be outside) */
	float trig_level_div;		/* trigger level, divisions on the source's trace (NaN unknown) */
	uint64_t time_us;		/* adapter uptime at the end of the acquisition */
	uint32_t reserved1[2];
	struct wave_ch ch[4];
};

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
