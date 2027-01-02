/*
 * What is on the BBB and the adapter themselves: I2C, clock chip, EEPROM, supply, /sd, update, restart, switching off, and what the
 * firmware says of itself (about).
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <rtems.h>
#include <rtems/libcsupport.h>
#include <rtems/thread.h>

#include "adapter.h"
#include "app.h"
#include "clkgen.h"
#include "ds3231.h"
#include "i2c.h"
#include "net.h"
#include "update.h"

#define EE_ADDR		0x54
#define PMIC_ADDR	0x24

static bool i2c_ready[I2C_NBUS];

int need_i2c(int bus)
{
	int rv;

	if (bus < 0 || bus >= I2C_NBUS) {
		printf("bus 0..%d\n", I2C_NBUS - 1);
		return -1;
	}
	if (!i2c_ready[bus]) {
		rv = i2c_init(bus);
		if (rv != 0) {
			printf("i2c%d init: %d\n", bus, rv);
			return rv;
		}
		i2c_ready[bus] = true;
	}
	return 0;
}

static void hexdump(uint32_t off, const uint8_t *p, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (i % 16 == 0)
			printf("%s%04x:", i ? "\n" : "", (unsigned)(off + i));
		printf(" %02x", p[i]);
	}
	printf("\n");
}

int cmd_i2c(int argc, char **argv)
{
	uint8_t buf[64], b;
	int bus, addr, rv, i, n;

	if (argc >= 2 && strcmp(argv[1], "scan") == 0) {
		bus = argc > 2 ? (int)hex(argv[2]) : I2C_ADAPTER;
		if (need_i2c(bus) != 0)
			return 1;
		printf("i2c%d  0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f", bus);
		for (addr = 0; addr < 0x78; addr++) {
			if (addr % 16 == 0)
				printf("\n%02x:  ", addr);
			if (addr < 0x08) {
				printf("   ");
				continue;
			}
			/* 1-byte read: harmless for EEPROMs and RTCs, unlike a write */
			rv = i2c_xfer(bus, (uint8_t)addr, NULL, 0, &b, 1);
			rv == 0 ? printf("%02x ", addr) : rv == -EIO ? printf("-- ") : printf("?? ");
		}
		printf("\n");
	} else if (argc >= 5 && strcmp(argv[1], "rd") == 0) {
		bus = (int)hex(argv[2]);
		n = argc > 5 ? (int)hex(argv[5]) : 1;
		if (need_i2c(bus) != 0 || n < 1 || n > (int)sizeof(buf))
			return 1;
		b = (uint8_t)hex(argv[4]);
		rv = i2c_xfer(bus, (uint8_t)hex(argv[3]), &b, 1, buf, (size_t)n);
		if (rv != 0) {
			printf("%s\n", rv == -EIO ? "NACK" : "error");
			return 1;
		}
		hexdump(b, buf, (size_t)n);
	} else if (argc >= 5 && strcmp(argv[1], "wr") == 0) {
		bus = (int)hex(argv[2]);
		if (need_i2c(bus) != 0 || argc - 4 > (int)sizeof(buf))
			return 1;
		for (i = 4; i < argc; i++)
			buf[i - 4] = (uint8_t)hex(argv[i]);
		rv = i2c_xfer(bus, (uint8_t)hex(argv[3]), buf, (size_t)(argc - 4), NULL, 0);
		if (rv != 0) {
			printf("%s\n", rv == -EIO ? "NACK" : "error");
			return 1;
		}
	} else {
		printf("usage: i2c scan [bus] | rd bus addr reg [n] | wr bus addr b..\n");
		return 1;
	}
	return 0;
}

/*
 * The BBB has no clock of its own that runs without power: its date comes from the adapter's DS3231 at boot, and from rtc set, which
 * the AI-64's start service sends when it has the network's time (lc-adapterd). Always UTC. Without a battery at J8 the chip loses
 * the time with the scope's power, and says so.
 */
