/* DDC/CI messages, ddcci.h */
#include "ddcci.h"

/* what both ends count into the checksum as the first byte: the address on the bus, or what the display takes for the host's */
#define TO_DISPLAY	(DDC_ADDR << 1)
#define TO_HOST		0x50
#define HOST		0x51
#define LENGTH		0x80
#define OP_GET		0x01
#define OP_ANSWER	0x02
#define OP_SET		0x03

static uint8_t sum(uint8_t x, const uint8_t *msg, int n)
{
	while (n-- > 0)
		x ^= *msg++;
	return x;
}

void ddc_get(uint8_t code, uint8_t msg[DDC_GET_LEN])
{
	msg[0] = HOST;
	msg[1] = LENGTH | 2;
	msg[2] = OP_GET;
	msg[3] = code;
	msg[4] = sum(TO_DISPLAY, msg, 4);
}

void ddc_set(uint8_t code, uint16_t value, uint8_t msg[DDC_SET_LEN])
{
	msg[0] = HOST;
	msg[1] = LENGTH | 4;
	msg[2] = OP_SET;
	msg[3] = code;
	msg[4] = (uint8_t)(value >> 8);
	msg[5] = (uint8_t)value;
	msg[6] = sum(TO_DISPLAY, msg, 6);
}

int ddc_answer(uint8_t code, const uint8_t msg[DDC_ANSWER_LEN], uint16_t *now, uint16_t *max)
{
	if (msg[0] != TO_DISPLAY || msg[1] != (LENGTH | 8) || msg[2] != OP_ANSWER || msg[4] != code ||
	    sum(TO_HOST, msg, DDC_ANSWER_LEN - 1) != msg[DDC_ANSWER_LEN - 1])
		return -1;
	if (msg[3] != 0)
		return 1;
	*max = (uint16_t)(msg[6] << 8 | msg[7]);
	*now = (uint16_t)(msg[8] << 8 | msg[9]);
	return 0;
}
