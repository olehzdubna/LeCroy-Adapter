/*
 * Front-panel 68HC05 link protocol (docs/16 §2, docs/02 §4.2). Portable; the board supplies the byte
 * exchange (SPI0 + -CPFP/-FPCP handshake on the BBB, a script in the host tests).
 *
 * Panel -> CPU messages, decided by the first byte:
 *   00           nothing
 *   5F vv        heartbeat, vv = 68HC05 version (0x0C)
 *   5E 07        alive (about every 3.8 s)
 *   01kkkkk dd   knob k (< 20) turned by the signed delta dd
 *   1p bbbbbb    button b, p = 1 pressed, 0 released
 */
#ifndef PANEL_FP_H
#define PANEL_FP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FP_VERSION		0x0c	/* the version 6.7.0 and 9.3.0 require */
#define FP_WATCHDOG_POLLS	0xa6	/* polls without 5F/5E before a restart (6.7.0 FP_Handle) */

struct fp_link {
	int (*begin)(void *ctx);				/* -SFPR low */
	int (*xchg)(void *ctx, uint8_t tx, uint8_t *rx);	/* one handshaken byte, full duplex */
	void (*end)(void *ctx);					/* -SFPR high */
	void *ctx;
	/*
	 * Optional. ready: true while the panel holds -FPCP low, i.e. has a message. It keeps -FPCP high when
	 * idle, so a poll without it would only time out. wait: one poll interval, between idle polls in
	 * fp_init/fp_restart.
	 */
	bool (*ready)(void *ctx);
	void (*wait)(void *ctx);
};

enum fp_ev_type {
	FP_EV_NONE,
	FP_EV_HEARTBEAT,	/* code = version */
	FP_EV_ALIVE,		/* code = second byte */
	FP_EV_KNOB,		/* code = knob, delta */
	FP_EV_BUTTON,		/* code = button, pressed */
	FP_EV_UNKNOWN,		/* raw[] holds the bytes */
};

struct fp_event {
	enum fp_ev_type type;
	uint8_t code;
	int8_t delta;
	bool pressed;
	uint8_t raw[2];
	uint8_t len;
};

struct fp {
	struct fp_link link;
	uint8_t version;		/* from the last heartbeat */
	unsigned polls_since_sign;	/* polls since the last 5F/5E */
	unsigned errors;		/* failed exchanges (handshake timeouts) */
};

/* Length of the message that starts with b (0 = idle byte). */
int fp_msg_len(uint8_t b);

/* Decode one message. */
void fp_decode(const uint8_t *msg, size_t len, struct fp_event *ev);

void fp_open(struct fp *fp, const struct fp_link *link);

/*
 * Send 81 5A 0D and wait (up to max_polls) for the 5F heartbeat; returns the version or -errno. Call it right
 * after a panel reset (-FPRT), as the original firmware does at every boot.
 */
int fp_init(struct fp *fp, unsigned max_polls);

/* Restart (81 53 06) while running, as 6.7.0 FP_Restart; reads out queued messages first. */
int fp_restart(struct fp *fp, unsigned max_polls);

/*
 * One poll: 00, and a second 00 in the same frame for a 2-byte message. 0 or -errno. With link.ready, an idle
 * panel gives FP_EV_NONE without a frame.
 */
int fp_poll(struct fp *fp, struct fp_event *ev);

/* true once FP_WATCHDOG_POLLS polls passed without a heartbeat or alive message */
bool fp_watchdog_expired(const struct fp *fp);

/*
 * Matrix position names (docs/16 §2.5, formula still to confirm on the 9304):
 * button b = scan * 8 + data -> "A0".."H7"; knob k = scan * 4 + pair -> "J10", "K32", ...
 */
const char *fp_button_name(uint8_t code, char buf[4]);
const char *fp_knob_name(uint8_t code, char buf[5]);

#endif
