/*
 * What the host tests share. Each test is a function in the list of test_main.c; CHECK() counts.
 */
#ifndef TEST_H
#define TEST_H

#include <stdbool.h>
#include <stdio.h>

#include "bus.h"
#include "mock9304.h"

extern int failures, checks;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

extern struct bus bus;

/* the log of the code under test: with -v */
void log_fn(void *arg, const char *fmt, ...);
/* a main board and the bus on it, out of reset */
void setup(struct mock9304 *m, struct bus_port *port);

/* the bus, trace and serial code, the model detection, the clock generator and the clock chip (test_bus.c) */
void test_bus_basics(void);
void test_block_and_trace(void);
void test_serial(void);
void test_identify(void);
void test_identify_lc584(void);
void test_clkgen(void);
void test_ds3231(void);

/* the LC584 (test_lc584.c) */
void test_lc584_buffer(void);
void test_lc584_bustest(void);
void test_lc584_init(void);
void test_lc584_calbnc(void);
void test_lc584_cal(void);
void test_lc584_acq(void);
void test_lc584_trig(void);
void test_lc584_var(void);
void test_lc584_cross(void);
void test_lc584_use(void);
void test_lc584_ext(void);
void test_lc584_smart(void);
void test_lc584_ris(void);
void test_lc584_seq(void);
void test_lc584_rate(void);
void test_lc584_rec_read(void);
void test_lc584_edge(void);
void test_lc584_coupling(void);
void test_probus(void);
void test_lc584_zero(void);
void test_lc584_zero_plan(void);
void test_lc584_vert(void);

/* the 93xx main boards (test_93xx.c) */
void test_init(void);
void test_mtb_read(void);
void test_overload(void);
void test_fe(void);
void test_acq(void);
void test_trig(void);
void test_tcal(void);
void test_vcal(void);
void test_cal937(void);
void test_acq_read(void);

/* the front panel (test_panel.c) */
void test_panel(void);
void test_panel_ready(void);
void test_panel_init_after_reset(void);
void test_panel_map(void);

/* the screen's core with the simulated adapter (test_ui.c) */
void test_ui_smart(void);
void test_ui_ris(void);
void test_ui_peak(void);
void test_ui_burst(void);
void test_ui_hist(void);
void test_ui_cross(void);
void test_ui_seq(void);
void test_ui_roll(void);
void test_ui_auto(void);
void test_ui_trig_cpl(void);
void test_ui_sources(void);
void test_ui_window(void);
void test_ui_hold(void);
void test_ui_auto_rest(void);
void test_ui_coupling(void);
void test_ui_var(void);
void test_ui(void);
void test_ui_record(void);

/* the math of the screen: files with their own counters */
void test_math(int *checks, int *failures);
void test_meas(int *checks, int *failures);
void test_demod(int *checks, int *failures);
void test_pers(int *checks, int *failures);
void test_ddcci(int *checks, int *failures);

#endif
