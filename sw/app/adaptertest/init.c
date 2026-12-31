/*
 * adaptertest: bring-up shell for the rev C/D GPMC adapter (docs/16 §4, docs/17 phase 3-4).
 * Numbers are hex, as in the LC584 serial monitor. Type "help adapter" for the commands.
 *
 *   ad init            pin-mux, GPMC CS0/CS5, CTRL safe, PAGE 0, BUSEN = 1 (acq board still in reset)
 *   ad reset 0|1       acquisition board _RESET
 *   ad ctrl [mask val] show / change CTRL bits
 *   ad status          STATUS bits
 *   ad gpmcto on|off   GPMC time-out backstop, only with the U12 Q6 bodge (docs/12 §3.1)
 *   clock [<MHz> [<ns>] | scan [<MHz> [<ns>]] | test [n] | save | forget]   BCK and HBCKC from the I2C clock generator in place
 *                      of X1 (board/clkgen.h, docs/12 §11.38); ad init starts it when it answers
 *   ad rdfix ns|off    diagnostic: reads without WAIT, sampled ns (decimal, 160..600) into the cycle
 *   ad gap [ns]        the pause between two bus cycles, 70..150 ns (docs/12 §3.1)
 *   ad words [passes]  the buffer memory read with 1 to 16 words an instruction: time and errors, after lc584 init
 *   ad dma [passes]    the same by the DMA controller, against the processor's reads: every sample, every 2nd, every 10th
 *   ad dma on | off    traces from the buffer memory by the DMA controller (default) or by the processor
 *   rb|rh addr [n]     read n bytes (8-bit port) / halfwords
 *   wb|wh addr val     write
 *   probe addr [1|2]   answered or BERR
 *   ser dev nbits [data] [flags]   bit-serial frame (flags: 1 strobe before, 2 after, 4 LSB first, 8 end)
 *   id                 model detection with every probe printed (docs/16 §3.1)
 *   mem ch             93xx buffer-memory sizing of channel ch (1..4, docs/16 §3.2; 937x: docs/19 §2.5)
 *   init9304           6.7.0 power-on init of a 9304/9310/9314 main board (docs/18)
 *   init9374           9350/9370/9380 setup for an acquisition, inputs 1 Mohm DC /100 (docs/19 §2.10)
 *   iic init | rd bus dev off n   main-board PCD8584 I2C (93xx; bus 6 = calibration EEPROM)
 *   wdadc              main-board ADC0858: probe sense, CALMON, board temperature (NTC on IN7)
 *   zero584 [now|auto on|off|clear]   LC584: the inputs' zeros by the scope itself (docs/12 §11.42)
 *   probe584 [again|rom <n>]   LC584: the ProBus probes on its inputs (docs/12 §11.43)
 *   vcal9374 [ch|all] [V/div|all]   937x vertical calibration at 1 Mohm DC (docs/19 §2.15), after init9374
 *   vert <ch|all> <V/div> [dc|ac] [off div]   calibrated range at 1 Mohm (9304 and 937x); cal save keeps it
 *   t16                docs/16 §4 steps 2-3 with expected answers
 *   bench addr [n] [r|w|b]   n back-to-back 16-bit reads (default) or writes, or 8-bit reads: ns per access
 *   fp init|poll|watch [s]|reset|raw b..   front panel (docs/16 §4 step 4)
 *   trace on|off|dump [n]
 *   i2c scan [bus] | rd bus addr reg [n] | wr bus addr b..   (bus 0 = BBB, 2 = adapter; default 2)
 *   rtc [set yymmddhhmmss]   DS3231 on the adapter (I2C2 0x68)
 *   ee [off] [n]       24LC256 cape EEPROM on the adapter (I2C2 0x54), read only
 *   pmic               TPS65217: which input powers the BBB, so whether the adapter +5 V can be up
 *   beep [ms|on|off]   93xx buzzer, ms in decimal, default 100 (the power-on beep; errors use 400)
 *   trig [ch pos|neg level [cpl]]  9304 edge trigger on a channel, level = threshold DAC code (hex)
 *   trig9374 [ch pos|neg level [cpl]]  937x edge trigger on a channel, level = DAC code (hex) or counts (12c)
 *   tcal9374 [ch|all] [V/div] [settle]  937x trigger threshold calibration (input cut off), cal save keeps it
 *   tb9374 [period]    937x sample period (4n .. seconds): _TRIB with DISFD, or the MTB411 fine divider
 *   acqt [post] [ms] [dump]        acquisition on that trigger, post blocks after it, trigger position
 *                      (937x: from the TDC, RT / DRT / IT, with the level crossing as a check)
 *   bwl9374 <ch> <full|200m|25m>   937x bandwidth limit of a channel's front end
 *   rec [points]       record length, a multiple of 16 (9304 up to 4096, 937x up to 1,048,544); init sets 128
 *   recdump <ch> [first] [count]   samples of the last acqt record, 16 per line
 *   tb [fd]            sample period (fd + 1) x FD clock (9304 10 ns, init9374 40 ns), fd decimal; init9304 sets 19
 *   mtb [off [n]]      9304 MTB411 registers, read sampled M93_MTB_READ_NS into the cycle (docs/16 §3.3a)
 *   sd mount|umount    µSD FAT at /sd plus FTP server, on demand (sys/update.h)
 *   update | reboot    install /sd/rtems.new uploaded by FTP (make deploy), restart
 *
 * The same commands, plus the libbsd network ones (ifconfig, ping, netstat...), are on telnet port 23 and on
 * the script port 5000 (sw/net/net.h, tools/bbbcmd.py). Display frames go out on port 5001 (sw/ui/wave_proto.h,
 * docs/20). The adapter commands and the frames take one lock, so the console, the telnet sessions, the scripts and
 * the frames never interleave bus accesses; a long one (fp watch) holds the others.
 */
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <rtems.h>
#include <rtems/counter.h>
#include <rtems/libcsupport.h>
#include <rtems/shell.h>
#include <rtems/thread.h>

#include "adapter.h"
#include "bus.h"
#include "clkgen.h"
#include "ds3231.h"
#include "display.h"
#include "edma.h"
#include "fp.h"
#include "fp_board.h"
#include "fp_map.h"
#include "i2c.h"
#include "leds.h"
#include "model.h"
#include "net.h"
#include "ui.h"
#include "update.h"
#include "wmeas.h"

/* the build (sw/Makefile): date, time, commit; mk-uimage.sh finds it by its first word and names the image after it */
#ifndef FW_BUILD
#define FW_BUILD "unknown"
#endif
#define FW_BUILD_TAG "fw-build "
static const char fw_build[] __attribute__((used)) = FW_BUILD_TAG FW_BUILD;

static struct bus bus;
static bool bus_ready;
static struct fp fp;
static bool fp_ready;
static struct model_info mi;

/* the identified main board is a 9350/9370/9380 (id, init9374) */
static bool is937x(void)
{
	return mi.family == FAMILY_93XX && mi.cls >= 8 && mi.cls <= 10;
}

/* the identified main board is a 9304 / 9314 (class 0; id, init9304) */
static bool is9304(void)
{
	return mi.family == FAMILY_93XX && mi.cls == 0;
}
static rtems_recursive_mutex cmd_lock = RTEMS_RECURSIVE_MUTEX_INITIALIZER("adapter");
static struct m93xx_overload ovl;
static volatile bool ovl_on;
/* shadows of the write-only main-board registers; A439 (_SWREG) starts at the 6.7.0 normal value */
static struct m93xx_regs regs = { .swreg = SWREG_NORMAL, .fd = MTB_FD_IDLE, .rec = M93_REC_POINTS };
/* the LC584 acquisition board (lc584 init) */
static struct lc584_regs lregs;
static bool lc584_ready;
/* what sits on its inputs by the ADC0858 (lc_watch) */
static struct {
	uint8_t raw[8], last[4], code[4];	/* enum lc584_probe: of the last scan, and after two alike */
	bool known;
	unsigned scans, fails;
	float temp;		/* the board's by the NTC, over some scans; 0: none yet */
} probes;
/* the ProBus probes (docs/12 §11.43), by input; and the last vert, for a probe that comes or goes */
static struct {
	struct probus p;
	uint8_t tries;		/* to read it, since its ring was seen */
	bool done;		/* read, or given up */
	uint8_t rom[PROBUS_ROM];
	bool known;		/* there was a vert: */
	uint8_t cpl;
	double vdiv;
	float off;
	uint32_t bwl;
} pb[4];
#define PROBUS_TRIES	10
/* the inputs' zeros by the scope itself (l584_zero), by input and the path it is on: 1 Mohm, the other */
static struct {
	bool off;		/* zero584 auto off */
	uint8_t raw;		/* front ends set by hand since their last vert: left alone */
	uint64_t set_ns;	/* the last vert */
	struct lc584_zero_plan plan[4][2];	/* when the next one is due */
	uint64_t hold_ns;	/* no acquisitions until then */
	unsigned runs, fails, ms;
	int rv;
} zc;
#define ZERO_QUIET_NS	500000000u		/* not while a V/div knob turns */
/* an input with nothing on it needs this long after the clamp, a driven one no time (docs/12 §11.42) */
#define ZERO_HOLD_DC_MS	100u
#define ZERO_HOLD_AC_MS	150u

static void delay_ms(void *arg, unsigned ms)
{
	(void)arg;
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(ms));
}

static void log_printf(void *arg, const char *fmt, ...)
{
	va_list ap;

	(void)arg;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static uint32_t hex(const char *s)
{
	return (uint32_t)strtoul(s, NULL, 16);
}

static bool need_bus(void)
{
	if (!bus_ready)
		printf("run 'ad init' first\n");
	return bus_ready;
}

static void print_status(uint8_t st)
{
	printf("STATUS %02x:%s%s%s%s%s%s%s%s\n", st,
	    st & STATUS_SDRA ? " SDRA" : "", st & STATUS_ITMB ? " _ITMB=1" : " _ITMB=0",
	    st & STATUS_INT4 ? " _INT4=1" : " _INT4=0", st & STATUS_FAST ? " _FAST=1" : " _FAST=0",
	    st & STATUS_LINE ? " LINE" : "", st & STATUS_FIN ? " _FIN=1" : " _FIN=0",
	    st & STATUS_BERR ? " BERR" : "", st & STATUS_FPBOOT_N ? " BOOT_N=1" : " BOOT_N=0");
}

static int clock_start(void);
static int clock_check(void);

static int words_test(unsigned passes);
static int dma_test(unsigned passes);

static int cmd_ad(int argc, char **argv)
{
	int rv;

	if (argc >= 2 && strcmp(argv[1], "init") == 0) {
		if (clock_start() != 0)
			return 1;
		rv = adapter_init();
		if (rv != 0) {
			printf("adapter_init: %d\n", rv);
			return 1;
		}
		ovl_on = false;			/* the board may not be a 93xx */
		regs.allow_50ohm = false;
		m93xx_fe_reset(&regs);		/* the acq board is held in reset */
		bus_init(&bus, adapter_bus_port(), 0);
		bus_ready = true;
		if (clock_check() != 0)
			return 1;
		led_set(LED_ADAPTER, true);
		printf("adapter ready, BUSEN = 1, acq board in reset (ad reset 0 to release)\n");
		print_status(bus_status(&bus));
	} else if (!need_bus()) {
		return 1;
	} else if (argc >= 3 && strcmp(argv[1], "reset") == 0) {
		bus_acq_reset(&bus, hex(argv[2]) != 0);
		if (hex(argv[2]) != 0)
			m93xx_fe_reset(&regs);	/* _RESET clears the 74HC594s */
	} else if (argc >= 2 && strcmp(argv[1], "ctrl") == 0) {
		if (argc >= 4)
			bus_ctrl(&bus, (uint16_t)hex(argv[2]), (uint16_t)hex(argv[3]));
		printf("CTRL %04x (PP1 %d, _RESET %d, BA0F %d, SER_N %d, FPRT_N %d)\n", bus.ctrl,
		    !!(bus.ctrl & CTRL_PP1), !!(bus.ctrl & CTRL_RESET_N), !!(bus.ctrl & CTRL_BA0F),
		    !!(bus.ctrl & CTRL_SER_N), !!(bus.ctrl & CTRL_FPRT_N));
	} else if (argc >= 3 && strcmp(argv[1], "gpmcto") == 0) {
		/* only with the U12 Q6 bodge (4 us adapter timeout), see docs/12 §3.1 */
		adapter_gpmc_timeout(strcmp(argv[2], "on") == 0);
		printf("GPMC time-out %s\n", strcmp(argv[2], "on") == 0 ? "on (5.11 us)" : "off");
	} else if (argc >= 3 && strcmp(argv[1], "rdfix") == 0) {
		rv = adapter_read_fixed(strcmp(argv[2], "off") == 0 ? 0 : (unsigned)strtoul(argv[2], NULL, 10));
		if (rv < 0) {
			printf("rdfix: 160..600 ns or off\n");
			return 1;
		}
		if (rv == 0)
			printf("reads: WAIT (normal)\n");
		else
			printf("reads: no WAIT, sampled at %d ns\n", rv);
	} else if (argc >= 2 && strcmp(argv[1], "gap") == 0) {
		rv = adapter_gap(argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 0);
		if (rv < 0 || (argc > 2 && strtoul(argv[2], NULL, 10) == 0)) {
			printf("gap: 70..150 ns\n");
			return 1;
		}
		printf("%d ns between two bus cycles\n", rv);
	} else if (argc > 2 && strcmp(argv[1], "dma") == 0 && argv[2][0] == 'o') {
		rv = adapter_dma(strcmp(argv[2], "on") == 0);
		printf("samples from the buffer memory %s\n", rv ? "by DMA" : "by the processor");
	} else if (argc >= 2 && (strcmp(argv[1], "words") == 0 || strcmp(argv[1], "dma") == 0)) {
		const unsigned passes = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 20;

		if (!lc584_ready || passes == 0 || passes > 200) {
			printf("ad %s [<passes, 1..200>], after lc584 init\n", argv[1]);
			return 1;
		}
		return argv[1][0] == 'w' ? words_test(passes) : dma_test(passes);
	} else if (argc >= 2 && strcmp(argv[1], "status") == 0) {
		print_status(bus_status(&bus));
	} else {
		printf("usage: ad init | reset 0|1 | ctrl [mask val] | status | gpmcto on|off | rdfix ns|off | gap [ns] | words [passes] | dma [passes|on|off]\n");
		return 1;
	}
	return 0;
}

static int cmd_read(int argc, char **argv)
{
	bool half = argv[0][1] == 'h';
	uint32_t addr, n, i;
	uint16_t w;
	uint8_t b;
	int rv;

	if (argc < 2 || !need_bus())
		return 1;
	addr = hex(argv[1]);
	n = argc > 2 ? hex(argv[2]) : 1;
	if (half && argc > 3 && strcmp(argv[3], "b") == 0) {
		/* one block read, no BERR check between words (the 9374 buffer reads differ, docs/19) */
		static uint16_t blk[256];

		if (n > 256)
			n = 256;
		rv = bus_read16_block(&bus, addr, blk, n);
		for (i = 0; i < n; i++)
			printf("%s%s%04x", i % 8 == 0 ? (i ? "\n" : "") : "",
			    i % 8 == 0 ? "" : " ", blk[i]);
		printf("%s\n", rv != 0 ? "  (BERR)" : "");
		return 0;
	}
	for (i = 0; i < n; i++) {
		if (i % (half ? 8 : 16) == 0)
			printf("%s%08x:", i ? "\n" : "", (unsigned)addr);
		if (half) {
			rv = bus_read16(&bus, addr, &w);
			rv == 0 ? printf(" %04x", w) : printf(" ----");
			addr += 2;
		} else {
			rv = bus_read8(&bus, addr, &b);
			rv == 0 ? printf(" %02x", b) : printf(" --");
			addr += 1;
		}
	}
	printf("\n");
	return 0;
}

static int cmd_write(int argc, char **argv)
{
	int rv;

	if (argc < 3 || !need_bus())
		return 1;
	rv = argv[0][1] == 'h' ? bus_write16(&bus, hex(argv[1]), (uint16_t)hex(argv[2])) :
	    bus_write8(&bus, hex(argv[1]), (uint8_t)hex(argv[2]));
	if (rv != 0)
		printf("%s\n", rv == -EIO ? "BERR (no _DSACK)" : "error");
	return rv != 0;
}

static int cmd_probe(int argc, char **argv)
{
	int width;

	if (argc < 2 || !need_bus())
		return 1;
	width = argc > 2 ? (int)hex(argv[2]) : 2;
	printf("%08x: %s\n", (unsigned)hex(argv[1]),
	    bus_probe(&bus, hex(argv[1]), width) ? "answers" : "silent (BERR)");
	return 0;
}

/* bit dev [n]: read a 1-bit serial device (93xx 12 overload, 13 `_MSTAT`, 19 EOC) n times, count the ones */
static int cmd_bit(int argc, char **argv)
{
	unsigned i, n, ones = 0;

	if (argc < 2 || !need_bus())
		return 1;
	n = argc > 2 ? strtoul(argv[2], NULL, 0) : 1;
	for (i = 0; i < n; i++)
		ones += bus_serial_bit(&bus, hex(argv[1]));
	printf("%u/%u\n", ones, n);
	return 0;
}

static int cmd_ser(int argc, char **argv)
{
	uint8_t tx[16] = { 0 }, rx[16];
	unsigned nbits, i, flags;
	const char *s;

	if (argc < 3 || !need_bus())
		return 1;
	nbits = hex(argv[2]);
	if (nbits > 128)
		return 1;
	if (argc > 3) {
		s = argv[3];
		for (i = 0; s[0] && s[1] && i < sizeof(tx); i++, s += 2) {
			char byte[3] = { s[0], s[1], 0 };

			tx[i] = (uint8_t)strtoul(byte, NULL, 16);
		}
	}
	flags = argc > 4 ? hex(argv[4]) : SER_STROBE_BEFORE | SER_END;
	bus_serial(&bus, hex(argv[1]), tx, rx, nbits, flags);
	printf("rx:");
	for (i = 0; i < (nbits + 7) / 8; i++)
		printf(" %02x", rx[i]);
	printf("\n");
	return 0;
}

static int cmd_id(int argc, char **argv)
{
	int rv;

	(void)argc;
	(void)argv;
	if (!need_bus())
		return 1;
	rv = model_detect(&bus, &mi, log_printf, NULL);
	if (rv != 0) {
		printf("no instrument identified (%d): acq board out of reset? (ad reset 0)\n", rv);
		return 1;
	}
	if (mi.family == FAMILY_LC584)
		printf("=> LC584 9614-3 board, register window on PP1 = 1 (left set)\n");
	else
		printf("=> %s, class %d, _CCPU on PP1 = %d\n", mi.name, mi.cls, mi.ccpu_pp1);
	return 0;
}

static int cmd_mem(int argc, char **argv)
{
	uint32_t pts;
	int ch;

	if (argc < 2 || !need_bus())
		return 1;
	ch = (int)hex(argv[1]) - 1;
	if (ch < 0 || ch > 3)
		return 1;
	if ((mi.cls >= 8 && mi.cls <= 10 ? m93xx_mem_size_9370 : m93xx_mem_size)(&bus, ch, 0x200000, &pts,
	    log_printf, NULL) != 0)
		printf("ch%d: buffer not answering\n", ch + 1);
	mi.mem_points[ch] = pts;
	return 0;
}

/*
 * Bus throughput with no printing in the loop: the best of 5 runs of an n-word block transfer, timed with the
 * uptime clock. "w" writes the data just read back to the same addresses, so the memory keeps its contents.
 */
static int cmd_bench(int argc, char **argv)
{
	static uint16_t buf[0x10000];
	uint64_t t0, dt, best = UINT64_MAX;
	uint32_t addr, n, i;
	char mode;
	uint8_t b;
	int run, rv = 0;

	if (argc < 2 || !need_bus())
		return 1;
	addr = hex(argv[1]) & ~1u;
	n = argc > 2 ? hex(argv[2]) : 0x1000;
	mode = argc > 3 ? argv[3][0] : 'r';
	if (n == 0 || n > sizeof(buf) / sizeof(buf[0]) || (mode != 'r' && mode != 'w' && mode != 'b')) {
		printf("usage: bench addr [n <= 10000] [r|w|b]\n");
		return 1;
	}
	if (mode == 'w' && bus_read16_block(&bus, addr, buf, n) != 0) {
		printf("read before write: BERR\n");
		return 1;
	}
	for (run = 0; run < 5; run++) {
		t0 = rtems_clock_get_uptime_nanoseconds();
		if (mode == 'r')
			rv = bus_read16_block(&bus, addr, buf, n);
		else if (mode == 'w')
			rv = bus_write16_block(&bus, addr, buf, n);
		else
			for (i = 0; i < n && rv == 0; i++)
				rv = bus_read8(&bus, addr + 2 * i, &b);
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		if (rv != 0) {
			printf("BERR during the run\n");
			return 1;
		}
		if (dt < best)
			best = dt;
	}
	printf("%s %u x %s at %08x: %llu ns, %llu ns per access, %llu kB/s\n",
	    mode == 'w' ? "write" : "read", (unsigned)n, mode == 'b' ? "8-bit" : "16-bit", (unsigned)addr,
	    (unsigned long long)best, (unsigned long long)(best / n),
	    (unsigned long long)((uint64_t)n * (mode == 'b' ? 1 : 2) * 1000000u / (best ? best : 1)));
	return 0;
}

static int cmd_t16(int argc, char **argv)
{
	uint32_t pts;
	uint8_t st;

	(void)argc;
	(void)argv;
	if (!need_bus())
		return 1;
	printf("docs/16 §4 step 1: BCK must run (scope probe); releasing _RESET\n");
	bus_acq_reset(&bus, false);
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(50));
	st = bus_status(&bus);
	print_status(st);

	printf("step 2: probe sequence (expect 02c00000 + 03100000 answer, 03700000 silent, "
	    "02d00000 low byte 0, status & f0 = c0)\n");
	if (model_detect(&bus, &mi, log_printf, NULL) != 0) {
		printf("  FAILED: no 93xx main board answers at either _CCPU level\n");
		return 1;
	}
	printf("  => %s (class %d)%s\n", mi.name, mi.cls,
	    strcmp(mi.name, "9304") == 0 ? "  OK" : "  (expected 9304)");

	printf("step 3: buffer memory ch1, pattern in D15..8, wrap = memory option\n");
	m93xx_mem_size(&bus, 0, 0x200000, &pts, log_printf, NULL);
	return 0;
}

static void print_event(const struct fp_event *ev)
{
	char name[5];

	if (ev->type != FP_EV_NONE)
		printf("[%02x%s", ev->raw[0], ev->len > 1 ? "" : "]   ");
	if (ev->type != FP_EV_NONE && ev->len > 1)
		printf(" %02x] ", ev->raw[1]);
	switch (ev->type) {
	case FP_EV_HEARTBEAT:
		printf("heartbeat, version %02x%s\n", ev->code, ev->code == FP_VERSION ? "" : " (want 0c)");
		break;
	case FP_EV_ALIVE:
		printf("alive %02x\n", ev->code);
		break;
	case FP_EV_KNOB:
		printf("knob %2u (%s) %+d  %s\n", ev->code, fp_knob_name(ev->code, name), ev->delta,
		    fp_map_knob(&fp_map_9304, ev->code) ?: "");
		break;
	case FP_EV_BUTTON:
		printf("button %02x (%s) %s  %s\n", ev->code, fp_button_name(ev->code, name),
		    ev->pressed ? "pressed" : "released", fp_map_button(&fp_map_9304, ev->code) ?: "");
		break;
	case FP_EV_UNKNOWN:
		printf("unknown %02x %02x\n", ev->raw[0], ev->len > 1 ? ev->raw[1] : 0);
		break;
	default:
		break;
	}
}

/* The panel link up (once), the panel reset, then 81 5A 0D: the panel's version, or -errno. Needs the bus. */
static int fp_start(void)
{
	int rv;

	if (!fp_ready) {
		rv = fp_board_init(&bus);	/* CK4M, McSPI0, panel reset */
		if (rv != 0)
			return rv;
		fp_open(&fp, fp_board_link());
		fp_ready = true;
	} else {
		/* init only after a reset: a running panel may have messages queued */
		fp_board_reset(&bus, true);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(20));
		fp_board_reset(&bus, false);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(100));
	}
	return fp_init(&fp, 1000);
}

static int cmd_fp(int argc, char **argv)
{
	const struct fp_board_stats *s;
	struct fp_event ev;
	uint8_t rx;
	int rv, i;
	uint64_t end;

	if (argc < 2 || !need_bus())
		return 1;
	if (strcmp(argv[1], "init") == 0) {
		rv = fp_start();
		if (!fp_ready) {
			printf("fp_board_init: %d\n", rv);
			return 1;
		}
		printf("-FPCP = %d (0 = panel ready)\n", fp_board_fpcp());
		printf("81 5A 0D -> %s", rv >= 0 ? "" : "error ");
		rv >= 0 ? printf("version %02x%s\n", rv, rv == FP_VERSION ? " OK" : " (want 0c)") :
		    printf("%d\n", rv);
	} else if (!fp_ready) {
		printf("run 'fp init' first\n");
		return 1;
	} else if (strcmp(argv[1], "poll") == 0) {
		rv = fp_poll(&fp, &ev);
		if (rv != 0)
			printf("poll: %d\n", rv);
		else if (ev.type == FP_EV_NONE)
			printf("idle\n");
		else
			print_event(&ev);
	} else if (strcmp(argv[1], "watch") == 0) {
		end = rtems_clock_get_uptime_nanoseconds() +
		    (argc > 2 ? hex(argv[2]) : 0x10) * 1000000000ull;
		printf("polling every 40 ms; press keys, turn knobs\n");
		while (rtems_clock_get_uptime_nanoseconds() < end) {
			if (fp_poll(&fp, &ev) == 0 && ev.type != FP_EV_NONE) {
				print_event(&ev);
				fflush(stdout);
				if (ferror(stdout))
					break;		/* the client went away */
			}
			if (fp_watchdog_expired(&fp)) {
				printf("watchdog: no 5F/5E, restart -> %d\n", fp_restart(&fp, 1000));
			}
			rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(40));
		}
	} else if (strcmp(argv[1], "reset") == 0) {
		fp_board_reset(&bus, true);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(20));
		fp_board_reset(&bus, false);
	} else if (strcmp(argv[1], "raw") == 0) {
		fp.link.begin(fp.link.ctx);
		for (i = 2; i < argc; i++) {
			rv = fp.link.xchg(fp.link.ctx, (uint8_t)hex(argv[i]), &rx);
			rv == 0 ? printf(" %02x", rx) : printf(" (%d)", rv);
		}
		fp.link.end(fp.link.ctx);
		printf("\n");
	}
	s = fp_board_stats();
	printf("[errors %u, ready timeouts %u, ack timeouts %u]\n", fp.errors, s->timeouts_ready,
	    s->timeouts_ack);
	return 0;
}

static int cmd_trace(int argc, char **argv)
{
	static const char *const ops[] = { "rb", "rh", "wb", "wh", "ser" };
	struct bus_trace_entry e;
	size_t i, n, first;

	if (argc < 2 || !need_bus())
		return 1;
	if (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0) {
		bus_trace_enable(&bus, argv[1][1] == 'n');
		return 0;
	}
	n = bus_trace_count(&bus);
	first = argc > 2 && hex(argv[2]) < n ? n - hex(argv[2]) : 0;
	for (i = first; i < n; i++) {
		bus_trace_get(&bus, i, &e);
		printf("%10llu %-3s %08x %08x%s", (unsigned long long)(e.t_ns / 1000), ops[e.op],
		    (unsigned)e.addr, (unsigned)e.data, e.berr ? " BERR" : "");
		e.op == BUS_SER ? printf(" (%u bits, flags %x)\n", e.nbits, e.flags) : printf("\n");
	}
	return 0;
}

#define I2C_ADAPTER	2
#define EE_ADDR		0x54
#define PMIC_ADDR	0x24

static bool i2c_ready[I2C_NBUS];

static int need_i2c(int bus)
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

static int cmd_i2c(int argc, char **argv)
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

static void date_from_chip(void)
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

static int cmd_rtc(int argc, char **argv)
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

/*
 * wdadc: the main-board ADC0858 inputs, and the board temperature from the NTC on IN7, assuming a ratiometric
 * reading (VREF about VCCADC), 47 k at 25 C with a nominal B = 4000 K and 22 k to ground: a rough figure.
 */
static double ntc_temp(uint8_t v)
{
	return 1.0 / (1.0 / 298.15 + log(22e3 * (256.0 / v - 1.0) / 47e3) / 4000.0) - 273.15;
}

static int cmd_wdadc(int argc, char **argv)
{
	static const char *const name[8] = { "PRG_A", "PRG_B", "PRG_C", "PRG_D", "PRG_T", "PRG_P", "CALMON", "NTC" };
	static const char *const probe[LPR_CODES] = { "none", "x1", "x10", "x100", "x1 A", "x2", "x5", "x20", "x50", "x200",
		"x500", "x1000", "x10 A", "bus", "bus, internal", "short" };
	const bool lc = mi.family == FAMILY_LC584;
	uint8_t v[8];
	int i, rv;

	(void)argc;
	(void)argv;
	if (!need_bus())
		return 1;
	rv = m93xx_wdadc_scan(&bus, lc ? LC584_SER_WINDOW : M93_SER_WINDOW, v);
	if (rv != 0) {
		printf("wdadc: %d (EOC never came)\n", rv);
		return 1;
	}
	for (i = 0; i < 8; i++)
		printf("IN%d %-6s %3u%s%s\n", i, name[i], v[i], lc && i < 6 ? "  " : "", lc && i < 6 ? probe[lc584_probe_code(v[i])] : "");
	if (lc)
		printf("watch: %u scans, %u failed\n", probes.scans, probes.fails);
	if (v[7] > 0 && v[7] < 255)
		printf("NTC %.1f kohm: about %.0f C (nominal NTC, B 4000)\n", 22 * (256.0 / v[7] - 1.0), ntc_temp(v[7]));
	return 0;
}

/* main-board PCD8584 (docs/chips/93xx/pcd8584.md): iic init | iic rd bus dev off n (hex) */
static int cmd_iic(int argc, char **argv)
{
	uint8_t buf[256];
	unsigned n, i;
	int rv;

	if (!need_bus())
		return 1;
	if (argc >= 2 && strcmp(argv[1], "init") == 0) {
		rv = m93xx_iic_init(&bus);
		printf("PCD8584 %s\n", rv == 0 ? "ready" : "not answering");
		return rv != 0;
	}
	if (argc < 6 || strcmp(argv[1], "rd") != 0) {
		printf("usage: iic init | iic rd bus dev off n (hex, n <= 100)\n");
		return 1;
	}
	n = hex(argv[5]);
	if (n == 0 || n > sizeof(buf))
		return 1;
	rv = m93xx_iic_read(&bus, (int)hex(argv[2]), (uint8_t)hex(argv[3]), (uint8_t)hex(argv[4]), buf, n);
	if (rv != 0) {
		printf("iic: %d\n", rv);
		return 1;
	}
	for (i = 0; i < n; i++)
		printf("%s%02x", i % 16 == 0 ? (i ? "\n" : "") : " ", buf[i]);
	printf("\n");
	return 0;
}

static int cmd_ee(int argc, char **argv)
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

static int cmd_pmic(int argc, char **argv)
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


static int buzzer(bool on)
{
	regs.swreg = on ? (regs.swreg | SWREG_BUZZER) : (regs.swreg & ~SWREG_BUZZER);
	return bus_write8(&bus, M93_SWREG, regs.swreg);
}

static int cmd_beep(int argc, char **argv)
{
	long ms = 100;

	if (!need_bus())
		return 1;
	if (argc > 1 && (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0))
		return buzzer(argv[1][1] == 'n') != 0;
	if (argc > 1)
		ms = strtol(argv[1], NULL, 10);
	if (ms <= 0 || ms > 5000) {
		printf("usage: beep [ms 1..5000, decimal] | on | off\n");
		return 1;
	}
	if (buzzer(true) != 0) {
		printf("BERR: no main board answering at %08x\n", (unsigned)M93_SWREG);
		return 1;
	}
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS((uint32_t)ms));
	return buzzer(false) != 0;
}

/*
 * docs/18 part 6: the 6.7.0 overload watch (LAB_3d53a), every 30 ms while on. An overloaded channel goes to DC
 * 1 Mohm and the external trigger loses 50 ohm, as in 3d3a8. init9304 turns it on, as 6.7.0 starts it in init
 * step 18; 50 ohm is allowed only while it runs.
 */
static bool l584_seq_runs(void);
static bool l584_acq_free(void);

/* the offset DAC codes of a division at an input's V/div; 0: not known */
static float l584_zero_codes(unsigned k)
{
	static struct {
		float vdiv, codes;
		int cpl;
	} at[4];
	struct lc584_vcal v;
	int range;

	if (at[k].vdiv != lregs.vdiv[k] || at[k].cpl != (int)lregs.cpl[k]) {
		at[k].vdiv = lregs.vdiv[k];
		at[k].cpl = (int)lregs.cpl[k];
		at[k].codes = lc584_var_point(&lregs, (int)k, (double)lregs.vdiv[k], lregs.cpl[k], &range, &v) == 0 ? v.per_div : 0;
	}
	return at[k].codes;
}

static double uptime_s(void)
{
	return (double)rtems_clock_get_uptime_nanoseconds() * 1e-9;
}

/*
 * The inputs' zeros again (lc584_zero_run): once an input has its V/div, on each path it is switched to, then as lc584_zero_plan has
 * it. Some 0.1 s, in which nothing is acquired. The caller has the lock.
 */
static unsigned l584_zero_due(void)
{
	const double now = uptime_s();
	unsigned k, in = 0, first = 0;
	bool due = false;

	if (!lc584_ready || !(probes.temp != 0))
		return 0;
	for (k = 0; k < 4; k++) {
		const unsigned p = lregs.fe[k] & LFE_HZ ? 0 : 1;
		struct lc584_zero_plan *z = &zc.plan[k][p];

		if (!(lregs.inputs & ~zc.raw & (1u << k)) || !(lregs.vdiv[k] > 0) || (p == 1 && !(lregs.lz[k].att[0] > 0)))
			continue;
		in |= 1u << k;
		if (!lregs.zset[k][p])
			z->set = false;			/* new tables */
		if (!lc584_zero_due(z, now, probes.temp, l584_zero_codes(k)))
			continue;
		if (z->set)
			due = true;
		else
			first |= 1u << k;
	}
	return due ? in : first;
}

/* no acquisitions for the next ms: an input settles, perhaps another one still longer */
static void l584_hold(unsigned ms)
{
	const uint64_t until = rtems_clock_get_uptime_nanoseconds() + ms * 1000000ull;

	if (ms > 0 && until > zc.hold_ns)
		zc.hold_ns = until;
}

static int l584_zero(unsigned inputs)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	unsigned k, done, hold = 0;
	int rv;

	rv = lc584_zero_run(&bus, &lregs, inputs, delay_ms, NULL, &done);
	if (rv == -ENODATA)
		return rv;
	for (k = 0; k < 4; k++) {
		const unsigned p = lregs.fe[k] & LFE_HZ ? 0 : 1;

		if (!(inputs & (1u << k)))
			continue;
		lc584_zero_took(&zc.plan[k][p], (double)t0 * 1e-9, probes.temp, done & (1u << k), lregs.zshift[k][p]);
		if (p == 0 && hold < ZERO_HOLD_AC_MS)
			hold = lregs.cpl[k] == CPL_AC1M ? ZERO_HOLD_AC_MS : ZERO_HOLD_DC_MS;
	}
	l584_hold(hold);
	zc.runs++;
	zc.fails += rv != 0;
	zc.rv = rv;
	zc.ms = (unsigned)((rtems_clock_get_uptime_nanoseconds() - t0) / 1000000u);
	return rv;
}

/* waits until the inputs have settled, without the lock, which the caller has: how long, for its own clock */
static uint64_t l584_zero_hold(void)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds();

	if (t0 >= zc.hold_ns)
		return 0;
	while (rtems_clock_get_uptime_nanoseconds() < zc.hold_ns) {
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(5));
		rtems_recursive_mutex_lock(&cmd_lock);
	}
	return rtems_clock_get_uptime_nanoseconds() - t0;
}

static void l584_zero_check(void)
{
	const unsigned in = zc.off ? 0 : l584_zero_due();

	if (in != 0)
		l584_zero(in);
}

/* before a sequence or roll, which has no time for it once it runs */
static void l584_zero_before(void)
{
	l584_zero_check();
	while (rtems_clock_get_uptime_nanoseconds() < zc.hold_ns)
		delay_ms(NULL, 5);		/* with the lock: nobody changes what the caller has checked */
}

static void l584_zero_watch(void)
{
	static unsigned waits;

	if (zc.off || !l584_acq_free() || rtems_clock_get_uptime_nanoseconds() - zc.set_ns < ZERO_QUIET_NS || l584_zero_due() == 0) {
		waits = 0;
		return;
	}
	if (++waits > 30)
		rtems_recursive_mutex_lock(&cmd_lock);
	else if (rtems_recursive_mutex_try_lock(&cmd_lock) != 0)
		return;
	waits = 0;
	if (l584_acq_free())
		l584_zero_check();
	rtems_recursive_mutex_unlock(&cmd_lock);
}

/*
 * zero584 [now | auto on|off | clear]: the inputs' zeros by the scope itself; now does it at once, clear goes back to the calibration
 * tables' zeros (from each input's next vert) and stops the automatic runs, for the tools that measure those tables.
 */
