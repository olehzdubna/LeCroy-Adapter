/*
 * Model detection across families (docs/14 §7).
 */
#include <errno.h>
#include <string.h>

#include "model.h"

#define LOG(...)	do { if (log != NULL) log(arg, __VA_ARGS__); } while (0)

/*
 * HA_DetectBoard (0x8b198, docs/02): +6 high nibble 1 = the later MTC428 programming, which must take 0x0A at +8;
 * otherwise +7 must read 0x96. The write is only tried when PP1 gates the answer: a 93xx main board with C21 open
 * (the 9304/9314) decodes the same BA25..0 whatever PP1 is.
 */
bool lc584_present(struct bus *bus, model_log_fn log, void *arg)
{
	const uint32_t rev_a = LC584_MTC428 + MTC428_REV, inc_a = LC584_MTC428 + MTC428_DRAM_INC;
	uint8_t rev, sig, old, v;

	bus_ctrl(bus, CTRL_PP1 | CTRL_PP2, 0);
	if (bus_probe(bus, rev_a, 1)) {
		LOG("  LC584: MTC428 0x%08x answers with PP1 = 0: not the register window\n", rev_a);
		return false;
	}
	bus_ctrl(bus, CTRL_PP1 | CTRL_PP2, CTRL_PP1);
	if (bus_read8(bus, rev_a, &rev) != 0) {
		LOG("  LC584: MTC428 0x%08x silent with PP1 = 1\n", rev_a);
		goto absent;
	}
	if ((rev & 0xf0) == 0x10) {
		if (bus_read8(bus, inc_a, &old) != 0 || bus_write8(bus, inc_a, 0x0a) != 0 ||
		    bus_read8(bus, inc_a, &v) != 0)
			goto absent;
		bus_write8(bus, inc_a, old);
		LOG("  LC584: MTC428 revision 0x%02x; 0x%08x wrote 0x0a, read 0x%02x (expect 0a)\n", rev, inc_a, v);
		if (v == 0x0a)
			return true;
		goto absent;
	}
	if (bus_read8(bus, LC584_MTC428 + MTC428_SIG, &sig) != 0)
		goto absent;
	LOG("  LC584: MTC428 revision 0x%02x, signature 0x%02x (expect 0x96)\n", rev, sig);
	if (sig == 0x96)
		return true;
absent:
	bus_ctrl(bus, CTRL_PP1 | CTRL_PP2, 0);
	return false;
}

int model_detect(struct bus *bus, struct model_info *mi, model_log_fn log, void *arg)
{
	int rv = -ENODEV;

	memset(mi, 0, sizeof(*mi));
	mi->cls = -1;

	LOG("93xx:\n");
	if (m93xx_find_ccpu(bus, mi, log, arg) == 0) {
		rv = m93xx_identify(bus, mi, log, arg);
		if (rv == 0)
			return 0;
		/* an LC584 answers a 93xx probe in its register window (PP1 = 1, BA25..0 alias) */
		memset(mi, 0, sizeof(*mi));
		mi->cls = -1;
	}

	LOG("LC584:\n");
	if (lc584_present(bus, log, arg)) {
		mi->family = FAMILY_LC584;
		mi->ccpu_pp1 = true;
		strcpy(mi->name, "LC584");
		return 0;
	}
	mi->family = FAMILY_UNKNOWN;
	return rv;
}