#define DATE_MIN	1767225600	/* 2026-01-01: an earlier date was never set */
static const char *date_from = "none";	/* the BBB's date is from the "chip" at boot, or "set" since */

static const char *utc_text(time_t t, char buf[20])
{
	struct tm tm;

	gmtime_r(&t, &tm);
	strftime(buf, 20, "%Y-%m-%d %H:%M:%S", &tm);
	return buf;
}

static int date_set(int64_t t, const char *from)
{
	const struct timespec ts = { .tv_sec = (time_t)t };

	if (t < DATE_MIN || clock_settime(CLOCK_REALTIME, &ts) != 0)
		return -EINVAL;
	date_from = from;
	return 0;
}

void date_from_chip(void)
{
	uint8_t r[DS3231_STATUS + 1], reg = 0;
	char s[20];

	if (need_i2c(I2C_ADAPTER) != 0 || i2c_xfer(I2C_ADAPTER, DS3231_ADDR, &reg, 1, r, sizeof(r)) != 0)
		printf("date: not set, no DS3231\n");
	else if (r[DS3231_STATUS] & DS3231_OSF || date_set(ds3231_seconds(r), "chip") != 0)
		printf("date: not set, the DS3231 has lost its time (no battery?)\n");
	else
		printf("date: %s UTC from the DS3231\n", utc_text(time(NULL), s));
}

int cmd_rtc(int argc, char **argv)
{
	uint8_t r[0x13], w[8], reg = 0;
	char s[20];
	int64_t t;

	if (need_i2c(I2C_ADAPTER) != 0)
		return 1;
	if (argc > 1) {
		t = argc == 3 && strcmp(argv[1], "set") == 0 ? ds3231_parse(argv[2]) : -1;
		if (t < 0 || date_set(t, "set") != 0) {
			printf("rtc set yymmddhhmmss, UTC, from 2026 on\n");
			return 1;
		}
		w[0] = 0;
		ds3231_registers(t, w + 1);
		if (i2c_xfer(I2C_ADAPTER, DS3231_ADDR, w, 8, NULL, 0) != 0)
			goto nack;
		/* clear OSF: the time is valid from now */
		w[0] = DS3231_STATUS;
		if (i2c_xfer(I2C_ADAPTER, DS3231_ADDR, w, 1, r, 1) != 0)
			goto nack;
		w[1] = r[0] & (uint8_t)~DS3231_OSF;
		if (i2c_xfer(I2C_ADAPTER, DS3231_ADDR, w, 2, NULL, 0) != 0)
			goto nack;
	}
	if (i2c_xfer(I2C_ADAPTER, DS3231_ADDR, &reg, 1, r, sizeof(r)) != 0)
		goto nack;
	t = ds3231_seconds(r);
	printf("DS3231 %s UTC  %d.%02u C\n", t < 0 ? "no time" : utc_text((time_t)t, s), (int8_t)r[0x11], (r[0x12] >> 6) * 25u);
	printf("control %02x  status %02x%s%s%s\n", r[0x0e], r[DS3231_STATUS],
	    r[DS3231_STATUS] & DS3231_OSF ? "  OSF: oscillator stopped since last set (no battery?), time invalid" : "",
	    r[DS3231_STATUS] & 0x08 ? "  EN32kHz (CK32K on)" : "", r[0x0e] & 0x80 ? "  EOSC_N: osc. off on battery" : "");
	printf("BBB    %s UTC, %s\n", utc_text(time(NULL), s), strcmp(date_from, "none") == 0 ? "never set" :
	    strcmp(date_from, "chip") == 0 ? "from the DS3231 at boot" : "set since the boot");
	return 0;
nack:
	printf("DS3231 at i2c2 0x68: no answer\n");
	return 1;
}