static int cmd_zero584(int argc, char **argv)
{
	const double now = uptime_s();
	int rv = 0;
	unsigned k, p;

	/* the setting is taken with any scope: the screen sends it whatever it is on */
	if (argc == 3 && strcmp(argv[1], "auto") == 0 && (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0)) {
		zc.off = strcmp(argv[2], "off") == 0;
		return 0;
	}
	if (!lc584_ready) {
		printf("zero584: after lc584 init\n");
		return 1;
	}
	if (argc == 2 && strcmp(argv[1], "now") == 0) {
		if (!l584_acq_free())
			printf("zero584: a sequence or roll is running\n");
		else
			rv = l584_zero(0xf & ~zc.raw);
		if (rv != 0 || !l584_acq_free()) {
			if (rv != 0)
				printf("zero584: %s\n", rv == -ENODATA ? "no input with a V/div and VAR data" :
				    rv == -ERANGE ? "an input's zero was not found" : "bus error");
			return 1;
		}
	} else if (argc == 2 && strcmp(argv[1], "clear") == 0) {
		zc.off = true;
		lc584_zero_clear(&lregs);
		memset(zc.plan, 0, sizeof(zc.plan));
	} else if (argc != 1) {
		printf("usage: zero584 [now | auto on|off | clear]\n");
		return 1;
	}
	printf("zero584: automatic %s, %u runs, %u failed, the last %u ms; board %.1f C\n", zc.off ? "off" : "on", zc.runs, zc.fails, zc.ms,
	    (double)probes.temp);
	for (k = 0; k < 4; k++) {
		printf("ch%u:", k + 1);
		for (p = 0; p < 2; p++)
			if (lregs.zset[k][p])
				printf(" %s %+.1f codes, %.1f C, %lu s ago%s", p == 0 ? "1 Mohm" : "50 ohm and grounded",
				    (double)lregs.zshift[k][p], (double)zc.plan[k][p].temp,
				    (unsigned long)fmax(now - zc.plan[k][p].try_s, 0), p == 0 && lregs.zset[k][1] ? ";" : "");
		p = lregs.fe[k] & LFE_HZ ? 0 : 1;
		if (!lregs.zset[k][0] && !lregs.zset[k][1])
			printf(" the table's\n");
		else if (!lregs.zset[k][p])
			printf("\n");
		else
			printf("; %.2f codes a minute, again after %.0f s\n", 60 * (double)zc.plan[k][p].rate,
			    lc584_zero_wait(&zc.plan[k][p], l584_zero_codes(k)));
	}
	return 0;
}

/* a line for each input with a ProBus probe: probe <n> <name> <serial> <x> <highest V/div at the BNC> <dc|dc,ac> <offset> <its limit, V at the tip>;
 * probe <n> <name or -> for one that cannot be set */
static int cmd_probe584(int argc, char **argv)
{
	unsigned k, i;

	if (argc == 2 && strcmp(argv[1], "again") == 0) {
		for (k = 0; k < 4; k++) {
			pb[k].done = pb[k].done && probes.code[k] != LPR_BUS;
			pb[k].tries = 0;
			pb[k].p.set = false;
		}
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "rom") == 0 && argv[2][0] >= '1' && argv[2][0] <= '4' && argv[2][1] == 0) {
		k = (unsigned)(argv[2][0] - '1');
		for (i = 0; pb[k].done && i < PROBUS_ROM; i++)
			printf("%02x%s", pb[k].rom[i], i % 16 == 15 ? "\n" : " ");
		return pb[k].done ? 0 : 1;
	}
	if (argc != 1) {
		printf("usage: probe584 [again | rom <1..4>]\n");
		return 1;
	}
	for (k = 0; k < 4; k++) {
		const struct probus *p = &pb[k].p;

		if (pb[k].done && p->on)
			printf("probe %u %s %s %g %g %s %.4f %g\n", k + 1, p->name, p->serial[0] != 0 ? p->serial : "-", (double)p->atten,
			    (double)p->vdiv_max, p->has_ac ? "dc,ac" : "dc", (double)(p->volts * p->atten),
			    (double)((p->hi < -p->lo ? p->hi : -p->lo) * p->atten));
		else if (pb[k].done)
			printf("probe %u %s\n", k + 1, p->name[0] != 0 ? p->name : "-");
	}
	return 0;
}

static void l584_delay_us(unsigned us);

/* the highest V/div with a FET probe */
static double l584_probe_vdiv(const struct probus *p)
{
	return p->vdiv_max > 0 && (double)p->vdiv_max < LC584_VDIV_MAX_50 ? (double)p->vdiv_max : LC584_VDIV_MAX_50;
}

/*
 * lc584_vert_var() with the probe that is on the input: a FET probe has the coupling and the offset, the input is at
 * 50 ohm with none. Grounded is the input's own. The caller has the lock. After a relay moved nothing is acquired until it
 * is quiet: the way of the trace to its new place would trigger.
 */
static int l584_vert(int k, double vdiv, enum m93xx_coupling cpl, float off, uint32_t bwl)
{
	const uint32_t was = lregs.fe[k];
	struct probus *p = &pb[k].p;
	int rv, ms;

	if (p->on) {	/* also what then fails: a probe being pulled off gets no answer, and the input has it afterwards */
		if (vdiv > l584_probe_vdiv(p) * 1.0001) {	/* the screen's first vert comes before it knows the probe */
			vdiv = l584_probe_vdiv(p);
			printf("ch%d: the %s goes up to %g V/div, set to that\n", k + 1, p->name, vdiv);
		}
		pb[k].known = true;
		pb[k].cpl = (uint8_t)cpl;
		pb[k].vdiv = vdiv;
		pb[k].off = off;
		pb[k].bwl = bwl;
	}
	if (!p->on || cpl == CPL_GND) {
		rv = lc584_vert_var(&bus, &lregs, k, vdiv, cpl, off, bwl, delay_ms, NULL);
	} else {
		ms = probus_set(&bus, k, p, cpl == CPL_AC1M && p->has_ac, off * vdiv, l584_delay_us);
		if (ms < 0) {
			printf("ch%d: the probe does not answer (%d)\n", k + 1, ms);
			return ms;
		}
		rv = lc584_vert_var(&bus, &lregs, k, vdiv, CPL_DC50, (float)((double)p->own / vdiv), bwl, delay_ms, NULL);
		l584_hold((unsigned)ms);
	}
	if (((was ^ lregs.fe[k]) & LFE_RELAYS) != 0)
		l584_hold(LFE_RELAY_MS);
	if (rv >= 0) {
		pb[k].known = true;
		pb[k].cpl = (uint8_t)cpl;
		pb[k].vdiv = vdiv;
		pb[k].off = off;
		pb[k].bwl = bwl;
	}
	return rv;
}

/* a probe on input k was put on, or taken off: with the lock, and no sequence or roll */
static void l584_probe_new(int k)
{
	const bool on = pb[k].p.on;
	enum m93xx_coupling cpl = (enum m93xx_coupling)pb[k].cpl;
	int rv;

	if (probes.code[k] != LPR_BUS) {
		pb[k].done = false;
		pb[k].tries = 0;
		memset(&pb[k].p, 0, sizeof(pb[k].p));
		if (!on)
			return;
		printf("ch%d: probe removed\n", k + 1);
	} else {
		rv = probus_read(&bus, k, pb[k].rom, l584_delay_us);
		if (rv == 0)
			rv = probus_parse(pb[k].rom, &pb[k].p);
		/* the contacts may still bounce */
		if (rv != 0 && rv != -ENOTSUP && ++pb[k].tries < PROBUS_TRIES)
			return;
		pb[k].done = true;
		if (!pb[k].p.on) {
			printf("ch%d: %s\n", k + 1, rv == -ENOTSUP ? pb[k].p.name : "the probe's EEPROM cannot be read");
			return;
		}
		printf("ch%d: probe %s, x%g\n", k + 1, pb[k].p.name, (double)pb[k].p.atten);
		if (cpl == CPL_DC50)
			cpl = CPL_DC1M;
	}
	/* not one that lc584 fe, gain or offset has set by hand */
	if (pb[k].known && !(zc.raw & (1u << k)))
		l584_vert(k, pb[k].vdiv, cpl, pb[k].off, pb[k].bwl);
	else if (pb[k].p.on)
		probus_set(&bus, k, &pb[k].p, false, 0, l584_delay_us);
}

/*
 * The LC584 every 30 ms: the overload of the inputs on 50 ohm, EXT's too, and twice a second the ADC0858 with the probes' rings
 * (about 1 ms), but not into a sequence. It waits up to a second for a moment when nobody has the bus.
 */
static void lc_watch(void)
{
	static unsigned since, dead;
	unsigned hit, k, on = lregs.ext.ohm50;
	uint8_t v[8], c;

	for (k = 0; k < 4; k++)
		on |= lregs.fe[k] & LFE_LZ;
	if (on != 0) {
		rtems_recursive_mutex_lock(&cmd_lock);
		hit = lc584_overload_poll(&bus, &lregs);
		if (hit != 0)
			lc584_overload_ground(&bus, &lregs, hit, delay_ms, NULL);
		rtems_recursive_mutex_unlock(&cmd_lock);
		for (k = 0; k < 4; k++)
			if (hit & (1u << k))
				printf("OVERLOAD on ch%u: grounded\n", k + 1);
		if (hit & LC584_OVL_EXT)
			printf("OVERLOAD on EXT: 1 Mohm\n");
	}
	l584_zero_watch();
	if (++since < (dead < 3 ? 16 : 330) || l584_seq_runs())
		return;
	if (since > (dead < 3 ? 50 : 364))
		rtems_recursive_mutex_lock(&cmd_lock);
	else if (rtems_recursive_mutex_try_lock(&cmd_lock) != 0)
		return;
	since = 0;
	if (lc584_ready) {
		probes.scans++;
		if (m93xx_wdadc_scan(&bus, LC584_SER_WINDOW, v) != 0) {
			probes.fails++;
			if (++dead == 3)
				probes.known = false;
		} else {
			dead = 0;
			memcpy(probes.raw, v, sizeof(v));
			for (k = 0; k < 4; k++) {
				c = (uint8_t)lc584_probe_code(v[k]);
				if (c == probes.last[k])
					probes.code[k] = c;
				probes.last[k] = c;
			}
			probes.known = probes.scans > 1;
			for (k = 0; k < 4 && l584_acq_free(); k++)
				if ((probes.code[k] == LPR_BUS) != pb[k].done)
					l584_probe_new((int)k);
			if (v[7] > 0 && v[7] < 255) {
				const float t = (float)ntc_temp(v[7]);

				probes.temp = probes.temp != 0 ? probes.temp + (t - probes.temp) / 16 : t;
			}
		}
	}
	rtems_recursive_mutex_unlock(&cmd_lock);
}

static rtems_task ovl_task(rtems_task_argument arg)
{
	static const char *const name[5] = { "ch1", "ch2", "ch3", "ch4", "the external trigger" };
	unsigned fresh, done, i;

	(void)arg;
	lregs.allow_50ohm = true;
	for (;;) {
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(30));
		if (lc584_ready)
			lc_watch();
		if (!ovl_on)
			continue;
		rtems_recursive_mutex_lock(&cmd_lock);
		fresh = bus_ready ? m93xx_overload_poll(&bus, &ovl) : 0;
		done = fresh != 0 ? m93xx_overload_action(&bus, &regs, fresh, delay_ms, NULL) : 0;
		rtems_recursive_mutex_unlock(&cmd_lock);
		for (i = 0; i < 5; i++)
			if (fresh & (1u << i))
				printf("OVERLOAD on %s (status %02x)%s\n", name[i], ovl.status,
				    (done & (1u << i)) ? (i < 4 ? ": switched to DC 1 Mohm" : ": 50 ohm off") : "");
	}
}

static int cmd_ovl(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "on") == 0) {
		if (!need_bus())
			return 1;
		ovl_on = true;
	} else if (argc > 1 && strcmp(argv[1], "off") == 0) {
		unsigned mask = 0;
		int ch;

		for (ch = 0; ch < 4; ch++)
			if (regs.fe[ch] & FE_50OHM)
				mask |= 1u << ch;
		if (regs.trig & TRIG_EXT50)
			mask |= 1u << M93_OVL_EXT;
		if (mask != 0 && bus_ready)
			printf("50 ohm off on %02x before stopping the watch\n",
			    m93xx_overload_action(&bus, &regs, mask, delay_ms, NULL));
		regs.allow_50ohm = false;
		ovl_on = false;
	} else if (argc > 1 && strcmp(argv[1], "clear") == 0) {
		memset(&ovl, 0, sizeof(ovl));
	} else if (argc > 1) {
		printf("usage: ovl [on|off|clear]\n");
		return 1;
	}
	printf("overload watch %s: %u polls; latched %02x; overloaded polls ch1..4 %u %u %u %u, ext %u; "
	    "last status %02x\n", ovl_on ? "on" : "off", (unsigned)ovl.polls, ovl.latched,
	    (unsigned)ovl.hits[0], (unsigned)ovl.hits[1], (unsigned)ovl.hits[2], (unsigned)ovl.hits[3],
	    (unsigned)ovl.hits[M93_OVL_EXT], ovl.status);
	return 0;
}

static void fe_show(void)
{
	static const char *const vdiv[] = { "2m", "5m", "10m", "20m", "50m", "100m" };
	uint16_t w;
	int ch, g;

	for (ch = 0; ch < 4; ch++) {
		w = regs.fe[ch];
		for (g = 0; g < 6 && (w & (0x2000u >> g)) == 0; g++)
			;
		printf("ch%d %04x: %s, %s%s, attenuator %s, gain cell %s%s%s%s\n", ch + 1, w,
		    (w & FE_INPUT) ? "input" : "ground", (w & FE_DC) ? "DC" : "AC",
		    (w & FE_50OHM) ? " 50 ohm" : " 1 Mohm", (w & FE_ATT_OUT) ? "out" : "in",
		    g < 6 ? vdiv[g] : "none", (w & FE_BWL) ? ", BWL" : "", (w & FE_TRIG2) ? ", -> trig A" : "",
		    (w & FE_TRIG1) ? ", -> trig B" : "");
	}
	printf("trigger %04x, TV/EXT %04x, 50 ohm %s\n", regs.trig, regs.tvext,
	    regs.allow_50ohm ? "allowed" : "refused");
}

static const char *const range_names[] = { "2m", "5m", "10m", "20m", "50m", "100m", "200m", "500m", "1", "2", "5" };

static int fe_range(const char *s)
{
	unsigned i;

	for (i = 0; i < sizeof(range_names) / sizeof(range_names[0]); i++)
		if (strcmp(s, range_names[i]) == 0)
			return M93_RANGE_MIN + (int)i;
	return -1;
}

static const char *range_name(int range)
{
	return range >= M93_RANGE_MIN && range <= M93_RANGE_MAX ? range_names[range - M93_RANGE_MIN] : "?";
}

static int fe_coupling(const char *s)
{
	if (strcmp(s, "gnd") == 0)
		return CPL_GND;
	if (strcmp(s, "dc") == 0)
		return CPL_DC1M;
	if (strcmp(s, "ac") == 0)
		return CPL_AC1M;
	if (strcmp(s, "dc50") == 0)
		return CPL_DC50;
	return -1;
}

/* docs/18 part 5: front ends, trigger and TV/EXT words, with 6.7.0's relay sequencing */
static int cmd_fe(int argc, char **argv)
{
	int ch, ch0, ch1, w, rv = 0;

	if (argc == 1) {
		fe_show();
		return 0;
	}
	if (!need_bus())
		return 1;
	if (argc == 3 && strcmp(argv[1], "50") == 0) {
		if (strcmp(argv[2], "on") == 0 && !ovl_on) {
			printf("50 ohm needs the overload watch (ovl on, or init9304)\n");
			return 1;
		}
		regs.allow_50ohm = strcmp(argv[2], "on") == 0;
	} else if (argc == 4 && strcmp(argv[1], "raw") == 0) {
		ch = (int)hex(argv[2]) - 1;
		rv = m93xx_fe_write(&bus, &regs, ch, (uint16_t)hex(argv[3]), delay_ms, NULL);
	} else if (argc == 3 && strcmp(argv[1], "trig") == 0) {
		rv = m93xx_trig_write(&bus, &regs, (uint16_t)hex(argv[2]));
	} else if (argc == 3 && strcmp(argv[1], "tvext") == 0) {
		rv = m93xx_tvext_write(&bus, &regs, (uint16_t)hex(argv[2]), delay_ms, NULL);
	} else if (argc == 4 || argc == 5) {
		if (strcmp(argv[1], "all") == 0) {
			ch0 = 0;
			ch1 = 3;
		} else {
			ch0 = ch1 = (int)hex(argv[1]) - 1;
		}
		w = m93xx_fe_word(fe_range(argv[2]), fe_coupling(argv[3]));
		if (ch0 < 0 || ch1 > 3 || w < 0) {
			printf("usage: fe <1..4|all> <2m 5m 10m 20m 50m 100m 200m 500m 1 2 5> <gnd|dc|ac|dc50> "
			    "[offset div]\n");
			return 1;
		}
		for (ch = ch0; ch <= ch1 && rv >= 0; ch++) {
			/* calibrated gain and zero (vcal); re-arm the overload latch for 50 ohm */
			rv = m93xx_vert_set(&bus, &regs, ch, fe_range(argv[2]), fe_coupling(argv[3]),
			    argc == 5 ? strtod(argv[4], NULL) : 0, delay_ms, NULL);
			if (rv >= 0 && (w & FE_50OHM))
				ovl.latched &= (uint8_t)~(1u << ch);
		}
	} else {
		printf("usage: fe | fe <1..4|all> <V/div> <gnd|dc|ac|dc50> [offset div] | fe raw <ch> <hex> | fe trig <hex> |\n"
		    "       fe tvext <hex> | fe 50 on|off\n");
		return 1;
	}
	if (rv == -EPERM)
		printf("refused: 50 ohm not allowed (fe 50 on, with the overload watch running)\n");
	else if (rv < 0)
		printf("error %d\n", rv);
	fe_show();
	return rv < 0;
}

/* wait ns, sleeping whole milliseconds and spinning the rest */
static void wait_ns(uint64_t ns)
{
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();

	if (ns >= 2000000u)
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS((uint32_t)(ns / 1000000u) - 1));
	while (rtems_clock_get_uptime_nanoseconds() - t0 < ns)
		;
}

/*
 * Acquisitions and records. acq_gen counts the acquisitions started and the record / time-base changes, so a wait
 * notices another client's acquisition or a new geometry, and the last acqt record (recdump) stays valid only while
 * acq_gen is unchanged. recbuf holds one record of one channel.
 */
static unsigned acq_gen;
static int last_ea = -1;
static unsigned last_gen;
static uint16_t recbuf[M937_REC_MAX];

/*
 * Poll every millisecond until ok() or the timeout. The adapter lock is let go between polls, so the other shell
 * clients, the wave port and the overload watch run meanwhile. 1 when ok, 0 on the timeout, -EINTR when acq_gen
 * moved (or the bus went away).
 */
static int wait_for(bool (*ok)(struct bus *), uint64_t timeout_ns)
{
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	unsigned gen = acq_gen;

	while (!ok(&bus)) {
		if (rtems_clock_get_uptime_nanoseconds() - t0 > timeout_ns)
			return 0;
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(1));
		rtems_recursive_mutex_lock(&cmd_lock);
		if (gen != acq_gen || !bus_ready)
			return -EINTR;
	}
	return 1;
}

/* n samples per channel in time order as signed counts (D15..8); all of them with dump */
static void acq_print(unsigned ea, uint32_t n, bool dump)
{
	int ch, mn, mx, v;
	int64_t sum;
	uint32_t i;
	uint64_t t0, dt;

	for (ch = 0; ch < 4; ch++) {
		t0 = rtems_clock_get_uptime_nanoseconds();
		if (m93xx_acq_read(&bus, &regs, ch, ea, recbuf, n) != 0) {
			printf("ch%d: BERR\n", ch + 1);
			continue;
		}
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		if (n > 4096)
			printf("ch%d: read %lu points in %.1f ms (%.2f MB/s)\n", ch + 1, (unsigned long)n, (double)dt * 1e-6,
			    2.0 * n / ((double)dt * 1e-3));
		sum = 0;
		mn = 127;
		mx = -128;
		for (i = 0; i < n; i++) {
			v = (int8_t)(recbuf[i] >> 8);
			sum += v;
			mn = v < mn ? v : mn;
			mx = v > mx ? v : mx;
		}
		printf("ch%d: mean %7.2f  min %4d  max %4d  |", ch + 1, (double)sum / (double)n, mn, mx);
		for (i = 0; i < n && (dump || i < 16); i++)
			printf("%s %4d", dump && i % 16 == 0 ? "\n " : "", (int8_t)(recbuf[i] >> 8));
		printf("\n");
	}
}

/*
 * 937x: the level crossing on the source channel within m937x_trig_window() of the TDC position pos (docs/19
 * §2.26). Only the record's tail from just before the window is read.
 */
static bool trig_crossing(unsigned ea, double pos, double *x)
{
	double level, w = m937x_trig_window(&regs), from = floor(pos - w) - 1;
	uint32_t first = from > 0 ? (uint32_t)from : 0;
	bool falling;

	if (!is937x() || first >= regs.rec || m937x_trig_level(&regs, &level, &falling) != 0 ||
	    m93xx_acq_read(&bus, &regs, regs.tsrc937 - 1, ea, recbuf, regs.rec - first) != 0 ||
	    m937x_trig_refine(recbuf, regs.rec - first, pos - first, level, falling, w, x) != 0)
		return false;
	*x += first;
	return true;
}

/*
 * Arm and wait until the pre-trigger part is full (PE = the whole ring). 0, -EFBIG (ring fill over 10 s), -EIO,
 * -ETIMEDOUT or -EINTR (wait_for); the acquisition is stopped on an error, which say prints.
 */
static int acq_start(uint32_t post, bool say)
{
	int rv;

	acq_gen++;
	if (m93xx_acq_fill_ns(&regs) > 10000000000ull) {
		if (say)
			printf("ring fill %.1f s: too slow (tb)\n", (double)m93xx_acq_fill_ns(&regs) * 1e-9);
		return -EFBIG;
	}
	if (m93xx_acq_arm(&bus, &regs, post) != 0) {
		rv = -EIO;
		if (say)
			printf("arm: BERR\n");
	} else if ((rv = wait_for(m93xx_acq_ready, 2 * m93xx_acq_fill_ns(&regs) + 100000000u)) > 0) {
		return 0;
	} else {
		rv = rv == 0 ? -ETIMEDOUT : rv;
		if (say)
			printf(rv == -EINTR ? "interrupted: another acquisition, or rec / tb changed\n" :
			    "not ready (MTB ST bit 4) after twice the ring fill\n");
	}
	m93xx_acq_stop(&bus, &regs);
	return rv;
}

/* after a trigger: the MTB411's EA / RT / IT (937x: and DRT), then stop and settle. 0 or -EIO */
static int acq_finish(struct m93xx_acq_info *ai)
{
	int rv = (is937x() ? m937x_acq_info(&bus, ai) : m93xx_acq_info(&bus, ai)) != 0 ||
	    ai->ea * 16 >= m93xx_ring_words(&regs) ? -EIO : 0;

	m93xx_acq_stop(&bus, &regs);
	if (rv == 0)
		wait_ns(m93xx_acq_settle_ns(&regs));
	return rv;
}

/* without a trigger: force, stop, settle, and the end block. 0 or -EIO */
static int acq_force_end(unsigned *ea)
{
	m93xx_acq_force(&bus);
	m93xx_acq_stop(&bus, &regs);
	wait_ns(m93xx_acq_settle_ns(&regs));
	return m93xx_acq_end_block(&bus, &regs, ea) != 0 ? -EIO : 0;
}

/*
 * docs/18 part 7: one acquisition with a forced trigger. The record is read in time order from the MTB411's EA
 * (to 16 words: a forced trigger has no finer position).
 */
static int cmd_acq(int argc, char **argv)
{
	uint32_t n = argc > 1 ? hex(argv[1]) : regs.rec;
	bool dump = argc > 2 && strcmp(argv[2], "dump") == 0;
	unsigned ea;

	if (!need_bus())
		return 1;
	if (n == 0 || n > regs.rec) {
		printf("usage: acq [n <= %lx (rec), hex] [dump]\n", (unsigned long)regs.rec);
		return 1;
	}
	if (acq_start(0, true) != 0)
		return 1;
	if (acq_force_end(&ea) != 0) {
		printf("EA unreadable or outside the ring\n");
		return 1;
	}
	printf("%.3f us/sample, EA %u: the newest %u words end at word %u, oldest first\n",
	    (double)m93xx_sample_ns(&regs) * 1e-3, ea, (unsigned)n, ea * 16);
	acq_print(ea, n, dump);
	return 0;
}

/*
 * One acquisition on the trigger set with trig (normal mode: no trigger within the timeout, no record). post blocks
 * of 16 samples are recorded after the trigger; the trigger's place in the record comes from RT.
 */
static int cmd_acqt(int argc, char **argv)
{
	uint32_t post = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 3;
	unsigned ms = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 1000;
	bool dump = argc > 3 && strcmp(argv[3], "dump") == 0;
	struct m93xx_acq_info ai;
	double pos, x;
	int rv;

	if (!need_bus())
		return 1;
	if (post > regs.rec / 16) {
		printf("usage: acqt [post blocks <= %lu] [timeout ms] [dump]\n", (unsigned long)regs.rec / 16);
		return 1;
	}
	if (acq_start(post, true) != 0)
		return 1;
	if ((rv = wait_for(m93xx_acq_done, (uint64_t)ms * 1000000u)) <= 0) {
		m93xx_acq_stop(&bus, &regs);
		if (rv < 0)
			printf("interrupted: another acquisition, or rec / tb changed\n");
		else if (is937x() && regs.tsrc937 != 0)
			printf("no trigger within %u ms (ch%d, threshold %04x)\n", ms, regs.tsrc937, regs.thr937[regs.tsrc937 - 1]);
		else
			printf("no trigger within %u ms (trigger %04x, threshold A %04x)\n", ms, regs.trig, regs.thr[0]);
		return 1;
	}
	if (acq_finish(&ai) != 0) {
		printf("MTB411 status unreadable\n");
		return 1;
	}
	pos = is937x() ? m937x_acq_trig_pos(&regs, &ai, regs.rec, post) : m93xx_acq_trig_pos(&regs, &ai, regs.rec, post);
	printf("%.3f us/sample, ST %02x EA %u IT %04x RT %lu: trigger at sample %.2f of %u", (double)m93xx_sample_ns(&regs) *
	    1e-3, ai.st, ai.ea, ai.it, (unsigned long)ai.rt, pos, (unsigned)regs.rec);
	if (is937x()) {
		printf(" (DRT %u", ai.drt);
		if (trig_crossing(ai.ea, pos, &x))
			printf(", level crossing %.2f)\n", x);
		else
			printf(", no level crossing within %.1f)\n", m937x_trig_window(&regs));
	} else {
		printf("\n");
	}
	last_ea = (int)ai.ea;
	last_gen = acq_gen;
	acq_print(ai.ea, regs.rec, dump);
	return 0;
}

/*
 * recdump <ch> [first] [count] [time]: samples of the last acqt record (ADC counts, 16 per line) from the buffer, or
 * with "time" the time to read the whole record.
 */
static int cmd_recdump(int argc, char **argv)
{
	int ch = argc > 1 ? (int)strtol(argv[1], NULL, 10) - 1 : -1;
	uint32_t first = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 0;
	uint32_t count = argc > 3 ? (uint32_t)strtoul(argv[3], NULL, 10) : regs.rec, i;
	bool timed = argc > 4 && strcmp(argv[4], "time") == 0;
	uint64_t t0;

	if (!need_bus())
		return 1;
	if (ch < 0 || ch > 3 || last_ea < 0 || last_gen != acq_gen || first >= regs.rec) {
		printf("usage: recdump <1..4> [first] [count] [time] (after acqt; record %lu points)\n",
		    (unsigned long)regs.rec);
		return 1;
	}
	if (count > regs.rec - first)
		count = regs.rec - first;
	if (timed)
		first = 0;
	/* the newest rec - first words: the record from sample first on */
	t0 = rtems_clock_get_uptime_nanoseconds();
	if (m93xx_acq_read(&bus, &regs, ch, (unsigned)last_ea, recbuf, regs.rec - first) != 0) {
		printf("BERR\n");
		return 1;
	}
	t0 = rtems_clock_get_uptime_nanoseconds() - t0;
	if (timed) {
		printf("read %lu points in %.2f ms (%.0f ns each)\n", (unsigned long)regs.rec, (double)t0 * 1e-6,
		    (double)t0 / (double)regs.rec);
		return 0;
	}
	for (i = 0; i < count; i++)
		printf("%d%c", (int8_t)(recbuf[i] >> 8), i % 16 == 15 || i + 1 == count ? '\n' : ' ');
	return 0;
}

/* edge trigger on a channel through path A (6.7.0 3c7c4), level as threshold DAC code */
static int cmd_trig(int argc, char **argv)
{
	static const char *const cpl[] = { "dc", "ac", "lfrej", "hfrej", "hf" };
	int ch, c = TCPL_DC, rv;
	bool falling;
	uint16_t level;
	size_t len;

	if (!need_bus())
		return 1;
	if (argc >= 4) {
		ch = (int)hex(argv[1]) - 1;
		if (argc > 4)
			for (c = 0; c <= TCPL_HF && strcmp(argv[4], cpl[c]) != 0; c++)
				;
		if ((strcmp(argv[2], "pos") != 0 && strcmp(argv[2], "neg") != 0) || c > TCPL_HF) {
			ch = -1;
		}
		falling = strcmp(argv[2], "neg") == 0;
		len = strlen(argv[3]);
		level = len > 1 && argv[3][len - 1] == 'c' ?
		    m93xx_tcal_code(&regs, ch, falling, strtod(argv[3], NULL)) : (uint16_t)hex(argv[3]);
		rv = ch < 0 ? -EINVAL : m93xx_trig_edge(&bus, &regs, ch, falling, c, level, delay_ms, NULL);
		if (rv != 0) {
			printf("usage: trig <1..4> <pos|neg> <level: DAC hex, or ADC counts as 12c / -3.5c> "
			    "[dc|ac|lfrej|hfrej|hf] (error %d)\n", rv);
			return 1;
		}
	}
	for (ch = 0; ch < 4 && !(regs.fe[ch] & FE_TRIG2); ch++)
		;
	printf("trigger %04x, TV/EXT %04x, threshold A %04x", regs.trig, regs.tvext, regs.thr[0]);
	if (ch < 4)
		printf(" = %+.1f counts on ch%d%s", m93xx_tcal_counts(&regs, ch), ch + 1,
		    regs.tcal[ch][(regs.fe[ch] & FE_INVERT) != 0].valid ? "" : " (nominal line, no tcal)");
	printf("\n");
	return 0;
}

/*
 * 937x edge trigger (docs/19 §2.22): trig9374 <1..4> <pos|neg> <level> [cpl]. The level is a threshold DAC code
 * (hex; a higher code is a lower level) or ADC counts with a 'c' (12c, -3.5c) through the tcal9374 line.
 */
static int cmd_trig9374(int argc, char **argv)
{
	static const char *const cpl[] = { "dc", "ac", "lfrej", "hfrej", "hf" };
	const struct m93xx_tcal *tc;
	int src, c = TCPL_DC, rv;
	uint16_t level;
	size_t len;

	if (!need_bus())
		return 1;
	if (!is937x()) {
		printf("trig9374: no 937x main board identified (init9374)\n");
		return 1;
	}
	if (argc >= 4) {
		src = (int)strtol(argv[1], NULL, 10) - 1;
		if (argc > 4)
			for (c = 0; c <= TCPL_HF && strcmp(argv[4], cpl[c]) != 0; c++)
				;
		if (strcmp(argv[2], "pos") != 0 && strcmp(argv[2], "neg") != 0)
			src = -1;
		len = strlen(argv[3]);
		level = (uint16_t)hex(argv[3]);
		rv = src < 0 || src > 3 ? -EINVAL : 0;
		if (rv == 0 && len > 1 && argv[3][len - 1] == 'c' &&
		    (rv = m937x_tcal_code(&regs, src, strcmp(argv[2], "neg") == 0, strtod(argv[3], NULL), &level)) == -ENODATA) {
			printf("trig9374: ch%d has no threshold calibration (tcal9374)\n", src + 1);
			return 1;
		}
		if (rv == 0)
			rv = m937x_trig_edge(&bus, &regs, src, strcmp(argv[2], "neg") == 0, c, level);
		if (rv != 0) {
			printf("usage: trig9374 <1..4> <pos|neg> <level: DAC hex (higher = lower level), or counts as 12c> "
			    "[dc|ac|lfrej|hfrej|hf] (error %d)\n", rv);
			return 1;
		}
	}
	if (regs.tsrc937 == 0) {
		printf("no trigger source set\n");
		return 0;
	}
	src = regs.tsrc937 - 1;
	printf("ch%d, coupling byte %02x (%s), _TRIB_T %08lx, threshold %04x, front end %06lx\n", src + 1,
	    regs.tcpl937[src], (regs.tcpl937[src] & 3) == 3 ? "both slopes" : (regs.tcpl937[src] & TRIG937_FALL) ?
	    "falling" : "rising", (unsigned long)regs.tribt937, regs.thr937[src], (unsigned long)regs.fe24[src]);
	tc = regs.range[src] >= M93_RANGE_MIN && regs.range[src] <= M93_RANGE_MAX &&
	    regs.vcal_g937[src][regs.range[src] - M93_RANGE_MIN] <= 2 ?
	    &regs.tcal937[src][regs.vcal_g937[src][regs.range[src] - M93_RANGE_MIN]] : NULL;
	if (tc != NULL && tc->valid)
		printf("  = %+.1f counts (tcal9374 line)\n", ((double)regs.thr937[src] -
		    ((regs.tcpl937[src] & 3) == TRIG937_FALL ? tc->fall : tc->rise)) / tc->slope);
	return 0;
}

/* one threshold line: the points and the fit, or the error */
static int tcal9374_one(int ch, int range, unsigned settle)
{
	struct m93xx_tcal_point pts[M93_TCAL_POINTS];
	const struct m93xx_tcal *t;
	int rv, i, g = regs.vcal_g937[ch][range - M93_RANGE_MIN];

	memset(pts, 0, sizeof(pts));
	rv = m937x_tcal_run(&bus, &regs, ch, range, settle, delay_ms, NULL, pts);
	printf("ch%d G%d (%s/div):", ch + 1, g, range_name(range));
	for (i = 0; i < M93_TCAL_POINTS && pts[i].rise != 0; i++)
		printf(" [%04x %+.1f: %04x %04x]", pts[i].offset, (double)pts[i].mean, pts[i].rise, pts[i].fall);
	if (rv == 0) {
		t = &regs.tcal937[ch][g];
		printf("\n  rise %.0f fall %.0f slope %.2f codes/count, hysteresis %.1f counts\n", (double)t->rise,
		    (double)t->fall, (double)t->slope, (double)((t->fall - t->rise) / t->slope));
	} else {
		printf("\n  failed (%d)%s\n", rv, rv == -ENODATA ? ": range not calibrated (vcal9374)" : "");
	}
	return rv;
}

/*
 * tcal9374 [ch|all] [V/div] [settle ms, 20]: 937x threshold calibration (m937x_tcal_run), one line per G1G0 code;
 * without a range, at 200 mV/div and the first calibrated range of each other G code. cal save keeps them.
 */
static int cmd_tcal9374(int argc, char **argv)
{
	static const char *const pref[] = { "200m", "2m", "5m", "10m", "20m", "50m", "100m", "500m", "1", "2", "5" };
	int ch, first = 0, last = 3, range = argc > 2 ? fe_range(argv[2]) : 0, fails = 0, g, k, r;
	unsigned settle = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 10) : 20, done;

	if (!need_bus())
		return 1;
	if (!is937x()) {
		printf("tcal9374: no 937x main board identified (init9374)\n");
		return 1;
	}
	if (argc > 1 && strcmp(argv[1], "all") != 0)
		first = last = (int)strtol(argv[1], NULL, 10) - 1;
	if (first < 0 || last > 3 || (argc > 2 && range < M93_RANGE_MIN)) {
		printf("usage: tcal9374 [1..4|all] [V/div: one G code; default all three] [settle ms, 20]\n");
		return 1;
	}
	for (ch = first; ch <= last; ch++) {
		if (argc > 2) {
			fails += tcal9374_one(ch, range, settle) != 0;
			continue;
		}
		for (done = 0, k = 0; k < (int)(sizeof(pref) / sizeof(pref[0])); k++) {
			r = fe_range(pref[k]);
			g = regs.vcal_g937[ch][r - M93_RANGE_MIN];
			if (!regs.vcal[ch][r - M93_RANGE_MIN].valid || g > 2 || (done & 1u << g))
				continue;
			done |= 1u << g;
			fails += tcal9374_one(ch, r, settle) != 0;
		}
		if (done == 0) {
			printf("ch%d: no calibrated range (vcal9374)\n", ch + 1);
			fails++;
		}
	}
	return fails != 0;
}

