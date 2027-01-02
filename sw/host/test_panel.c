/*
 * Host tests: the front panel (sw/panel).
 */
#include <errno.h>
#include <string.h>

#include "fp.h"
#include "fp_map.h"
#include "model.h"
#include "test.h"

/* Scripted panel: replies byte by byte; checks the frames the CPU sends. */
struct panel_script {
	const uint8_t *reply;
	size_t n, pos;
	uint8_t sent[64];
	size_t nsent;
	int frames;
	bool in_frame;
};

static int ps_begin(void *ctx)
{
	struct panel_script *p = ctx;

	p->in_frame = true;
	p->frames++;
	return 0;
}

static int ps_xchg(void *ctx, uint8_t tx, uint8_t *rx)
{
	struct panel_script *p = ctx;

	if (!p->in_frame)
		return -EIO;
	if (p->nsent < sizeof(p->sent))
		p->sent[p->nsent++] = tx;
	*rx = p->pos < p->n ? p->reply[p->pos++] : 0x00;
	return 0;
}

static void ps_end(void *ctx)
{
	((struct panel_script *)ctx)->in_frame = false;
}

void test_panel(void)
{
	/* LC584 capture fp2.sr (docs/16 §2.3): init reply in the same transfer, then polls */
	static const uint8_t reply[] = {
		0x5f, 0x0c, 0x00,	/* answer to 81 5A 0D */
		0x00,			/* idle */
		0x5f, 0x0c,		/* heartbeat */
		0x5e, 0x07,		/* alive */
		0x48, 0xec,		/* knob 8, -20 */
		0x4f, 0x1f,		/* knob 15, +31 */
		0xd5,			/* button 0x15 pressed (D5) */
		0x95,			/* released */
		0x7c,			/* not in the protocol */
	};
	struct panel_script ps = { reply, sizeof(reply), 0, { 0 }, 0, 0, false };
	struct fp_link link = { .begin = ps_begin, .xchg = ps_xchg, .end = ps_end, .ctx = &ps };
	struct fp fp;
	struct fp_event ev;
	char name[5];

	fp_open(&fp, &link);
	CHECK(fp_init(&fp, 10) == FP_VERSION);
	CHECK(ps.nsent == 3 && ps.sent[0] == 0x81 && ps.sent[1] == 0x5a && ps.sent[2] == 0x0d);

	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_NONE);
	CHECK(ps.nsent == 4);			/* one 00 for an idle reply */
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_HEARTBEAT && ev.code == 0x0c);
	CHECK(ps.nsent == 6);			/* 00 00 in one frame for a 2-byte message */
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_ALIVE && ev.code == 0x07);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_KNOB && ev.code == 8 && ev.delta == -20);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_KNOB && ev.code == 15 && ev.delta == 31);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_BUTTON && ev.code == 0x15 && ev.pressed);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_BUTTON && ev.code == 0x15 && !ev.pressed);
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_UNKNOWN && ev.raw[0] == 0x7c);
	CHECK(ps.frames == 9);

	/* watchdog: no 5F/5E for more than 0xA6 polls */
	CHECK(!fp_watchdog_expired(&fp));
	while (fp.polls_since_sign <= FP_WATCHDOG_POLLS)
		fp_poll(&fp, &ev);
	CHECK(fp_watchdog_expired(&fp));

	CHECK(strcmp(fp_button_name(0x15, name), "C5") == 0);
	CHECK(strcmp(fp_knob_name(0, name), "J10") == 0);
	CHECK(strcmp(fp_knob_name(19, name), "N76") == 0);
	CHECK(strcmp(fp_knob_name(20, name), "?") == 0);
}

/* The real panel keeps -FPCP high while idle (BBB 2026-11-14): with link.ready, no frame then. */
static bool pr_has_msg;
static int pr_waits;

static bool pr_ready(void *ctx)
{
	struct panel_script *p = ctx;

	return pr_has_msg && p->pos < p->n;
}

static void pr_wait(void *ctx)
{
	(void)ctx;
	if (++pr_waits == 5)
		pr_has_msg = true;	/* heartbeat ready after a few poll intervals */
}

void test_panel_ready(void)
{
	static const uint8_t reply[] = {
		0x00, 0x00, 0x00,	/* no answer inside the init frame */
		0x5f, 0x0c,		/* heartbeat, later */
		0x5e, 0x07,
	};
	struct panel_script ps = { reply, sizeof(reply), 0, { 0 }, 0, 0, false };
	struct fp_link link = { ps_begin, ps_xchg, ps_end, &ps, pr_ready, pr_wait };
	struct fp fp;
	struct fp_event ev;

	pr_has_msg = false;
	pr_waits = 0;
	fp_open(&fp, &link);
	CHECK(fp_init(&fp, 10) == FP_VERSION);	/* waits through idle polls */
	CHECK(pr_waits == 5);
	CHECK(ps.frames == 2);			/* init + the heartbeat poll, none while idle */
	CHECK(fp.errors == 0);
	pr_has_msg = false;
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_NONE && ps.frames == 2);
	pr_has_msg = true;
	CHECK(fp_poll(&fp, &ev) == 0 && ev.type == FP_EV_ALIVE && ps.frames == 3);
	pr_has_msg = false;
	pr_waits = 0;
	CHECK(fp_init(&fp, 10) == -ETIMEDOUT && pr_waits == 10);	/* silent panel */
}