int cmd_ee(int argc, char **argv)
{
	uint8_t a[2], buf[256];
	uint32_t off;
	size_t n, i, chunk;

	if (need_i2c(I2C_ADAPTER) != 0)
		return 1;
	off = argc > 1 ? hex(argv[1]) : 0;
	n = argc > 2 ? hex(argv[2]) : 0x40;
	if (n > sizeof(buf) || off + n > 0x8000) {
		printf("24LC256: 32 KB, up to 100 bytes per command\n");
		return 1;
	}
	for (i = 0; i < n; i += chunk) {
		chunk = n - i > 64 ? 64 : n - i;
		a[0] = (uint8_t)((off + i) >> 8);
		a[1] = (uint8_t)(off + i);
		if (i2c_xfer(I2C_ADAPTER, EE_ADDR, a, 2, buf + i, chunk) != 0) {
			printf("24LC256 at i2c2 0x54: no answer\n");
			return 1;
		}
	}
	hexdump(off, buf, n);
	for (i = 0; i < n && buf[i] == 0xff; i++)
		;
	if (i == n)
		printf("(all ff: blank)\n");
	return 0;
}

int cmd_pmic(int argc, char **argv)
{
	uint8_t reg, id, st;

	(void)argc;
	(void)argv;
	if (need_i2c(0) != 0)
		return 1;
	reg = 0x00;
	if (i2c_xfer(0, PMIC_ADDR, &reg, 1, &id, 1) != 0)
		goto nack;
	reg = 0x0a;
	if (i2c_xfer(0, PMIC_ADDR, &reg, 1, &st, 1) != 0)
		goto nack;
	printf("TPS65217 chip %02x, status %02x: AC (VDD_5V, P9_5/6) %s, USB %s\n", id, st,
	    st & 0x08 ? "present" : "absent", st & 0x04 ? "present" : "absent");
	printf(st & 0x08 ? "VDD_5V is up, so the adapter +5 V net is too (fed through F1): 5 V logic and panel powered\n" :
	    "no VDD_5V: the adapter +5 V side (5 V logic, BCK, front panel) is unpowered; do not use CS0\n");
	return 0;
nack:
	printf("TPS65217 at i2c0 0x24: no answer\n");
	return 1;
}

int cmd_sd(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "mount") == 0)
		return sd_mount() != 0;
	if (argc >= 2 && strcmp(argv[1], "umount") == 0)
		return sd_unmount() != 0;
	printf("usage: sd mount|umount (now %s)\n", sd_is_mounted() ? "mounted at " SD_MOUNT : "not mounted");
	return 1;
}

int cmd_update(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	return update_install() != 0;
}

int cmd_reboot(int argc, char **argv)
{
	bool cold = argc < 2 || strcmp(argv[1], "cold") == 0;
	unsigned k, lz = 0;

	if (argc > 2 || (argc == 2 && !cold && strcmp(argv[1], "warm") != 0)) {
		printf("usage: reboot [cold|warm]\n");
		return 1;
	}
	/* the relays keep their places through the reset, and until the next start nobody watches for an overload */
	rtems_recursive_mutex_lock(&cmd_lock);
	for (k = 0; k < 4; k++)
		lz |= lregs.fe[k] & LFE_LZ ? 1u << k : 0;
	if (lz != 0 && lc584_ready)
		lc584_overload_ground(&bus, &lregs, lz, delay_ms, NULL);
	rtems_recursive_mutex_unlock(&cmd_lock);
	printf("rebooting in 0.5 s (%s software reset)\n", cold ? "cold" : "warm");
	update_reboot(500, cold);
	return 0;
}

/*
 * poweroff arm [s] | now | cancel: the LC584's supply off, with everything it feeds: this BBB and the AI-64 (docs/20
 * §7). The AI-64 cannot do it after it has shut down, so it arms this first: acquisitions stop, /sd is flushed and
 * a timer runs. At the end of its shutdown, with its disks unmounted, it sends "now", and the supply goes
 * POFF_NOW_MS later. Without a "now" (the AI-64 hangs) the timer does it.
 * /sd is flushed, not unmounted: unmount() waits for every user of /sd, and that would block the switch-off.
 */