/* tcal [ch|all] [settle ms]: path A threshold calibration, normal and inverting ranges (m93xx_tcal_run) */
static int cmd_tcal(int argc, char **argv)
{
	static const char *const name[2] = { "1 V/div", "200 mV/div, inverting" };
	struct m93xx_tcal_point pts[M93_TCAL_POINTS];
	unsigned settle = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 20;
	int ch, first = 0, last = 3, inv, rv, i, fails = 0;
	const struct m93xx_tcal *t;

	if (!need_bus())
		return 1;
	if (argc > 1 && strcmp(argv[1], "all") != 0) {
		first = last = (int)strtol(argv[1], NULL, 10) - 1;
		if (first < 0 || first > 3) {
			printf("usage: tcal [1..4|all] [settle ms, 20]\n");
			return 1;
		}
	}
	for (ch = first; ch <= last; ch++) {
		for (inv = 0; inv < 2; inv++) {
			memset(pts, 0, sizeof(pts));
			rv = m93xx_tcal_run(&bus, &regs, ch, inv, settle, delay_ms, NULL, pts);
			printf("ch%d, %s:", ch + 1, name[inv]);
			for (i = 0; i < M93_TCAL_POINTS && pts[i].rise != 0; i++)
				printf(" [%04x %+.1f: %04x %04x]", pts[i].offset, (double)pts[i].mean, pts[i].rise,
				    pts[i].fall);
			t = &regs.tcal[ch][inv];
			if (rv == 0)
				printf("\n  rise %.0f fall %.0f slope %.2f codes/count, hysteresis %.1f counts\n",
				    (double)t->rise, (double)t->fall, (double)t->slope,
				    (double)((t->fall - t->rise) / t->slope));
			else
				printf("\n  failed (%d)%s\n", rv, rv == -EBUSY ? ": an input is at 50 ohm" : "");
			fails += rv != 0;
			if (rv == -EBUSY)
				return 1;
		}
	}
	return fails != 0;
}

/* vcal [ch|all] [range|all] [settle ms]: vertical calibration (m93xx_vcal_run), then the channel's range again */
/* vert <1..4|all> <V/div> [dc|ac] [offset div]: a calibrated range at 1 Mohm (9304: fe; 937x: m937x_vert_set) */
/*
 * vert on the LC584 (docs/12 §11.14): the gain calibration's table (vcal584, cal load) for its 1-2-5 values, and any
 * other V/div from 2 mV to 10 V through VAR (lc584_vert_var, vvar584; "0.62" or "620m"); dc50 up to 1 V, from the data of
 * lz584, as gnd, which keeps the BNC on 1 Mohm. A fifth argument sets the
 * bandwidth limit; without it the limit stays.
 */
static int vert_lc584(int argc, char **argv, double vdiv, double off)
{
	static const struct { const char *arg, *name; enum m93xx_coupling cpl; } cpls[] = {
		{ "dc", "DC", CPL_DC1M }, { "ac", "AC", CPL_AC1M }, { "gnd", "Grounded", CPL_GND }, { "dc50", "DC 50 ohm", CPL_DC50 },
	};
	static const char *const names[] = { "full", "200m", "25m" };
	static const uint32_t bits[] = { 0, LFE_BWL_200M, LFE_BWL_25M };
	int k, k0, k1, b, c, rv = 0;
	uint32_t bwl;

	for (c = 0; argc > 3 && c < 4 && strcmp(argv[3], cpls[c].arg) != 0; c++)
		;
	for (b = 0; argc > 5 && b < 3 && strcmp(argv[5], names[b]) != 0; b++)
		;
	k0 = k1 = (int)strtol(argv[1], NULL, 10) - 1;
	if (strcmp(argv[1], "all") == 0) {
		k0 = 0;
		k1 = 3;
	}
	if (!lc584_ready || b == 3 || c == 4 || k0 < 0 || k1 > 3 || !(vdiv >= LC584_VDIV_MIN * 0.9999 &&
	    vdiv <= (cpls[c].cpl == CPL_DC50 ? LC584_VDIV_MAX_50 : LC584_VDIV_MAX) * 1.0001)) {
		printf("usage: vert <1..4|all> <V/div 2m..10, dc50 ..1> [dc|ac|gnd|dc50] [offset div] [full|200m|25m] (after lc584 init)\n");
		return 1;
	}
	zc.set_ns = rtems_clock_get_uptime_nanoseconds();
	for (k = k0; k <= k1 && rv >= 0; k++) {
		bwl = argc > 5 ? bits[b] : lregs.fe[k] & (LFE_BWL_200M | LFE_BWL_25M);
		rv = l584_vert(k, vdiv, cpls[c].cpl, (float)off, bwl);
		if (rv == 0)
			zc.raw &= (uint8_t)~(1u << k);
		if (rv == -ENODATA)
			printf("ch%d: %s V/div %s not calibrated (vcal584, vvar584, lz584, or cal load)\n", k + 1, argv[2],
			    cpls[c].name);
		else if (rv < 0)
			printf("ch%d: error %d\n", k + 1, rv);
		else
			printf("ch%d: %s/div %s %s, offset %+.2f div: front end %06x, gain %04x offset %04x\n", k + 1,
			    argv[2], cpls[c].name, names[bwl & LFE_BWL_25M ? 2 : bwl ? 1 : 0],
			    (double)lregs.offset_div[k], (unsigned)lregs.fe[k], lregs.gain[k], lregs.offset[k]);
	}
	return rv < 0;
}

/* a V/div: "0.62", "620m", "10" */
static double vdiv_arg(const char *s)
{
	char *end;
	double v = strtod(s, &end);

	if (end == s)
		return -1;
	if (strcmp(end, "m") == 0)
		return v / 1000;
	return *end == 0 ? v : -1;
}

static int cmd_vert(int argc, char **argv)
{
	int ch, c0, c1, range, rv = 0;
	bool dc = argc < 4 || strcmp(argv[3], "ac") != 0;
	double off = argc > 4 ? strtod(argv[4], NULL) : 0;

	if (!need_bus())
		return 1;
	if (mi.family == FAMILY_LC584 && argc > 2)	/* vert_lc584 gives the usage for a wrong V/div or coupling */
		return vert_lc584(argc, argv, vdiv_arg(argv[2]), off);
	range = argc > 2 ? fe_range(argv[2]) : -1;
	if (argc < 3 || range < M93_RANGE_MIN || (argc > 3 && strcmp(argv[3], "dc") != 0 && strcmp(argv[3], "ac") != 0)) {
		printf("usage: vert <1..4|all> <2m 5m 10m 20m 50m 100m 200m 500m 1 2 5> [dc|ac] [offset div]\n");
		return 1;
	}
	if (mi.family != FAMILY_93XX || (mi.cls != 0 && !is937x())) {
		printf("vert: no main board identified (init9304 or init9374)\n");
		return 1;
	}
	c0 = c1 = (int)strtol(argv[1], NULL, 10) - 1;
	if (strcmp(argv[1], "all") == 0) {
		c0 = 0;
		c1 = 3;
	}
	if (c0 < 0 || c1 > 3)
		return 1;
	for (ch = c0; ch <= c1 && rv >= 0; ch++) {
		rv = is937x() ? m937x_vert_set(&bus, &regs, ch, range, dc, off, delay_ms, NULL) :
		    m93xx_vert_set(&bus, &regs, ch, range, dc ? CPL_DC1M : CPL_AC1M, off, delay_ms, NULL);
		if (rv == -ENODATA)
			printf("ch%d: range not calibrated (vcal9374, or cal load)\n", ch + 1);
		else if (rv < 0)
			printf("ch%d: error %d\n", ch + 1, rv);
		else
			printf("ch%d: %s/div %s, offset %+.2f div: gain %04x offset %04x\n", ch + 1, argv[2],
			    dc ? "DC" : "AC", off, regs.gain[ch], regs.offset[ch]);
	}
	return rv < 0;
}

/* bwl9374 <1..4> <full|200m|25m>: the HFE419 bandwidth limit (BWL1BWL0) of the channel's present front-end word, and
 * on the trigger source the trigger coupling's limit (m937x_bwl_set) */
static int cmd_bwl9374(int argc, char **argv)
{
	static const char *const names[] = { "full", "200m", "25m" };
	static const uint32_t bits[] = { 0, FE937_BWL200, FE937_BWL25 };
	int ch = argc > 1 ? (int)strtol(argv[1], NULL, 10) - 1 : -1;
	unsigned i;

	if (!need_bus())
		return 1;
	for (i = 0; argc > 2 && i < 3 && strcmp(argv[2], names[i]) != 0; i++)
		;
	if (!is937x() || ch < 0 || ch > 3 || argc < 3 || i == 3) {
		printf("usage: bwl9374 <1..4> <full|200m|25m> (after init9374)\n");
		return 1;
	}
	if (m937x_bwl_set(&bus, &regs, ch, bits[i]) != 0) {
		printf("BERR\n");
		return 1;
	}
	printf("ch%d: front end %06lx", ch + 1, (unsigned long)regs.fe24[ch]);
	if (regs.tsrc937 == ch + 1)
		printf(", trigger coupling byte %02x", regs.tcpl937[ch]);
	printf("\n");
	return 0;
}

/* docs/19 §2.15: 937x vertical calibration at 1 Mohm DC; needs init9374 (EEPROM tables) */
static int cmd_vcal9374(int argc, char **argv)
{
	static const char *const name[] = { "2m", "5m", "10m", "20m", "50m", "100m", "200m", "500m", "1", "2", "5" };
	int ch, c0 = 0, c1 = 3, r0 = M93_RANGE_MIN, r1 = M93_RANGE_MAX, range, rv, fails = 0;
	const struct m93xx_vcal *v;

	if (!need_bus())
		return 1;
	if (argc > 1 && strcmp(argv[1], "all") != 0)
		c0 = c1 = (int)strtol(argv[1], NULL, 10) - 1;
	if (argc > 2 && strcmp(argv[2], "all") != 0)
		r0 = r1 = fe_range(argv[2]);
	if (c0 < 0 || c1 > 3 || r0 < M93_RANGE_MIN) {
		printf("usage: vcal9374 [1..4|all] [V/div|all]   (after init9374)\n");
		return 1;
	}
	for (ch = c0; ch <= c1; ch++) {
		for (range = r0; range <= r1; range++) {
			rv = m937x_vcal_run(&bus, &regs, ch, range, delay_ms, NULL, log_printf, NULL);
			v = &regs.vcal[ch][range - M93_RANGE_MIN];
			if (rv == 0)
				printf("ch%d %-4s: G %d gain %04x zero %04x %8.1f codes/div\n", ch + 1,
				    name[range - M93_RANGE_MIN], regs.vcal_g937[ch][range - M93_RANGE_MIN], v->gain,
				    v->zero, (double)v->per_div);
			else
				printf("ch%d %-4s: failed (%d)\n", ch + 1, name[range - M93_RANGE_MIN], rv);
			fails += rv != 0;
		}
	}
	return fails != 0;
}

static int cmd_vcal(int argc, char **argv)
{
	static const char *const name[] = { "2m", "5m", "10m", "20m", "50m", "100m", "200m", "500m", "1", "2", "5" };
	struct m93xx_vcal_report rep;
	unsigned settle = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 10) : 20;
	int ch, c0 = 0, c1 = 3, r0 = M93_RANGE_MIN, r1 = M93_RANGE_MAX, range, rv, fails = 0;
	const struct m93xx_vcal *v;

	if (!need_bus())
		return 1;
	if (argc > 1 && strcmp(argv[1], "all") != 0)
		c0 = c1 = (int)strtol(argv[1], NULL, 10) - 1;
	if (argc > 2 && strcmp(argv[2], "all") != 0)
		r0 = r1 = fe_range(argv[2]);
	if (c0 < 0 || c1 > 3 || r0 < M93_RANGE_MIN) {
		printf("usage: vcal [1..4|all] [V/div|all] [settle ms, 20]\n");
		return 1;
	}
	printf("ch range   cpd@mid  gain  cpd    zero@mid  zero  codes/div  steps\n");
	for (ch = c0; ch <= c1; ch++) {
		for (range = r0; range <= r1; range++) {
			memset(&rep, 0, sizeof(rep));
			rv = m93xx_vcal_run(&bus, &regs, ch, range, settle, delay_ms, NULL, &rep);
			v = &regs.vcal[ch][range - M93_RANGE_MIN];
			printf("%d  %-5s  %6.2f  ", ch + 1, name[range - M93_RANGE_MIN], (double)rep.cpd_mid);
			if (rv == 0)
				printf("%04x  %6.2f  %+6.2f  %04x  %8.1f  %u\n", v->gain, (double)rep.cpd, (double)rep.zero_mid,
				    v->zero, (double)v->per_div, rep.steps);
			else
				printf("failed (%d)%s: cpd %.2f, zero@mid %+.2f, zero %+.2f, %u steps\n", rv,
				    rv == -EBUSY ? ", an input is at 50 ohm" : "", (double)rep.cpd, (double)rep.zero_mid,
				    (double)rep.zero, rep.steps);
			fails += rv != 0;
			if (rv == -EBUSY)
				return 1;
		}
		if (regs.range[ch] != 0)	/* the channel's own range, now calibrated */
			m93xx_vert_set(&bus, &regs, ch, regs.range[ch], regs.cpl[ch], 0, delay_ms, NULL);
	}
	return fails != 0;
}

#define CAL_FILE	SD_MOUNT "/cal93.bin"
#define CAL_FILE_937	SD_MOUNT "/cal9374.bin"	/* 9350/9370/9380: m937x_cal_pack() */
#define CAL_FILE_584	SD_MOUNT "/cal584.bin"	/* LC584: lc584_cal_pack() */


/* the calibration in use as its file has it: name, version (the LC584's), last 32 bits (the checksum), date; NULL: none */
static struct {
	const char *file;
	unsigned version;
	uint32_t sum;
	time_t date;
} cal_used;

static void cal_note(const char *name, const uint8_t *img, int n)
{
	struct stat st;

	cal_used.date = stat(name, &st) == 0 ? st.st_mtime : 0;
	cal_used.file = strrchr(name, '/') + 1;
	cal_used.version = mi.family == FAMILY_LC584 ? img[4] : 0;
	cal_used.sum = (uint32_t)img[n - 4] << 24 | (uint32_t)img[n - 3] << 16 | (uint32_t)img[n - 2] << 8 | img[n - 1];
}

/* the calibrations (tcal, vcal) to or from the µSD card */
static int cal_file(bool save, bool quiet)
{
	static uint8_t img[M93_CAL_IMAGE_MAX];
	bool lc = mi.family == FAMILY_LC584;
	const char *name = lc ? CAL_FILE_584 : is937x() ? CAL_FILE_937 : CAL_FILE;
	FILE *f;
	int n, rv;

	if (sd_mount() != 0)
		return -1;
	if (save) {
		n = lc ? lc584_cal_pack(&lregs, img, sizeof(img)) : is937x() ? m937x_cal_pack(&regs, img, sizeof(img)) :
		    m93xx_cal_pack(&regs, img, sizeof(img));
		f = fopen(name, "wb");
		rv = n > 0 && f != NULL && fwrite(img, 1, (size_t)n, f) == (size_t)n ? 0 : -1;
		if (f != NULL && fclose(f) != 0)
			rv = -1;
		if (rv == 0 && sd_flush() != 0)
			rv = -1;
		if (rv == 0)
			cal_note(name, img, n);
		printf("calibration %s %s (%d bytes)\n", rv == 0 ? "saved to" : "NOT saved to", name, n);
		return rv;
	}
	f = fopen(name, "rb");
	if (f == NULL) {
		if (!quiet)
			printf("%s: %s\n", name, strerror(errno));
		return -1;
	}
	n = (int)fread(img, 1, sizeof(img), f);
	fclose(f);
	rv = lc ? lc584_cal_unpack(&lregs, img, n > 0 ? (unsigned)n : 0) :
	    is937x() ? m937x_cal_unpack(&regs, img, n > 0 ? (unsigned)n : 0) :
	    m93xx_cal_unpack(&regs, img, n > 0 ? (unsigned)n : 0);
	if (rv == 0)
		cal_note(name, img, n);
	printf("calibration %s %s\n", rv == 0 ? "loaded from" : "NOT loaded (wrong or damaged file):", name);
	return rv;
}

static void cal_show(void)
{
	static const char *const name[] = { "2m", "5m", "10m", "20m", "50m", "100m", "200m", "500m", "1", "2", "5" };
	const struct m93xx_vcal *v;
	const struct lc584_vcal *l;
	const struct m93xx_tcal *t;
	int ch, i, inv;

	for (ch = 0; mi.family == FAMILY_LC584 && ch < 4; ch++) {
		printf("ch%d (gain/zero, offset codes per div):", ch + 1);
		for (i = 0; i < LC584_RANGES; i++) {
			l = &lregs.vcal[ch][i];
			if (l->valid)
				printf("%s %s %04x/%04x %.2f", i % 4 == 0 ? "\n   " : "", name[i], l->gain, l->zero,
				    (double)l->per_div);
			else
				printf("%s %s -", i % 4 == 0 ? "\n   " : "", name[i]);
		}
		printf("\n");
	}
	for (ch = 0; mi.family == FAMILY_LC584 && ch < 4; ch++) {
		printf("record %d ADC trims (gain/offset a..d):", ch + 1);
		for (i = 0; i < 4 && lregs.trim[ch].valid; i++)
			printf(" %03x/%03x", lregs.trim[ch].gain[i], lregs.trim[ch].offset[i]);
		printf("%s\n", lregs.trim[ch].valid ? "" : " mid-scale");
	}
	for (ch = 0; mi.family != FAMILY_LC584 && ch < 4; ch++) {
		printf("ch%d vcal:", ch + 1);
		for (i = 0; i <= M93_RANGE_MAX - M93_RANGE_MIN; i++) {
			v = &regs.vcal[ch][i];
			if (v->valid && is937x())
				printf(" %s G%d %04x/%04x", name[i], regs.vcal_g937[ch][i], v->gain, v->zero);
			else if (v->valid)
				printf(" %s %04x/%04x", name[i], v->gain, v->zero);
			else
				printf(" %s -", name[i]);
		}
		if (is937x()) {
			printf("\n");
			continue;
		}
		printf("\n    tcal:");
		for (inv = 0; inv < 2; inv++) {
			t = &regs.tcal[ch][inv];
			if (t->valid)
				printf(" %s rise %.0f fall %.0f slope %.2f;", inv ? "inverting" : "normal", (double)t->rise,
				    (double)t->fall, (double)t->slope);
			else
				printf(" %s -;", inv ? "inverting" : "normal");
		}
		printf("\n");
	}
}

/* cal [show|save|load] */
static int cmd_cal(int argc, char **argv)
{
	if (argc == 1 || strcmp(argv[1], "show") == 0) {
		cal_show();
		return 0;
	}
	if (strcmp(argv[1], "save") == 0)
		return cal_file(true, false) != 0;
	if (strcmp(argv[1], "load") == 0)
		return cal_file(false, false) != 0;
	printf("usage: cal [show|save|load] (%s, init9304 / %s, init9374 / %s, lc584 init load them)\n", CAL_FILE,
	    CAL_FILE_937, CAL_FILE_584);
	return 1;
}

static struct display disp;

/* disp [<mode>|edid|status|pattern]: the BBB HDMI output (TDA19988), e.g. to an RTD2556 eDP board */
static int cmd_disp(int argc, char **argv)
{
	uint32_t st;
	size_t i;
	int rv;

	if (argc == 1) {
		printf("display %s", disp.mode != NULL ? disp.mode->name : "off");
		if (disp.mode != NULL)
			printf(", pixel clock %lu kHz, TDA19988 %04x", (unsigned long)disp.pclk_khz, disp.tda_version);
		printf("\nmodes:");
		for (i = 0; i < display_mode_count; i++)
			printf(" %s", display_modes[i].name);
		printf("\n");
		return 0;
	}
	if (strcmp(argv[1], "edid") == 0) {
		display_print_edid();
		return 0;
	}
	if (strcmp(argv[1], "status") == 0) {
		if (disp.mode == NULL) {	/* the LCDC registers abort with its clock off */
			printf("display off\n");
			return 0;
		}
		st = display_lcdc_status();
		printf("LCDC IRQSTATUS_RAW %03lx:%s%s%s%s\n", (unsigned long)st,
		    st & (1u << 0) ? " frame-done" : "", st & (1u << 2) ? " SYNC-LOST" : "",
		    st & (1u << 5) ? " FIFO-UNDERFLOW" : "", st & (3u << 8) ? " eof" : "");
		return 0;
	}
	if (strcmp(argv[1], "rotate") == 0) {
		if (argc == 3 && (strcmp(argv[2], "0") == 0 || strcmp(argv[2], "180") == 0))
			disp.rot180 = argv[2][0] == '1';
		else if (argc != 2) {
			printf("usage: disp rotate [0|180]\n");
			return 1;
		}
		printf("rotation %d\n", disp.rot180 ? 180 : 0);
		if (argc == 3 && disp.mode != NULL)
			display_test_pattern(&disp);
		return 0;
	}
	if (strcmp(argv[1], "pattern") == 0) {
		if (disp.mode == NULL) {
			printf("display off: disp <mode> first\n");
			return 1;
		}
		display_test_pattern(&disp);
		return 0;
	}
	for (i = 0; i < display_mode_count && strncmp(argv[1], display_modes[i].name, strlen(argv[1])) != 0; i++)
		;
	if (i == display_mode_count) {
		printf("usage: disp [<mode, e.g. 1024x768>|edid|status|pattern|rotate [0|180]]\n");
		return 1;
	}
	rv = display_init(&disp, &display_modes[i]);
	if (rv != 0) {
		printf("display %s: failed (%d)\n", display_modes[i].name, rv);
		return 1;
	}
	display_test_pattern(&disp);
	printf("display %s: pixel clock %lu kHz (want %lu), TDA19988 %04x\n", disp.mode->name,
	    (unsigned long)disp.pclk_khz, (unsigned long)disp.mode->pclk_khz, disp.tda_version);
	return 0;
}

/* 6.7.0 power-on init up to the front ends (docs/18 parts 1-4), then the power-on beep (c0478, 100 ms) */
static int cmd_init9304(int argc, char **argv)
{
	int rv;

	(void)argc;
	(void)argv;
	if (!need_bus())
		return 1;
	/* a known state: _RESET clears the front-end, trigger and TV/EXT registers (inputs disconnected) */
	bus_acq_reset(&bus, true);
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(10));
	bus_acq_reset(&bus, false);
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(50));
	regs.allow_50ohm = false;
	rv = m93xx_init(&bus, &mi, &regs, log_printf, NULL);
	if (rv == -EIO || rv == 0) {
		memset(&ovl, 0, sizeof(ovl));
		ovl_on = true;
		printf("overload watch on (ovl)\n");
		buzzer(true);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(100));
		buzzer(false);
	}
	printf("init9304: %s\n", rv == 0 ? "done" : rv == -EIO ? "done, with failed steps" : "no 9304 main board");
	if (rv == 0 || rv == -EIO)
		cal_file(false, true);		/* the saved calibrations, if any (cal save) */
	return rv != 0;
}

/* docs/19: 9350/9370/9380 setup for an acquisition (m937x_init) */
static int cmd_init9374(int argc, char **argv)
{
	int rv;

	(void)argc;
	(void)argv;
	if (!need_bus())
		return 1;
	bus_acq_reset(&bus, true);
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(10));
	bus_acq_reset(&bus, false);
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(50));
	regs.allow_50ohm = false;
	rv = m937x_init(&bus, &mi, &regs, delay_ms, NULL, log_printf, NULL);
	printf("init9374: %s\n", rv == 0 ? "done" : rv == -EIO ? "done, with failed steps" : "no 937x main board");
	if (rv == 0 || rv == -EIO)
		cal_file(false, true);		/* the saved calibration, if any (vcal9374, cal save) */
	return rv != 0 && rv != -EIO;
}

/* record length */
static int cmd_rec(int argc, char **argv)
{
	if (!need_bus())
		return 1;
	if (argc > 1)
		acq_gen++;	/* a new geometry: running waits and the last record are void */
	if (argc > 1 && m93xx_record(&bus, &regs, (uint32_t)strtoul(argv[1], NULL, 10)) != 0) {
		printf("usage: rec [points: 16..%u, a multiple of 16, decimal]\n", (unsigned)M93X_REC_MAX(&regs));
		return 1;
	}
	printf("record %lu points, ring %lu words (MTB +0x04 = %lu)\n", (unsigned long)regs.rec,
	    (unsigned long)m93xx_ring_words(&regs), (unsigned long)regs.rec / 16 + 1);
	return 0;
}

/* MTB411 sample period */
static int cmd_tb(int argc, char **argv)
{
	if (!need_bus())
		return 1;
	if (argc > 1)
		acq_gen++;
	if (argc > 1 && m93xx_timebase(&bus, &regs, (uint32_t)strtoul(argv[1], NULL, 10)) != 0) {
		printf("BERR\n");
		return 1;
	}
	printf("FD %lu: %.3f us/sample, ring of %u samples = %.3f ms\n", (unsigned long)regs.fd,
	    (double)m93xx_sample_ns(&regs) * 1e-3, (unsigned)m93xx_ring_words(&regs), (double)m93xx_acq_fill_ns(&regs) * 1e-6);
	return 0;
}

/* tb9374 [period: 4n, 250n, 3u, 1m]: 937x sample period through _TRIB and the MTB411 FD (m937x_timebase) */
static int cmd_tb9374(int argc, char **argv)
{
	double v;
	char *end;
	int rv;

	if (!need_bus())
		return 1;
	if (!is937x()) {
		printf("tb9374: no 937x main board identified (init9374)\n");
		return 1;
	}
	if (argc > 1) {
		acq_gen++;
		v = strtod(argv[1], &end);
		v *= *end == 'n' ? 1 : *end == 'u' ? 1e3 : *end == 'm' ? 1e6 : *end == 's' ? 1e9 : 0;
		rv = v >= 1 && v < 4e9 ? m937x_timebase(&bus, &regs, (uint32_t)lround(v), delay_ms, NULL) : -EINVAL;
		if (rv != 0) {
			printf("usage: tb9374 <sample period: 4n 5n 10n 20n 25n 40n 50n 100n .. 3u 1m> (error %d: %s)\n", rv,
			    rv == -EINVAL ? "no _TRIB/FD setting gives it" : "bus");
			return 1;
		}
	}
	printf("_TRIB %04x%s, FD %lu: %.3f ns/sample, ring of %u samples = %.3f ms\n", regs.trib,
	    (regs.trib & TRIB_DISFD) ? " (DISFD)" : "", (unsigned long)regs.fd, (double)m93xx_sample_ns(&regs),
	    (unsigned)m93xx_ring_words(&regs), (double)m93xx_acq_fill_ns(&regs) * 1e-6);
	return 0;
}

/* MTB411 registers with the fixed-time read (normal reads give ff on the 9304, docs/16 §3.3a) */
static int cmd_mtb(int argc, char **argv)
{
	uint8_t buf[MTB_LEN];
	unsigned off, n, i;

	if (!need_bus())
		return 1;
	off = argc > 1 ? hex(argv[1]) : 0;
	n = argc > 2 ? hex(argv[2]) : MTB_LEN - off;
	if (off >= MTB_LEN || m93xx_mtb_read(&bus, off, buf, n) != 0) {
		printf("usage: mtb [off [n]], off + n <= %x\n", MTB_LEN);
		return 1;
	}
	for (i = 0; i < n; i++) {
		if (i % 16 == 0)
			printf("%s%08x:", i ? "\n" : "", (unsigned)(M93_MTB + off + i));
		printf(" %02x", buf[i]);
	}
	printf("\n");
	return 0;
}

/*
 * The record in the buffer memory, in ADC counts. The four ADCs of a channel take turns, so the mean is also
 * given for every fourth sample; which ADC comes first depends on where the record starts.
 */
static int lc584_print(const struct lc584_acq_info *ai, uint32_t n, bool dump)
{
	static uint16_t buf[256];
	double sum[4];
	uint32_t k, i, cnt;
	int ch, v, lo, hi;

	for (ch = 0; ch < 4; ch++) {
		sum[0] = sum[1] = sum[2] = sum[3] = 0;
		lo = 127;
		hi = -128;
		if (dump)
			printf("ch%d:", ch + 1);
		for (k = 0; k < n; k += cnt) {
			cnt = n - k < 256 ? n - k : 256;
			if (lc584_buf_read(&bus, ch, k, buf, cnt) != 0) {
				printf("ch%d: BERR\n", ch + 1);
				return 1;
			}
			for (i = 0; i < cnt; i++) {
				v = (int8_t)(buf[i] >> 8);
				sum[(k + i) % 4] += v;
				lo = v < lo ? v : lo;
				hi = v > hi ? v : hi;
				if (dump && k + i < 32)
					printf(" %d", v);
			}
		}
		if (dump)
			printf("\n");
		printf("ch%d: %d..%d (MNX427 %d..%d), mean %.2f, every fourth %.2f %.2f %.2f %.2f\n", ch + 1, lo, hi,
		    ai->min[ch], ai->max[ch], (sum[0] + sum[1] + sum[2] + sum[3]) / n, sum[0] / ((n + 3) / 4),
		    sum[1] / ((n + 2) / 4), sum[2] / ((n + 1) / 4), sum[3] / (n / 4));
	}
	return 0;
}

static void lc584_fe_print(void)
{
	int k;

	for (k = 0; k < 4; k++)
		printf("front end %d (record ch%d): %06x%s\n", k, LC584_FE_REC(k) + 1, (unsigned)lregs.fe[k],
		    lregs.fe[k] & LFE_CLAMP ? ", clamped" : "");
	printf("calibrator latch: %02x\n", lregs.calosc);
}

/* a code from the command line; one that is too long stays out of range */
static uint16_t code16(uint32_t v)
{
	return v > 0xffff ? 0xffff : (uint16_t)v;
}

/*
 * Front ends, trims and calibrator (docs/12 §11.4), codes in hex. A front-end frame is counted 0..3 as on the bus,
 * a digitizer as the record channel it fills. -EINVAL for a line that is not one of these or is out of range.
 */
static int lc584_set(int argc, char **argv)
{
	static const uint32_t dacs[3] = { LC584_SER_DAC(0), LC584_SER_DAC(2), LC584_SER_DAC_E };
	const char *what = argv[1];
	uint16_t gain[4], offset[4];
	uint32_t v[9] = { 0 };
	char *end;
	int i, k, rv;

	for (i = 2; i < argc && i < 11; i++)
		v[i - 2] = hex(argv[i]);
	k = v[0] < 4 ? (int)v[0] : -1;
	if (strcmp(what, "cal") == 0 && argc == 3) {
		if (strcmp(argv[2], "off") == 0) {
			v[0] = 0;
		} else {
			v[0] = (uint32_t)strtoul(argv[2], &end, 10);
			if (*end != 0 || v[0] == 0)
				return -EINVAL;
		}
		rv = lc584_cal(&bus, &lregs, v[0], delay_ms, NULL);
		if (rv == 0 && v[0] != 0)
			printf("cal: %u Hz, tuning word %08x\n", (unsigned)v[0], (unsigned)lc584_nco_word(v[0]));
		return rv;
	}
	if (strcmp(what, "calosc") == 0 && argc == 3 && v[0] <= 0xff)
		return lc584_calosc(&bus, &lregs, (uint8_t)v[0]);
	if (strcmp(what, "fe") == 0 && argc == 4 && k >= 0) {
		if (strcmp(argv[3], "normal") == 0) {
			v[1] = LFE_NORMAL(k);
		} else if (strcmp(argv[3], "cal") == 0) {
			v[1] = LFE_CAL(k);
		} else {
			/* a word switches relays: nothing that is not a number */
			v[1] = (uint32_t)strtoul(argv[3], &end, 16);
			if (*end != 0 || end == argv[3])
				return -EINVAL;
		}
		zc.raw |= (uint8_t)(1u << k);
		return lc584_fe_set(&bus, &lregs, k, v[1], delay_ms, NULL);
	}
	if ((strcmp(what, "gain") == 0 || strcmp(what, "offset") == 0) && argc == 4 && k >= 0 && k < 4) {
		zc.raw |= (uint8_t)(1u << k);
		return lc584_dac(&bus, LC584_SER_DAC(k), what[0] == 'g' ? LDAC_GAIN(k) : LDAC_OFFSET(k), code16(v[1]));
	}
	if (strcmp(what, "dac") == 0 && argc == 5 && v[0] < 3)
		return lc584_dac(&bus, dacs[v[0]], v[1], code16(v[2]));
	if (strcmp(what, "trim") == 0 && (argc == 5 || argc == 11)) {
		struct lc584_trim *t = v[0] >= 1 && v[0] <= 4 ? &lregs.trim[v[0] - 1] : NULL;
		int rv;

		for (i = 0; i < 4; i++) {
			gain[i] = code16(v[argc == 5 ? 1 : 1 + 2 * i]);
			offset[i] = code16(v[argc == 5 ? 2 : 2 + 2 * i]);
		}
		rv = lc584_di_trim(&bus, (int)v[0] - 1, gain, offset);
		if (rv == 0 && t != NULL) {		/* what cal save keeps */
			memcpy(t->gain, gain, sizeof(gain));
			memcpy(t->offset, offset, sizeof(offset));
			t->valid = true;
		}
		return rv;
	}
	if (strcmp(what, "delay") == 0 && argc == 5 && v[1] < 4 && v[2] <= 0xff)
		return lc584_di_delay(&bus, (int)v[0] - 1, (int)v[1], (uint8_t)v[2]);
	return -EINVAL;
}

/*
 * The LC584 on the wave port (wave_frame_lc584): the record at the hardware rate, with the hardware trigger or, after
 * trig584 hw off, the software one: each try is then a forced acquisition of the record and up to as many samples again,
 * in which lc584_edge() looks for the edge.
 */
#define L584_SEARCH_MIN	1024u		/* samples the trigger may move in, at least */
#define L584_HYST	4.0f		/* counts: an eighth of a division */
#define L584_WAIT_MS	1u		/* arm to stop, besides the time the ring takes to fill */
#define L584_DEPHASE_US	1000u		/* a try stops 0 to this much after a tick (l584_delay) */
/* samples a record may take before the rate drops below 100 MS/s: an LC584 set to a 10 k record (docs/04 §3.1) */
#define L584_REC_TARGET	10000u

static struct {
	uint32_t rec;		/* record in samples of the hardware rate (tb584) */
	int64_t post;		/* samples from the trigger to the record (post-trigger delay), 0 = none */
	unsigned ris;		/* RIS: steps to a sample of 500 ps, rec and post count these; 0 = off */
	int src;		/* trigger source: front end 0..3 (BNC 1..4), and with hw LC584_SRC_EXT, LC584_SRC_LINE */
	bool falling;
	float level;		/* counts, EXT: volts x LC584_COUNTS_PER_DIV; the lower level of a runt or slew */
	float upper;		/* and its upper one */
	float window;		/* the edge trigger's window, this far on both sides of the level; 0 = none, a slope */
	bool hw;		/* the hardware trigger (docs/12 §11.23); else lc584_edge() */
	uint8_t cpl;		/* its coupling, enum lc584_tcpl */
	bool stride;		/* decimated reads with lc584_rec_read()'s stride (docs/12 §11.18) */
	bool std_tried;		/* the delay lines' curves asked for since the init */
} l584 = { .rec = 1072, .upper = 2 * LC584_COUNTS_PER_DIV, .cpl = LTC_DC, .stride = true };
static unsigned l584_cross_bad;		/* frames whose level crossings failed (wave_cross_find) */
static int8_t l584_src[100000];
static int l584_trig_apply(void);

/* the edge trigger's slope as wave_hdr.trig_slope has it */
static uint8_t l584_slope(void)
{
	return l584.window > 0 && l584.hw && lregs.smart.type == LSM_EDGE ? WAVE_SLOPE_WINDOW : l584.falling;
}

/* the trigger part of a frame header; src: the source the frame was taken with */
static void l584_trig_hdr(struct wave_hdr *h, int src)
{
	h->trig_src = (uint8_t)(src + 1);
	h->trig_slope = l584_slope();
	h->trig_level_div = src < 4 ? l584.level / LC584_COUNTS_PER_DIV : NAN;
}

static void l584_delay(void *ctx, unsigned ms);

/*
 * Roll on the wave port (WAVE_REQ_ROLL, docs/12 §11.22): a free-running acquisition with the MAM424s' roll bits
 * on (§11.21). roll_task takes the blocks of the four channels every tick and keeps every decim-th sample in a
 * ring per channel; a request gets the points after the one it names. One block more waits in the MAMs; a block
 * not read before the one after it is lost (counted from the time between reads). cmd_lock around all of it.
 */
#define L584_ROLL_RING		8192u		/* points a channel, a power of 2 */
#define L584_ROLL_IDLE_MS	1500u		/* no roll request for this long: stop */
#define L584_ROLL_WAIT_MS	200u		/* a request waits for new points this long at most */
#define L584_ROLL_MIN_PS	50000000u	/* 50 us a sample: a block every 3.2 ms, read each 1 ms tick */
#define L584_ROLL_STALE		8u		/* the first block's first reads (9.3.0 drops them) */
static struct {
	bool on;
	uint32_t decim, phase;
	volatile uint32_t wr;		/* points written, never reset: a request names a point by it */
	unsigned stale;
	uint64_t block_ns, last_req_ns, last_read_ns;
	uint32_t blocks, lost, starts;
	int8_t ring[4][L584_ROLL_RING];
} l584r;
static uint16_t l584r_blk[4][LC584_MAM_BLOCK];

/* the roll bits off, the acquisition stopped */
static void l584_roll_halt(struct lc584_acq_info *ai)
{
	lc584_roll_off(&bus);
	lc584_acq_stop(&bus, &lregs, ai);
}

/*
 * Sequence on the wave port (WAVE_REQ_SEQ, docs/12 §11.25): seq_task takes each segment as it ends and starts the
 * next, woken by the MTB411's _ITMB (the tick is for a record whose end gives no edge). cmd_lock for each segment.
 */