/*
 * After a reset the panel holds -FPCP low because it waits for the command (BBB 2026-11-14): fp_init must send
 * 81 5A 0D at once, without polling first. fp_restart reads out queued messages first.
 */
static bool always_ready(void *ctx)
{
	(void)ctx;
	return true;
}

/* queued 5E 07 pending until it is read */
static bool queued_ready(void *ctx)
{
	return ((struct panel_script *)ctx)->pos < 2;
}

void test_panel_init_after_reset(void)
{
	static const uint8_t reply[] = { 0x5f, 0x0c, 0x00 };
	static const uint8_t queued[] = { 0x5e, 0x07, 0x5f, 0x0c, 0x00 };
	struct panel_script ps = { reply, sizeof(reply), 0, { 0 }, 0, 0, false };
	struct fp_link link = { ps_begin, ps_xchg, ps_end, &ps, always_ready, NULL };
	struct fp fp;

	fp_open(&fp, &link);
	CHECK(fp_init(&fp, 10) == FP_VERSION);
	CHECK(ps.frames == 1 && ps.sent[0] == 0x81);

	ps = (struct panel_script){ queued, sizeof(queued), 0, { 0 }, 0, 0, false };
	link.ready = queued_ready;
	fp_open(&fp, &link);
	CHECK(fp_restart(&fp, 10) == FP_VERSION);
	CHECK(ps.sent[0] == 0x00 && ps.sent[2] == 0x81);	/* 5E 07 read out, then 81 53 06 */
}

void test_panel_map(void)
{
	int i, buttons = 0, knobs = 0;

	for (i = 0; i < 64; i++)
		buttons += fp_map_button(&fp_map_9304, (uint8_t)i) != NULL;
	for (i = 0; i < 20; i++)
		knobs += fp_map_knob(&fp_map_9304, (uint8_t)i) != NULL;
	CHECK(buttons == 43 && knobs == 11);
	CHECK(strcmp(fp_map_button(&fp_map_9304, 0x37), "AUTO SETUP") == 0);	/* G7 */
	CHECK(strcmp(fp_map_button(&fp_map_9304, 0x2e), "TIMEBASE SETUP") == 0);	/* F6 */
	CHECK(strcmp(fp_map_knob(&fp_map_9304, 3), "DELAY") == 0);
	CHECK(fp_map_button(&fp_map_9304, 64) == NULL && fp_map_knob(&fp_map_9304, 20) == NULL);
	/* knob counts to steps, as 9.3.0 (docs/16 §2.7) */
	{
		static const int up[] = { 1, 1, 1, 1, 1, 1, -1, -1, -1 }, up_n[] = { 0, 1, 0, 0, 1, 0, 0, -1, 0 };
		static const int four[] = { 4, 4, -4, -4, 4 }, four_n[] = { 1, 1, -1, -1, 1 };
		static const int menu[] = { 1, 1, 1, 1, 9, -2, -3, -6, -2 }, menu_n[] = { 0, 0, 0, 1, 2, 0, -1, -1, -1 };
		struct fp_knob_acc a;
		uint32_t r = 12345;
		int total, steps, k, c;

		CHECK(strcmp(fp_map_knob(&fp_map_lc584, 16), "VOLTS/DIV") == 0 &&
		    strcmp(fp_map_knob(&fp_map_lc584, 7), "TIME/DIV") == 0 && strcmp(fp_map_knob(&fp_map_lc584, 11), "MENU KNOB 1") == 0);
		memset(&a, 0, sizeof(a));
		for (i = 0; i < 9; i++)
			CHECK(fp_knob_steps(&a, 16, up[i]) == up_n[i]);		/* rounding: VOLTS/DIV */
		memset(&a, 0, sizeof(a));
		for (i = 0; i < 5; i++)
			CHECK(fp_knob_steps(&a, 7, four[i]) == four_n[i]);
		memset(&a, 0, sizeof(a));
		for (i = 0; i < 9; i++)
			CHECK(fp_knob_steps(&a, 11, menu[i]) == menu_n[i]);	/* four counts: MENU KNOB 1 */
		memset(&a, 0, sizeof(a));
		CHECK(fp_knob_steps(&a, 17, 16) == 4 && fp_knob_steps(&a, 0, -57) == -14 && fp_knob_steps(&a, 16, 16) == 4);
		CHECK(fp_knob_steps(&a, 16, 0) == 0 && fp_knob_steps(&a, 20, 8) == 0 && fp_knob_steps(&a, 255, -8) == 0);
		/* four counts make a step however the messages split them: counts = 4 steps + the rest kept */
		memset(&a, 0, sizeof(a));
		for (total = steps = 0, k = 0; k < 400; k++) {
			r = r * 1103515245u + 12345u;
			c = 1 + (int)((r >> 16) % 7);
			if ((r >> 8) & 1)
				c = -c;
			total += c;
			steps += fp_knob_steps(&a, 15, c);
			CHECK(total == 4 * steps + a.rest[15] && a.rest[15] > -4 && a.rest[15] < 4);
		}
	}
}