#define POFF_ARM_S	90	/* the fallback; systemd gives a service that hangs 90 s */
#define POFF_NOW_MS	5000	/* the AI-64's kernel stops the eMMC and the board after its "now" */
static struct {
	bool armed, was_ready;
	bool task;		/* poff_task runs */
	rtems_interval at;	/* the tick to switch off at */
} poff;				/* under cmd_lock */

static void poff_in(uint32_t ms)
{
	poff.at = rtems_clock_get_ticks_since_boot() + RTEMS_MILLISECONDS_TO_TICKS(ms);
}

static rtems_task poff_task(rtems_task_argument arg)
{
	bool off = false;

	(void)arg;
	for (;;) {
		rtems_recursive_mutex_lock(&cmd_lock);
		if (!poff.armed)
			break;
		if ((int32_t)(rtems_clock_get_ticks_since_boot() - poff.at) >= 0) {
			sd_flush();
			printf("poweroff: switching the supply off\n");
			rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(100));	/* the console's last characters */
			off = bus_ready && lc584_power_off(&bus, &lregs) == 0;
			poff.armed = false;
			break;
		}
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(100));
	}
	poff.task = false;
	rtems_recursive_mutex_unlock(&cmd_lock);
	if (off) {
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(3000));
		printf("poweroff: written, but the supply is still on: use the front button\n");
	}
	rtems_task_exit();
}

int cmd_poweroff(int argc, char **argv)
{
	const char *what = argc >= 2 ? argv[1] : "";
	unsigned long s = argc == 3 ? strtoul(argv[2], NULL, 10) : POFF_ARM_S;
	rtems_id id;

	if (strcmp(what, "arm") == 0 && argc <= 3 && s >= 5 && s <= 600) {
		if (!need_bus())
			return 1;
		if (mi.family != FAMILY_LC584) {
			printf("poweroff: only an LC584 can switch its supply off (id)\n");
			return 1;
		}
		if (!poff.task) {
			if (rtems_task_create(rtems_build_name('P', 'O', 'F', 'F'), 95, 16 * 1024, RTEMS_DEFAULT_MODES,
			    RTEMS_FLOATING_POINT, &id) != RTEMS_SUCCESSFUL) {
				printf("poweroff: no task\n");
				return 1;
			}
			poff.task = true;
			rtems_task_start(id, poff_task, 0);	/* it waits for cmd_lock */
		}
		if (!poff.armed) {
			l584_bg_stop();
			poff.was_ready = lc584_ready;
			lc584_ready = false;	/* no more acquisitions */
		}
		poff.armed = true;
		if (sd_flush() != 0)
			printf("poweroff: flushing /sd failed\n");
		poff_in((uint32_t)s * 1000);
		printf("poweroff: armed, off in %lu s, or %u s after 'poweroff now'\n", s, POFF_NOW_MS / 1000);
		return 0;
	}
	if (strcmp(what, "now") == 0 && argc == 2 && poff.armed) {
		poff_in(POFF_NOW_MS);
		printf("poweroff: off in %u s\n", POFF_NOW_MS / 1000);
		return 0;
	}
	if (strcmp(what, "cancel") == 0 && argc == 2) {
		if (poff.armed)
			lc584_ready = poff.was_ready;
		poff.armed = false;
		printf("poweroff: not armed\n");
		return 0;
	}
	printf("usage: poweroff arm [5..600 s] | now | cancel (%s)\n", poff.armed ? "armed" : "not armed");
	return 1;
}

/* The reset sources since the previous boot, from PRM_RSTST (read and cleared at boot), with commas */
static void reset_cause_print(void)
{
	static const struct { uint32_t bit; const char *name; } src[] = {
		{ 1u << 0, "cold" }, { 1u << 1, "warm software" }, { 1u << 4, "watchdog 1" },
		{ 1u << 5, "external warm" }, { 1u << 9, "ICEPick" },
	};
	const uint32_t v = update_reset_cause();
	const char *sep = "";

	for (size_t i = 0; i < sizeof(src) / sizeof(src[0]); i++)
		if (v & src[i].bit) {
			printf("%s%s", sep, src[i].name);
			sep = ", ";
		}
}