#define L584_SEQ_IDLE_MS	1500u		/* no request for this long while it runs: stop */
#define L584_SEQ_SPIN_NS	50000u		/* polls for the next segment's end before it sleeps */
#define L584_SEQ_BURST		64u		/* segments without giving the lock away */
#define L584_EV_ITMB		RTEMS_EVENT_20	/* to the task in l584_hw_wait() */
static struct {
	unsigned count;			/* seq584: segments, 0 = off */
	uint32_t auto_ms;		/* AUTO: ends it when no trigger comes for this long */
	enum { SEQ_NONE, SEQ_RUN, SEQ_DONE } state;
	unsigned done, gen, id;		/* id counts the sequences */
	bool sent, autom, irq_ok;
	uint32_t n, decim;		/* a segment's samples, samples a point */
	unsigned points, pct;
	uint64_t arm_ns, req_ns;
	uint64_t rec_ns;		/* when the present segment was first seen triggered, 0 = not yet */
	uint64_t end_ns;		/* lc584_acq_complete()'s */
	volatile uint64_t irq_ns;	/* the last _ITMB edge */
	uint32_t irqs, dead_max;
	uint64_t dead_sum;
	rtems_id task;
	volatile rtems_id waiter;	/* in l584_hw_wait() */
	uint64_t t_ns[LC584_SEQ_MAX];	/* uptime at the segment's end */
	struct lc584_acq_info info[LC584_SEQ_MAX];
} l584s = { .auto_ms = 1000 };

/* no sequence or roll, and no segments that somebody may still ask for */
static bool l584_acq_free(void)
{
	return l584s.state == SEQ_NONE && !l584r.on;
}

static bool l584_seq_runs(void)
{
	return l584s.state == SEQ_RUN;
}

/* a roll or a sequence ends: before every other acquisition, buffer read and time base change */
static void l584_bg_stop(void)
{
	struct lc584_acq_info ai;

	if (l584s.state == SEQ_RUN)
		lc584_acq_stop(&bus, &lregs, &ai);
	l584s.state = SEQ_NONE;
	if (l584r.on) {
		l584r.on = false;
		l584_roll_halt(&ai);
	}
}

static int l584_roll_start(uint32_t decim)
{
	l584_bg_stop();
	if (l584.ris != 0)
		return -ERANGE;
	/* roll reads each input from its own digitizer */
	if (lc584_period_ps(&lregs) < L584_ROLL_MIN_PS || decim == 0 || lregs.comb != 1)
		return -ERANGE;
	/* a trigger would end the acquisition: wave_frame_lc584() connects it again */
	if (lregs.trig.on && lc584_trig_off(&bus, &lregs, delay_ms, NULL) != 0)
		return -EIO;
	l584_zero_before();
	if (lc584_acq_arm(&bus, &lregs, L584_REC_TARGET) != 0 || lc584_roll_on(&bus) != 0) {
		struct lc584_acq_info ai;

		l584_roll_halt(&ai);
		return -EIO;
	}
	l584r.decim = decim;
	l584r.phase = 0;
	l584r.stale = L584_ROLL_STALE;
	l584r.block_ns = lc584_period_ps(&lregs) * LC584_MAM_BLOCK / 1000u;
	l584r.last_read_ns = rtems_clock_get_uptime_nanoseconds();
	l584r.blocks = l584r.lost = 0;
	l584r.starts++;
	l584r.on = true;
	return 0;
}

/* the waiting blocks: at most two (the one flagged and the one more the MAMs hold) */
static void l584_roll_poll(void)
{
	uint64_t now, gap;
	unsigned k, ch, i;
	uint8_t st;

	for (k = 0; k < 2; k++) {
		if (lc584_roll_st(&bus, 0, &st) != 0 || !(st & MAM_ST_BLOCK))
			return;
		now = rtems_clock_get_uptime_nanoseconds();
		gap = now - l584r.last_read_ns;
		if (k == 0 && gap > 3 * l584r.block_ns)
			l584r.lost += (uint32_t)(gap / l584r.block_ns - 2);
		l584r.last_read_ns = now;
		if (lc584_roll_ack(&bus, 0, st) != 0)
			return;
		for (ch = 0; ch < 4; ch++)
			if (lc584_roll_read(&bus, (int)ch, l584r_blk[ch], LC584_MAM_BLOCK, false) != 0)
				return;
		l584r.blocks++;
		for (i = 0; i < LC584_MAM_BLOCK; i++) {
			if (l584r.stale != 0) {
				l584r.stale--;
				continue;
			}
			if (l584r.phase == 0) {
				const uint32_t w = l584r.wr % L584_ROLL_RING;

				for (ch = 0; ch < 4; ch++)
					l584r.ring[ch][w] = (int8_t)(l584r_blk[ch][i] >> 8);
				l584r.wr++;
			}
			l584r.phase = l584r.phase + 1 < l584r.decim ? l584r.phase + 1 : 0;
		}
	}
}

static rtems_task roll_task(rtems_task_argument arg)
{
	(void)arg;
	for (;;) {
		rtems_task_wake_after(1);
		if (!l584r.on)
			continue;
		rtems_recursive_mutex_lock(&cmd_lock);	/* (and on again under it) */
		if (l584r.on) {
			if (rtems_clock_get_uptime_nanoseconds() - l584r.last_req_ns > L584_ROLL_IDLE_MS * 1000000ull)
				l584_bg_stop();
			else
				l584_roll_poll();
		}
		rtems_recursive_mutex_unlock(&cmd_lock);
	}
}

/* lc584 rec: a decimated read both ways, compared, with the time each took */
static int lc584_rec_check(int ch, uint32_t first, unsigned n, unsigned decim)
{
	static int8_t b[WAVE_POINTS_MAX];
	uint64_t t0, t1, t2;
	unsigned i, same = 0;

	if (ch < 0 || ch > 3 || n == 0 || n > WAVE_POINTS_MAX || decim == 0) {
		printf("rec: <ch 1..4> <first> <points 1..%u> <decim> (decimal)\n", WAVE_POINTS_MAX);
		return 1;
	}
	t0 = rtems_clock_get_uptime_nanoseconds();
	if (lc584_rec_read(&bus, ch, first, l584_src, n, decim, false) != 0)
		return printf("rec: BERR or out of range\n"), 1;
	t1 = rtems_clock_get_uptime_nanoseconds();
	if (lc584_rec_read(&bus, ch, first, b, n, decim, true) != 0)
		return printf("rec: BERR or out of range\n"), 1;
	t2 = rtems_clock_get_uptime_nanoseconds();
	for (i = 0; i < n; i++)
		same += l584_src[i] == b[i];
	printf("blocks %llu us, stride %llu us; %u of %u points agree; first points:",
	    (unsigned long long)(t1 - t0) / 1000, (unsigned long long)(t2 - t1) / 1000, same, n);
	for (i = 0; i < n && i < 16; i++)
		printf(" %d/%d", l584_src[i], b[i]);
	printf("\n");
	return same != n;
}

/*
 * lc584 seam: a 2 M ring at 1 MS/s without a trigger, chips a and b of channel D, path d read round the two places
 * where the recording goes from one to the other (1.05 s and 2.10 s after the start). Every change of either status is
 * printed with the counters before and after it. It shows what a stop on such a block reads (stop_block()).
 */
static int l584_seam(void)
{
	static struct { uint32_t us; uint8_t st[2]; uint16_t ea[2]; } log[24];
	const uint32_t div = lregs.div_n;
	struct lc584_acq_info ai;
	uint64_t t0, now, t_end;
	unsigned n = 0, k, i, pass;
	uint8_t hi, lo;
	int rv = 0;

	if (!lc584_ready || lc584_acq_max(&lregs) != LC584_ACQ_MAX) {
		printf("lc584 seam: after lc584 init, with four inputs and 256K MAM424s\n");
		return 1;
	}
	l584_bg_stop();
	lc584_rate_set(&lregs, lregs.s2edge ? 4000 : 2000);
	rv = lc584_acq_arm(&bus, &lregs, LC584_ACQ_MAX);
	t0 = rtems_clock_get_uptime_nanoseconds();
	for (pass = 1; rv == 0 && pass <= 2; pass++) {
		/* 16384 blocks of 64 us; the ring's second part ends lregs.seglen blocks after the start */
		const uint64_t at = (pass == 1 ? LC584_MAM_CHIP : lregs.seglen) * 64000ull;
		unsigned first = n;

		while (rtems_clock_get_uptime_nanoseconds() - t0 < at - 12000000u)
			rtems_task_wake_after(1);
		t_end = at + 3000000u;
		do {
			typeof(log[0]) s;

			now = rtems_clock_get_uptime_nanoseconds() - t0;
			s.us = (uint32_t)(now / 1000u);
			for (k = 0; k < 2; k++) {
				const uint32_t mam = LC584_MAM(3, 3, k);

				rv |= bus_read8(&bus, mam + MAM_SR, &s.st[k]);
				rv |= bus_read8(&bus, mam + MAM_EA, &hi) | bus_read8(&bus, mam + MAM_EA + 1, &lo);
				s.ea[k] = (uint16_t)(hi << 8 | lo);
			}
			/* every status change, and the counters of the blocks next to it */
			if (n < 24 && (n == first || s.st[0] != log[n - 1].st[0] || s.st[1] != log[n - 1].st[1] ||
			    (s.ea[0] <= 2 && s.ea[0] != log[n - 1].ea[0]) || (s.ea[1] <= 2 && s.ea[1] != log[n - 1].ea[1])))
				log[n++] = s;
		} while (rv == 0 && now < t_end);
	}
	lc584_acq_stop(&bus, &lregs, &ai);
	lregs.div_n = div;
	for (i = 0; i < n; i++)
		printf("%8u us: a st %02x ea %04x   b st %02x ea %04x\n", (unsigned)log[i].us, log[i].st[0], log[i].ea[0],
		    log[i].st[1], log[i].ea[1]);
	printf("lc584 seam: %s, ring %u blocks\n", rv == 0 ? "done" : "BERR", lregs.seglen);
	return rv != 0;
}

/* lc584_init(), and what the wave port and the card add to it; log NULL: only what went wrong. Its result. */
static int l584_init(model_log_fn log)
{
	/* the MAM type shows after _RESET only: a second init keeps what the first one read */
	const uint8_t mam_st = lregs.mam_st;
	int ch, rv;

	l584_bg_stop();
	/* init writes the front-end frames as after _RESET: a clamped one goes back in three frames first */
	for (ch = 0; lc584_ready && ch < 4; ch++)
		if (lregs.fe[ch] & LFE_CLAMP)
			lc584_fe_set(&bus, &lregs, ch, LFE_NORMAL(ch), delay_ms, NULL);
	rv = lc584_init(&bus, &mi, &lregs, delay_ms, NULL, log, NULL);
	lregs.mam_st |= mam_st & MAM_ST_256K;
	lc584_ready = rv == 0 || rv == -EIO;
	if (log != NULL || rv != 0)
		printf("lc584 init: %s\n", rv == 0 ? "done" : rv == -EIO ? "done, with failed steps" :
		    "no LC584 acquisition board");
	zc.raw = 0;
	memset(zc.plan, 0, sizeof(zc.plan));
	memset(pb, 0, sizeof(pb));	/* the probes again, by the next scan */
	l584.rec = 1072;		/* lc584_init: 100 MS/s */
	l584.ris = 0;
	l584.std_tried = false;
	l584.post = 0;
	memset(lregs.trim, 0, sizeof(lregs.trim));	/* and the trims mid-scale */
	if (lc584_ready && cal_file(false, true) == 0 && lc584_trims_apply(&bus, &lregs) != 0)
		printf("lc584 init: an ADC trim of the file is out of range\n");
	l584.hw = lc584_ready && l584_trig_apply() == 0;	/* init leaves no trigger set */
	if (lc584_ready && !l584.hw)
		printf("lc584 init: the hardware trigger failed, software trigger\n");
	return rv;
}

/*
 * LC584 9614-3 board (docs/12 §11.2):
 *   lc584 init			set-up of docs/04 §6: chips idle, 4 channels, front ends 1 Mohm DC
 *   lc584 seam	the MAM registers where the ring changes chips
 *   lc584 acq [n] [dump]	n samples per channel at the tb584 rate, stopped by hand after 30 ms (decimal)
 *   lc584 buf <ch 1..4> [first word] [n words], hex
 *   lc584 rec <ch 1..4> <first> <points> <decim>	the record decimated, by blocks and with stride (decimal)
 *   lc584 cal <Hz>|off		the calibration square wave into all four channels (decimal, up to 31250000)
 *   lc584 fe [...]		front-end frames, and the other lines of lc584_set()
 */
static int cmd_lc584(int argc, char **argv)
{
	static uint16_t buf[256];
	struct lc584_acq_info ai;
	uint32_t first;
	unsigned n, i;
	int ch, rv;

	if (!need_bus())
		return 1;
	if (argc == 2 && strcmp(argv[1], "init") == 0)
		return l584_init(log_printf) != 0;
	if (argc == 2 && strcmp(argv[1], "seam") == 0)
		return l584_seam();
	if (argc >= 2 && strcmp(argv[1], "acq") == 0) {
		n = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 10000;
		if (!lc584_ready || n < LC584_ACQ_MIN || n > lc584_acq_max(&lregs)) {
			printf("acq: after lc584 init; n %u..%u\n", LC584_ACQ_MIN, LC584_ACQ_MAX);
			return 1;
		}
		l584_bg_stop();
		rv = lc584_acq(&bus, &lregs, n, 0, delay_ms, NULL, &ai);
		if (rv != 0) {
			printf("acq: %s\n", rv == -ERANGE ? "stop block outside the ring" :
			    rv == -ETIMEDOUT ? "the MTC428 stays busy" : "BERR");
			return 1;
		}
		printf("%u samples of %.2f ns, trigger point at %u: MTB411 %02x, ring %u blocks, stop %u, read from "
		    "%u, skip %u\n", n, lc584_period_ps(&lregs) / 1000.0, (unsigned)(lregs.delay * lregs.comb), ai.mtb_st,
		    lregs.seglen, ai.stop, ai.rs, ai.skip);
		return lc584_print(&ai, n, argc > 3 && strcmp(argv[3], "dump") == 0);
	}
	if (argc == 6 && strcmp(argv[1], "rec") == 0) {
		l584_bg_stop();
		return lc584_rec_check((int)strtol(argv[2], NULL, 10) - 1, (uint32_t)strtoul(argv[3], NULL, 10),
		    (unsigned)strtoul(argv[4], NULL, 10), (unsigned)strtoul(argv[5], NULL, 10));
	}
	if (argc >= 3 && strcmp(argv[1], "buf") == 0) {
		l584_bg_stop();
		ch = (int)hex(argv[2]) - 1;
		first = argc > 3 ? hex(argv[3]) : 0;
		n = argc > 4 ? hex(argv[4]) : 0x20;
		if (n == 0 || n > sizeof(buf) / sizeof(buf[0]) || lc584_buf_read(&bus, ch, first, buf, n) != 0) {
			printf("buf: ch 1..4, first + n within the channel, n <= %x; BERR?\n",
			    (unsigned)(sizeof(buf) / sizeof(buf[0])));
			return 1;
		}
		for (i = 0; i < n; i++)
			printf("%s%04x", i % 16 == 0 ? (i ? "\n" : "") : " ", buf[i]);
		printf("\n");
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "fe") == 0 && lc584_ready) {
		lc584_fe_print();
		return 0;
	}
	if (argc >= 3 && lc584_ready) {
		rv = lc584_set(argc, argv);
		if (rv == 0) {
			printf("lc584 %s: done\n", argv[1]);
			return 0;
		}
		if (rv == -EIO) {
			printf("lc584 %s: BERR\n", argv[1]);
			return 1;
		}
	}
	printf("usage: lc584 init | acq [n] [dump] | buf <1..4> [first] [n] | rec <1..4> <first> <points> <decim>\n"
	    "  lc584 seam: the MAM chips' registers where a 2 M ring goes from chip a to chip b and back (3 s)\n"
	    "after init, codes in hex, front-end frame 0..3 = record ch 1, 3, 2, 4:\n"
	    "  lc584 cal <Hz>|off | calosc <byte, bit 0 clear>\n"
	    "  lc584 fe [<0..3> normal|cal|<word, bit 8 clear>]\n"
	    "  lc584 gain|offset <0..3> <code 0..3fff> | dac <0 A/B, 1 C/D, 2 E> <1..8> <code>\n"
	    "  lc584 trim <ch 1..4> <gain> <offset> (or gain, offset of ADC a, b, c, d; 0..3ff)\n"
	    "  lc584 delay <ch 1..4> <ADC 0..3> <00..ff>\n");
	return 1;
}


/* the acquired inputs as tb584 takes them */
static const char *l584_inputs(void)
{
	static char t[5];
	unsigned k, n = 0;

	for (k = 0; k < 4; k++)
		if (lregs.inputs & (1u << k))
			t[n++] = (char)('1' + k);
	t[n] = 0;
	return t;
}

/*
 * tb584 <sample ns> <points>: the LC584's sample period for the wave port. The hardware runs at the longest of its
 * periods that divides the one asked for (lc584_rate_best) and is no longer than 10 ns or, if longer, than a record
 * of L584_REC_TARGET samples allows: at 100 points a division 100 MS/s up to 10 us/div, then 50 MS/s at 20 us/div,
 * 20 MS/s at 50 us/div, 1 MS/s at 1 ms/div, as on an LC584 with a 10 k record. The record is points samples of the
 * period asked for, so every decim-th sample of the hardware's. Decimal numbers.
 *
 * tb584 <sample ns> <samples> exact [<post>]: that sample period itself, a record of that many samples, and the
 * record starting post samples after the trigger (the scope screen's "record up to" picks the rate, docs/20 §7).
 * With inputs 1234 ris: RIS, a period of 500 ps divided by 2 .. 25, put together from many triggers.
 */
static int cmd_tb584(int argc, char **argv)
{
	const bool ris = argc == 7 && strcmp(argv[6], "ris") == 0;
	const bool exact = argc >= 4 && (argc <= 6 || ris) && strcmp(argv[3], "exact") == 0;
	unsigned bins = 0;
	unsigned in = 0xf;
	uint32_t rec_max;
	const unsigned long long post = argc >= 5 ? strtoull(argv[4], NULL, 10) : 0;
	double ns = argc == 3 || exact ? strtod(argv[1], NULL) : 0;
	unsigned long pts = argc == 3 || exact ? strtoul(argv[2], NULL, 10) : 0;
	uint64_t rec, ps, max_ps;
	uint32_t n;

	if (argc == 3 && strcmp(argv[1], "stride") == 0 && (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0))
		l584.stride = strcmp(argv[2], "on") == 0;
	if ((argc == 1 || strcmp(argv[1], "stride") == 0) && lc584_ready) {
		printf("tb584: %.3f ns per sample, record %u samples, inputs %s, decimated reads %s\n",
		    lc584_period_ps(&lregs) / 1000.0, (unsigned)l584.rec, l584_inputs(), l584.stride ? "with stride" : "by blocks");
		return 0;
	}
	if (argc == 6 || ris) {
		const char *p = argv[5];

		for (in = 0; *p >= '1' && *p <= '4'; p++)
			in |= 1u << (*p - '1');
		if (*p != 0)
			in = 0;
	}
	if (ris) {
		bins = ns > 0 ? (unsigned)(0.5 / ns + 0.5) : 0;
		if (bins < 2 || bins > LC584_RIS_BINS || fabs(ns * bins - 0.5) > 1e-6 || in != 0xf)
			in = 0;
		else
			ns = 0.5;		/* what the hardware does; pts and post are in steps */
	}
	/* what the channel use allows */
	n = in == 0xf ? 1 : __builtin_popcount(in) == 2 ? 2 : __builtin_popcount(in) == 1 ? 4 : 0;
	rec_max = (lregs.mam_st & MAM_ST_256K ? LC584_ACQ_MAX : LC584_ACQ_MAX_32K) * (n != 0 ? n : 1) - L584_SEARCH_MIN - 4;
	if (!lc584_ready || n == 0 || !(ns >= 0.125 && ns <= 1e8) || pts < 16 || pts > rec_max || post > LC584_POST_MAX ||
	    post * ns > 1e14) {
		printf("usage: tb584 [<sample ns> <points> | <sample ns> <samples> exact [<post> [<inputs> [ris]]] | stride on|off]\n"
		    "(after lc584 init; samples 16..%u; inputs 1234, or two or one of them)\n", (unsigned)rec_max);
		return 1;
	}
	ps = (uint64_t)(ns * 1000 + 0.5);
	max_ps = (ps * pts + L584_REC_TARGET - 1) / L584_REC_TARGET;
	l584_bg_stop();		/* the next roll request starts again at the new rate */
	if (lc584_use(&bus, &lregs, in, delay_ms, NULL) != 0) {
		printf("tb584: bus error\n");
		return 1;
	}
	l584.ris = bins;
	n = exact ? 0 : lc584_rate_best(&lregs, ps, max_ps > LC584_SAMPLE_PS ? max_ps : LC584_SAMPLE_PS);
	if (exact ? lc584_period_set(&lregs, ps) != 0 : n == 0 || lc584_rate_set(&lregs, n) != 0) {
		printf("tb584: no sample period of the LC584 divides %llu ps\n", (unsigned long long)ps);
		return 1;
	}
	n = lregs.div_n;
	rec = pts * (ps / lc584_period_ps(&lregs));
	l584.rec = rec < rec_max ? (uint32_t)rec : rec_max;
	l584.post = (int64_t)post;
	printf("tb584: %.3f ns per sample (divider %u%s), inputs %s, record %u samples%s\n",
	    lc584_period_ps(&lregs) / 1000.0, (unsigned)n, n >= 200 && n % 100 == 0 ? ", through the MTB411" : "",
	    l584_inputs(), (unsigned)l584.rec,
	    rec > rec_max ? ", the longest (the trace is shorter than asked for)" : "");
	if (bins != 0)
		printf("tb584: RIS, %u steps of %.0f ps to a sample\n", bins, 500.0 / bins);
	if (post != 0)
		printf("tb584: the record starts %llu samples after the trigger%s\n", post,
		    l584.hw ? "" : " (not with the software trigger)");
	return 0;
}

/* the trig584 setting to the hardware, the level by the input's line and, for an edge, its hysteresis (level584) */
static int l584_trig_apply(void)
{
	const bool window = l584_slope() == WAVE_SLOPE_WINDOW;
	const int cpl = (l584.cpl == LTC_HF && lregs.smart.type != LSM_EDGE ? LTC_AC : l584.cpl) |	/* as 9.3.0 */
	    (window ? LTC_WINDOW : 0);
	const uint16_t code = lc584_two_levels(&lregs, l584.src, l584.falling, cpl,
	    (window ? l584.level - l584.window : l584.level) / LC584_COUNTS_PER_DIV,
	    (window ? l584.level + l584.window : l584.upper) / LC584_COUNTS_PER_DIV);

	return lc584_trig_set(&bus, &lregs, l584.src, l584.falling, cpl, code, delay_ms, NULL);
}

#define L584_READ_NS(n, points)	(160ull * (n) + 1000ull * (points) + 100000u)
#define L584_HW_SPIN_NS		300000u		/* polls without a sleep: a fast signal does not wait for a tick */
#define L584_HW_END_NS		100000000u	/* a trigger has this long, besides the record, to complete */

/* the time a ring takes to fill at the present rate: no forced stop before it */
static uint64_t l584_fill_ns(void)
{
	return (uint64_t)lregs.seglen * LC584_MAM_BLOCK * lc584_period_ps(&lregs) * lregs.comb / 1000u;
}

/*
 * Waits for the end of an acquisition armed with lc584_acq_arm_trig(): 1 when it is complete, 0 without a trigger
 * by tmo_ns (but not before the ring could fill), -EIO, -ETIMEDOUT (triggered and never complete), or -EINTR when
 * something else armed or changed the set-up. With share the lock goes between polls. After L584_HW_SPIN_NS it sleeps
 * until _ITMB falls, a tick at most.
 */
static int hw_wait(uint64_t tmo_ns, bool share)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds(), fill = l584_fill_ns() + 1000000u;
	const uint64_t post = (uint64_t)lregs.post * LC584_MAM_BLOCK * lc584_period_ps(&lregs) * lregs.comb / 1000u;
	const unsigned gen = lregs.gen;
	uint64_t dt, end = 0;
	rtems_event_set ev;
	uint8_t st;

	tmo_ns = tmo_ns > fill ? tmo_ns : fill;
	for (;;) {
		if (lc584_acq_poll(&bus, &st) != 0)
			return -EIO;
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		if (lc584_acq_complete(&lregs, st, !gpio_get(PIN_ITMB), dt, &end))
			return 1;
		if ((st & LMTB_ST_WAIT) && dt > tmo_ns)
			return 0;
		if (dt > tmo_ns + fill + post + L584_HW_END_NS)
			return -ETIMEDOUT;
		if (dt < L584_HW_SPIN_NS)
			continue;
		if (share)
			rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_event_receive(L584_EV_ITMB, RTEMS_WAIT | RTEMS_EVENT_ANY, 1, &ev);
		if (share) {
			rtems_recursive_mutex_lock(&cmd_lock);
			if (gen != lregs.gen || !bus_ready || !lc584_ready)
				return -EINTR;
		}
	}
}

static int l584_hw_wait(uint64_t tmo_ns, bool share)
{
	int rv;

	l584s.waiter = rtems_task_self();
	rv = hw_wait(tmo_ns, share);
	l584s.waiter = 0;
	return rv;
}

/* _ITMB fell, in interrupt context */
static void seq_isr(void *arg)
{
	const rtems_id waiter = l584s.waiter;

	(void)arg;
	l584s.irq_ns = rtems_clock_get_uptime_nanoseconds();
	l584s.irqs++;
	if (l584s.state == SEQ_RUN)
		rtems_event_send(l584s.task, RTEMS_EVENT_0);
	if (waiter != 0)
		rtems_event_send(waiter, L584_EV_ITMB);
}

/* under cmd_lock: a sequence of the present time base and trigger, segments of `points` points */
static int seq_start(unsigned points, unsigned pct)
{
	int rv;

	l584_bg_stop();
	if (!l584.hw || l584s.task == 0 || l584.ris != 0)
		return -ENOTSUP;
	if (!lregs.trig.on && l584_trig_apply() != 0)
		return -EIO;
	l584_zero_before();
	l584s.points = points;
	l584s.pct = pct;
	l584s.decim = l584.rec / points;
	l584s.n = points * l584s.decim;
	if (l584s.n < LC584_ACQ_MIN)
		l584s.n = LC584_ACQ_MIN;
	l584s.done = 0;
	l584s.sent = false;
	l584s.dead_max = 0;
	l584s.dead_sum = 0;
	l584s.id++;
	rv = lc584_seq_arm(&bus, &lregs, l584s.n, l584.post > 0 ? -l584.post :
	    (int64_t)(points * pct / 100) * l584s.decim, l584s.count);
	if (rv != 0)
		return rv;
	l584s.gen = lregs.gen;
	l584s.arm_ns = l584s.req_ns = rtems_clock_get_uptime_nanoseconds();
	l584s.rec_ns = l584s.end_ns = 0;
	l584s.state = SEQ_RUN;
	rtems_event_send(l584s.task, RTEMS_EVENT_0);
	return 0;
}

/* under cmd_lock: the segments that have ended, and the reasons to stop */
static void seq_poll(void)
{
	const uint64_t fill = l584_fill_ns() + 1000000u;
	const uint64_t post = (uint64_t)lregs.post * LC584_MAM_BLOCK * lc584_period_ps(&lregs) * lregs.comb / 1000u;
	struct lc584_acq_info ai;
	uint64_t t = rtems_clock_get_uptime_nanoseconds(), end = t + L584_SEQ_SPIN_NS, irq;
	unsigned n = 0;
	uint32_t dead;
	uint8_t st;

	/* a setting changed: the segments so far do not go with the next ones */
	if (!bus_ready || !lc584_ready || l584s.gen != lregs.gen || t - l584s.req_ns > L584_SEQ_IDLE_MS * 1000000ull) {
		if (!bus_ready || !lc584_ready)
			l584s.state = SEQ_NONE;		/* nothing to stop any more */
		l584_bg_stop();
		return;
	}
	for (;;) {
		if (lc584_acq_poll(&bus, &st) != 0)
			goto fail;
		t = rtems_clock_get_uptime_nanoseconds();
		if (!lc584_acq_complete(&lregs, st, !gpio_get(PIN_ITMB), t - l584s.arm_ns, &l584s.end_ns)) {
			if (t < end)
				continue;
			break;
		}
		if (lc584_seq_next(&bus, &lregs, l584s.done, l584s.count, &l584s.info[l584s.done]) != 0)
			goto fail;
		irq = l584s.irq_ns;
		l584s.t_ns[l584s.done] = irq > l584s.arm_ns && irq < t ? irq : t;
		l584s.arm_ns = rtems_clock_get_uptime_nanoseconds();
		dead = (uint32_t)(l584s.arm_ns - l584s.t_ns[l584s.done]);
		l584s.dead_max = dead > l584s.dead_max ? dead : l584s.dead_max;
		l584s.dead_sum += dead;
		l584s.end_ns = 0;
		if (++l584s.done == l584s.count) {
			l584s.state = SEQ_DONE;
			return;
		}
		if (++n == L584_SEQ_BURST) {
			l584s.rec_ns = 0;
			rtems_event_send(l584s.task, RTEMS_EVENT_0);	/* on at once */
			return;
		}
		l584s.rec_ns = 0;
		end = l584s.arm_ns + L584_SEQ_SPIN_NS;
	}
	if (st & LMTB_ST_WAIT) {
		if (l584s.autom && l584s.done > 0 && t - l584s.arm_ns > l584s.auto_ms * 1000000ull + fill) {
			lc584_acq_stop(&bus, &lregs, &ai);
			l584s.state = SEQ_DONE;
		}
		return;
	}
	/* triggered: it has the record's time to end */
	if (l584s.rec_ns == 0)
		l584s.rec_ns = t;
	if (t - l584s.rec_ns < fill + post + L584_HW_END_NS)
		return;
fail:
	printf("seq584: segment %u failed\n", l584s.done + 1);
	l584_bg_stop();
}

static rtems_task seq_task(rtems_task_argument arg)
{
	rtems_event_set ev;

	(void)arg;
	for (;;) {
		rtems_event_receive(RTEMS_EVENT_0, RTEMS_WAIT | RTEMS_EVENT_ANY,
		    l584s.state == SEQ_RUN ? 1 : RTEMS_NO_TIMEOUT, &ev);
		if (l584s.state != SEQ_RUN)
			continue;
		rtems_recursive_mutex_lock(&cmd_lock);
		if (l584s.state == SEQ_RUN)
			seq_poll();
		rtems_recursive_mutex_unlock(&cmd_lock);
	}
}

/* segment k's trigger, seconds after the first one's */
static double seq_time(unsigned k)
{
	return (double)(lc584_trig_time(&lregs, &l584s.info[k]) - lc584_trig_time(&lregs, &l584s.info[0])) * 1e-12;
}

/*
 * seq584 <segments> [<auto ms>] | off | times [<first> [<n>]]: the wave port's sequence. The time ends a sequence in AUTO
 * when no trigger comes. times lists the last one's: the triggers by the scope's clock, the ends by the
 * adapter's, and the MTB411's registers.
 */
static int cmd_seq584(int argc, char **argv)
{
	static const char *const st[] = { "none", "running", "complete" };
	unsigned n = argc >= 2 ? (unsigned)strtoul(argv[1], NULL, 10) : 0, i, first, last;
	unsigned long ms = argc == 3 ? strtoul(argv[2], NULL, 10) : l584s.auto_ms;

	if (argc >= 2 && strcmp(argv[1], "times") == 0) {
		first = argc >= 3 ? (unsigned)strtoul(argv[2], NULL, 10) : 1;
		n = argc >= 4 ? (unsigned)strtoul(argv[3], NULL, 10) : 20;
		first = first < 1 ? 1 : first;
		last = l584s.state == SEQ_NONE ? 0 : l584s.done;
		if (n < last && first + n - 1 < last)
			last = first + n - 1;
		for (i = first; i <= last; i++) {
			const struct lc584_acq_info *a = &l584s.info[i - 1];

			printf("%u %.9f ms, adapter %.6f ms, ts %llu it %u rt %lu mrt %02x stop %u\n", i,
			    seq_time(i - 1) * 1e3, (double)(l584s.t_ns[i - 1] - l584s.t_ns[0]) * 1e-6, (unsigned long long)a->ts, a->it,
			    (unsigned long)a->rt, a->mrt, a->stop);
		}
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "off") == 0) {
		l584_bg_stop();
		l584s.count = 0;
	} else if (argc == 2 || argc == 3) {
		if (n < 2 || n > LC584_SEQ_MAX || ms < 1 || ms > 3600000) {
			printf("usage: seq584 [<segments 2..%u> [<auto ms>] | off | times [<first> [<n>]]]\n", LC584_SEQ_MAX);
			return 1;
		}
		if (n != l584s.count)
			l584_bg_stop();
		l584s.count = n;
		l584s.auto_ms = (uint32_t)ms;
	}
	if (l584s.count == 0) {
		printf("seq584: off\n");
		return 0;
	}
	printf("seq584: %u segments, AUTO ends after %lu ms; %s, %u done", l584s.count, (unsigned long)l584s.auto_ms,
	    st[l584s.state], l584s.done);
	if (l584s.done != 0)
		printf(", end to start %.1f us, at most %.1f", (double)l584s.dead_sum / l584s.done * 1e-3, l584s.dead_max * 1e-3);
	printf("; %s, %lu edges", l584s.irq_ok ? "_ITMB interrupt" : "polling", (unsigned long)l584s.irqs);
	if (lc584_ready)
		printf("; segments up to %lu samples", (unsigned long)lc584_seq_max(&lregs, l584s.count));
	printf("\n");
	return 0;
}

/* a checksum of cnt samples in their order, on from sum */
static uint32_t l584_sum(uint32_t sum, const int8_t *s, uint32_t cnt)
{
	while (cnt-- != 0)
		sum = (sum ^ (uint8_t)*s++) * 16777619u;
	return sum;
}

/*
 * peak584 [<points> [<from> <to>]]: a record of the wave port's length, stopped by hand, into the buffer memory four
 * times: as it is, with the extremes of every column as a frame of so many points has them, with the histogram of points
 * from to to - 1, and with both. Then every word of it is read and what the MNX427s found compared; it is still the record of
 * the first time, so none of the stops lost a sample. Ends a sequence or roll; the lock is held.
 */
static int cmd_peak584(int argc, char **argv)
{
	static int8_t out[4 * 2 * WAVE_PEAKS_MAX];
	static uint32_t counts[2][4 * WAVE_HIST_CODES], want[WAVE_HIST_CODES];
	const unsigned points = argc >= 2 ? (unsigned)strtoul(argv[1], NULL, 10) : 1000;
	const unsigned from = argc == 4 ? (unsigned)strtoul(argv[2], NULL, 10) : points / 10 + 1;
	const unsigned to = argc == 4 ? (unsigned)strtoul(argv[3], NULL, 10) : points - points / 10;
	struct lc584_peaks pk = { 0xf, 0, 0, out };
	struct lc584_hist hs = { 0xf, 0, 0, counts[0] };
	struct lc584_acq_info ai, ap;
	unsigned decim, group, k, j, i, n = 0, bad = 0, reads = 0;
	uint64_t t0, took[4];
	uint32_t at, end, cnt, m, h0, h1, first[4], sum[4];
	uint8_t recs[4];

	if (!lc584_ready || points < 16 || points > WAVE_POINTS_MAX || (decim = l584.rec / points) < 2 || argc == 3 || to > points ||
	    from + 4 > to) {
		printf("usage: peak584 [<points 16..%u> [<from> <to>]] (after lc584 init, half the record's samples or less)\n",
		    WAVE_POINTS_MAX);
		return 1;
	}
	hs.first = from * decim;
	hs.n = (to - 1 - from) * decim + 1;
	l584_bg_stop();
	group = wave_peak_group(points, decim);
	pk.width = group * decim;
	pk.count = (points + group - 1) / group;
	if (lc584_acq(&bus, &lregs, points * decim < LC584_ACQ_MIN ? LC584_ACQ_MIN : points * decim, L584_WAIT_MS, l584_delay,
	    NULL, &ai) != 0) {
		printf("peak584: no record\n");
		return 1;
	}
	for (i = 0; i < 4; i++) {
		t0 = rtems_clock_get_uptime_nanoseconds();
		hs.out = counts[i == 3];
		ap = ai;
		if (lc584_acq_transfer_find(&bus, &lregs, i == 0 ? &ai : &ap, i & 1 ? &pk : NULL, i & 2 ? &hs : NULL) != 0)
			goto berr;
		took[i] = rtems_clock_get_uptime_nanoseconds() - t0;
		end = lc584_dig_at(&lregs, pk.count * pk.width);
		for (k = 0; i == 0 && k < 4; k++)
			for (first[k] = sum[k] = 2166136261u, at = 0; at < end; at += cnt) {
				cnt = end - at < sizeof(l584_src) ? end - at : sizeof(l584_src);
				if (lc584_rec_read(&bus, k, at, l584_src, cnt, 1, false) != 0)
					goto berr;
				first[k] = l584_sum(first[k], l584_src, cnt);
			}
	}
	h0 = lc584_dig_at(&lregs, hs.first);
	h1 = lc584_dig_at(&lregs, hs.first + hs.n);
	printf("%u points of %u samples, %.3f ns; %u columns of %u\n", points, decim, lc584_period_ps(&lregs) / 1000.0, pk.count,
	    (unsigned)pk.width);
	printf("transfer of %u samples a digitizer: %.2f ms (%.4f us a sample), with the columns %.2f, the histogram %.2f, both %.2f\n",
	    (unsigned)lregs.n, took[0] * 1e-6, took[0] * 1e-3 / lregs.n, took[1] * 1e-6, took[2] * 1e-6, took[3] * 1e-6);
	for (k = 0; k < 4; k++) {
		const unsigned c = lc584_in_recs(&lregs, (int)k, recs);
		const int8_t *p = out + 2 * n * pk.count;
		unsigned wrong = 0, wide = 0;
		uint32_t total = 0, differ = 0;
		int span = 0;

		if (c == 0)
			continue;
		memset(want, 0, sizeof(want));
		for (j = 0; j < pk.count; j++) {
			int lo = 127, hi = -128;

			end = lc584_dig_at(&lregs, (j + 1) * pk.width);
			for (i = 0; i < c; i++)
				for (at = lc584_dig_at(&lregs, j * pk.width); at < end; at += cnt) {
					cnt = end - at < sizeof(l584_src) ? end - at : sizeof(l584_src);
					if (lc584_rec_read(&bus, recs[i], at, l584_src, cnt, 1, false) != 0)
						goto berr;
					sum[recs[i]] = l584_sum(sum[recs[i]], l584_src, cnt);
					for (m = 0; m < cnt; m++) {
						lo = l584_src[m] < lo ? l584_src[m] : lo;
						hi = l584_src[m] > hi ? l584_src[m] : hi;
						if (at + m >= h0 && at + m < h1)
							want[l584_src[m] + 128]++;
					}
					reads += cnt;
				}
			if (p[2 * j] != lo || p[2 * j + 1] != hi) {
				if (wrong++ < 4)
					printf("  ch%u column %u: %d..%d, the memory has %d..%d\n", k + 1, j, p[2 * j], p[2 * j + 1], lo, hi);
			}
			span = hi - lo > span ? hi - lo : span;
			wide += hi - lo > 8;
		}
		for (i = 0; i < c; i++) {
			wrong += ap.min[recs[i]] != ai.min[recs[i]] || ap.max[recs[i]] != ai.max[recs[i]];
			if (sum[recs[i]] != first[recs[i]]) {
				printf("  ch%u: another record than without columns and histogram\n", k + 1);
				wrong++;
			}
		}
		for (i = 0; i < WAVE_HIST_CODES; i++) {
			total += want[i];
			differ += want[i] != counts[0][n * WAVE_HIST_CODES + i] || want[i] != counts[1][n * WAVE_HIST_CODES + i];
		}
		printf("ch%u: %u of %u columns wrong, up to %d codes high, %u more than 8; %u of 256 counts wrong, %u samples in them\n",
		    k + 1, wrong, pk.count, span, wide, (unsigned)differ, (unsigned)total);
		wrong += differ;
		bad += wrong;
		n++;
	}
	printf("peak584: %s, %u samples compared\n", bad == 0 ? "exact" : "WRONG", reads);
	return bad != 0;
berr:
	printf("peak584: bus error\n");
	return 1;
}

