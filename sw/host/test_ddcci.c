/* Host tests for the DDC/CI messages (sw/ui/ddcci.c, docs/20 §7), against what our panel's board took and answered */
#include <stdio.h>
#include <string.h>

#include "ddcci.h"

static int *nchecks, *nfail;

#define CHECK(cond) do { \
	(*nchecks)++; \
	if (!(cond)) { \
		(*nfail)++; \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

void test_ddcci(int *checks, int *failures)
{
	static const uint8_t bright[DDC_ANSWER_LEN] = { 0x6e, 0x88, 0x02, 0x00, 0x10, 0x00, 0x00, 0x64, 0x00, 0x32, 0xf2 };
	static const uint8_t at100[DDC_ANSWER_LEN] = { 0x6e, 0x88, 0x02, 0x00, 0x10, 0x00, 0x00, 0x64, 0x00, 0x64, 0xa4 };
	static const uint8_t get[DDC_GET_LEN] = { 0x51, 0x82, 0x01, 0x10, 0xac };
	static const uint8_t set[DDC_SET_LEN] = { 0x51, 0x84, 0x03, 0x12, 0x00, 0x5a, 0xf0 };
	uint8_t msg[16];
	uint16_t now = 7, max = 7;
	int i, bit;

	nchecks = checks;
	nfail = failures;
	ddc_get(DDC_BRIGHTNESS, msg);
	CHECK(memcmp(msg, get, sizeof(get)) == 0);
	ddc_set(DDC_CONTRAST, 90, msg);
	CHECK(memcmp(msg, set, sizeof(set)) == 0);
	ddc_set(DDC_CONTRAST, 0x1234, msg);
	CHECK(msg[4] == 0x12 && msg[5] == 0x34);

	CHECK(ddc_answer(DDC_BRIGHTNESS, bright, &now, &max) == 0 && now == 50 && max == 100);
	CHECK(ddc_answer(DDC_BRIGHTNESS, at100, &now, &max) == 0 && now == 100 && max == 100);
	/* an answer to something else, and any wrong bit */
	now = max = 7;
	CHECK(ddc_answer(DDC_CONTRAST, bright, &now, &max) == -1);
	for (i = 0; i < DDC_ANSWER_LEN; i++)
		for (bit = 0; bit < 8; bit++) {
			memcpy(msg, bright, sizeof(bright));
			msg[i] ^= (uint8_t)(1 << bit);
			CHECK(ddc_answer(DDC_BRIGHTNESS, msg, &now, &max) == -1);
		}
	/* a setting it does not have */
	memcpy(msg, bright, sizeof(bright));
	msg[3] ^= 1;
	msg[10] ^= 1;
	CHECK(ddc_answer(DDC_BRIGHTNESS, msg, &now, &max) == 1);
	/* nobody there: the bus reads as ones or zeros */
	memset(msg, 0xff, sizeof(msg));
	CHECK(ddc_answer(DDC_BRIGHTNESS, msg, &now, &max) == -1);
	memset(msg, 0, sizeof(msg));
	CHECK(ddc_answer(DDC_BRIGHTNESS, msg, &now, &max) == -1);
	CHECK(now == 7 && max == 7);
}
