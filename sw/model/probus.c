/*
 * ProBus probes on the LC584 (docs/12 §11.43): a 256-byte EEPROM and, in the FET probes AP020 to AP022, two PCF8574 ports on
 * the input's own I2C bus. One port has the coupling and the latch of the offset DAC's high byte, the other the DAC's
 * data. All as 9.3.0 does it (0xe3264, 0xe03e4, 0xe0cdc). After power-up the ports are all ones: the DAC is at
 * the end of its range until probus_set().
 */
#include <errno.h>
#include <math.h>
#include <string.h>

#include "model.h"

#define EEPROM		0x50	/* 7-bit addresses */

/* the EEPROM's records: type, length with these two bytes, data; 0 ends them */
enum { R_NAME = 0x01, R_SERIAL = 0x04, R_ATTEN = 0x11, R_VDIV_MAX = 0x15, R_OFS_DAC = 0x21, R_OFS_RANGE = 0x22, R_OFS_PORT = 0x24,
	R_OFS_OWN = 0x25, R_CONTROL = 0x34, R_COUPLINGS = 0x36 };

static float le_float(const uint8_t *p)
{
	const uint32_t v = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
	float f;

	memcpy(&f, &v, sizeof(f));
	return f;
}

int probus_parse(const uint8_t rom[PROBUS_ROM], struct probus *p)
{
	static const char hex[] = "0123456789ABCDEF";
	const uint8_t *port = NULL, *ctl = NULL, *cpls = NULL;
	unsigned i, k, n, ctls = 0, ncpl = 0;
	bool dac = false;

	memset(p, 0, sizeof(*p));
	for (i = 0; i + 1 < PROBUS_ROM && rom[i] != 0; i += n) {
		const uint8_t *d = &rom[i + 2];
		const unsigned len = (n = rom[i + 1]) - 2;

		if (n < 2 || i + n > PROBUS_ROM)
			return -EINVAL;
		switch (rom[i]) {
		case R_NAME:		/* a zero before it */
			for (k = 1; k < len && k < sizeof(p->name) && d[k] > ' ' && d[k] < 0x7f; k++)
				p->name[k - 1] = (char)d[k];
			break;
		case R_SERIAL:
			for (k = 0; k < len && k < 4; k++) {
				p->serial[2 * k] = hex[d[k] >> 4];
				p->serial[2 * k + 1] = hex[d[k] & 15];
			}
			break;
		case R_ATTEN:
			p->atten = len >= 4 ? le_float(d) : 0;
			break;
		case R_VDIV_MAX:
			p->vdiv_max = len >= 4 ? le_float(d) : 0;
			break;
		case R_OFS_DAC:
			if ((dac = len >= 8)) {
				p->zero = le_float(d);
				p->step = le_float(d + 4);
			}
			break;
		case R_OFS_RANGE:
			if (len >= 8) {
				p->lo = le_float(d);
				p->hi = le_float(d + 4);
			}
			break;
		case R_OFS_PORT:
			port = len >= 5 ? d : NULL;
			break;
		case R_OFS_OWN:
			p->own = len >= 4 ? le_float(d) : 0;
			break;
		case R_CONTROL:
			ctl = d;
			ctls = len;
			break;
		case R_COUPLINGS:
			cpls = d;
			ncpl = len;
			break;
		}
	}
	if (p->name[0] == 0)
		return -EINVAL;
	/* only what 9.3.0 has in the same class: these take the input at 50 ohm */
	if (strcmp(p->name, "AP020") != 0 && strcmp(p->name, "AP021") != 0 && strcmp(p->name, "AP022") != 0)
		return -ENOTSUP;
	/* the control bytes are by the place in the list DC, Grounded, AC, after one byte that is not used */
	if (!dac || port == NULL || port[0] != 1 || (port[1] & 1) || (port[2] & 1) || ctls < 2 || !(p->atten > 0) || !isfinite(p->atten) ||
	    !isfinite(p->zero) || !(fabsf(p->step) > 1e-6f) || !isfinite(p->step) || !(p->lo < 0 && p->hi > 0) || !isfinite(p->own) ||
	    !isfinite(p->vdiv_max) || p->vdiv_max < 0)
		return -EINVAL;
	memcpy(p->port, port + 1, sizeof(p->port));
	p->ctl_dc = ctl[1];
	for (k = 0; k < ncpl; k++)
		if (cpls[k] == 4 && ctls >= 4) {
			p->has_ac = true;
			p->ctl_ac = ctl[3];
		}
	p->on = true;
	return 0;
}

int probus_read(struct bus *bus, int k, uint8_t rom[PROBUS_ROM], void (*delay_us)(unsigned))
{
	uint8_t step, s1;
	int rv;

	if (k < 0 || k > 3)
		return -EINVAL;
	rv = pcd8584_init(bus, LC584_IIC(k));
	return rv != 0 ? rv : pcd8584_read_stop(bus, LC584_IIC(k), EEPROM, 0, rom, PROBUS_ROM, delay_us, &step, &s1);
}

int probus_set(struct bus *bus, int k, struct probus *p, bool ac, double volts, void (*delay_us)(unsigned))
{
	const uint8_t ctl = ac ? p->ctl_ac : p->ctl_dc;
	uint16_t code;
	uint8_t v[4], i;
	int rv = 0;

	if (!p->on || k < 0 || k > 3 || (ac && !p->has_ac) || !isfinite(volts))
		return -EINVAL;
	volts = volts < (double)p->lo ? (double)p->lo : volts > (double)p->hi ? (double)p->hi : volts;
	/* the low 16 bits of a number that is negative with the AP020's zero */
	code = (uint16_t)(int32_t)((volts - (double)p->zero) / (double)p->step);
	if (p->set && code == p->code && ctl == p->ctl)
		return 0;
	volts = (double)p->zero + (double)p->step * (double)(int32_t)((volts - (double)p->zero) / (double)p->step);	/* as the DAC has it */
	v[0] = (uint8_t)(code >> 8);
	v[1] = ctl | p->port[2];	/* the latch open, */
	v[2] = ctl | p->port[3];	/* and closed */
	v[3] = (uint8_t)code;
	p->set = false;
	for (i = 0; i < 4 && rv == 0; i++)
		rv = pcd8584_write(bus, LC584_IIC(k), p->port[i == 1 || i == 2] >> 1, v[i], delay_us);
	if (rv != 0)
		return rv;
	i = ac != p->ac && ac;
	p->code = code;
	p->ctl = ctl;
	p->ac = ac;
	p->volts = (float)volts;
	p->set = true;
	return i ? PROBUS_SETTLE_AC_MS : PROBUS_SETTLE_MS;
}