/*
 * cross584 [<hysteresis %> [<from %> <to %>]]: a record of the wave port's length, stopped by hand, and where each input
 * crosses the middle between its extremes, by the MNX427s and by a look at every sample of its first digitizer. The
 * hysteresis is of the height, the part of the record; 0 and an input without a signal fill the lists soonest. Ends a sequence
 * or roll; the lock is held.
 */
static int cmd_cross584(int argc, char **argv)
{
	static struct lc584_cross x;
	const double hyst = argc >= 2 ? strtod(argv[1], NULL) : 20;
	const double from = argc == 4 ? strtod(argv[2], NULL) : 0, to = argc == 4 ? strtod(argv[3], NULL) : 100;
	struct lc584_acq_info ai;
	uint64_t t0, t1, t2;
	uint32_t at, cnt, m, h0, h1, last, reads = 0;
	unsigned k, bad = 0;
	uint8_t recs[4];
	int rv;

	if (!lc584_ready || argc == 3 || argc > 4 || !(hyst >= 0 && hyst <= 90) || !(from >= 0 && to <= 100 && to > from)) {
		printf("usage: cross584 [<hysteresis, %% of the height> [<from %%> <to %%>]] (after lc584 init)\n");
		return 1;
	}
	l584_bg_stop();
	if (lc584_acq(&bus, &lregs, l584.rec < LC584_ACQ_MIN ? LC584_ACQ_MIN : l584.rec, L584_WAIT_MS, l584_delay, NULL, &ai) != 0) {
		printf("cross584: no record\n");
		return 1;
	}
	t0 = rtems_clock_get_uptime_nanoseconds();
	if (lc584_acq_transfer(&bus, &lregs, &ai) != 0)
		goto berr;
	t1 = rtems_clock_get_uptime_nanoseconds();
	x.inputs = 0xf;
	x.first = (uint32_t)(l584.rec * from / 100);
	x.n = (uint32_t)(l584.rec * (to - from) / 100);
	x.max = LC584_CROSS_MAX;
	for (k = 0; k < 4; k++) {
		if (lc584_in_recs(&lregs, (int)k, recs) == 0)
			continue;
		x.level[k] = (ai.min[recs[0]] + ai.max[recs[0]]) / 2.0f;
		x.hyst[k] = (float)((ai.max[recs[0]] - ai.min[recs[0]]) * hyst / 100);
	}
	if ((rv = lc584_crossings(&bus, &lregs, &x)) != 0) {
		printf("cross584: %s after %u scans, again %u\n", strerror(-rv), x.scans, x.again);
		return 1;
	}
	t2 = rtems_clock_get_uptime_nanoseconds();
	h0 = lc584_dig_at(&lregs, x.first);
	h1 = lc584_dig_at(&lregs, x.first + x.n);
	printf("%u samples a digitizer, %.3f ns: transfer %.2f ms; crossings in %u of them %.2f ms, %u scans, again %u, at an end %u, "
	    "odd %u\n",
	    (unsigned)lregs.n, lc584_period_ps(&lregs) / 1000.0, (t1 - t0) * 1e-6, (unsigned)(h1 - h0), (t2 - t1) * 1e-6, x.scans,
	    x.again, x.ends, x.odd);
	bad = x.odd;
	for (k = 0; k < 4; k++) {
		const unsigned c = lc584_in_recs(&lregs, (int)k, recs);
		const float lv = x.level[k], half = x.hyst[k] / 2;
		unsigned n = 0, wrong = 0;
		int side = 0;
		float y1 = 0, a = 0;

		if (c == 0)
			continue;
		for (at = h0, last = 0; at < h1 && n < x.max; at += cnt) {
			cnt = h1 - at < sizeof(l584_src) ? h1 - at : sizeof(l584_src);
			if (lc584_rec_read(&bus, recs[0], at, l584_src, cnt, 1, false) != 0)
				goto berr;
			reads += cnt;
			for (m = 0; m < cnt && n < x.max; m++) {
				const float y = l584_src[m];
				const int s = y >= lv && y >= lv + half ? 1 : y < lv - half ? -1 : 0;

				if (at + m > h0 && (y >= lv) != (y1 >= lv)) {
					last = at + m;
					a = (lv - y1) / (y - y1);
				}
				y1 = y;
				if (s == 0 || s == side)
					continue;
				if (side != 0) {
					const uint32_t e = n < x.count[k] ? x.at[k][n] : 0, p = e & ~LC584_CROSS_UP;
					const uint32_t step = LC584_CROSS_FRAC * c;

					/* between the same two samples of the first digitizer; alone, at the same place */
					if (n >= x.count[k] || (e >> 31) != (s > 0) || p < (last - 1) * step || p > last * step ||
					    (c == 1 && fabsf((float)(p - (last - 1) * step) - a * step) > 1)) {
						if (wrong++ < 4)
							printf("  ch%u crossing %u: %.2f%c, the samples have %.2f%c\n", k + 1, n, (double)p / step,
							    e >> 31 ? '+' : '-', last - 1 + a, s > 0 ? '+' : '-');
					}
					n++;
				}
				side = s;
			}
		}
		wrong += n < x.count[k] ? x.count[k] - n : 0;
		printf("ch%u: level %.1f, hysteresis %.1f: %u crossings, by the samples %u, %u wrong", k + 1, lv, x.hyst[k], x.count[k],
		    n, wrong);
		if (x.count[k] > 2)
			printf("; the first %.2f us, every other %.4f us apart",
			    (x.at[k][0] & ~LC584_CROSS_UP) * (double)lc584_period_ps(&lregs) * 1e-6 / LC584_CROSS_FRAC,
			    ((x.at[k][(x.count[k] - 1) / 2 * 2] & ~LC584_CROSS_UP) - (double)(x.at[k][0] & ~LC584_CROSS_UP)) /
			    ((x.count[k] - 1) / 2) * lc584_period_ps(&lregs) * 1e-6 / LC584_CROSS_FRAC);
		printf("\n");
		bad += wrong;
	}
	printf("cross584: %s, %u samples looked at; %u frames without their crossings so far\n", bad == 0 ? "exact" : "WRONG",
	    (unsigned)reads, l584_cross_bad);
	return bad != 0;
berr:
	printf("cross584: bus error\n");
	return 1;
}

/*
 * BCK and HBCKC from an I2C clock generator in place of X1 (board/clkgen.h, docs/12 §11.38). `ad init` starts it when it
 * answers: without BCK no bus cycle would end, not even a silent one. The settings are in RAM until `clock save` writes them to
 * the card, where the next boot finds them; without a file it is 16 MHz with both edges together, as X1 gives them.
 */
#define CLOCK_FILE	SD_MOUNT "/clock.cfg"
#define CLOCK_BCK_N	64u		/* BCK periods of a silent read (rev D: U12's Q6) */
#define CLOCK_OVER_NS	280u		/* and what comes with them: by hw/lc584gpmc_revD/sim.py, not measured yet */
#define CLOCK_REC	4096u		/* samples of the record that is transferred again and again */
#define CLOCK_REINITS	10u		/* a scan gives up after so many */

static struct {
	const struct clkgen_rate *rate;		/* as set; NULL: BCK and HBCKC come from X1 */
	unsigned delay;
} clk;
static struct lc584_acq_info clk_ai;		/* the test's record: what the MAMs hold, */
static uint32_t clk_sum[4], clk_regs;		/* its sums, and the registers a good pass compares */

static int clk_xfer(void *ctx, const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen)
{
	(void)ctx;
	return i2c_xfer(I2C_ADAPTER, CLKGEN_ADDR, w, wlen, r, rlen);
}

static void clk_delay(void *ctx, unsigned us)
{
	(void)ctx;
	rtems_counter_delay_nanoseconds(us * 1000u);
}

static const struct clkgen_io clk_io = { clk_xfer, clk_delay, NULL };

/*
 * BCK in MHz by the time a silent read takes, about; 0: it does not run, or something answers there. *cycle: what
 * adapter_silent_cycle() said about it first.
 */
static double clock_bck(int *cycle)
{
	const struct bus_port *p = adapter_bus_port();
	uint64_t t;
	uint16_t w;
	unsigned i;

	p->page_write(p->ctx, 0);			/* the CPU card's own memory: nothing there */
	bus.page = 0;
	*cycle = adapter_silent_cycle();
	if (*cycle < 0 || bus_read16(&bus, 0, &w) == 0)	/* a read without BCK would never end */
		return 0;
	t = rtems_clock_get_uptime_nanoseconds();
	for (i = 0; i < 64; i++)
		p->rd16(p->ctx, 0);
	t = (rtems_clock_get_uptime_nanoseconds() - t) / 64;
	bus_read16(&bus, 0, &w);			/* clears the BERR latch */
	return t > CLOCK_OVER_NS ? CLOCK_BCK_N * 1000.0 / (double)(t - CLOCK_OVER_NS) : 0;
}

/* 0 if BCK runs; the bus is not used any more if not. With X1 it may also be a BBB without its adapter, as ever. */
static int clock_check(void)
{
	int cycle;

	if (clock_bck(&cycle) > 0 || (clk.rate == NULL && cycle != -ETIMEDOUT))
		return 0;
	bus_ready = lc584_ready = false;
	bus.port->busen(bus.port->ctx, false);
	if (cycle == -ENODEV)
		printf("clock: the adapter does not start a bus cycle (BUSY stays low): the bus stays off\n");
	else if (cycle != -ETIMEDOUT)
		printf("clock: a silent cycle took %d ns by hand, and a read is not silent: the bus stays off\n", cycle);
	else
		printf("clock: no BCK at the adapter: %s? The bus stays off\n", clk.rate != NULL ?
		    "is the generator's CLK1 on U18 pin 1" : "X1, or a generator on U18 pin 1 that does not answer on I2C");
	return -1;
}

/* the lock is held and nothing runs on the bus */
static int clock_set(const struct clkgen_rate *r, unsigned delay)
{
	const int rv = clkgen_set(&clk_io, r, delay);

	if (rv == 0) {
		clk.rate = r;
		clk.delay = delay;
		return bus_ready ? clock_check() : 0;
	}
	/* its outputs are off now, or nobody knows */
	bus_ready = lc584_ready = false;
	printf("clock: %s: both clocks are off, and so is the bus\n", rv == -ETIMEDOUT ? "the PLL does not lock" :
	    rv == -EILSEQ ? "a register reads back wrong" : "the chip does not answer");
	return rv;
}

static void clock_print(void)
{
	printf("clock: HBCKC %.3f MHz, BCK %.3f MHz, HBCKC's edge %.2f ns after BCK's (0..%.2f)\n",
	    (double)CLKGEN_VCO_MHZ / clk.rate->hbckc_div, (double)CLKGEN_VCO_MHZ / clk.rate->bck_div, clk.delay * CLKGEN_STEP_NS,
	    (clkgen_steps(clk.rate) - 1) * CLKGEN_STEP_NS);
}

/* a line "MHz steps" on the card */
static int clock_load(const struct clkgen_rate **r, unsigned *delay)
{
	unsigned mhz = 0;
	FILE *f;
	int n;

	if (sd_mount() != 0 || (f = fopen(CLOCK_FILE, "r")) == NULL)
		return -1;
	n = fscanf(f, "%u %u", &mhz, delay);
	fclose(f);
	*r = clkgen_rate_find(mhz);
	if (n == 2 && *r != NULL && *delay < clkgen_steps(*r))
		return 0;
	printf("clock: %s is damaged\n", CLOCK_FILE);
	return -1;
}

static int clock_save(void)
{
	FILE *f;
	int rv;

	if (sd_mount() != 0)
		return -1;
	f = fopen(CLOCK_FILE, "w");
	rv = f != NULL && fprintf(f, "%u %u\n", clk.rate->mhz, clk.delay) > 0 ? 0 : -1;
	if (f != NULL && fclose(f) != 0)
		rv = -1;
	if (rv == 0 && sd_flush() != 0)
		rv = -1;
	printf("clock %s %s\n", rv == 0 ? "saved to" : "NOT saved to", CLOCK_FILE);
	return rv;
}

/*
 * For ad init, before the first bus cycle: 0 if there is a clock, from the generator or, without one, from X1. A setting
 * on the card says that U18 is wired to a generator: then there is no clock without it.
 */
static int clock_start(void)
{
	const struct clkgen_rate *r = clk.rate;
	unsigned delay = clk.delay;
	int rv;

	rv = need_i2c(I2C_ADAPTER) != 0 ? -ENODEV : clkgen_probe(&clk_io);
	if (rv != 0) {
		if (rv == -ENODEV && r == NULL && clock_load(&r, &delay) != 0)
			return 0;
		bus_ready = lc584_ready = false;
		printf("clock: the generator %s, so there is no BCK: the bus stays off (X1 back in use: clock forget)\n",
		    rv == -ENODEV ? "does not answer" : "does not start");
		return -1;
	}
	if (r == NULL && clock_load(&r, &delay) != 0) {
		r = clkgen_rate_find(CLKGEN_DEF_MHZ);
		delay = r->delay;
	}
	if (clkgen_is(&clk_io, r, delay)) {
		clk.rate = r;
		clk.delay = delay;
	} else {
		bus_ready = false;		/* bus_init() comes next: no check yet */
		if (clock_set(r, delay) != 0)
			return -1;
	}
	clock_print();
	return 0;
}

/* the record in the MAMs once more through the MNX427s into the buffer memory, and its sums */
static int clock_rec(uint32_t sum[4])
{
	struct lc584_acq_info ai = clk_ai;
	int k;

	if (lc584_acq_transfer(&bus, &lregs, &ai) != 0)
		return -1;
	for (k = 0; k < 4; k++) {
		if (lc584_rec_read(&bus, k, 0, l584_src, lregs.n, 1, false) != 0)
			return -1;
		sum[k] = l584_sum(2166136261u, l584_src, lregs.n);
		sum[k] = l584_sum(l584_sum(sum[k], &ai.min[k], 1), &ai.max[k], 1);
	}
	return 0;
}

struct clock_run {
	struct lc584_bustest t;
	unsigned passes, recs_bad;
};

/* true if every pass was good: registers, buffer memory, and the record as it was */
static bool clock_run(struct clock_run *q, unsigned passes)
{
	static uint32_t seed;
	uint32_t sum[4];

	memset(q, 0, sizeof(*q));
	for (q->passes = 0; q->passes < passes; q->passes++) {
		lc584_bus_test(&bus, seed++, &q->t);
		if (clock_rec(sum) != 0 || memcmp(sum, clk_sum, sizeof(sum)) != 0)
			q->recs_bad++;
	}
	return q->t.berr == 0 && q->t.regs_bad == 0 && q->t.words_bad == 0 && q->recs_bad == 0 && q->t.regs == clk_regs * passes;
}

static void clock_run_print(const struct clock_run *q, bool ok)
{
	const struct lc584_bustest *t = &q->t;

	printf("%s, a read %.0f ns", ok ? "good" : "BAD", t->words != 0 ? (double)t->read_ns / t->words : 0);
	if (!ok) {
		printf("; wrong: %u of %u registers, %u of %u words, %u of %u records; %u bus errors", (unsigned)t->regs_bad,
		    (unsigned)t->regs, (unsigned)t->words_bad, (unsigned)t->words, q->recs_bad, q->passes, (unsigned)t->berr);
		if (t->bad_at != 0)
			printf("; first at %08x: %04x, not %04x", (unsigned)t->bad_at, t->bad_got, t->bad_want);
	}
	printf("\n");
}

/* a new record for the test, at the clock there is, and what a good pass looks like */
static bool clock_ref(struct clock_run *q)
{
	struct lc584_bustest t = { 0 };

	l584_bg_stop();
	memset(q, 0, sizeof(*q));
	if (lc584_acq(&bus, &lregs, CLOCK_REC, L584_WAIT_MS, l584_delay, NULL, &clk_ai) != 0 || clock_rec(clk_sum) != 0)
		return false;
	lc584_bus_test(&bus, 0, &t);
	clk_regs = t.regs;
	return clock_run(q, 2);
}

/*
 * After a bad clock: back to the good one. A state machine that has lost its way comes back with lc584 init, and if not, with
 * _RESET before it.
 */
static bool clock_recover(const struct clkgen_rate *r, unsigned delay, unsigned *reinits)
{
	struct clock_run q;
	unsigned i;

	if (clock_set(r, delay) != 0)
		return false;
	if (clock_run(&q, 1))
		return true;
	for (i = 0; i < 2 && ++*reinits <= CLOCK_REINITS; i++) {
		if (i == 1) {
			bus_acq_reset(&bus, true);
			delay_ms(NULL, 10);
			bus_acq_reset(&bus, false);
			delay_ms(NULL, 50);
		}
		if (l584_init(NULL) == 0 && clock_ref(&q))
			return true;
	}
	return false;
}

/* every step-th delay of a rate; then the one in the middle of the widest good run, and a longer test there */
static int clock_scan(const struct clkgen_rate *r, unsigned step)
{
	static bool good[4 * 50];
	const struct clkgen_rate *const r0 = clk.rate;
	const unsigned d0 = clk.delay, n = clkgen_steps(r) / step;
	unsigned i, mid, len, reinits = 0;
	struct clock_run q;
	bool ok;

	ok = clock_ref(&q);
	printf("as it is, HBCKC %u MHz, %.2f ns: ", r0->mhz, d0 * CLKGEN_STEP_NS);
	clock_run_print(&q, ok);
	if (!ok) {
		printf("clock scan: the bus has to be good to begin with\n");
		return 1;
	}
	for (i = 0; i < n; i++) {
		if (clock_set(r, i * step) != 0)
			return 1;
		good[i] = clock_run(&q, 2);
		printf("%2u MHz %6.2f ns: ", r->mhz, i * step * CLKGEN_STEP_NS);
		clock_run_print(&q, good[i]);
		if (!good[i] && !clock_recover(r0, d0, &reinits)) {
			printf("clock scan: the board does not come back; ad reset 1, ad reset 0, lc584 init\n");
			return 1;
		}
	}
	len = clkgen_window(good, n, &mid);
	printf("clock scan: %u of %u delays in a row are good", len, n);
	if (reinits != 0)
		printf(", %u times lc584 init", reinits);
	printf("\n");
	if (len >= 2) {
		if (clock_set(r, mid * step) != 0)
			return 1;
		ok = clock_run(&q, 20);
		printf("%2u MHz %6.2f ns, 20 passes: ", r->mhz, mid * step * CLKGEN_STEP_NS);
		clock_run_print(&q, ok);
		if (ok) {
			printf("set; clock save keeps it for the next start\n");
			return 0;
		}
	}
	ok = clock_recover(r0, d0, &reinits);
	printf("clock scan: back at %u MHz, %.2f ns%s\n", r0->mhz, d0 * CLKGEN_STEP_NS, ok ? "" : ", and the bus fails there now");
	return 1;
}

/*
 * ad words: the buffer memory read with 1, 2, 4, 8 and 16 words an instruction, at the pause there is (ad gap): time a word and
 * whether they are right (lc584_buf_read() takes 16 where it can). Overwrites a block of each channel's buffer memory, as clock test does.
 */
#define WORDS_N		1024u
static int words_test(unsigned passes)
{
	static uint16_t want[WORDS_N + 1], got[WORDS_N];
	static uint32_t seed = 1;
	const uint32_t at = 32 * 1024 - 1;	/* each read gives the word before: the one after it starts at an even 32 bytes */
	unsigned bad[5] = { 0 }, berr = 0, first = 0, p, ch, k, i;
	uint64_t ns[5] = { 0 }, t0;
	uint16_t stale;
	int rv;

	l584_bg_stop();
	for (p = 0; p < passes; p++)
		for (ch = 0; ch < 4; ch++) {
			const uint32_t a = LC584_BUF(ch) + 2 * at;

			for (i = 0; i <= WORDS_N; i++) {
				seed = seed * 1664525u + 1013904223u;
				want[i] = (uint16_t)(seed >> 16);
			}
			lc584_window(&bus, LC584_WIN_BUF);
			if (bus_write16_block(&bus, a, want, WORDS_N + 1) != 0)
				berr++;
			for (k = 0; k < 5; k++) {
				memset(got, 0, sizeof(got));
				if (bus_read16(&bus, a, &stale) != 0)
					berr++;
				t0 = rtems_clock_get_uptime_nanoseconds();
				rv = 0;
				if (k == 0)
					rv = bus_read16_block(&bus, a + 2, got, WORDS_N);
				else
					for (i = 0; i < WORDS_N; i += 1u << k)
						bus.port->rd16_words(bus.port->ctx, (a + 2 + 2 * i) & (BUS_WINDOW - 1), got + i, 1u << k);
				ns[k] += rtems_clock_get_uptime_nanoseconds() - t0;
				if (rv != 0 || bus_read16(&bus, a, &stale) != 0)	/* (finds a BERR of the block, too) */
					berr++;
				for (i = 0; i < WORDS_N; i++)
					if ((want[i] ^ got[i]) & 0xff00) {	/* the memory keeps a sample, the high byte */
						if (first++ == 0)
							printf("ch%u word %u, %u an instruction: %04x and not %04x\n", ch + 1, i,
							    1u << k, got[i], want[i]);
						bad[k]++;
					}
			}
			lc584_window(&bus, LC584_WIN_REGS);
		}
	printf("%d ns between two bus cycles, %u words each:\n", adapter_gap(0), passes * 4 * WORDS_N);
	for (k = 0; k < 5; k++)
		printf("%2u an instruction: %4u ns a word, %u wrong\n", 1u << k, (unsigned)(ns[k] / (passes * 4 * WORDS_N)), bad[k]);
	printf("%u cycles without an answer\n", berr);
	return berr != 0 || first != 0;
}

/*
 * ad dma: samples of the buffer memory, every one, every 2nd and every 10th, by the processor's reads and by the DMA
 * controller, as words and as bytes (the sample's half of the word alone, which come packed). Time a sample, with the set-up,
 * and whether they are right. Overwrites a block of each channel's buffer memory.
 */
#define DMA_N		1024u
#define DMA_STEP	10u
static int dma_test(unsigned passes)
{
	static const unsigned step[] = { 1, 2, DMA_STEP }, count[] = { DMA_N, 104 };
	static uint16_t want[DMA_N * DMA_STEP + 1], got[DMA_N];
	static uint16_t *dma;
	static uint32_t seed = 1;
	const uint32_t at = 32 * 1024 - 1;		/* all of it in one page: 128 KB */
	unsigned bad[2][3][3] = { { { 0 } } }, berr = 0, first = 0, p, ch, c, s, m, i;
	uint64_t ns[2][3][3] = { { { 0 } } }, t0;
	uint16_t stale;
	uint8_t v;
	int rv;

	rv = edma_init();
	if (rv != 0) {
		printf("ad dma: no DMA controller: %s\n", strerror(-rv));
		return 1;
	}
	if (dma == NULL && (dma = rtems_cache_coherent_allocate(DMA_N * sizeof(*dma), 64, 0)) == NULL) {
		printf("ad dma: no memory\n");
		return 1;
	}
	l584_bg_stop();
	for (p = 0; p < passes; p++)
		for (ch = 0; ch < 4; ch++) {
			const uint32_t a = LC584_BUF(ch) + 2 * at;

			for (i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
				seed = seed * 1664525u + 1013904223u;
				want[i] = (uint16_t)(seed >> 16);
			}
			lc584_window(&bus, LC584_WIN_BUF);
			if (bus_write16_block(&bus, a, want, sizeof(want) / sizeof(want[0])) != 0)
				berr++;
			for (c = 0; c < 2; c++)
				for (s = 0; s < 3; s++)
					for (m = 0; m < 3; m++) {
						const uint32_t from = a + 2 * step[s];	/* each read gives the word of the one before */
						const uintptr_t cs0 = ADAPTER_CS0 + (from & (BUS_WINDOW - 1));

						memset(dma, 0, DMA_N * sizeof(*dma));
						memset(got, 0, sizeof(got));
						if (bus_read16(&bus, a, &stale) != 0)
							berr++;
						t0 = rtems_clock_get_uptime_nanoseconds();
						if (m == 0)
							rv = step[s] == 1 ? bus_read16_burst(&bus, from, got, count[c]) :
							    bus_read16_stride(&bus, from, 2 * step[s], got, count[c]);
						else
							rv = edma_read(cs0, dma, m == 1 ? 2 : 1, (int)(2 * step[s]), count[c]);
						ns[c][s][m] += rtems_clock_get_uptime_nanoseconds() - t0;
						if (rv != 0 && m != 0) {
							lc584_window(&bus, LC584_WIN_REGS);
							printf("ad dma: ch%u, %u samples, every %u.: %s; no more DMA until the next start\n",
							    ch + 1, count[c], step[s], strerror(-rv));
							return 1;
						}
						if (rv != 0 || bus_read16(&bus, a, &stale) != 0)	/* (finds a BERR of the DMA, too) */
							berr++;
						for (i = 0; i < count[c]; i++) {
							/* the high byte of the board's word is the low one of the GPMC's */
							v = m == 0 ? (uint8_t)(got[i] >> 8) : m == 1 ? (uint8_t)dma[i] : ((uint8_t *)dma)[i];
							if (v == want[i * step[s]] >> 8)
								continue;
							if (first++ == 0)
								printf("ch%u, every %u., %s, sample %u: %02x and not %02x\n", ch + 1, step[s],
								    m == 0 ? "processor" : m == 1 ? "DMA words" : "DMA bytes", i, v,
								    want[i * step[s]] >> 8);
							bad[c][s][m]++;
						}
					}
			lc584_window(&bus, LC584_WIN_REGS);
		}
	printf("%d ns between two bus cycles, %u times each; ns a sample by the processor, by DMA in words, in bytes; wrong ones\n",
	    adapter_gap(0), passes * 4);
	for (c = 0; c < 2; c++)
		for (s = 0; s < 3; s++) {
			printf("%4u samples, every %2u.: ", count[c], step[s]);
			for (m = 0; m < 3; m++)
				printf(" %4u", (unsigned)(ns[c][s][m] / (passes * 4 * count[c])));
			printf(";  %u %u %u\n", bad[c][s][0], bad[c][s][1], bad[c][s][2]);
		}
	printf("%u cycles without an answer; traces %s\n", berr, adapter_dma(-1) ? "by DMA" : "by the processor");
	return berr != 0 || first != 0;
}

static void clock_bck_print(void)
{
	int cycle;
	const double mhz = clock_bck(&cycle);

	printf("BCK measured: %.2f MHz (a silent cycle by hand: %d ns)\n", mhz, cycle);
}

/*
 * clock			what is set, and BCK measured
 * clock <MHz> [<ns>]		HBCKC, and its edge after BCK's (the rate's own); also before ad init, to look at both with a probe
 * clock scan [<MHz> [<ns>]]	every so many ns of HBCKC's period tried (32 MHz, 1.25 ns); ends at the best one
 * clock test [<passes>]	registers, buffer memory and transfers at the clock there is, X1's too
 * clock save			for the next start
 * clock forget			the saved setting deleted: X1 is back in use, or the default (32 MHz) at the next start
 */
static int cmd_clock(int argc, char **argv)
{
	const struct clkgen_rate *r;
	struct clock_run q;
	unsigned i, step, passes;
	bool ok;

	if (argc >= 2 && strcmp(argv[1], "test") == 0) {
		passes = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 20;
		if (!lc584_ready || passes == 0 || passes > 1000) {
			printf("clock test [<passes, 1..1000>], after lc584 init\n");
			return 1;
		}
		ok = clock_ref(&q) && clock_run(&q, passes);
		printf("clock test, %u passes: ", q.passes);
		clock_run_print(&q, ok);
		return !ok;
	}
	if (argc == 2 && strcmp(argv[1], "forget") == 0) {
		clk.rate = NULL;
		if (sd_mount() != 0 || (unlink(CLOCK_FILE) != 0 && errno != ENOENT) || sd_flush() != 0) {
			printf("clock forget: %s NOT deleted\n", CLOCK_FILE);
			return 1;
		}
		printf("clock forget: done\n");
		return 0;
	}
	if (need_i2c(I2C_ADAPTER) != 0)
		return 1;
	if (clkgen_probe(&clk_io) != 0) {
		printf("clock: no generator at 0x%02x on the adapter's I2C: BCK and HBCKC 16 MHz from X1\n", CLKGEN_ADDR);
		if (argc == 1 && bus_ready && clk.rate == NULL)
			clock_bck_print();
		return argc != 1;
	}
	if (argc == 1) {
		if (clk.rate == NULL) {
			printf("clock: a generator, not set yet: clock <MHz>, or ad init\n");
			return 0;
		}
		clock_print();
		ok = clkgen_is(&clk_io, clk.rate, clk.delay);
		printf("the chip: %s\n", ok ? "locked, set like that" : "NOT set like that, or not locked");
		if (bus_ready && ok)
			clock_bck_print();
		return !ok;
	}
	if (strcmp(argv[1], "save") == 0) {
		if (clk.rate == NULL) {
			printf("clock save: nothing is set\n");
			return 1;
		}
		return clock_save() != 0;
	}
	if (strcmp(argv[1], "scan") == 0) {
		r = clkgen_rate_find(argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 32);
		step = (unsigned)lround((argc > 3 ? strtod(argv[3], NULL) : 1.25) / CLKGEN_STEP_NS);
		if (lc584_ready && clk.rate != NULL && r != NULL && step >= 1 && step <= clkgen_steps(r) / 4)
			return clock_scan(r, step);
	} else if ((r = clkgen_rate_find((unsigned)strtoul(argv[1], NULL, 10))) != NULL) {
		const double ns = argc > 2 ? strtod(argv[2], NULL) : r->delay * CLKGEN_STEP_NS;

		if (ns >= 0 && ns < clkgen_steps(r) * CLKGEN_STEP_NS) {
			if (bus_ready && lc584_ready)
				l584_bg_stop();
			if (clock_set(r, (unsigned)lround(ns / CLKGEN_STEP_NS) % clkgen_steps(r)) != 0)
				return 1;
			clock_print();
			return 0;
		}
	}
	printf("usage: clock [<MHz> [<ns after BCK>] | scan [<MHz> [<step ns>]] | test [<passes>] | save | forget]\n"
	    "  scan: after ad init and lc584 init. MHz:");
	for (i = 0; (r = clkgen_rate(i)) != NULL; i++)
		printf(" %u", r->mhz);
	printf("\n");
	return 1;
}

/*
 * trig584 probe <shots> [<points>]: triggered records at the present rate, the trigger in the middle. For each the
 * status, the stop block, the time registers, the position from them and the edge lc584_edge() finds next to it on
 * the source. The lock is held, so the wave port waits; it ends at the first shot without a trigger (1 s).
 */
static int l584_probe(unsigned shots, uint32_t n)
{
	struct lc584_acq_info ai;
	unsigned i, good = 0;
	uint64_t t0, dt, sum_ns = 0;
	double x, d, sum = 0, sq = 0;
	uint32_t from, to;
	uint8_t st0, st1;
	unsigned itmb;
	int rv;

	printf("source ch%d %s, code %04x, %u samples of %.2f ns\n", l584.src + 1, l584.falling ? "falling" : "rising",
	    lregs.trig.code, (unsigned)n, lc584_period_ps(&lregs) / 1000.0);
	for (i = 0; i < shots; i++) {
		if (lc584_acq_arm_trig(&bus, &lregs, n, n / 2) != 0 || lc584_acq_poll(&bus, &st0) != 0) {
			printf("arm failed\n");
			return 1;
		}
		t0 = rtems_clock_get_uptime_nanoseconds();
		rv = l584_hw_wait(1000000000u, false);
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		itmb = bus_status(&bus) & STATUS_ITMB;
		if (rv != 1) {
			lc584_acq_poll(&bus, &st1);
			lc584_acq_stop(&bus, &lregs, &ai);
			printf("%u: %s; status %02x at the arm, %02x now, _ITMB %u, stop %u of %u\n", i,
			    rv == 0 ? "no trigger" : rv == -ETIMEDOUT ? "triggered, never complete" : "BERR", st0, st1,
			    itmb != 0, ai.stop, lregs.seglen);
			return 1;
		}
		if ((rv = lc584_acq_take(&bus, &lregs, &ai)) != 0 || (rv = lc584_acq_transfer(&bus, &lregs, &ai)) != 0 ||
		    (rv = lc584_in_read(&bus, &lregs, l584.src, 0, l584_src, n, 1, false)) != 0) {
			printf("%u: readout error %d; status %02x, stop %u of %u, IT %u, RT %lu, MCG %02x\n", i, rv, ai.mtb_st,
			    ai.stop, lregs.seglen, ai.it, (unsigned long)ai.rt, ai.mrt);
			return 1;
		}
		sum_ns += dt;
		/* the edge nearest to the position: from half a record's quarter before it on */
		from = ai.pos > n / 8 ? (uint32_t)ai.pos - n / 8 : 0;
		to = (uint32_t)ai.pos + n / 8 < n ? (uint32_t)ai.pos + n / 8 : n;
		d = NAN;
		while (lc584_edge(l584_src, from, to, l584.level, L584_HYST, l584.falling, &x)) {
			if (isnan(d) || fabs(x - ai.pos) < fabs(d))
				d = x - ai.pos;
			from = (uint32_t)x + 1;
		}
		if (!isnan(d)) {
			good++;
			sum += d;
			sq += d * d;
		}
		if (i < 24)
			printf("%2u: st %02x>%02x itmb %u %5lu us stop %3u IT %4u RT %3lu MCG %02x pos %8.3f edge %+8.3f (%d..%d)\n",
			    i, st0, ai.mtb_st, itmb != 0, (unsigned long)(dt / 1000), ai.stop, ai.it, (unsigned long)ai.rt,
			    ai.mrt, ai.pos, d, ai.min[LC584_FE_REC(l584.src)], ai.max[LC584_FE_REC(l584.src)]);
	}
	printf("%u of %u with the edge; less the position: mean %.3f samples (%.3f ns), rms about it %.3f; wait %.0f us\n",
	    good, shots, good ? sum / good : 0, good ? sum / good * lc584_period_ps(&lregs) / 1000.0 : 0,
	    good ? sqrt(fmax(0, sq / good - sum / good * sum / good)) : 0, (double)sum_ns / 1000 / shots);
	return 0;
}

/*
 * trig584 [<1..4> <pos|neg> <level div> [dc|ac|lfrej|hfrej|hf]]: the LC584's edge trigger. In software (lc584_edge(), which
 * takes no coupling), or in hardware (DC if none is given; HF only rising, and AC with a SMART trigger):
 *   trig584 <1..4> win <level div> dc|ac|lfrej|hfrej <div>	(hardware, edge) when the signal leaves the level +- div (docs/12 §11.49)
 *   trig584 ext|ext5 pos|neg|win <level V> ...	(hardware) the external input, 1.2 V or through its divider 6 V: every level that the
 *				channels have in div is in volts; trig584 ext50 on|off: on 50 ohm
 *   trig584 line pos|neg	(hardware) the mains, an edge trigger whatever the type is (docs/12 §11.50)
 *   trig584 hw on|off		(on after lc584 init; off disconnects the trigger's sources)
 *   trig584 cpl dc|ac|lfrej|hfrej|hf, trig584 code <threshold DAC, hex>, trig584 skew <ps>	(hardware only)
 *   trig584 probe <shots> [<points>]	l584_probe()
 *   trig584 edge | width|interval [lt <ns>] [gt <ns>] | dropout gt <ns>	the SMART triggers (lc584_smart_set); slope neg: negative pulses,
 *				falling edges
 *   trig584 runt [lt <ns>] [gt <ns>], trig584 upper <div>	pulses that cross the level but not the upper one; neg: the other way
 *   trig584 slew [lt <ns>] [gt <ns>]	edges by their time from the level to the upper one; neg: from the upper one down
 *   trig584 std		the delay lines' factory curves from the board's EEPROM
 */
