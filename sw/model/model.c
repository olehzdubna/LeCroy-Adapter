/*
 * Model detection across families (docs/14 §7).
 */
#include <errno.h>
#include <string.h>

#include "model.h"

#define LOG(...)	do { if (log != NULL) log(arg, __VA_ARGS__); } while (0)

bool lc584_present(struct bus *bus, model_log_fn log, void *arg)
{
	uint8_t sig;

	if (bus_read8(bus, LC584_MTC428_SIG, &sig) != 0) {
		LOG("  LC584: MTC428 0x%08x silent\n", LC584_MTC428_SIG);
		return false;
	}
	LOG("  LC584: MTC428 0x%08x = 0x%02x (expect 0x96)\n", LC584_MTC428_SIG, sig);
	return sig == 0x96;
}

int model_detect(struct bus *bus, struct model_info *mi, model_log_fn log, void *arg)
{
	memset(mi, 0, sizeof(*mi));
	mi->cls = -1;

	LOG("93xx:\n");
	if (m93xx_find_ccpu(bus, mi, log, arg) == 0)
		return m93xx_identify(bus, mi, log, arg);

	/* [verify] PP1/PP2 levels for the LC584 window decode; both idle for now */
	bus_ctrl(bus, CTRL_PP1 | CTRL_PP2, 0);
	LOG("LC584:\n");
	if (lc584_present(bus, log, arg)) {
		mi->family = FAMILY_LC584;
		strcpy(mi->name, "LC584");
		return 0;
	}
	mi->family = FAMILY_UNKNOWN;
	return -ENODEV;
}
