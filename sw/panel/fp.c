/*
 * Front-panel 68HC05 link protocol (docs/16 §2).
 */
#include <errno.h>
#include <string.h>

#include "fp.h"

static const uint8_t cmd_init[3] = { 0x81, 0x5a, 0x0d };
static const uint8_t cmd_restart[3] = { 0x81, 0x53, 0x06 };

int fp_msg_len(uint8_t b)
{
	if (b == 0x00)
		return 0;
	if (b & 0x80)
		return 1;		/* button */
	if ((b & 0xc0) == 0x40)
		return 2;		/* knob, 5E alive, 5F heartbeat */
	return 1;			/* not in the protocol: report it alone */
}

void fp_decode(const uint8_t *msg, size_t len, struct fp_event *ev)
{
	memset(ev, 0, sizeof(*ev));
	ev->len = len > 2 ? 2 : (uint8_t)len;
	memcpy(ev->raw, msg, ev->len);
	if (len == 0) {
		ev->type = FP_EV_NONE;
	} else if (msg[0] & 0x80) {
		ev->type = FP_EV_BUTTON;
		ev->pressed = (msg[0] & 0x40) != 0;
		ev->code = msg[0] & 0x3f;
	} else if (msg[0] == 0x5f && len == 2) {
		ev->type = FP_EV_HEARTBEAT;
		ev->code = msg[1];
	} else if (msg[0] == 0x5e && len == 2) {
		ev->type = FP_EV_ALIVE;
		ev->code = msg[1];
	} else if ((msg[0] & 0xc0) == 0x40 && (msg[0] & 0x1f) < 20 && len == 2) {
		ev->type = FP_EV_KNOB;
		ev->code = msg[0] & 0x1f;
		ev->delta = (int8_t)msg[1];
	} else {
		ev->type = FP_EV_UNKNOWN;
	}
}

void fp_open(struct fp *fp, const struct fp_link *link)
{
	memset(fp, 0, sizeof(*fp));
	fp->link = *link;
}

static void note(struct fp *fp, const struct fp_event *ev)
{
	if (ev->type == FP_EV_HEARTBEAT || ev->type == FP_EV_ALIVE)
		fp->polls_since_sign = 0;
	else
		fp->polls_since_sign++;
	if (ev->type == FP_EV_HEARTBEAT)
		fp->version = ev->code;
}

/* Send a command frame; the panel may already answer in it (full duplex, e.g. 5F 0C 00). */
static int command(struct fp *fp, const uint8_t *cmd, size_t n, uint8_t *rx)
{
	size_t i;
	int rv;

	rv = fp->link.begin(fp->link.ctx);
	for (i = 0; rv == 0 && i < n; i++)
		rv = fp->link.xchg(fp->link.ctx, cmd[i], &rx[i]);
	fp->link.end(fp->link.ctx);
	if (rv != 0)
		fp->errors++;
	return rv;
}

static int command_and_wait(struct fp *fp, const uint8_t *cmd, unsigned max_polls, bool drain)
{
	struct fp_event ev;
	uint8_t rx[3];
	unsigned i;
	int rv;

	/*
	 * Restart while running: read out what the panel has queued first, a command sent into a pending message
	 * times out. Not after a reset: there -FPCP low means "ready for the command", and polls confuse it.
	 */
	for (i = 0; drain && fp->link.ready != NULL && fp->link.ready(fp->link.ctx) && i < 64; i++)
		if (fp_poll(fp, &ev) != 0)
			break;
	rv = command(fp, cmd, sizeof(cmd_init), rx);
	if (rv != 0)
		return rv;
	if (rx[0] == 0x5f) {
		fp_decode(rx, 2, &ev);
		note(fp, &ev);
		return fp->version;
	}
	for (i = 0; i < max_polls; i++) {
		rv = fp_poll(fp, &ev);
		if (rv != 0)
			return rv;
		if (ev.type == FP_EV_HEARTBEAT)
			return fp->version;
		if (ev.type != FP_EV_NONE && ev.type != FP_EV_ALIVE)
			return -EPROTO;		/* 6.7.0: "FP_Restart: funny count-message" */
		if (ev.type == FP_EV_NONE && fp->link.wait != NULL)
			fp->link.wait(fp->link.ctx);
	}
	return -ETIMEDOUT;
}

int fp_init(struct fp *fp, unsigned max_polls)
{
	return command_and_wait(fp, cmd_init, max_polls, false);
}

int fp_restart(struct fp *fp, unsigned max_polls)
{
	return command_and_wait(fp, cmd_restart, max_polls, true);
}

int fp_poll(struct fp *fp, struct fp_event *ev)
{
	uint8_t msg[2] = { 0, 0 };
	int rv, len;

	if (fp->link.ready != NULL && !fp->link.ready(fp->link.ctx)) {
		fp_decode(msg, 0, ev);		/* idle: nothing to read */
		note(fp, ev);
		return 0;
	}
	rv = fp->link.begin(fp->link.ctx);
	if (rv == 0)
		rv = fp->link.xchg(fp->link.ctx, 0x00, &msg[0]);
	len = rv == 0 ? fp_msg_len(msg[0]) : 0;
	if (rv == 0 && len == 2)
		rv = fp->link.xchg(fp->link.ctx, 0x00, &msg[1]);
	fp->link.end(fp->link.ctx);
	if (rv != 0) {
		fp->errors++;
		return rv;
	}
	fp_decode(msg, (size_t)len, ev);
	note(fp, ev);
	return 0;
}

bool fp_watchdog_expired(const struct fp *fp)
{
	return fp->polls_since_sign > FP_WATCHDOG_POLLS;
}

const char *fp_button_name(uint8_t code, char buf[4])
{
	buf[0] = (char)('A' + ((code >> 3) & 7));
	buf[1] = (char)('0' + (code & 7));
	buf[2] = '\0';
	return buf;
}

const char *fp_knob_name(uint8_t code, char buf[5])
{
	static const char *const pairs[4] = { "10", "32", "54", "76" };

	if (code >= 20) {
		strcpy(buf, "?");
		return buf;
	}
	buf[0] = (char)('J' + code / 4);
	buf[1] = pairs[code % 4][0];
	buf[2] = pairs[code % 4][1];
	buf[3] = '\0';
	return buf;
}