static void l584_log(void *arg, const char *fmt, ...)
{
	va_list ap;

	(void)arg;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static void l584_delay_us(unsigned us)
{
	rtems_counter_delay_nanoseconds(us * 1000u);
}

/* the delay lines' factory curves; with log also all of the EEPROM's bytes, 32 a line: a copy for a new chip */
static int l584_std_load(model_log_fn log)
{
	static uint8_t ee[LC584_EE_SIZE];
	unsigned i, k;
	int rv = lc584_ee_read(&bus, ee, l584_delay_us, log, NULL);

	if (log != NULL && rv != 0)
		log(NULL, "   EEPROM: error %d\n", rv);
	if (rv != 0)
		return rv;
	for (i = 0; log != NULL && i < LC584_EE_SIZE; i += 32) {
		log(NULL, "ee %03x ", i);
		for (k = 0; k < 32; k++)
			log(NULL, "%02x", ee[i + k]);
		log(NULL, "\n");
	}
	return lc584_std_parse(&lregs, ee, log, NULL);
}

/* once: without them the times are some ns off, and there are none below 100 ns */
static void l584_std_try(void)
{
	if (lregs.std_valid || l584.std_tried)
		return;
	l584.std_tried = true;
	if (l584_std_load(NULL) != 0)
		printf("trig584: no factory curves of the delay lines\n");
}

/* "1" .. "4", "ext", "ext5", "line", or -1 */
static int l584_src_of(const char *s)
{
	return s[0] >= '1' && s[0] <= '4' && s[1] == 0 ? s[0] - '1' : strcmp(s, "ext") == 0 || strcmp(s, "ext5") == 0 ? LC584_SRC_EXT :
	    strcmp(s, "line") == 0 ? LC584_SRC_LINE : -1;
}

static const char *l584_src_name(void)
{
	static const char *const names[] = { "ch1", "ch2", "ch3", "ch4", "EXT", "line" };

	return l584.src == LC584_SRC_EXT && lregs.ext.div5 ? "EXT/5" : names[l584.src];
}

static int cmd_trig584(int argc, char **argv)
{
	static const char *const tests[] = { ">=", "<=", "inside", "outside", "any time" };
	static const char *const types[] = { "edge", "width", "interval", "dropout", "runt", "slew" };
	static const struct { const char *name; uint8_t cpl; } cpls[] = {
		{ "dc", LTC_DC }, { "ac", LTC_AC }, { "lfrej", LTC_LFREJ }, { "hfrej", LTC_HFREJ },
		{ "hf", LTC_HF },
	};
	const unsigned ncpl = sizeof(cpls) / sizeof(cpls[0]);
	const bool win = argc == 6 && strcmp(argv[2], "win") == 0;
	const double size = win ? strtod(argv[5], NULL) : 0;
	const int src = argc >= 3 ? l584_src_of(argv[1]) : -1;
	const bool ext = src == LC584_SRC_EXT, ext5 = ext && argv[1][3] == '5';
	const double least = ext ? 0.05 : 0.1, most = !ext ? 8 : ext5 ? 2 * (double)LC584_EXT5_MAX_V : 2 * (double)LC584_EXT_MAX_V;
	double lvl = argc >= 4 ? strtod(argv[3], NULL) * LC584_COUNTS_PER_DIV : 0;
	const bool set = src == LC584_SRC_LINE ? argc == 3 : src >= 0 && (argc == 4 || argc == 5 || win);
	unsigned i, n;
	int rv = 0;

	if (set && (win || strcmp(argv[2], "pos") == 0 || strcmp(argv[2], "neg") == 0)) {
		for (i = 0; argc >= 5 && i < ncpl && strcmp(argv[4], cpls[i].name) != 0; i++)
			;
		if (i == ncpl || (cpls[i].cpl == LTC_HF && argv[2][0] != 'p') || (win && !(l584.hw && size >= least && size <= most)) ||
		    (src > 3 && !l584.hw) || (ext && !(fabs(lvl) <= most / 2 * 1.001 * LC584_COUNTS_PER_DIV)))
			goto usage;
		if (ext) {
			l584_std_try();
			lregs.ext.div5 = ext5;		/* lc584_trig_set() writes it */
		}
		l584.window = (float)(size * LC584_COUNTS_PER_DIV);
		l584.cpl = cpls[i].cpl;
		l584.src = src;
		l584.falling = argv[2][0] == 'n';
		l584.level = (float)(ext ? lvl : lvl < -127 ? -127 : lvl > 127 ? 127 : lvl);
		rv = l584.hw ? l584_trig_apply() : 0;
	} else if (argc >= 3 && lc584_ready && strcmp(argv[1], "hw") == 0) {
		l584_bg_stop();
		l584.hw = strcmp(argv[2], "on") == 0;
		if (!l584.hw && l584.src > 3) {		/* the software trigger has the four records alone */
			l584.src = 0;
			l584.level = 0;
		}
		rv = l584.hw ? l584_trig_apply() : lc584_trig_off(&bus, &lregs, delay_ms, NULL);
	} else if (argc == 3 && lc584_ready && strcmp(argv[1], "ext50") == 0) {
		rv = lc584_ext_set(&bus, &lregs, lregs.ext.div5, strcmp(argv[2], "on") == 0);
		if (rv == 0 && l584.hw && l584.src == LC584_SRC_EXT)
			rv = l584_trig_apply();		/* waits for the relay */
		printf("trig584: EXT on %s\n", lregs.ext.ohm50 ? "50 ohm" : "1 Mohm");
		return rv != 0;
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "cpl") == 0) {
		for (i = 0; i < ncpl && strcmp(argv[2], cpls[i].name) != 0; i++)
			;
		if (i == ncpl || (cpls[i].cpl == LTC_HF && (l584.falling || l584.window > 0)))
			goto usage;
		l584.cpl = cpls[i].cpl;
		rv = l584_trig_apply();
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "code") == 0) {
		rv = lc584_trig_set(&bus, &lregs, l584.src, l584.falling, lregs.trig.cpl, (uint16_t)hex(argv[2]), delay_ms, NULL);
	} else if (argc == 2 && lc584_ready && strcmp(argv[1], "std") == 0) {
		rv = l584_std_load(l584_log);
	} else if (argc >= 2 && l584.hw && (strcmp(argv[1], "edge") == 0 || strcmp(argv[1], "width") == 0 ||
	    strcmp(argv[1], "interval") == 0 || strcmp(argv[1], "dropout") == 0 || strcmp(argv[1], "runt") == 0 ||
	    strcmp(argv[1], "slew") == 0)) {
		const int type = argv[1][0] == 'e' ? LSM_EDGE : argv[1][0] == 'w' ? LSM_WIDTH :
		    argv[1][0] == 'i' ? LSM_INTERVAL : argv[1][0] == 'd' ? LSM_DROPOUT :
		    argv[1][0] == 'r' ? LSM_RUNT : LSM_SLEW;
		uint64_t lim[2] = { 0, 0 };

		for (i = 2; i + 1 < (unsigned)argc && (strcmp(argv[i], "lt") == 0 || strcmp(argv[i], "gt") == 0); i += 2) {
			const double ns = strtod(argv[i + 1], NULL);

			lim[argv[i][0] == 'g'] = ns >= 0.1 && ns <= 20e9 ? (uint64_t)(ns * 1000 + 0.5) : 1;
		}
		if (i != (unsigned)argc || (type == LSM_EDGE && argc != 2) ||
		    (type != LSM_EDGE && type < LSM_RUNT && argc == 2))
			goto usage;
		if (type != LSM_EDGE)
			l584_std_try();
		rv = lc584_smart_set(&lregs, type, lim[0], lim[1]);
		if (rv == -ENOENT) {
			printf("trig584: below 100 ns only with the factory curves (trig584 std)\n");
			return 1;
		}
		if (rv != 0)
			goto usage;
		rv = l584_trig_apply();
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "holdoff") == 0) {
		const struct lc584_hold was = lregs.hold;
		const double v = argc == 4 ? strtod(argv[3], NULL) : 0;

		if (argc == 3 && strcmp(argv[2], "off") == 0) {
			rv = lc584_hold_set(&lregs, 0, 0);
		} else if (argc == 4 && strcmp(argv[2], "time") == 0 && v >= 1 && v <= 21e9) {
			l584_std_try();
			rv = lc584_hold_set(&lregs, (uint64_t)(v * 1000 + 0.5), 0);
		} else if (argc == 4 && strcmp(argv[2], "events") == 0 && v >= 1 && v <= LC584_HOLD_EVENTS_MAX) {
			l584_std_try();
			rv = lc584_hold_set(&lregs, 0, (uint32_t)v);
		} else {
			goto usage;
		}
		if (rv == -ENOENT) {
			printf("trig584: below 100 ns only with the factory curves (trig584 std)\n");
			return 1;
		}
		if (rv != 0)
			goto usage;
		if (lregs.hold.ps != was.ps || lregs.hold.events != was.events)		/* the same: the count goes on */
			rv = l584_trig_apply();
	} else if (argc == 3 && l584.hw && strcmp(argv[1], "upper") == 0) {
		char *end;

		lvl = strtod(argv[2], &end) * LC584_COUNTS_PER_DIV;
		if (*end != 0 || !(lvl >= -8 * LC584_COUNTS_PER_DIV && lvl <= 8 * LC584_COUNTS_PER_DIV))
			goto usage;
		l584.upper = (float)lvl;
		rv = l584_trig_apply();
	} else if (argc >= 3 && strcmp(argv[1], "skew") == 0) {
		lregs.trig_skew_ps = (int32_t)strtol(argv[2], NULL, 10);
	} else if (argc >= 3 && l584.hw && strcmp(argv[1], "probe") == 0) {
		i = (unsigned)strtoul(argv[2], NULL, 10);
		n = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 10) : 1072;
		if (i < 1 || i > 1000 || n < LC584_ACQ_MIN || n > 20000 || l584.src > 3)
			goto usage;
		l584_bg_stop();
		if (!lregs.trig.on && l584_trig_apply() != 0)
			return 1;
		return l584_probe(i, n);
	} else if (argc != 1) {
		goto usage;
	}
	printf("trig584: %s %s, ", l584_src_name(), l584_slope() == WAVE_SLOPE_WINDOW ? "window" : l584.falling ? "falling" : "rising");
	if (l584.src < 4)
		printf("%.1f counts (%.2f div), ", (double)l584.level, (double)l584.level / LC584_COUNTS_PER_DIV);
	else if (l584.src == LC584_SRC_EXT)
		printf("%.3f V, %s, ", (double)l584.level / LC584_COUNTS_PER_DIV, lregs.ext.ohm50 ? "50 ohm" : "1 Mohm");
	if (!l584.hw)
		printf("software\n");
	else {
		for (i = 0; i < ncpl - 1 && cpls[i].cpl != (lregs.trig.cpl & ~LTC_WINDOW); i++)
			;
		printf("hardware, code %04x, coupling %s, skew %ld ps\n", lregs.trig.code, cpls[i].name, (long)lregs.trig_skew_ps);
	}
	if (l584.hw && lregs.smart.type != LSM_EDGE)
		printf("trig584: %s %s %.3f%s%.3f ns\n", types[lregs.smart.type],
		    tests[lregs.smart.test], lregs.smart.ps[0] / 1000.0,
		    lregs.smart.test == LSL_IN || lregs.smart.test == LSL_OUT ? " .. " : ", ",
		    lregs.smart.ps[1] / 1000.0);
	if (l584_slope() == WAVE_SLOPE_WINDOW)
		printf("trig584: leaving %.2f .. %.2f %s, second code %04x\n", (double)(l584.level - l584.window) / LC584_COUNTS_PER_DIV,
		    (double)(l584.level + l584.window) / LC584_COUNTS_PER_DIV, l584.src == LC584_SRC_EXT ? "V" : "div", lregs.second);
	if (l584.hw && lregs.smart.type == LSM_EDGE && lregs.hold.ps != 0)
		printf("trig584: hold-off %.3f ns\n", lregs.hold.ps / 1000.0);
	if (l584.hw && lregs.smart.type == LSM_EDGE && lregs.hold.events != 0)
		printf("trig584: hold-off %lu events\n", (unsigned long)lregs.hold.events);
	if (l584.hw && lregs.smart.type >= LSM_RUNT)
		printf("trig584: between %.2f and %.2f div%s, second code %04x\n", (double)l584.level / LC584_COUNTS_PER_DIV,
		    (double)l584.upper / LC584_COUNTS_PER_DIV, l584.upper > l584.level ? "" : " (the upper level is not above the lower)",
		    lregs.second);
	if (rv != 0)
		printf("trig584: error %d\n", rv);
	return rv != 0;
usage:
	printf("usage: trig584 [<1..4> <pos|neg> <level div> [dc|ac|lfrej|hfrej|hf] | hw on|off | skew <ps>]	(hf: pos)\n"
	    "       with hw on: trig584 ext|ext5 as the channels, all levels in V (1.2 V, 6 V) | ext50 on|off | line pos|neg |\n"
	    "       with hw on: trig584 <1..4> win <level div> dc|ac|lfrej|hfrej <div> (0.1 .. 8 each way) |\n"
	    "       cpl dc|ac|lfrej|hfrej|hf | code <hex> | probe <shots 1..1000> [<points>] |\n"
	    "       edge | width|interval [lt <ns>] [gt <ns>] | dropout gt <ns> (2 ns, widths 0.6 ns, .. 20 s) | std |\n"
	    "       runt|slew [lt <ns>] [gt <ns>] | upper <div>	(the level is the lower one) |\n"
	    "       holdoff off | time <ns> (2 ns .. 20 s) | events <1..%u>	(with edge)\n", LC584_HOLD_EVENTS_MAX);
	return 1;
}

/*
 * calbnc [default | <cal|off|passfail|trigout|trigrdy|dc> [square|pulse] [<Hz>] [<mV>]]: the CAL BNC as UTILITIES,
 * CAL BNC Setup sets it (lc584_calbnc). What is left out stays as it was; Hz 500 .. 2000000 in 1-2-5 steps, mV
 * 50 .. 1000 into 1 Mohm. Alone it shows the set-up.
 */
/*
 * roll584 <us a sample> <blocks> [word|byte]: the roll probe (docs/12 §11.21). Arms a free-running acquisition at
 * that sample period with roll on, polls letter a's reference chip every tick for a block (ST bit 7), acknowledges
 * it and reads its 64 samples of each channel from the data ports (the first block's first 8 dropped, as 9.3.0),
 * then stops. Prints the block times, the status bytes and the samples of BNC 1.
 */
#define ROLL_PROBE_MAX	400u
static uint16_t roll_probe[4][ROLL_PROBE_MAX * LC584_MAM_BLOCK];

static int cmd_roll584(int argc, char **argv)
{
	static uint32_t t_us[ROLL_PROBE_MAX];
	static uint8_t st_seen[ROLL_PROBE_MAX], st_after[ROLL_PROBE_MAX];
	static uint16_t polls[ROLL_PROBE_MAX];
	struct lc584_acq_info ai;
	unsigned blocks, nb = 0, i, ch, keep, idle = 0;
	double us;
	uint64_t ps, t0 = rtems_clock_get_uptime_nanoseconds(), limit_ns;
	uint32_t n;
	bool bytes;
	uint8_t st, st0, st1;
	int rv = 0;

	if (argc == 1) {
		printf("roll: %s, %u samples a point, points written %lu, blocks %lu, lost %lu, starts %lu\n",
		    l584r.on ? "on" : "off", (unsigned)l584r.decim, (unsigned long)l584r.wr,
		    (unsigned long)l584r.blocks, (unsigned long)l584r.lost, (unsigned long)l584r.starts);
		return 0;
	}
	if (argc < 3 || (us = strtod(argv[1], NULL)) < 0.01 || us > 100000 || (blocks = strtoul(argv[2], NULL, 0)) < 1 ||
	    blocks > ROLL_PROBE_MAX || (argc > 3 && strcmp(argv[3], "word") != 0 && strcmp(argv[3], "byte") != 0)) {
		printf("usage: roll584 [<us a sample> <blocks 1..%u> [word|byte]] (none: the wave port's roll)\n",
		    ROLL_PROBE_MAX);
		return 1;
	}
	if (!lc584_ready) {
		printf("roll584: after lc584 init\n");
		return 1;
	}
	bytes = argc > 3 && strcmp(argv[3], "byte") == 0;
	l584_bg_stop();
	ps = (uint64_t)(us * 1e6 + 0.5);
	n = lc584_rate_best(&lregs, ps, ps);
	if (n == 0 || lc584_rate_set(&lregs, n) != 0 || lc584_period_ps(&lregs) != ps) {
		printf("roll584: %.3f us is not a sample period of the LC584\n", us);
		return 1;
	}
	printf("roll584: %.3f us a sample, a block of 64 every %.3f ms, %s reads\n", us, us * 64 / 1000,
	    bytes ? "two byte" : "word");
	if (lc584_acq_arm(&bus, &lregs, 10000) != 0 || lc584_roll_st(&bus, 0, &st0) != 0 ||
	    lc584_roll_st(&bus, 1, &st1) != 0) {
		printf("roll584: arm failed\n");
		return 1;
	}
	printf("ST after the arm: a %02x b %02x\n", st0, st1);
	if (lc584_roll_on(&bus) != 0 || lc584_roll_st(&bus, 0, &st0) != 0 || lc584_roll_st(&bus, 1, &st1) != 0) {
		printf("roll584: roll on failed\n");
		rv = 1;
		goto stop;
	}
	printf("ST after roll on: a %02x b %02x\n", st0, st1);
	t0 = rtems_clock_get_uptime_nanoseconds();
	limit_ns = (uint64_t)(us * 1000 * 64 * (blocks + 4)) + 500000000u;
	while (nb < blocks && rtems_clock_get_uptime_nanoseconds() - t0 < limit_ns) {
		if (lc584_roll_st(&bus, 0, &st) != 0) {
			rv = 1;
			break;
		}
		if (!(st & MAM_ST_BLOCK)) {
			idle++;
			rtems_task_wake_after(1);
			continue;
		}
		t_us[nb] = (uint32_t)((rtems_clock_get_uptime_nanoseconds() - t0) / 1000);
		st_seen[nb] = st;
		polls[nb] = (uint16_t)(idle < 65535 ? idle : 65535);
		idle = 0;
		if (lc584_roll_ack(&bus, 0, st) != 0) {
			rv = 1;
			break;
		}
		for (ch = 0; ch < 4 && rv == 0; ch++)
			rv = lc584_roll_read(&bus, (int)ch, &roll_probe[ch][nb * LC584_MAM_BLOCK], LC584_MAM_BLOCK, bytes);
		if (rv != 0 || lc584_roll_st(&bus, 0, &st_after[nb]) != 0) {
			rv = 1;
			break;
		}
		nb++;
	}
stop:
	l584_roll_halt(&ai);
	printf("%u blocks in %.1f ms (asked %u); MTB status at the stop %02x\n", nb,
	    (rtems_clock_get_uptime_nanoseconds() - t0) / 1e6, blocks, ai.mtb_st);
	if (nb == 0)
		return 1;
	printf("block   t us  dt us  ST  ST after  idle polls\n");
	for (i = 0; i < nb; i++)
		if (i < 12 || i + 3 >= nb)
			printf("%5u %7lu %6ld  %02x  %02x  %u\n", i, (unsigned long)t_us[i],
			    i ? (long)(t_us[i] - t_us[i - 1]) : 0L, st_seen[i], st_after[i], polls[i]);
	if (nb > 2)
		printf("mean interval %.1f us (expected %.1f)\n", (t_us[nb - 1] - t_us[0]) / (double)(nb - 1), us * 64);
	for (ch = 0; ch < 4; ch++) {
		const uint16_t *d = roll_probe[ch];
		unsigned hmin = 255, hmax = 0, lmin = 255, lmax = 0;
		int8_t h;

		keep = nb * LC584_MAM_BLOCK;
		for (i = 8; i < keep; i++) {
			h = (int8_t)(d[i] >> 8);
			hmin = (unsigned)(h + 128) < hmin ? (unsigned)(h + 128) : hmin;
			hmax = (unsigned)(h + 128) > hmax ? (unsigned)(h + 128) : hmax;
			lmin = (d[i] & 0xff) < lmin ? (d[i] & 0xff) : lmin;
			lmax = (d[i] & 0xff) > lmax ? (d[i] & 0xff) : lmax;
		}
		printf("BNC %u: high byte %d..%d (signed), low byte %02x..%02x\n", ch + 1, (int)hmin - 128,
		    (int)hmax - 128, lmin, lmax);
	}
	printf("BNC 1, the first 32 words:");
	for (i = 0; i < 32 && i < nb * LC584_MAM_BLOCK; i++)
		printf("%s%04x", i % 16 ? " " : "\n  ", roll_probe[0][i]);
	printf("\nBNC 1, the mean of the high byte (signed) a block:");
	for (i = 0; i < nb && i < 64; i++) {
		long sum = 0;
		unsigned j;

		for (j = i ? 0 : 8; j < LC584_MAM_BLOCK; j++)
			sum += (int8_t)(roll_probe[0][i * LC584_MAM_BLOCK + j] >> 8);
		printf("%s%4ld", i % 16 ? " " : "\n  ", sum / (long)(LC584_MAM_BLOCK - (i ? 0 : 8)));
	}
	printf("\n");
	return rv;
}

static int cmd_calbnc(int argc, char **argv)
{
	const struct lc584_calbnc *c = &lregs.calbnc;
	unsigned long hz = c->hz, mv = c->mv;
	int i = 2, mode = c->mode, rv;
	bool pulse = c->pulse;
	char *end;

	if (!lc584_ready) {
		printf("calbnc: after lc584 init\n");
		return 1;
	}
	if (argc == 2 && strcmp(argv[1], "default") == 0) {
		mode = LCB_CAL;
		pulse = false;
		hz = LCB_HZ_DEFAULT;
		mv = LCB_MV_DEFAULT;
	} else if (argc >= 2) {
		for (mode = 0; mode < LCB_MODES && strcmp(argv[1], lc584_calbnc_names[mode]) != 0; mode++)
			;
		if (i < argc && (strcmp(argv[i], "square") == 0 || strcmp(argv[i], "pulse") == 0))
			pulse = argv[i++][0] == 'p';
		if (i < argc) {
			hz = strtoul(argv[i], &end, 10);
			i += *end == '\0';
		}
		if (i < argc) {
			mv = strtoul(argv[i], &end, 10);
			i += *end == '\0';
		}
	}
	rv = argc < 2 ? 0 : i < argc || hz > UINT32_MAX || mv > LCB_MV_MAX ? -EINVAL :
	    lc584_calbnc(&bus, &lregs, mode, pulse, (uint32_t)hz, (unsigned)mv);
	if (rv == -EINVAL) {
		printf("usage: calbnc [default | <cal|off|passfail|trigout|trigrdy|dc> [square|pulse] [<Hz 500..2000000, "
		    "1-2-5>] [<mV 50..1000>]]\n");
		return 1;
	}
	if (rv != 0) {
		printf("calbnc: bus error\n");
		return 1;
	}
	printf("calbnc: %s%s, %u Hz, %u mV (latch %02x)\n", lc584_calbnc_names[c->mode],
	    c->mode == LCB_CAL ? (c->pulse ? " pulse" : " square") : "", (unsigned)c->hz, (unsigned)c->mv,
	    lregs.calosc);
	return 0;
}

/*
 * vcal584 <1..4> <range> <gain> <zero> <codes per div>: one entry of the LC584's V/div table, DAC codes in hex, the
 * offset slope decimal with its sign. cal save keeps the table with the ADC trims lc584 trim set last, and lc584
 * init sets those again from the file. tools/lc584_proto/gaincal/vcal584.py sends both from cal_frame*.json.
 * vcal584 alone shows the table.
 */
static int cmd_vcal584(int argc, char **argv)
{
	int k = argc == 6 ? (int)strtol(argv[1], NULL, 10) - 1 : -1, range = argc == 6 ? fe_range(argv[2]) : -1;
	struct lc584_vcal *v;
	char *end;
	double pd;

	if (argc == 1) {
		cal_show();
		return 0;
	}
	pd = argc == 6 ? strtod(argv[5], &end) : 0;
	if (k < 0 || k > 3 || range < M93_RANGE_MIN || hex(argv[3]) > LDAC_CODE_MAX || hex(argv[4]) > LDAC_CODE_MAX ||
	    *end != 0 || pd == 0) {
		printf("usage: vcal584 [<1..4> <2m..5> <gain hex> <zero hex> <offset codes per div>]\n");
		return 1;
	}
	v = &lregs.vcal[k][range - M93_RANGE_MIN];
	v->gain = (uint16_t)hex(argv[3]);
	v->zero = (uint16_t)hex(argv[4]);
	v->per_div = (float)pd;
	v->valid = true;
	return 0;
}

/*
 * ilv584 <set> <1..4> <gain x4> <offset x4> <delay x4>: a digitizer's ADCs a..d in an interleave set (4f, 2, 2f, 1, 1f,
 * 1ff; struct lc584_ilv), all decimal, gains and offsets as steps to add to its trims;
 * ilv584 ref <1..4> <gain> <offset>: a digitizer's level against digitizer 1's, in steps;
 * ilv584 default; ilv584 alone shows them. cal save keeps them. From tools/ilvcal584.py.
 */
static int cmd_ilv584(int argc, char **argv)
{
	const int dig = argc >= 3 ? (int)strtol(argv[2], NULL, 10) - 1 : -1;
	int v[12], i, d, set;

	if (argc == 1) {
		for (set = 0; set < LC584_ILVS; set++)
			for (d = 0; d < 4; d++) {
				const struct lc584_ilv *l = &lregs.ilv[set];

				printf("%-3s %d: gain %d %d %d %d  offset %d %d %d %d  delay %u %u %u %u\n", lc584_ilv_names[set],
				    d + 1, l->gain[d][0], l->gain[d][1], l->gain[d][2], l->gain[d][3], l->offset[d][0],
				    l->offset[d][1], l->offset[d][2], l->offset[d][3], l->delay[d][0], l->delay[d][1],
				    l->delay[d][2], l->delay[d][3]);
			}
		for (d = 0; d < 4; d++)
			printf("ref %d: gain %d offset %d\n", d + 1, lregs.ref_gain[d], lregs.ref_offset[d]);
		return 0;
	}
	for (i = 0; i < 12 && i + 3 < argc; i++) {
		char *end;

		v[i] = (int)strtol(argv[i + 3], &end, 10);
		if (*end != 0 || v[i] < (i < 8 ? -0x3ff : 0) || v[i] > (i < 8 ? 0x3ff : 0xff))
			goto usage;
	}
	for (set = 0; set < LC584_ILVS && strcmp(argv[1], lc584_ilv_names[set]) != 0; set++)
		;
	if (argc == 2 && strcmp(argv[1], "default") == 0) {
		lc584_ilv_default(&lregs);
	} else if (argc == 5 && strcmp(argv[1], "ref") == 0 && dig >= 0 && dig <= 3) {
		lregs.ref_gain[dig] = (int16_t)v[0];
		lregs.ref_offset[dig] = (int16_t)v[1];
	} else if (argc == 15 && set < LC584_ILVS && dig >= 0 && dig <= 3) {
		for (i = 0; i < 4; i++) {
			lregs.ilv[set].gain[dig][i] = (int16_t)v[i];
			lregs.ilv[set].offset[dig][i] = (int16_t)v[4 + i];
			lregs.ilv[set].delay[dig][i] = (uint8_t)v[8 + i];
		}
	} else {
		goto usage;
	}
	lregs.gen++;
	lregs.trims_known = false;		/* the next acquisition sets them */
	return 0;
usage:
	printf("usage: ilv584 [4f|2|2f|1|1f|1ff <1..4> <gain x4> <offset x4> <delay x4> | ref <1..4> <gain> <offset> | default]\n");
	return 1;
}

/*
 * level584 <1..4> <scale> <centre div> [<half hysteresis div>]: an input's trigger level line: the level that acts, of
 * the nominal codes, is scale x the level set + centre, and half the hysteresis more on a rising edge, less on a falling
 * one; without that it stays as it is. level584 default: the nominal codes; level584 alone shows them. cal save keeps
 * them. From tools/level584.py (scale and centre) and tools/lag584.py (centre and hysteresis).
 */
static int cmd_level584(int argc, char **argv)
{
	const int k = argc >= 4 ? (int)strtol(argv[1], NULL, 10) - 1 : -1;
	char *e1 = NULL, *e2 = NULL, *e3 = NULL;
	int i, rv = 0;

	if (argc == 4 || argc == 5) {
		const float scale = strtof(argv[2], &e1), centre = strtof(argv[3], &e2);
		const float hyst = argc == 5 ? strtof(argv[4], &e3) : lc584_level_hyst(&lregs, k);

		if (*e1 != 0 || *e2 != 0 || (e3 != NULL && *e3 != 0) || lc584_level_set(&lregs, k, scale, centre, hyst) != 0)
			goto usage;
	} else if (argc == 2 && strcmp(argv[1], "default") == 0) {
		memset(lregs.level, 0, sizeof(lregs.level));
	} else if (argc != 1) {
		goto usage;
	}
	if (argc != 1 && lc584_ready && l584.hw)
		rv = l584_trig_apply();
	for (i = 0; i < 4; i++)
		if (lregs.level[i].scale != 0)
			printf("ch%d: level x %.4f %+.4f div, hysteresis %.3f either way\n", i + 1, (double)lregs.level[i].scale,
			    (double)lregs.level[i].centre, (double)lc584_level_hyst(&lregs, i));
		else
			printf("ch%d: nominal, hysteresis %.3f either way\n", i + 1, (double)lc584_level_hyst(&lregs, i));
	if (rv != 0)
		printf("level584: error %d\n", rv);
	return rv != 0;
usage:
	printf("usage: level584 [<1..4> <scale 0.8..1.25> <centre -1..1 div> [<half hysteresis 0..1 div>] | default]\n");
	return 1;
}

/*
 * late584 <1..4> <4f|4|2|2f|1|1f|1ff> <ps>: with the trigger on this input, its mark is that much later in the record; by
 * the set of the channel use and rate as in ilv584, 4 four inputs below 2 GS/s. late584 default: none; late584 alone
 * shows them. cal save keeps them. From tools/late584.py.
 */
static int cmd_late584(int argc, char **argv)
{
	unsigned set = 0;
	char *end;
	int i;

	if (argc == 4) {
		const int k = (int)strtol(argv[1], NULL, 10) - 1, ps = (int)strtol(argv[3], &end, 10);

		while (set <= LC584_ILVS && strcmp(argv[2], lc584_ilv_names[set]) != 0)
			set++;
		if (*end != 0 || end == argv[3] || lc584_late_set(&lregs, k, set, ps) != 0)
			goto usage;
	} else if (argc == 2 && strcmp(argv[1], "default") == 0) {
		memset(lregs.late, 0, sizeof(lregs.late));
	} else if (argc != 1) {
		goto usage;
	}
	if (argc != 1)
		lregs.gen++;		/* an unfinished RIS frame starts again */
	for (i = 0; i < 4; i++) {
		printf("ch%d:", i + 1);
		for (set = 0; set <= LC584_ILVS; set++)
			printf(" %s %d", lc584_ilv_names[set], lregs.late[i][set]);
		printf(" ps\n");
	}
	return 0;
usage:
	printf("usage: late584 [<1..4> <4f|4|2|2f|1|1f|1ff> <-%d..%d ps> | default]\n", LC584_LATE_MAX_PS, LC584_LATE_MAX_PS);
	return 1;
}

/*
 * vvar584 <1..4> att <÷10> <÷100>: the attenuator factors of an input's VAR data (the knots go);
 * vvar584 <1..4> <1|2|5> <code hex> <counts/V> <zero code> <kappa>: one knot of a gain step, codes rising;
 * vvar584 alone: the knots of each input. From cal_frame*.json by tools/lc584_proto/gaincal/vcal584.py; cal save
 * keeps them (lc584_var_att, lc584_var_add, docs/12 §11.20).
 */
static int cmd_vvar584(int argc, char **argv)
{
	int k = argc >= 2 ? (int)strtol(argv[1], NULL, 10) - 1 : -1, rv = -EINVAL, i;
	char *end = NULL;

	if (argc == 1) {
		for (k = 0; k < 4; k++) {
			const struct lc584_var *v = &lregs.var[k];

			printf("ch%d: att %.4f %.3f, knots x1 %u x2 %u x5 %u", k + 1, (double)v->att[0], (double)v->att[1],
			    v->n[0], v->n[1], v->n[2]);
			for (i = 0; i < 3; i++)
				if (v->n[i] != 0)
					printf("; x%d %04x..%04x %.1f..%.1f", i == 0 ? 1 : i == 1 ? 2 : 5, v->k[i][0].code,
					    v->k[i][v->n[i] - 1].code, exp((double)v->k[i][0].ln_s),
					    exp((double)v->k[i][v->n[i] - 1].ln_s));
			printf("\n");
		}
		return 0;
	}
	if (argc == 5 && strcmp(argv[2], "att") == 0)
		rv = lc584_var_att(&lregs, k, strtod(argv[3], NULL), strtod(argv[4], NULL));
	else if (argc == 7)
		rv = lc584_var_add(&lregs, k, (int)strtol(argv[2], &end, 10), hex(argv[3]), strtod(argv[4], NULL),
		    strtod(argv[5], NULL), strtod(argv[6], NULL));
	if (rv != 0) {
		printf("%s\nusage: vvar584 [<1..4> att <÷10> <÷100> | <1..4> <1|2|5> <code hex> <counts/V> <zero> <kappa>]\n",
		    rv == -ENOSPC ? "vvar584: no room for another knot" : "vvar584: refused (order, or a value)");
		return 1;
	}
	return 0;
}

/*
 * lz584 <1..4> <att /1> <att /10> <kappa> <zero x1 x2 x5> <slope x1 x2 x5> <shift /10> <shift gnd>: an input's 50 ohm path
 * against its 1 Mohm one (struct lc584_lz), from tools/lz584.py; lz584 alone shows them. cal save keeps them.
 */
static int cmd_lz584(int argc, char **argv)
{
	struct lc584_lz z;
	float v[11];
	char *end;
	int k, i;

	if (argc == 13) {
		for (i = 0; i < 11; i++) {
			v[i] = strtof(argv[i + 2], &end);
			if (*end != 0)
				break;
		}
		z = (struct lc584_lz){ .att = { v[0], v[1] }, .kappa = v[2], .zero = { v[3], v[4], v[5] },
			.slope = { v[6], v[7], v[8] }, .shift = { v[9], v[10] } };
		if (i == 11 && lc584_lz_set(&lregs, (int)strtol(argv[1], NULL, 10) - 1, &z) == 0)
			argc = 1;
	}
	if (argc != 1) {
		printf("usage: lz584 [<1..4> <att /1> <att /10> <kappa> <zero x1 x2 x5> <slope x1 x2 x5> <shift /10> <shift gnd>]\n");
		return 1;
	}
	for (k = 0; k < 4; k++) {
		const struct lc584_lz *l = &lregs.lz[k];

		if (l->att[0] > 0)
			printf("ch%d: att %.4f %.4f, kappa %.4f, zero %.1f %.1f %.1f, slope %.4f %.4f %.4f, shift %.1f %.1f\n", k + 1,
			    (double)l->att[0], (double)l->att[1], (double)l->kappa, (double)l->zero[0], (double)l->zero[1],
			    (double)l->zero[2], (double)l->slope[0], (double)l->slope[1], (double)l->slope[2], (double)l->shift[0],
			    (double)l->shift[1]);
		else
			printf("ch%d: not measured\n", k + 1);
	}
	return 0;
}

static int cmd_sd(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "mount") == 0)
		return sd_mount() != 0;
	if (argc >= 2 && strcmp(argv[1], "umount") == 0)
		return sd_unmount() != 0;
	printf("usage: sd mount|umount (now %s)\n", sd_is_mounted() ? "mounted at " SD_MOUNT : "not mounted");
	return 1;
}

static int cmd_update(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	return update_install() != 0;
}

static int cmd_reboot(int argc, char **argv)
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

static int cmd_poweroff(int argc, char **argv)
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

static int cmd_resetcause(int argc, char **argv)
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
static int cmd_about(int argc, char **argv)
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

/* the channel part of an LC584 frame header */
static void wave_ch_lc584(struct wave_ch *c, int k)
{
	uint32_t bwl = lregs.fe[k] & (LFE_BWL_200M | LFE_BWL_25M);

	c->counts_per_div = LC584_COUNTS_PER_DIV;
	c->coupling = lregs.cpl[k] == CPL_AC1M ? WAVE_CPL_AC1M : lregs.cpl[k] == CPL_GND ? WAVE_CPL_GND :
	    lregs.cpl[k] == CPL_DC50 ? WAVE_CPL_DC50 : WAVE_CPL_DC1M;
	c->bwl = bwl & LFE_BWL_25M ? WAVE_BWL_25M : bwl ? WAVE_BWL_200M : WAVE_BWL_FULL;
	_Static_assert((int)WAVE_PR_X10 == LPR_X10 && (int)WAVE_PR_CODES == LPR_CODES, "probe codes");
	/* a ProBus probe once probe584 knows it */
	c->flags = (uint8_t)((lregs.overload & (1u << k) ? WAVE_CH_OVERLOAD : 0) |
	    (k == 0 && (lregs.overload & LC584_OVL_EXT) ? WAVE_CH_EXT_OVERLOAD : 0) |
	    (probes.known && (probes.code[k] != LPR_BUS || pb[k].done) ? WAVE_CH_PROBE | (unsigned)probes.code[k] << 4 : 0));
	if (lregs.range[k] == 0)
		return;
	c->volts_per_div = lregs.vdiv[k] > 0 ? lregs.vdiv[k] : (float)m93xx_range_vdiv(lregs.range[k]);
	c->offset_div = lregs.offset_div[k];
	if (pb[k].p.on && lregs.cpl[k] == CPL_DC50) {	/* the probe has them */
		c->coupling = pb[k].p.ac ? WAVE_CPL_AC1M : WAVE_CPL_DC1M;
		c->offset_div = pb[k].p.volts / c->volts_per_div;
	}
	c->range = lregs.range[k];
	c->flags |= WAVE_CH_SET;
}