int cmd_resetcause(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	printf("PRM_RSTST at boot 0x%03lx: ", (unsigned long)update_reset_cause());
	reset_cause_print();
	printf("\n");
	return 0;
}

/*
 * about: what this adapter is and how it does, a line "name value ..." each, for the scope screen's SHOW STATUS (docs/26).
 * From memory and the adapter's clock chip, nothing on the scope's bus. Without the lock, so that a sequence or a long command
 * does not wait for it, nor it for them; only the temperature needs it, and is an earlier one when it is taken.
 */
int cmd_about(int argc, char **argv)
{
	static bool have_temp;
	static double temp;
	Heap_Information_block heap;
	uint8_t reg = 0x11, t[2];
	char s[20];
	unsigned i;
	const unsigned done = l584s.done;

	(void)argc;
	(void)argv;
	printf("firmware %s\n", fw_build + sizeof(FW_BUILD_TAG) - 1);
	printf("system %s\n", rtems_get_version_string());
	printf("uptime %lu\n", (unsigned long)rtems_clock_get_uptime_seconds());
	printf("reset ");
	reset_cause_print();
	printf("\nboard %s %s\n", mi.name[0] != '\0' ? mi.name : "-", !bus_ready ? "off" : mi.family != FAMILY_LC584 || lc584_ready ?
	    "ready" : "waiting");
	printf("time %s %s\n", utc_text(time(NULL), s), date_from);
	if (cal_used.file != NULL)
		printf("calibration %s %u %08lx%s%.10s\n", cal_used.file, cal_used.version, (unsigned long)cal_used.sum,
		    cal_used.date < DATE_MIN ? "" : " ", cal_used.date < DATE_MIN ? "" : utc_text(cal_used.date, s));
	if (clk.rate != NULL)
		printf("clock %g %g %.3f\n", (double)CLKGEN_VCO_MHZ / clk.rate->bck_div, (double)CLKGEN_VCO_MHZ / clk.rate->hbckc_div,
		    clk.delay * CLKGEN_STEP_NS);
	if (probes.known)
		printf("probes %u %u %u %u\n", probes.raw[0], probes.raw[1], probes.raw[2], probes.raw[3]);
	if (lc584_ready && zc.runs != 0) {
		const struct lc584_zero_plan *z = &zc.plan[0][0];

		for (i = 1; i < 8; i++)
			if (zc.plan[i / 2][i % 2].try_s > z->try_s)
				z = &zc.plan[i / 2][i % 2];
		printf("zero %s %lu %.1f %.1f\n", zc.rv != 0 ? "failed" : zc.off ? "off" : "on",
		    (unsigned long)fmax(uptime_s() - z->try_s, 0), (double)z->temp, (double)probes.temp);
	}

	printf("gap %d\n", adapter_gap(0));
	printf("dma %d\n", adapter_dma(-1));
	printf("silent %lu\n", (unsigned long)bus.berr_count);
	if (lc584_ready)
		printf("memory %lu %lu\n", (unsigned long)l584.rec, (unsigned long)lc584_acq_max(&lregs));
	if (l584s.count != 0 && done != 0)
		printf("dead %.1f %.1f\n", (double)l584s.dead_sum / done * 1e-3, l584s.dead_max * 1e-3);
	if (malloc_info(&heap) == 0)
		printf("heap %lu %lu\n", (unsigned long)heap.Free.total, (unsigned long)(heap.Free.total + heap.Used.total));
	if (l584s.state != SEQ_RUN && rtems_recursive_mutex_try_lock(&cmd_lock) == 0) {
		if (need_i2c(I2C_ADAPTER) == 0 && i2c_xfer(I2C_ADAPTER, DS3231_ADDR, &reg, 1, t, 2) == 0) {
			temp = (int8_t)t[0] + (t[1] >> 6) * 0.25;
			have_temp = true;
		}
		rtems_recursive_mutex_unlock(&cmd_lock);
	}
	if (have_temp)
		printf("temperature %.2f\n", temp);
	return 0;
}
