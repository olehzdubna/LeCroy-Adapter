#include "ds3231.h"

#include <string.h>

#define DAY	86400
#define Y2000	946684800	/* 2000-01-01, a Saturday */

static const uint8_t month_days[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

/* 2000-2099: every fourth year is a leap year */
static int days_in(unsigned y, unsigned m)
{
	return m == 2 && y % 4 != 0 ? 28 : month_days[m - 1];
}

/* y 0-99, m and d from 1; -1: no such time */
static int64_t seconds(unsigned y, unsigned m, unsigned d, unsigned h, unsigned mi, unsigned s)
{
	int64_t days;

	if (y > 99 || m < 1 || m > 12 || d < 1 || (int)d > days_in(y, m) || h > 23 || mi > 59 || s > 59)
		return -1;
	days = y * 365 + (y + 3) / 4 + d - 1;
	while (--m >= 1)
		days += days_in(y, m);
	return Y2000 + days * DAY + h * 3600 + mi * 60 + s;
}

/* 100 (no valid number anywhere here) for a digit over 9 */
static unsigned bcd(uint8_t v)
{
	return (v & 15) > 9 || v >> 4 > 9 ? 100 : (v >> 4) * 10u + (v & 15);
}

static uint8_t to_bcd(unsigned v)
{
	return (uint8_t)(v / 10 << 4 | v % 10);
}

int64_t ds3231_seconds(const uint8_t r[7])
{
	unsigned h = bcd(r[2] & 0x3f);

	if (r[2] & 0x40) {			/* 12 h: bit 5 is PM */
		h = bcd(r[2] & 0x1f);
		if (h < 1 || h > 12)
			return -1;
		h = h % 12 + (r[2] & 0x20 ? 12 : 0);
	}
	if (!(r[5] & 0x80))			/* the century bit: 20yy, as ds3231_registers() sets it */
		return -1;
	return seconds(bcd(r[6]), bcd(r[5] & 0x1f), bcd(r[4]), h, bcd(r[1]), bcd(r[0]));
}

void ds3231_registers(int64_t t, uint8_t r[7])
{
	const unsigned s = (unsigned)((t - Y2000) % DAY);
	int days = (int)((t - Y2000) / DAY);
	unsigned y, m;

	r[0] = to_bcd(s % 60);
	r[1] = to_bcd(s / 60 % 60);
	r[2] = to_bcd(s / 3600);
	r[3] = (uint8_t)((days + 5) % 7 + 1);
	for (y = 0; days >= (y % 4 != 0 ? 365 : 366); y++)
		days -= y % 4 != 0 ? 365 : 366;
	for (m = 1; days >= days_in(y, m); m++)
		days -= days_in(y, m);
	r[4] = to_bcd((unsigned)days + 1);
	r[5] = to_bcd(m) | 0x80;
	r[6] = to_bcd(y);
}

int64_t ds3231_parse(const char *s)
{
	unsigned v[6];

	if (strlen(s) != 12 || strspn(s, "0123456789") != 12)
		return -1;
	for (int i = 0; i < 6; i++)
		v[i] = (unsigned)(s[2 * i] - '0') * 10u + (unsigned)(s[2 * i + 1] - '0');
	return seconds(v[0], v[1], v[2], v[3], v[4], v[5]);
}