/*
 * docs/20 §2 on the LC584. Each try acquires the record and as much again, reads the trigger source at the frame's
 * point spacing (every decim-th sample) and looks for the edge there with lc584_edge(): trig_pct of the frame from
 * the start of what was read and the rest of the frame from its end. Without one by timeout_ms: an untriggered frame
 * (the end of the last acquisition) with WAVE_REQ_AUTO, else WAVE_ST_TIMEOUT. WAVE_REQ_FORCE takes the first
 * acquisition. cmd_lock goes between tries.
 */
/*
 * lc584_acq()'s wait from arm to stop for the wave port. delay_ms() ends on a clock tick, so every record would end
 * on one, and a signal in step with the ticks (the CAL BNC's 1 kHz) would put its edge on the same place of every
 * record: outside the search window, try after try, until the timeout (docs/12 §11.18). A pseudo-random busy wait
 * of 0 to L584_DEPHASE_US past the tick takes the records out of step.
 */
static void l584_delay(void *arg, unsigned ms)
{
	static uint32_t lcg = 1;

	delay_ms(arg, ms);
	lcg = lcg * 1664525u + 1013904223u;
	rtems_counter_delay_nanoseconds((lcg >> 8) % L584_DEPHASE_US * 1000u);
}

/*
 * WAVE_REQ_ROLL (wave_proto.h): starts the roll when it is off or the time base or the point spacing changed, then
 * waits up to timeout_ms (at most L584_ROLL_WAIT_MS) for points after roll_pos and sends them, req.points at most
 * (the newest, when more came in). Every channel asked for; no trigger.
 */
static size_t wave_roll_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	const unsigned wait = req->timeout_ms < L584_ROLL_WAIT_MS ? req->timeout_ms : L584_ROLL_WAIT_MS;
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	uint32_t decim, wr, from;
	unsigned k, i, n = 0, m = 0;
	bool start = false;

	wave_hdr_init(h, seq, 0);
	h->trig_level_div = NAN;
	rtems_recursive_mutex_lock(&cmd_lock);
	if (!bus_ready || !lc584_ready || points < 16 || points > WAVE_POINTS_MAX || points > l584.rec ||
	    sizeof(*h) + wave_ch_count(req->ch_mask) * points > max)
		goto fail;
	decim = l584.rec / points;
	if (!l584r.on || l584r.decim != decim) {
		if (l584_roll_start(decim) != 0)
			goto fail;
		start = true;
	}
	l584r.last_req_ns = t0;
	wr = l584r.wr;
	from = start ? wr : wave_roll_from(wr, req->roll_pos);
	if (wr - from > L584_ROLL_RING)
		from = wr - points;
	rtems_recursive_mutex_unlock(&cmd_lock);
	while (l584r.wr == from && l584r.on && rtems_clock_get_uptime_nanoseconds() - t0 < wait * 1000000ull)
		rtems_task_wake_after(1);
	rtems_recursive_mutex_lock(&cmd_lock);
	wr = l584r.wr;
	n = wr - from < points ? wr - from : points;
	from = wr - n;
	for (k = 0; k < 4; k++) {
		if (!(req->ch_mask & (1u << k)))
			continue;
		for (i = 0; i < n; i++)
			data[m * n + i] = l584r.ring[k][(from + i) % L584_ROLL_RING];
		h->ch_mask |= (uint8_t)(1u << k);
		m++;
	}
	h->status = WAVE_ST_ROLL | (start ? WAVE_ST_ROLL_START : 0);
	h->points = (uint16_t)n;
	h->roll_first = from;
	h->decim = decim;
	h->rec_points = l584.rec;
	h->sample_ns = lc584_period_ps(&lregs) / 1000.0;
	for (k = 0; k < 4; k++)
		wave_ch_lc584(&h->ch[k], (int)k);
	goto out;
fail:
	h->status = WAVE_ST_ERROR;
	h->ch_mask = 0;
	n = m = 0;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return sizeof(*h) + (size_t)m * n;
}

/* segment k (from 0) of the finished sequence into the buffer memories */
static int seq_fetch(unsigned k, struct lc584_acq_info *ai)
{
	*ai = l584s.info[k];
	lc584_seq_select(&lregs, k);
	return lc584_acq_transfer(&bus, &lregs, ai);
}

/*
 * A sequence frame (wave_proto.h). The lock goes between two segments of an overview: thousands take longer than the
 * watch and the other commands can wait.
 */
static size_t wave_seq_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	const unsigned pct = req->trig_pct != 0 ? req->trig_pct : 50;
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	struct lc584_acq_info ai;
	static int8_t part[WAVE_POINTS_MAX];	/* cmd_lock */
	unsigned k, j, c, nch = 0, per, group, step, slots, id, chs[4], n, from;
	double ask;
	bool margins;
	uint8_t recs[4];

	wave_hdr_init(h, seq, 0);
	h->trig_level_div = NAN;
	h->status = WAVE_ST_ERROR;
	rtems_recursive_mutex_lock(&cmd_lock);
	if (!bus_ready || !lc584_ready || points < 16 || points > WAVE_POINTS_MAX || pct > 100 ||
	    sizeof(*h) + 4 * WAVE_POINTS_MAX > max)
		goto out;
	h->status = WAVE_ST_RETRY | WAVE_ST_SEQ;
	if (l584s.count == 0)
		goto out;			/* seq584 comes on the other connection */
	l584s.req_ns = t0;
	if (req->roll_pos == 0) {
		l584s.autom = req->flags & WAVE_REQ_AUTO;
		if (req->flags & WAVE_REQ_FORCE) {
			if (l584s.state == SEQ_RUN) {
				lc584_acq_stop(&bus, &lregs, &ai);
				l584s.state = l584s.done != 0 ? SEQ_DONE : SEQ_NONE;
			}
		} else if (l584s.state == SEQ_NONE || (l584s.state == SEQ_DONE && l584s.sent) ||
		    l584s.points != points || l584s.pct != pct) {
			if (points > l584.rec || seq_start(points, pct) != 0) {
				h->status = WAVE_ST_ERROR;
				goto out;
			}
		}
		while (l584s.state == SEQ_RUN &&
		    rtems_clock_get_uptime_nanoseconds() - t0 < req->timeout_ms * 1000000ull) {
			rtems_recursive_mutex_unlock(&cmd_lock);
			rtems_task_wake_after(1);
			rtems_recursive_mutex_lock(&cmd_lock);
			l584s.req_ns = rtems_clock_get_uptime_nanoseconds();
		}
		h->seg_done = (uint16_t)l584s.done;
		if (l584s.state == SEQ_RUN) {
			h->status = WAVE_ST_TIMEOUT | WAVE_ST_SEQ;
			goto out;
		}
	}
	if (l584s.state != SEQ_DONE || (req->roll_pos > l584s.done && req->roll_pos != WAVE_SEQ_ALL))
		goto out;
	h->seg_done = (uint16_t)l584s.done;
	h->decim = l584s.decim;
	h->rec_points = l584s.points * l584s.decim;
	h->sample_ns = lc584_period_ps(&lregs) / 1000.0;
	for (k = 0; k < 4; k++) {
		wave_ch_lc584(&h->ch[k], (int)k);
		if ((req->ch_mask & (1u << k)) && lc584_in_recs(&lregs, (int)k, recs) != 0)
			chs[nch++] = k;
	}
	l584_trig_hdr(h, l584.src);
	if (req->roll_pos != 0 && req->roll_pos != WAVE_SEQ_ALL) {
		k = req->roll_pos - 1u;
		if (seq_fetch(k, &ai) != 0)
			goto fail;
		for (c = 0; c < nch; c++)
			if (lc584_in_read(&bus, &lregs, (int)chs[c], 0, data + c * l584s.points, l584s.points, l584s.decim,
			    l584.stride && l584s.decim > 1) != 0)
				goto fail;
		h->points = (uint16_t)l584s.points;
		h->trig_pos = (float)(ai.pos / l584s.decim);
		h->seg = req->roll_pos;
		h->seg_time = (float)seq_time(k);
		goto good;
	}
	/* the points of a segment that are on the screen, which move with its trigger; the others are margins */
	ask = l584.post > 0 ? -(double)l584.post / l584s.decim : l584s.points * l584s.pct / 100;
	n = wave_seq_part(req, l584s.points, 0, &from);
	margins = (l584s.points - n) * 6 > n;		/* worth reading the points instead of the extremes of all samples */
	per = wave_seq_share(l584s.count, n, &group, &step);
	slots = (l584s.done + group - 1) / group;
	h->points = (uint16_t)(slots * per);
	h->roll_first = (l584s.count + group - 1) / group * per;
	id = l584s.id;
	for (k = 0; k < l584s.done; k++) {
		if (seq_fetch(k, &ai) != 0)
			goto fail;
		/* the trigger's place as the segment's own frame has it */
		wave_seq_part(req, l584s.points, (double)(float)(ai.pos / l584s.decim) - ask, &from);
		for (c = 0; c < nch; c++) {
			int8_t *d = data + c * h->points + k / group * per;

			if (per > 2) {
				const unsigned dec = step * l584s.decim;

				if (lc584_in_read(&bus, &lregs, (int)chs[c], from * l584s.decim, part, n / step, dec,
				    l584.stride && dec > 1) != 0)
					goto fail;
				wave_extremes(d, per, part, n / step);
				continue;
			}
			if (k % group == 0) {
				d[0] = INT8_MAX;
				d[1] = INT8_MIN;
			}
			if (margins) {
				if (lc584_in_read(&bus, &lregs, (int)chs[c], from * l584s.decim, part, n, l584s.decim,
				    l584.stride && l584s.decim > 1) != 0)
					goto fail;
				for (j = 0; j < n; j++) {
					d[0] = part[j] < d[0] ? part[j] : d[0];
					d[1] = part[j] > d[1] ? part[j] : d[1];
				}
				continue;
			}
			/* the MNX427s found them on the way */
			for (j = lc584_in_recs(&lregs, (int)chs[c], recs); j-- > 0; ) {
				d[0] = ai.min[recs[j]] < d[0] ? ai.min[recs[j]] : d[0];
				d[1] = ai.max[recs[j]] > d[1] ? ai.max[recs[j]] : d[1];
			}
		}
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_recursive_mutex_lock(&cmd_lock);
		if (l584s.state != SEQ_DONE || l584s.id != id) {
			h->status = WAVE_ST_RETRY | WAVE_ST_SEQ;
			h->points = 0;
			nch = 0;
			goto out;
		}
	}
	l584s.sent = true;
good:
	h->status = WAVE_ST_TRIGGERED | WAVE_ST_SEQ;
	for (c = 0; c < nch; c++)
		h->ch_mask |= (uint8_t)(1u << chs[c]);
	goto out;
fail:
	h->status = WAVE_ST_ERROR;
	h->points = 0;
	nch = 0;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return sizeof(*h) + (size_t)nch * h->points;
}

/*
 * RIS (docs/12 §11.26): batches of triggered records as a sequence takes them, the best of each class read into the
 * frame. What is there is kept from one request to the next as long as nothing else was set or acquired.
 */
#define L584_RIS_BATCH		100u		/* records between two readouts, at most */
#define L584_RIS_EXTRA		2000u		/* triggers that brought nothing: it ends as it is (9.3.0) */
static struct {
	struct lc584_ris q;
	bool on;
	unsigned gen, tries;		/* tries: triggers since the last new class */
	unsigned long trigs;
	uint16_t gain[4], offset[4];	/* the DACs it was started with: these do not count in lregs.gen */
	int8_t out[4][WAVE_POINTS_MAX];
} l584x;

static bool ris_same_vert(void)
{
	return memcmp(l584x.gain, lregs.gain, sizeof(l584x.gain)) == 0 &&
	    memcmp(l584x.offset, lregs.offset, sizeof(l584x.offset)) == 0;
}

/* record k's points, when they are new or clearly nearer to the grid than those there */
static int ris_take(unsigned k)
{
	static int8_t part[WAVE_POINTS_MAX];
	struct lc584_acq_info ai = l584s.info[k];
	const double pos = lc584_trig_pos(&lregs, &ai);
	unsigned c, ch, j, js, is, m, n;
	uint32_t i;
	float err;

	c = lc584_ris_class(&l584x.q, pos, &err);
	l584x.trigs++;
	l584x.tries++;
	if (err > l584x.q.err[c] - 0.1f)
		return 0;			/* that includes a class not needed */
	n = lc584_ris_points(&l584x.q, pos, &j, &js, &i, &is);
	if (n == 0 || i + (n - 1) * is >= lregs.n)
		return -ERANGE;
	lc584_seq_select(&lregs, k);
	if (lc584_acq_transfer(&bus, &lregs, &ai) != 0)
		return -EIO;
	for (ch = 0; ch < 4; ch++) {
		if (lc584_in_read(&bus, &lregs, (int)ch, i, part, n, is, l584.stride && is > 1) != 0)
			return -EIO;
		for (m = 0; m < n; m++)
			l584x.out[ch][j + m * js] = part[m];
	}
	if (l584x.q.err[c] == 1) {
		l584x.q.have++;
		l584x.tries = 0;
	}
	l584x.q.err[c] = err;
	return 0;
}

/* the points of the classes that did not come, from the nearest point that did */
static void ris_fill(void)
{
	const struct lc584_ris *q = &l584x.q;
	static bool there[WAVE_POINTS_MAX];
	unsigned j, d, ch;

	for (j = 0; j < q->points; j++)
		there[j] = q->err[((q->q0 + (int64_t)j * q->decim) % q->bins + q->bins) % q->bins] < 0.9f;
	for (j = 0; j < q->points; j++) {
		if (there[j])
			continue;
		for (d = 1; d < q->points; d++)
			if ((j >= d && there[j - d]) || (j + d < q->points && there[j + d]))
				break;
		if (d == q->points)
			return;
		d = j >= d && there[j - d] ? j - d : j + d;
		for (ch = 0; ch < 4; ch++)
			l584x.out[ch][j] = l584x.out[ch][d];
	}
}

/* no trigger in AUTO: one record as it is, each point from the sample before it */
static int ris_untriggered(uint32_t n, int64_t delay)
{
	const struct lc584_ris *q = &l584x.q;
	struct lc584_acq_info ai;
	unsigned j, ch;

	if (lc584_acq(&bus, &lregs, n, L584_WAIT_MS, l584_delay, NULL, &ai) != 0)
		return -EIO;
	for (ch = 0; ch < 4; ch++) {
		if (lc584_in_read(&bus, &lregs, (int)ch, 0, l584_src, n, 1, false) != 0)
			return -EIO;
		for (j = 0; j < q->points; j++) {
			const int64_t i = delay + (q->q0 + (int64_t)j * q->decim + 1000ll * q->bins) / q->bins - 1000;

			l584x.out[ch][j] = l584_src[i < 0 ? 0 : i >= (int64_t)n ? n - 1 : (uint32_t)i];
		}
	}
	return 0;
}

static size_t wave_ris_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	const unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	const unsigned pct = req->trig_pct != 0 ? req->trig_pct : 50;
	const uint64_t tmo = (uint64_t)(req->timeout_ms != 0 ? req->timeout_ms : 1) * 1000000u;
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	struct lc584_acq_info ai;
	unsigned decim, count, k, i, ch, nch = 0;
	int64_t q0, delay;
	uint32_t n;
	uint64_t dt;
	bool done = false;
	int rv;

	wave_hdr_init(h, seq, 0);
	h->trig_level_div = NAN;
	h->status = WAVE_ST_ERROR;
	rtems_recursive_mutex_lock(&cmd_lock);
again:
	t0 += l584_zero_hold();
	l584_bg_stop();
	if (!bus_ready || !lc584_ready || !l584.hw || l584.ris == 0 || points < 16 || points > WAVE_POINTS_MAX ||
	    points > l584.rec || pct > 100 || sizeof(*h) + 4 * points > max ||
	    (!lregs.trig.on && l584_trig_apply() != 0))
		goto out;
	decim = l584.rec / points;
	q0 = l584.post > 0 ? l584.post : -(int64_t)(points * pct / 100) * decim;
	if (!l584x.on || l584x.gen != lregs.gen || l584x.q.points != points || l584x.q.decim != decim ||
	    l584x.q.bins != l584.ris || l584x.q.q0 != q0 || !ris_same_vert()) {
		if (lc584_ris_init(&l584x.q, l584.ris, points, decim, q0) != 0)
			goto out;
		l584x.on = true;
		l584x.gen = lregs.gen;
		l584x.tries = 0;
		l584x.trigs = 0;
		memcpy(l584x.gain, lregs.gain, sizeof(l584x.gain));
		memcpy(l584x.offset, lregs.offset, sizeof(l584x.offset));
	}
	n = lc584_ris_rec(&l584x.q, &delay);
	/* as many as the memory holds, and not many more than are still missing */
	count = 4 * (l584x.q.need - l584x.q.have);
	count = count < 8 ? 8 : count > L584_RIS_BATCH ? L584_RIS_BATCH : count;
	while (count > 2 && lc584_seq_max(&lregs, count) < n)
		count--;
	while (!done) {
		rv = lc584_seq_arm(&bus, &lregs, n, delay, count);
		if (rv != 0)
			goto fail;
		l584x.gen = lregs.gen;
		for (k = 0; k < count; k++) {
			dt = rtems_clock_get_uptime_nanoseconds() - t0;
			rv = dt < tmo ? l584_hw_wait(tmo - dt, true) : 0;
			if (rv != 1)
				break;
			rv = lc584_seq_next(&bus, &lregs, k, count, &l584s.info[k]);
			if (rv != 0)
				goto fail;
			rv = 1;
		}
		if (k < count && rv != -EINTR && lc584_acq_stop(&bus, &lregs, &ai) == -EIO)
			goto fail;
		if (rv == -EINTR || (rv >= 0 && !ris_same_vert())) {	/* something was set: from the start */
			l584x.on = false;
			if (rtems_clock_get_uptime_nanoseconds() - t0 < tmo)
				goto again;
			h->status = WAVE_ST_TIMEOUT | WAVE_ST_RIS;
			goto out;
		}
		if (rv < 0)
			goto fail;
		for (i = 0; i < k; i++) {
			rv = ris_take(i);
			if (rv == -EIO)
				goto fail;
		}
		dt = rtems_clock_get_uptime_nanoseconds() - t0;
		done = l584x.q.have == l584x.q.need || l584x.tries > L584_RIS_EXTRA;
		if (!done && dt >= tmo)
			break;
	}
	h->status = WAVE_ST_RIS;
	h->seg_done = (uint16_t)l584x.q.have;
	h->seg = (uint16_t)l584x.q.need;
	h->roll_first = (uint32_t)l584x.trigs;
	if (!done && !(req->flags & WAVE_REQ_AUTO)) {
		h->status |= WAVE_ST_TIMEOUT;		/* goes on with the next request */
		goto out;
	}
	if (l584x.q.have != 0) {
		h->status |= WAVE_ST_TRIGGERED;
		ris_fill();
	} else {
		if (ris_untriggered(n, delay) != 0)
			goto fail;
		h->status |= WAVE_ST_AUTO;
	}
	l584x.on = false;				/* the next one is new */
	h->points = (uint16_t)points;
	h->decim = decim;
	h->rec_points = points * decim;
	h->sample_ns = 0.5 / l584x.q.bins;
	h->trig_pos = (float)(-(double)q0 / decim);
	l584_trig_hdr(h, l584.src);
	for (ch = 0; ch < 4; ch++) {
		wave_ch_lc584(&h->ch[ch], (int)ch);
		if (!(req->ch_mask & (1u << ch)))
			continue;
		memcpy(data + nch++ * points, l584x.out[ch], points);
		h->ch_mask |= (uint8_t)(1u << ch);
	}
	goto out;
fail:
	lc584_acq_stop(&bus, &lregs, &ai);
	l584x.on = false;
	h->status = WAVE_ST_ERROR;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return sizeof(*h) + (size_t)nch * h->points;
}

/*
 * The level crossings of the record in the buffer memory for a frame (WAVE_REQ_CROSS), between the levels that the
 * histograms of its channels give, ch1 first. The frame does without them when the search fails: x->inputs 0.
 */
static int l584_edge_read(void *ctx, uint32_t first, unsigned step, unsigned n, int8_t *out)
{
	return lc584_in_read(&bus, &lregs, *(const int *)ctx, first, out, n, step, l584.stride && step > 1);
}

/* and of the inputs in edge_mask, how long the edges there take: ed */
static void wave_cross_find(const struct wave_req *req, const struct lc584_hist *h, struct lc584_cross *x, struct wave_edges ed[4])
{
	const uint32_t *counts = h->out;
	uint8_t recs[4];
	double base[4], top[4];
	struct wp_edges e;
	unsigned k;

	x->inputs = 0;
	x->first = h->first;
	x->n = h->n;
	x->max = WAVE_CROSS_MAX;
	for (k = 0; k < 4; k++) {
		if (!(req->ch_mask & (1u << k)) || lc584_in_recs(&lregs, (int)k, recs) == 0)
			continue;
		x->level[k] = x->hyst[k] = 0;
		x->count[k] = 0;
		if ((req->cross_mask & (1u << k)) && wp_levels(counts, &base[k], &top[k])) {
			x->inputs |= (uint8_t)(1u << k);
			x->level[k] = (float)((base[k] + top[k]) / 2);
			x->hyst[k] = (float)(WP_HYST * (top[k] - base[k]));
		}
		counts += WAVE_HIST_CODES;
	}
	if (x->inputs != 0 && lc584_crossings(&bus, &lregs, x) != 0) {
		l584_cross_bad++;
		x->inputs = 0;
	}
	for (k = 0; k < 4; k++) {
		int in = (int)k;

		wave_edges_set(&ed[k], NULL, NULL, 0);
		if (!(x->inputs & req->edge_mask & (1u << k)))
			continue;
		if (wp_edges_find(x->at[k], x->count[k], LC584_CROSS_FRAC, x->count[k] == x->max, h->first, h->first + h->n, base[k],
		    top[k], l584_edge_read, &in, &e) == 0)
			wave_edges_set(&ed[k], e.mean, e.n, e.less);
		else
			l584_cross_bad++;
	}
}

/*
 * WAVE_REQ_BURST: the record that has just ended is segment 0 of a sequence; takes it and more of them, count in all at most,
 * for as long as they and reading them (read_ns each) fit into ns. How many, all ended, or < 0 with none on its way.
 */
static int burst_take(unsigned count, uint64_t ns, uint64_t read_ns)
{
	const uint64_t t0 = rtems_clock_get_uptime_nanoseconds(), next = l584_fill_ns() + read_ns;
	struct lc584_acq_info ai;
	uint64_t used;
	unsigned k;
	bool more;
	int rv;

	for (k = 0;; k++) {
		used = rtems_clock_get_uptime_nanoseconds() - t0 + k * read_ns;
		more = k + 1 < count && used + next < ns;
		rv = lc584_seq_next(&bus, &lregs, k, more ? count : k + 1, &l584s.info[k]);
		if (rv != 0) {
			lc584_acq_stop(&bus, &lregs, &ai);
			return rv;
		}
		if (!more)
			return (int)k + 1;
		rv = l584_hw_wait(ns - used - read_ns, true);
		if (rv != 1) {
			if (rv == -EIO || lc584_acq_stop(&bus, &lregs, &ai) == -EIO)
				return -EIO;
			return rv == -EINTR ? rv : (int)k + 1;	/* no trigger any more: those there are */
		}
	}
}

/* the first n segments behind the frame h of the one after them, as many as max has room for */
static int burst_read(struct wave_hdr *h, unsigned n, size_t max)
{
	uint8_t *to = (uint8_t *)h + wave_burst_at(h);
	const size_t size = wave_sweep_size(h);
	struct lc584_acq_info ai;
	unsigned i, k;
	float pos;
	int rv;

	for (i = 0; i < n && wave_burst_at(h) + (h->roll_first + 1) * size <= max; i++) {
		rv = seq_fetch(i, &ai);
		if (rv == -ERANGE)
			continue;
		if (rv != 0)
			return rv;
		pos = (float)(ai.pos / h->decim);
		memcpy(to, &pos, sizeof(pos));
		to += sizeof(pos);
		for (k = 0; k < 4; k++) {
			if (!(h->ch_mask & (1u << k)))
				continue;
			rv = lc584_in_read(&bus, &lregs, (int)k, 0, (int8_t *)to, h->points, h->decim, l584.stride && h->decim > 1);
			if (rv != 0)
				return rv;
			to += h->points;
		}
		h->roll_first++;
		h->status |= WAVE_ST_BURST;
	}
	return 0;
}

static size_t wave_frame_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	unsigned pct = req->trig_pct != 0 ? req->trig_pct : 50, k, n = 0, nch = 0;
	uint64_t t0 = rtems_clock_get_uptime_nanoseconds();
	uint64_t tmo = (uint64_t)(req->timeout_ms != 0 ? req->timeout_ms : 1) * 1000000u;
	bool force = req->flags & WAVE_REQ_FORCE, found, hw;
	struct lc584_acq_info ai;
	uint32_t rec, decim, nacq, ns, pre, first;
	double pos = 0;
	int src, rv = 0;
	uint8_t recs[4];
	static uint32_t counts[4 * WAVE_HIST_CODES];
	struct lc584_peaks pk = { 0, 0, 0, NULL };
	struct lc584_hist hs = { 0, 0, 0, NULL };
	static struct lc584_cross cr;
	static struct wave_edges edges[4];
	const uint16_t gate[2] = { req->hist_from, req->hist_to };
	unsigned group = 0, sweeps = 1;

	if (req->flags & WAVE_REQ_ROLL)
		return wave_roll_lc584(req, seq, out, max);
	if (req->flags & WAVE_REQ_SEQ)
		return wave_seq_lc584(req, seq, out, max);
	if (l584.ris != 0 && !(req->flags & WAVE_REQ_FORCE))
		return wave_ris_lc584(req, seq, out, max);
	wave_hdr_init(h, seq, points);
	h->trig_level_div = NAN;
	nch = wave_ch_count(req->ch_mask);
	rtems_recursive_mutex_lock(&cmd_lock);
	l584_bg_stop();
	rtems_recursive_mutex_unlock(&cmd_lock);
	for (;;) {
		rtems_recursive_mutex_lock(&cmd_lock);
		t0 += l584_zero_hold();
		if (!bus_ready || !lc584_ready || points < 16 || points > wave_points_max(req->ch_mask) ||
		    points > l584.rec || pct > 100 || sizeof(*h) + nch * points > max)
			goto fail;
		decim = l584.rec / points;
		rec = points * decim;
		/* FORCE: the record only, no search (the demodulator's full-rate records) */
		nacq = force ? rec : rec + (rec > L584_SEARCH_MIN ? rec : L584_SEARCH_MIN);
		nacq = nacq < LC584_ACQ_MIN ? LC584_ACQ_MIN : nacq < lc584_acq_max(&lregs) ? nacq : lc584_acq_max(&lregs);
		ns = nacq / decim;			/* source points read */
		ns = ns < sizeof(l584_src) ? ns : sizeof(l584_src);
		pre = points * pct / 100;
		src = l584.src;
		hw = l584.hw && !force;
		if (hw) {
			uint64_t dt = rtems_clock_get_uptime_nanoseconds() - t0;

			if (l584r.on || (!lregs.trig.on && l584_trig_apply() != 0))
				goto fail;
			nacq = rec < LC584_ACQ_MIN ? LC584_ACQ_MIN : rec;
			ns = nacq / decim;
			if (lc584_acq_arm_trig(&bus, &lregs, nacq, l584.post > 0 ? -l584.post :
			    (int64_t)pre * decim) != 0)
				goto fail;
			rv = l584_hw_wait(tmo > dt ? tmo - dt : 0, true);
			/* pairs of extremes take several ms a sweep: no burst with them */
			sweeps = decim > 1 && (req->flags & WAVE_REQ_PEAK) ? 1 : 1 + wave_burst_more(req);
			while (sweeps > 1 && lc584_seq_max(&lregs, sweeps) < nacq)
				sweeps--;
			if (rv == 1 && sweeps > 1) {
				rv = burst_take(sweeps, wave_burst_ms(req) * 1000000ull, L584_READ_NS(lregs.n, nch * points));
				if (rv < 0 && rv != -EINTR)
					goto fail;
				sweeps = rv > 0 ? (unsigned)rv : 1;
				if (rv > 0) {
					ai = l584s.info[sweeps - 1];
					lc584_seq_select(&lregs, sweeps - 1);
				}
				found = rv > 0;
			} else {
				sweeps = 1;
				found = rv == 1;
				if (rv == -EIO || (found ? lc584_acq_take(&bus, &lregs, &ai) :
				    lc584_acq_stop(&bus, &lregs, &ai)) != 0)
					goto fail;
			}
			if (rv == -EINTR && rtems_clock_get_uptime_nanoseconds() - t0 < tmo) {
				rtems_recursive_mutex_unlock(&cmd_lock);	/* set up anew */
				continue;
			}
			if (rv == -EINTR || (!found && !(req->flags & WAVE_REQ_AUTO)))
				break;			/* no record: WAVE_ST_TIMEOUT below */
			if ((req->flags & WAVE_REQ_HIST) && decim > 1 && points <= WAVE_POINTS_MAX && nacq == rec &&
			    gate[0] < gate[1] && gate[1] <= points) {
				hs = (struct lc584_hist) { req->ch_mask, gate[0] * decim, (gate[1] - 1u - gate[0]) * decim + 1, counts };
				if (lc584_dig_at(&lregs, hs.first) == lc584_dig_at(&lregs, hs.first + hs.n))
					hs.n = 0;
			}
			if ((req->flags & WAVE_REQ_PEAK) && decim > 1 && points <= WAVE_POINTS_MAX && nacq == rec) {
				for (k = nch = 0; k < 4; k++)
					if ((req->ch_mask & (1u << k)) && lc584_in_recs(&lregs, (int)k, recs) != 0)
						nch++;
				group = wave_peak_group(points, decim);
				pk = (struct lc584_peaks) { req->ch_mask, group * decim, (points + group - 1) / group,
				    data + nch * points };
				if (sizeof(*h) + nch * (points + 2 * pk.count) > max)
					goto fail;
			}
			if (lc584_acq_transfer_find(&bus, &lregs, &ai, &pk, hs.n != 0 ? &hs : NULL) != 0)
				goto fail;
			if (hs.n != 0 && (req->flags & WAVE_REQ_CROSS))
				wave_cross_find(req, &hs, &cr, edges);
			pos = found ? ai.pos / decim : 0;
			break;
		}
		/* the software search needs the source's own record */
		if (!force && lc584_in_recs(&lregs, src, recs) == 0)
			force = true;
		if (lc584_acq(&bus, &lregs, nacq, L584_WAIT_MS, l584_delay, NULL, &ai) != 0 || (!force &&
		    lc584_in_read(&bus, &lregs, src, 0, l584_src, ns, decim, l584.stride && decim > 1) != 0))
			goto fail;
		found = !force &&
		    lc584_edge(l584_src, pre, ns - (points - pre), l584.level, L584_HYST, l584.falling, &pos);
		if (found || force || rtems_clock_get_uptime_nanoseconds() - t0 >= tmo)
			break;
		rtems_recursive_mutex_unlock(&cmd_lock);
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(1));
	}
	h->decim = decim;
	h->rec_points = rec;
	h->sample_ns = lc584_period_ps(&lregs) / 1000.0;
	for (k = 0; k < 4; k++)
		wave_ch_lc584(&h->ch[k], (int)k);
	l584_trig_hdr(h, src);
	if (hw && rv == -EINTR) {
		h->status = WAVE_ST_TIMEOUT;		/* the set-up kept changing: nothing to show */
		goto out;
	}
	if (found) {
		/* in points; pos >= pre, and the frame ends before ns. The hardware puts the trigger there itself. */
		first = hw ? 0 : (uint32_t)pos - pre;
		h->status = WAVE_ST_TRIGGERED;
		h->trig_pos = (float)(pos - first);
	} else if (req->flags & (WAVE_REQ_AUTO | WAVE_REQ_FORCE)) {
		first = ns - points;
		h->status = WAVE_ST_AUTO;
	} else {
		h->status = WAVE_ST_TIMEOUT;
		goto out;
	}
	for (k = 0; k < 4; k++) {
		/* an input that is not acquired has no samples: it is left out of the frame */
		if (!(req->ch_mask & (1u << k)) || lc584_in_recs(&lregs, (int)k, recs) == 0)
			continue;
		if ((int)k == src && !force && !hw)
			memcpy(data + n * points, l584_src + first, points);
		else if (lc584_in_read(&bus, &lregs, (int)k, first * decim, data + n * points, points, decim,
		    l584.stride && decim > 1) != 0)
			goto fail;
		h->ch_mask |= (uint8_t)(1u << k);
		n++;
	}
	if (pk.count != 0) {
		h->status |= WAVE_ST_PEAK;
		h->seg = (uint16_t)pk.count;
		h->seg_done = (uint16_t)group;
	}
	if (hs.n != 0) {
		const size_t at = wave_hist_at(h);

		h->status |= WAVE_ST_HIST;
		if (wave_frame_size(h) > max)
			goto fail;
		memcpy(out + at, gate, sizeof(gate));
		memcpy(out + at + sizeof(gate), counts, n * WAVE_HIST_CODES * sizeof(counts[0]));
	}
	if (hs.n != 0 && (req->flags & WAVE_REQ_CROSS)) {
		uint8_t *to = out + wave_cross_at(h);

		_Static_assert(WAVE_CROSS_FRAC == LC584_CROSS_FRAC && WAVE_CROSS_UP == LC584_CROSS_UP &&
		    WAVE_CROSS_MAX <= LC584_CROSS_MAX, "crossings");
		h->status |= WAVE_ST_CROSS | (req->edge_mask != 0 ? WAVE_ST_EDGES : 0);
		if (wave_frame_size(h) > max)
			goto fail;
		for (k = 0; k < 4; k++) {
			static struct wave_cross wc;

			if (!(h->ch_mask & (1u << k)))
				continue;
			memset(&wc, 0, sizeof(wc));
			wc.n = WAVE_CROSS_NONE;
			if (cr.inputs & (1u << k)) {
				wc.n = cr.count[k];
				wc.level = cr.level[k];
				wc.hyst = cr.hyst[k];
				memcpy(wc.at, cr.at[k], wc.n * sizeof(wc.at[0]));
			}
			memcpy(to, &wc, sizeof(wc));
			to += sizeof(wc);
		}
		for (k = 0; req->edge_mask != 0 && k < 4; k++)
			if (h->ch_mask & (1u << k)) {
				memcpy(to, &edges[k], sizeof(edges[k]));
				to += sizeof(edges[k]);
			}
	}
	if (sweeps > 1 && burst_read(h, sweeps - 1, max) != 0)
		goto fail;
	goto out;
fail:
	h->status = WAVE_ST_ERROR;
	h->ch_mask = 0;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return wave_frame_size(h);
}

/* docs/20 §2: the channel part of a wave frame header from the shadows */
static void wave_ch_info(struct wave_ch *c, int ch)
{
	int range = regs.range[ch];
	const struct m93xx_vcal *v;
	uint32_t bwl = regs.fe24[ch] & (FE937_BWL25 | FE937_BWL200);

	c->counts_per_div = (float)M93_COUNTS_PER_DIV;
	c->coupling = regs.cpl[ch] == CPL_AC1M ? WAVE_CPL_AC1M : regs.cpl[ch] == CPL_GND ? WAVE_CPL_GND :
	    regs.cpl[ch] == CPL_DC50 ? WAVE_CPL_DC50 : WAVE_CPL_DC1M;
	c->bwl = bwl & FE937_BWL25 ? WAVE_BWL_25M : bwl ? WAVE_BWL_200M : WAVE_BWL_FULL;
	if (range < M93_RANGE_MIN || range > M93_RANGE_MAX)
		return;
	v = &regs.vcal[ch][range - M93_RANGE_MIN];
	c->volts_per_div = (float)m93xx_range_vdiv(range);
	c->offset_div = v->valid && v->per_div != 0 ? ((float)regs.offset[ch] - (float)v->zero) / v->per_div : 0.0f;
	c->range = (uint8_t)range;
	c->flags = WAVE_CH_SET;
}

/*
 * docs/20 §2: one display frame for the wave port and the scope screen (937x, 9304; the LC584 has its own). Arms
 * with the trigger at trig_pct of the record, waits for it (wait_for lets the lock go, so shell commands still run),
 * then reads every decim-th sample of the channels asked for.
 */
static size_t wave_frame(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max)
{
	struct wave_hdr *h = (struct wave_hdr *)out;
	int8_t *data = (int8_t *)(out + sizeof(*h));
	unsigned points = req->points != 0 ? req->points : WAVE_POINTS_DEFAULT;
	unsigned pct = req->trig_pct != 0 ? req->trig_pct : 50, ch, k = 0, decim, ea;
	bool force = req->flags & WAVE_REQ_FORCE, falling;
	struct m93xx_acq_info ai;
	uint32_t post;
	double level;
	int rv = -EINVAL;

	if (mi.family == FAMILY_LC584)
		return wave_frame_lc584(req, seq, out, max);
	wave_hdr_init(h, seq, points);
	h->trig_level_div = NAN;
	rtems_recursive_mutex_lock(&cmd_lock);
	if (!bus_ready || !(is937x() || is9304()) || points < 16 || points > WAVE_POINTS_MAX || points > regs.rec ||
	    pct > 100 ||
	    sizeof(*h) + 4u * points > max)
		goto fail;
	decim = regs.rec / points;
	post = (uint32_t)((uint64_t)regs.rec * (100 - pct) / 100 / 16);
	h->decim = decim;
	h->rec_points = regs.rec;
	h->sample_ns = (double)m93xx_sample_ns(&regs);
	for (ch = 0; ch < 4; ch++)
		wave_ch_info(&h->ch[ch], (int)ch);
	if (is937x() && regs.tsrc937 >= 1 && regs.tsrc937 <= 4) {
		h->trig_src = regs.tsrc937;
		h->trig_slope = (regs.tcpl937[regs.tsrc937 - 1] & 3) == TRIG937_FALL;
		if (m937x_trig_level(&regs, &level, &falling) == 0)
			h->trig_level_div = (float)(level / M93_COUNTS_PER_DIV);
	}
	for (ch = 0; is9304() && ch < 4; ch++) {
		if (regs.fe[ch] & FE_TRIG2) {	/* the path A source (cmd_trig) */
			h->trig_src = (uint8_t)(ch + 1);
			h->trig_level_div = (float)(m93xx_tcal_counts(&regs, (int)ch) / M93_COUNTS_PER_DIV);
			break;
		}
	}
	if ((rv = acq_start(force ? 0 : post, false)) != 0)
		goto fail;
	rv = force ? 0 : wait_for(m93xx_acq_done, (uint64_t)(req->timeout_ms != 0 ? req->timeout_ms : 1) * 1000000u);
	if (rv < 0)
		goto fail;
	if (rv == 1) {
		if ((rv = acq_finish(&ai)) != 0)
			goto fail;
		ea = ai.ea;
		h->status = WAVE_ST_TRIGGERED;
		h->trig_pos = (float)(((is937x() ? m937x_acq_trig_pos(&regs, &ai, regs.rec, post) :
		    m93xx_acq_trig_pos(&regs, &ai, regs.rec, post)) - (double)(regs.rec - points * decim)) / decim);
	} else if (req->flags & (WAVE_REQ_AUTO | WAVE_REQ_FORCE)) {
		if ((rv = acq_force_end(&ea)) != 0)
			goto fail;
		h->status = WAVE_ST_AUTO;
	} else {
		m93xx_acq_stop(&bus, &regs);
		h->status = WAVE_ST_TIMEOUT;
		goto out;
	}
	for (ch = 0; ch < 4; ch++) {
		if (!(req->ch_mask & (1u << ch)))
			continue;
		if ((rv = m93xx_acq_read_decim(&bus, &regs, (int)ch, ea, data + k * points, points, decim)) != 0)
			goto fail;
		h->ch_mask |= (uint8_t)(1u << ch);
		k++;
	}
	goto out;
fail:
	if (bus_ready)
		m93xx_acq_stop(&bus, &regs);
	h->status = rv == -EINTR ? WAVE_ST_RETRY : WAVE_ST_ERROR;
	h->ch_mask = 0;
	k = 0;
out:
	h->time_us = rtems_clock_get_uptime_nanoseconds() / 1000u;
	rtems_recursive_mutex_unlock(&cmd_lock);
	return sizeof(*h) + (size_t)k * points;
}

/*
 * The scope screen (docs/20 §5 item 1): the ui core on the HDMI output, driven by the front panel. Two tasks:
 *   - acquisition: the next request from the ui, wave_frame() (it lets cmd_lock go while it waits), the frame
 *     back to the ui;
 *   - screen: every SCOPE_TICK_MS the queued panel messages as ui keys and knobs (which set the hardware through
 *     the ui_host calls below), then a render into the back buffer and display_present() (turned if rot180).
 * The ui state is under scope.lock, taken for short times only; the hardware under cmd_lock, so shell commands
 * still run beside it. The lock order is scope.lock, then cmd_lock.
 */
#define SCOPE_TICK_MS	40
#define SCOPE_MODE	"1024x768"
/* the MENU 1..7 keys beside the screen, in its pixels: the 9314 in the printed frame, from a photo (2026-11-25) */
#define SCOPE_MENU_Y0		163.0f
#define SCOPE_MENU_PITCH	71.5f

static struct {
	struct ui u;
	rtems_mutex lock;
	uint16_t *back;
	volatile bool run;
	volatile int tasks;
	uint32_t seq, frames, fps_frames;
	uint64_t fps_t0;
	unsigned render_us, present_us;
	struct fp_knob_acc knobs;	/* the panel's counts not yet a step */
} scope = { .lock = RTEMS_MUTEX_INITIALIZER("scope") };
static uint8_t scope_buf[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];

static void scope_vert(void *ctx, int ch, const struct ui_channel *c)
{
	int range = M93_RANGE_MIN + c->range, rv;
	bool dc = c->coupling != WAVE_CPL_AC1M;

	rtems_recursive_mutex_lock(&cmd_lock);
	if (is937x()) {
		rv = m937x_vert_set(&bus, &regs, ch, range, dc, c->offset_div, delay_ms, NULL);
		if (rv >= 0 && m937x_bwl_set(&bus, &regs, ch, c->bwl == WAVE_BWL_25M ? FE937_BWL25 :
		    c->bwl == WAVE_BWL_200M ? FE937_BWL200 : 0) != 0)
			rv = -EIO;
	} else {
		rv = m93xx_vert_set(&bus, &regs, ch, range, dc ? CPL_DC1M : CPL_AC1M, c->offset_div, delay_ms, NULL);
	}
	rtems_recursive_mutex_unlock(&cmd_lock);
	if (rv == -ENODATA)
		ui_notice(ctx, "CH%d %sV/div: not calibrated (vcal)", ch + 1, ui_range_names[c->range]);
	else if (rv < 0)
		ui_notice(ctx, "CH%d: error %d", ch + 1, rv);
}

static void scope_timebase(void *ctx, double sample_ns, uint32_t rec)
{
	int rv;

	rtems_recursive_mutex_lock(&cmd_lock);
	acq_gen++;
	if (is937x())
		rv = m937x_timebase(&bus, &regs, (uint32_t)lround(sample_ns), delay_ms, NULL);
	else	/* 10 ns x (FD + 1) */
		rv = m93xx_timebase(&bus, &regs, sample_ns <= 10 ? 0 : (uint32_t)lround(sample_ns / 10) - 1);
	if (rv == 0)
		rv = m93xx_record(&bus, &regs, rec);
	rtems_recursive_mutex_unlock(&cmd_lock);
	if (rv != 0)
		ui_notice(ctx, "time base %.0f ns, %lu points: error %d", sample_ns, (unsigned long)rec, rv);
}

static void scope_trigger(void *ctx, int src, int slope, int cpl, float level_div)
{
	double counts = level_div * M93_COUNTS_PER_DIV;
	uint16_t code;
	int rv;

	rtems_recursive_mutex_lock(&cmd_lock);
	if (is937x()) {
		rv = m937x_tcal_code(&regs, src, slope != 0, counts, &code);
		if (rv == 0)
			rv = m937x_trig_edge(&bus, &regs, src, slope != 0, cpl, code);
	} else {
		rv = m93xx_trig_edge(&bus, &regs, src, slope != 0, cpl, m93xx_tcal_code(&regs, src, slope != 0, counts),
		    delay_ms, NULL);
	}
	rtems_recursive_mutex_unlock(&cmd_lock);
	if (rv == -ENODATA)
		ui_notice(ctx, "CH%d: no threshold calibration (tcal)", src + 1);
	else if (rv != 0)
		ui_notice(ctx, "trigger: error %d", rv);
}

static rtems_task scope_acq_task(rtems_task_argument arg)
{
	const struct wave_hdr *h = (const struct wave_hdr *)scope_buf;
	struct wave_req req;
	bool want;

	(void)arg;
	while (scope.run) {
		rtems_mutex_lock(&scope.lock);
		want = ui_next_request(&scope.u, &req);
		rtems_mutex_unlock(&scope.lock);
		if (!want) {
			rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(SCOPE_TICK_MS));
			continue;
		}
		wave_frame(&req, scope.seq++, scope_buf, sizeof(scope_buf));
		rtems_mutex_lock(&scope.lock);
		ui_frame(&scope.u, h, (const int8_t *)(scope_buf + sizeof(*h)));
		if (h->status & (WAVE_ST_TRIGGERED | WAVE_ST_AUTO))
			scope.frames++;
		rtems_mutex_unlock(&scope.lock);
		/* let the screen task in; after an error, do not spin on it */
		rtems_task_wake_after(h->status & WAVE_ST_ERROR ? RTEMS_MILLISECONDS_TO_TICKS(200) : 1);
	}
	scope.tasks--;
	rtems_task_exit();
}

static rtems_task scope_screen_task(rtems_task_argument arg)
{
	struct ui_canvas c;
	struct fp_event ev;
	const char *name;
	uint64_t t0, t1, t2;
	int i, rv, steps;

	(void)arg;
	ui_canvas_init(&c, scope.back, disp.mode->hdisplay, disp.mode->vdisplay, disp.mode->hdisplay);
	while (scope.run) {
		t0 = rtems_clock_get_uptime_nanoseconds();
		rtems_mutex_lock(&scope.lock);
		for (i = 0; fp_ready && i < 16; i++) {	/* the queued panel messages */
			rtems_recursive_mutex_lock(&cmd_lock);
			rv = fp_poll(&fp, &ev);
			if (fp_watchdog_expired(&fp))
				fp_restart(&fp, 1000);
			rtems_recursive_mutex_unlock(&cmd_lock);
			if (rv != 0 || ev.type == FP_EV_NONE)
				break;
			if (ev.type == FP_EV_BUTTON && ev.pressed && (name = fp_map_button(&fp_map_9304, ev.code)) != NULL)
				ui_key(&scope.u, name);
			else if (ev.type == FP_EV_KNOB && (name = fp_map_knob(&fp_map_9304, ev.code)) != NULL &&
			    (steps = fp_knob_steps(&scope.knobs, ev.code, ev.delta)) != 0)
				ui_knob(&scope.u, name, steps);
		}
		if (t0 - scope.fps_t0 >= 1000000000u) {
			scope.u.fps = (float)((double)(scope.frames - scope.fps_frames) * 1e9 / (double)(t0 - scope.fps_t0));
			scope.fps_frames = scope.frames;
			scope.fps_t0 = t0;
		}
		t1 = rtems_clock_get_uptime_nanoseconds();
		ui_render(&scope.u, &c);
		rtems_mutex_unlock(&scope.lock);
		t2 = rtems_clock_get_uptime_nanoseconds();
		display_present(&disp, scope.back);
		scope.render_us = (unsigned)((t2 - t1) / 1000u);
		scope.present_us = (unsigned)((rtems_clock_get_uptime_nanoseconds() - t2) / 1000u);
		t1 = (rtems_clock_get_uptime_nanoseconds() - t0) / 1000000u;
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(t1 < SCOPE_TICK_MS ? SCOPE_TICK_MS - t1 : 1));
	}
	scope.tasks--;
	rtems_task_exit();
}

static int scope_start(void)
{
	static const struct ui_host host = {
		.ctx = &scope.u, .vert = scope_vert, .timebase = scope_timebase, .trigger = scope_trigger,
	};
	rtems_id id;
	size_t i;
	int rv;

	if (!need_bus())
		return 1;
	if (!is937x() && !is9304()) {
		printf("scope: no main board identified (init9304 or init9374)\n");
		return 1;
	}
	rtems_recursive_mutex_lock(&cmd_lock);
	for (i = 0; disp.mode == NULL && i < display_mode_count; i++)
		if (strncmp(display_modes[i].name, SCOPE_MODE, strlen(SCOPE_MODE)) == 0 &&
		    (rv = display_init(&disp, &display_modes[i])) != 0)
			printf("scope: display %s: error %d\n", display_modes[i].name, rv);
	rv = fp_start();
	rtems_recursive_mutex_unlock(&cmd_lock);
	if (disp.mode == NULL)
		return 1;
	if (rv < 0)
		printf("scope: front panel: error %d, running without it\n", rv);
	free(scope.back);
	scope.back = malloc((size_t)disp.mode->hdisplay * disp.mode->vdisplay * 2);
	if (scope.back == NULL)
		return 1;
	ui_init(&scope.u, &host);
	scope.u.sample_min_ns = is937x() ? 4.0 : 10.0;
	scope.u.menu_y0 = SCOPE_MENU_Y0;
	scope.u.menu_pitch = SCOPE_MENU_PITCH;
	ui_apply_all(&scope.u);
	scope.run = true;
	scope.fps_t0 = rtems_clock_get_uptime_nanoseconds();
	scope.frames = scope.fps_frames = 0;
	for (i = 0; i < 2; i++) {
		if (rtems_task_create(rtems_build_name('S', 'C', 'P', i == 0 ? 'A' : 'S'), 120, 32 * 1024,
		    RTEMS_DEFAULT_MODES, RTEMS_FLOATING_POINT, &id) != RTEMS_SUCCESSFUL)
			break;
		scope.tasks++;
		rtems_task_start(id, i == 0 ? scope_acq_task : scope_screen_task, 0);
	}
	printf("scope: running on %s%s, panel %s\n", disp.mode->name, disp.rot180 ? " turned 180" : "",
	    rv >= 0 ? "on" : "off");
	return scope.tasks == 2 ? 0 : 1;
}

/* scope [start|stop|status]: the scope screen on the HDMI output with the front panel. Not under cmd_lock: stop
 * waits for the tasks, which take it. */
static int cmd_scope(int argc, char **argv)
{
	int i;

	if (argc > 1 && strcmp(argv[1], "start") == 0) {
		if (scope.run) {
			printf("scope: running\n");
			return 0;
		}
		return scope_start();
	}
	if (argc > 1 && strcmp(argv[1], "stop") == 0) {
		scope.run = false;
		for (i = 0; i < 300 && scope.tasks > 0; i++)
			rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(10));
		printf("scope: %s\n", scope.tasks == 0 ? "stopped" : "tasks still running");
		return scope.tasks != 0;
	}
	if (argc == 4 && strcmp(argv[1], "menu") == 0) {	/* fine-tune the boxes against the MENU keys */
		rtems_mutex_lock(&scope.lock);
		scope.u.menu_y0 = strtof(argv[2], NULL);
		scope.u.menu_pitch = strtof(argv[3], NULL);
		rtems_mutex_unlock(&scope.lock);
	} else if (argc > 1 && strcmp(argv[1], "status") != 0) {
		printf("usage: scope [start|stop|status|menu <key 1 y> <pitch>]\n");
		return 1;
	}
	printf("scope: %s, %lu frames, %.1f frames/s, render %u us, present %u us, menu keys at %.1f + %.1f px\n",
	    scope.run ? "running" : "stopped", (unsigned long)scope.frames, (double)scope.u.fps, scope.render_us,
	    scope.present_us, (double)scope.u.menu_y0, (double)scope.u.menu_pitch);
	return 0;
}

/*
 * The panel port (net.h, docs/20 §7): the front panel's messages for the AI-64's GUI. It waits for 'ad init' (it
 * never starts the bus itself) and leaves the panel to the HDMI scope screen while that runs.
 */
static const char *hello_model;		/* what the last LCPANEL line said; only the panel port's task uses these */
static int hello_version;

static const char *panel_model(void)
{
	return mi.family == FAMILY_LC584 ? "lc584" : is937x() ? "937x" : is9304() ? "9304" : "unknown";
}

static void panel_line(char *line, size_t n)
{
	hello_model = panel_model();
	snprintf(line, n, "LCPANEL 1 %s %02x", hello_model, hello_version);
}

static int panel_hello(char *line, size_t n)
{
	int rv;

	if (!bus_ready)
		return -ENXIO;
	if (scope.run)
		return -EBUSY;
	rtems_recursive_mutex_lock(&cmd_lock);
	rv = fp_start();
	if (rv >= 0) {
		hello_version = rv;
		panel_line(line, n);
	}
	rtems_recursive_mutex_unlock(&cmd_lock);
	return rv < 0 ? rv : 0;
}

/* The lock: "id" clears mi while it looks, which must not go out as a change to "unknown". */
static bool panel_rehello(char *line, size_t n)
{
	bool changed;

	rtems_recursive_mutex_lock(&cmd_lock);
	changed = panel_model() != hello_model;	/* string literals of one function: the pointers tell */
	if (changed)
		panel_line(line, n);
	rtems_recursive_mutex_unlock(&cmd_lock);
	return changed;
}

static int panel_poll(struct fp_event *ev)
{
	int rv;

	if (scope.run)
		return -EBUSY;
	rtems_recursive_mutex_lock(&cmd_lock);
	rv = fp_ready ? fp_poll(&fp, ev) : -ENXIO;
	if (rv == 0 && fp_watchdog_expired(&fp))
		rv = fp_restart(&fp, 1000) < 0 ? -EIO : 1;
	rtems_recursive_mutex_unlock(&cmd_lock);
	if (rv > 0)
		ev->type = FP_EV_NONE;
	return rv;
}

/* one adapter command at a time, whichever shell it comes from */
#define LOCKED(fn)							\
	static int fn##_locked(int argc, char **argv)			\
	{								\
		int rv;							\
									\
		rtems_recursive_mutex_lock(&cmd_lock);			\
		rv = fn(argc, argv);					\
		rtems_recursive_mutex_unlock(&cmd_lock);		\
		return rv;						\
	}
LOCKED(cmd_ad)
LOCKED(cmd_read)
LOCKED(cmd_write)
LOCKED(cmd_probe)
LOCKED(cmd_ser)
LOCKED(cmd_bit)
LOCKED(cmd_id)
LOCKED(cmd_mem)
LOCKED(cmd_iic)
LOCKED(cmd_wdadc)
LOCKED(cmd_init9374)
LOCKED(cmd_vcal9374)
LOCKED(cmd_vert)
LOCKED(cmd_bwl9374)
LOCKED(cmd_t16)
LOCKED(cmd_bench)
LOCKED(cmd_fp)
LOCKED(cmd_trace)
LOCKED(cmd_i2c)
LOCKED(cmd_rtc)
LOCKED(cmd_ee)
LOCKED(cmd_pmic)
LOCKED(cmd_beep)
LOCKED(cmd_init9304)
LOCKED(cmd_mtb)
LOCKED(cmd_lc584)
LOCKED(cmd_tb584)
LOCKED(cmd_seq584)
LOCKED(cmd_peak584)
LOCKED(cmd_cross584)
LOCKED(cmd_clock)
LOCKED(cmd_trig584)
LOCKED(cmd_calbnc)
LOCKED(cmd_roll584)
LOCKED(cmd_vcal584)
LOCKED(cmd_ilv584)
LOCKED(cmd_level584)
LOCKED(cmd_late584)
LOCKED(cmd_lz584)
LOCKED(cmd_zero584)
LOCKED(cmd_probe584)
LOCKED(cmd_vvar584)
LOCKED(cmd_tb)
LOCKED(cmd_rec)
LOCKED(cmd_ovl)
LOCKED(cmd_fe)
LOCKED(cmd_acq)
LOCKED(cmd_acqt)
LOCKED(cmd_recdump)
LOCKED(cmd_trig)
LOCKED(cmd_trig9374)
LOCKED(cmd_tcal9374)
LOCKED(cmd_tb9374)
LOCKED(cmd_tcal)
LOCKED(cmd_vcal)
LOCKED(cmd_cal)
LOCKED(cmd_disp)
LOCKED(cmd_sd)
LOCKED(cmd_update)
LOCKED(cmd_reboot)
LOCKED(cmd_poweroff)

static void net_bound(void)
{
	led_set(LED_NET, true);
}

static rtems_task Init(rtems_task_argument arg)
{
	(void)arg;
	leds_init();			/* first: from here on the LEDs show how far the boot got */
	update_reset_cause_init();
	printf("\nadaptertest, build %s\n", fw_build + sizeof(FW_BUILD_TAG) - 1);
	printf("rev C/D GPMC adapter bring-up (docs/16 §4). 'help adapter' lists commands.\n"
	    "Start with: ad init, ad reset 0, t16, fp init, fp watch\n");
	date_from_chip();
	rtems_shell_add_cmd("ad", "adapter", "ad init|reset 0|1|ctrl [mask val]|status|gpmcto on|off|rdfix ns|off|gap [ns]|words [passes]|dma [passes|on|off]",
	    cmd_ad_locked);
	rtems_shell_add_cmd("clock", "adapter", "clock [<MHz> [<ns after BCK>] | scan [<MHz> [<step ns>]] | test [<passes>] | save | forget]: "
	    "BCK and HBCKC from the I2C clock generator (docs/12 11.38)", cmd_clock_locked);
	rtems_shell_add_cmd("rb", "adapter", "rb addr [n]: read 8-bit port", cmd_read_locked);
	rtems_shell_add_cmd("rh", "adapter", "rh addr [n] [b]: read halfwords (b: one block read)", cmd_read_locked);
	rtems_shell_add_cmd("wb", "adapter", "wb addr val", cmd_write_locked);
	rtems_shell_add_cmd("wh", "adapter", "wh addr val", cmd_write_locked);
	rtems_shell_add_cmd("probe", "adapter", "probe addr [1|2]", cmd_probe_locked);
	rtems_shell_add_cmd("ser", "adapter", "ser dev nbits [hexdata] [flags 1|2|4|8]", cmd_ser_locked);
	rtems_shell_add_cmd("bit", "adapter", "bit dev [n]: read a 1-bit serial device n times", cmd_bit_locked);
	rtems_shell_add_cmd("id", "adapter", "id: model detection", cmd_id_locked);
	rtems_shell_add_cmd("mem", "adapter", "mem ch: 93xx buffer sizing", cmd_mem_locked);
	rtems_shell_add_cmd("t16", "adapter", "t16: docs/16 section 4 steps 1-3", cmd_t16_locked);
	rtems_shell_add_cmd("bench", "adapter", "bench addr [n] [r|w|b]: bus throughput", cmd_bench_locked);
	rtems_shell_add_cmd("fp", "adapter", "fp init|poll|watch [s]|reset|raw b..", cmd_fp_locked);
	rtems_shell_add_cmd("trace", "adapter", "trace on|off|dump [n]", cmd_trace_locked);
	rtems_shell_add_cmd("i2c", "adapter", "i2c scan [bus] | rd bus addr reg [n] | wr bus addr b..", cmd_i2c_locked);
	rtems_shell_add_cmd("rtc", "adapter", "rtc [set yymmddhhmmss]: DS3231 and the BBB's date, UTC", cmd_rtc_locked);
	rtems_shell_add_cmd("init9374", "adapter", "init9374: 9350/9370/9380 setup, inputs 1 Mohm DC /100 (docs/19)", cmd_init9374_locked);
	rtems_shell_add_cmd("vert", "adapter", "vert <1..4|all> <V/div> [dc|ac] [offset div]: calibrated range, 1 Mohm; LC584 also gnd, dc50", cmd_vert_locked);
	rtems_shell_add_cmd("bwl9374", "adapter", "bwl9374 <1..4> <full|200m|25m>: 937x bandwidth limit", cmd_bwl9374_locked);
	rtems_shell_add_cmd("vcal9374", "adapter", "vcal9374 [1..4|all] [V/div|all]: 937x vertical calibration (docs/19)", cmd_vcal9374_locked);
	rtems_shell_add_cmd("wdadc", "adapter", "wdadc: main-board ADC0858 inputs and the board temperature (NTC)", cmd_wdadc_locked);
	rtems_shell_add_cmd("iic", "adapter", "iic init | iic rd bus dev off n: main-board PCD8584", cmd_iic_locked);
	rtems_shell_add_cmd("ee", "adapter", "ee [off] [n]: 24LC256 cape EEPROM, read", cmd_ee_locked);
	rtems_shell_add_cmd("beep", "adapter", "beep [ms|on|off]: 93xx buzzer (0x03200006 bit 2)", cmd_beep_locked);
	rtems_shell_add_cmd("init9304", "adapter", "init9304: 6.7.0 power-on init, no relays, no arming (docs/18)",
	    cmd_init9304_locked);
	rtems_shell_add_cmd("rec", "adapter", "rec [points]: 9304 record length, a multiple of 16 (docs/18 part 7)",
	    cmd_rec_locked);
	rtems_shell_add_cmd("tb", "adapter", "tb [fd]: 9304 sample period 10 ns x (fd + 1), fd decimal (docs/18 part 7)",
	    cmd_tb_locked);
	rtems_shell_add_cmd("lc584", "adapter", "lc584 init | acq [n] [dump] | buf <1..4> [first] [n] | cal <Hz>|off | "
	    "fe ...: LC584 set-up, acquisition stopped by hand (n decimal), buffer words (hex), calibration square "
	    "wave, front ends and trims (lc584 alone lists them)", cmd_lc584_locked);
	rtems_shell_add_cmd("tb584", "adapter", "tb584 [<sample ns> <points> [exact [<post> [<inputs>]]] | stride on|off]: LC584 sample period and "
	    "record of the wave port", cmd_tb584_locked);
	rtems_shell_add_cmd("seq584", "adapter", "seq584 [<segments> [<auto ms>] | off | times [<first> [<n>]]]: LC584 sequence",
	    cmd_seq584_locked);
	rtems_shell_add_cmd("cross584", "adapter", "cross584 [<hysteresis %> [<from %> <to %>]]: LC584 level crossings against the record",
	    cmd_cross584_locked);
	rtems_shell_add_cmd("peak584", "adapter", "peak584 [<points> [<from> <to>]]: LC584 peak detect and histogram against the record",
	    cmd_peak584_locked);
	rtems_shell_add_cmd("trig584", "adapter", "trig584 [<1..4|ext|ext5> <pos|neg> <level> [<coupling>] | line pos|neg | hw on|off | probe <shots>]: "
	    "LC584 edge trigger, in software or hardware",
	    cmd_trig584_locked);
	rtems_shell_add_cmd("roll584", "adapter", "roll584 <us a sample> <blocks> [word|byte]: LC584 roll probe: blocks "
	    "from the MAM data ports while the acquisition runs", cmd_roll584_locked);
	rtems_shell_add_cmd("calbnc", "adapter", "calbnc [default | <cal|off|passfail|trigout|trigrdy|dc> [square|pulse] "
	    "[<Hz>] [<mV>]]: LC584 CAL BNC", cmd_calbnc_locked);
	rtems_shell_add_cmd("level584", "adapter", "level584 [<1..4> <scale> <centre div> [<half hyst div>] | default]: LC584 trigger level "
	    "(cal save keeps it)", cmd_level584_locked);
	rtems_shell_add_cmd("late584", "adapter", "late584 [<1..4> <set> <ps> | default]: LC584 trigger mark by input and "
	    "channel use (cal save keeps it)", cmd_late584_locked);
	rtems_shell_add_cmd("ilv584", "adapter", "ilv584 [<set> <1..4> <gain x4> <offset x4> <delay x4> | ref ...]: "
	    "trims for combined channels", cmd_ilv584_locked);
	rtems_shell_add_cmd("vcal584", "adapter", "vcal584 [<1..4> <range> <gain> <zero> <codes per div>]: LC584 V/div "
	    "table (cal save keeps it)", cmd_vcal584_locked);
	rtems_shell_add_cmd("vvar584", "adapter", "vvar584 [<1..4> att <a10> <a100> | <1..4> <1|2|5> <code> <counts/V> "
	    "<zero> <kappa>]: LC584 VAR data (cal save keeps it)", cmd_vvar584_locked);
	rtems_shell_add_cmd("zero584", "adapter", "zero584 [now | auto on|off | clear]: LC584, the inputs' zeros by the scope itself",
	    cmd_zero584_locked);
	rtems_shell_add_cmd("probe584", "adapter", "probe584 [again | rom <1..4>]: the LC584's ProBus probes", cmd_probe584_locked);
	rtems_shell_add_cmd("lz584", "adapter", "lz584 [<1..4> <11 numbers>]: LC584 50 ohm path (cal save keeps it)", cmd_lz584_locked);
	rtems_shell_add_cmd("mtb", "adapter", "mtb [off [n]]: 9304 MTB411 registers, fixed-time read (docs/16 3.3a)",
	    cmd_mtb_locked);
	rtems_shell_add_cmd("ovl", "adapter", "ovl [on|off|clear]: 93xx 50 ohm overload watch, 30 ms (docs/18 part 6)",
	    cmd_ovl_locked);
	rtems_shell_add_cmd("fe", "adapter", "fe [<ch|all> <V/div> <gnd|dc|ac|dc50> | raw|trig|tvext|50 ...]: "
	    "9304 front ends (docs/18 part 5)", cmd_fe_locked);
	rtems_shell_add_cmd("acq", "adapter", "acq [n] [dump]: 9304 acquisition, forced trigger; n samples per channel (docs/18 "
	    "part 7)", cmd_acq_locked);
	rtems_shell_add_cmd("recdump", "adapter", "recdump <ch> [first] [count]: samples of the last acqt record", cmd_recdump_locked);
	rtems_shell_add_cmd("acqt", "adapter", "acqt [post blocks] [timeout ms] [dump]: 9304 acquisition on the trigger "
	    "(docs/18 part 7)", cmd_acqt_locked);
	rtems_shell_add_cmd("trig9374", "adapter", "trig9374 [<1..4> <pos|neg> <level hex> [dc|ac|lfrej|hfrej|hf]]: 937x edge trigger", cmd_trig9374_locked);
	rtems_shell_add_cmd("tcal9374", "adapter", "tcal9374 [1..4|all] [V/div] [settle ms]: 937x threshold calibration, a line per gain code", cmd_tcal9374_locked);
	rtems_shell_add_cmd("tb9374", "adapter", "tb9374 [period: 4n 250n 3u 1m]: 937x sample period (_TRIB, MTB411 FD)", cmd_tb9374_locked);
	rtems_shell_add_cmd("trig", "adapter", "trig [<1..4> <pos|neg> <level: hex code or counts as 12c> "
	    "[dc|ac|lfrej|hfrej|hf]]: 9304 edge trigger, path A (docs/18 part 5)", cmd_trig_locked);
	rtems_shell_add_cmd("disp", "adapter", "disp [<mode>|edid|status|pattern|rotate [0|180]]: HDMI output, test pattern",
	    cmd_disp_locked);
	rtems_shell_add_cmd("scope", "adapter", "scope [start|stop|status|menu y0 pitch]: the scope screen on HDMI, front-panel controls "
	    "(after init9304 or init9374)", cmd_scope);
	rtems_shell_add_cmd("cal", "adapter", "cal [show|save|load]: the tcal/vcal results, " SD_MOUNT "/cal93.bin",
	    cmd_cal_locked);
	rtems_shell_add_cmd("vcal", "adapter", "vcal [1..4|all] [V/div|all] [settle ms]: gain and zero calibration "
	    "(docs/18 part 8)", cmd_vcal_locked);
	rtems_shell_add_cmd("tcal", "adapter", "tcal [1..4|all] [settle ms]: path A trigger threshold calibration",
	    cmd_tcal_locked);
	rtems_shell_add_cmd("pmic", "adapter", "pmic: BBB power inputs (adapter +5 V up?)", cmd_pmic_locked);
	rtems_shell_add_cmd("sd", "system", "sd mount|umount: µSD at /sd and FTP, on demand", cmd_sd_locked);
	rtems_shell_add_cmd("update", "system", "update: install /sd/rtems.new (make deploy)", cmd_update_locked);
	rtems_shell_add_cmd("reboot", "system", "reboot [cold|warm]: flush /sd, reset the BBB (default cold)",
	    cmd_reboot_locked);
	rtems_shell_add_cmd("poweroff", "system", "poweroff arm [s] | now | cancel: LC584 supply off, the BBB with it",
	    cmd_poweroff_locked);
	rtems_shell_add_cmd("resetcause", "system", "resetcause: reset sources before this boot (PRM_RSTST)",
	    cmd_resetcause);
	rtems_shell_add_cmd("about", "system", "about: versions and state, for the scope screen's SHOW STATUS", cmd_about);
	rtems_shell_add_cmd("iperf3", "net", "iperf3 [port]: iperf3 server task for link tests (default 5201)",
	    net_iperf3_cmd);

	/* the console shell comes up even when the network does not (no cable, no DHCP server) */
	{
		rtems_id id;

		/* above the shells (100): the watch keeps its 30 ms while a command is typed */
		if (rtems_task_create(rtems_build_name('O', 'V', 'L', 'D'), 90, 16 * 1024, RTEMS_DEFAULT_MODES,
		    RTEMS_DEFAULT_ATTRIBUTES, &id) == RTEMS_SUCCESSFUL)
			rtems_task_start(id, ovl_task, 0);
		/* above the watch and the network: a roll block waits 3 ms at least (L584_ROLL_MIN_PS) */
		if (rtems_task_create(rtems_build_name('R', 'O', 'L', 'L'), 80, 8 * 1024, RTEMS_DEFAULT_MODES,
		    RTEMS_DEFAULT_ATTRIBUTES, &id) == RTEMS_SUCCESSFUL)
			rtems_task_start(id, roll_task, 0);
		/* above them all: the time from a segment's end to the next one's start is lost to triggers */
		if (rtems_task_create(rtems_build_name('S', 'E', 'Q', ' '), 75, 8 * 1024, RTEMS_DEFAULT_MODES,
		    RTEMS_DEFAULT_ATTRIBUTES, &l584s.task) == RTEMS_SUCCESSFUL) {
			rtems_task_start(l584s.task, seq_task, 0);
			l584s.irq_ok = gpio_on_fall(PIN_ITMB, seq_isr, NULL) == 0;
			if (!l584s.irq_ok)
				printf("seq584: no _ITMB interrupt, polling\n");
		} else
			l584s.task = 0;
	}
	if (net_start("lc-adapter", net_bound) == 0) {
		net_telnet_start(NET_TELNET_PORT, 3);
		net_cmd_start(NET_CMD_PORT);
		net_wave_start(WAVE_PORT, wave_frame);
		{
			static const struct net_panel_ops panel_ops = { .hello = panel_hello, .poll = panel_poll,
			    .rehello = panel_rehello };

			net_panel_start(NET_PANEL_PORT, &panel_ops);
		}
	}
	rtems_shell_init("SHLL", 32 * 1024, 100, "/dev/console", true, true, NULL);
	exit(0);
}

/* libbsd: the Beagle nexus (cpsw, sdhci on µSD, musb); the adapter DTB keeps eMMC off (docs/12 §5) */
#define RTEMS_BSD_CONFIG_NET_PF_UNIX
#define RTEMS_BSD_CONFIG_BSP_CONFIG
#define RTEMS_BSD_CONFIG_INIT
#include <machine/rtems-bsd-config.h>

/* USB0 as a CDC Ethernet device for the J721E host (net.h, net.c): the device templates and the cdce driver */
SYSINIT_REFERENCE(usb_temp_init);
SYSINIT_DRIVER_REFERENCE(cdce, uhub);

#define CONFIGURE_APPLICATION_NEEDS_CLOCK_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_CONSOLE_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_STUB_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_ZERO_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_LIBBLOCK
#define CONFIGURE_FILESYSTEM_DOSFS
#define CONFIGURE_BDBUF_BUFFER_MAX_SIZE (64 * 1024)
#define CONFIGURE_BDBUF_CACHE_MEMORY_SIZE (1024 * 1024)
#define CONFIGURE_UNLIMITED_OBJECTS
#define CONFIGURE_UNLIMITED_ALLOCATION_SIZE 32
#define CONFIGURE_UNIFIED_WORK_AREAS
#define CONFIGURE_MAXIMUM_FILE_DESCRIPTORS 64
#define CONFIGURE_MAXIMUM_USER_EXTENSIONS 1
#define CONFIGURE_MICROSECONDS_PER_TICK 1000
#define CONFIGURE_INIT_TASK_STACK_SIZE (32 * 1024)
#define CONFIGURE_INIT_TASK_ATTRIBUTES RTEMS_FLOATING_POINT
#define CONFIGURE_RTEMS_INIT_TASKS_TABLE
#define CONFIGURE_INITIAL_EXTENSIONS { .fatal = (rtems_fatal_extension)leds_fatal_extension }
#define CONFIGURE_INIT
#include <rtems/confdefs.h>

#define CONFIGURE_SHELL_COMMANDS_INIT
#define CONFIGURE_SHELL_COMMAND_MDUMP
#define CONFIGURE_SHELL_COMMAND_WDUMP
#define CONFIGURE_SHELL_COMMAND_LDUMP
#define CONFIGURE_SHELL_COMMAND_MEDIT
#define CONFIGURE_SHELL_COMMAND_CPUUSE
#define CONFIGURE_SHELL_COMMAND_STACKUSE
#define CONFIGURE_SHELL_COMMAND_RTEMS
#define CONFIGURE_SHELL_COMMAND_CPUINFO
#define CONFIGURE_SHELL_COMMAND_LS
#define CONFIGURE_SHELL_COMMAND_CD
#define CONFIGURE_SHELL_COMMAND_PWD
#define CONFIGURE_SHELL_COMMAND_CAT
#define CONFIGURE_SHELL_COMMAND_MOUNT
#define CONFIGURE_SHELL_COMMAND_UNMOUNT
#define CONFIGURE_SHELL_COMMAND_DF
#define CONFIGURE_SHELL_COMMAND_DATE
#define CONFIGURE_SHELL_COMMAND_LSOF
#define CONFIGURE_SHELL_MOUNT_MSDOS
#include <rtems/netcmds-config.h>
#define CONFIGURE_SHELL_USER_COMMANDS \
	&rtems_shell_ARP_Command, \
	&rtems_shell_HOSTNAME_Command, \
	&rtems_shell_PING_Command, \
	&rtems_shell_ROUTE_Command, \
	&rtems_shell_NETSTAT_Command, \
	&rtems_shell_IFCONFIG_Command, \
	&rtems_shell_SYSCTL_Command, \
	&rtems_shell_VMSTAT_Command
#include <rtems/shellconfig.h>
