/*
 * Host tests for the portable firmware and screen code against simulated hardware: the list, and what all of them use.
 * Run: make -C sw/host
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model.h"
#include "test.h"

int failures, checks;

static bool verbose;

void log_fn(void *arg, const char *fmt, ...)
{
	va_list ap;

	(void)arg;
	if (!verbose)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

struct bus bus;		/* large (trace ring): static */

void setup(struct mock9304 *m, struct bus_port *port)
{
	mock9304_init(m);
	mock9304_port(m, port);
	bus_init(&bus, port, 0);
	bus_acq_reset(&bus, false);
}

static void all_math(void)
{
	test_math(&checks, &failures);
}

static void all_meas(void)
{
	test_meas(&checks, &failures);
}

static void all_demod(void)
{
	test_demod(&checks, &failures);
}

static void all_pers(void)
{
	test_pers(&checks, &failures);
}

static void all_ddcci(void)
{
	test_ddcci(&checks, &failures);
}

static void (*const tests[])(void) = {
	test_bus_basics, test_block_and_trace, test_serial, test_identify, test_identify_lc584,
	test_clkgen, test_ds3231, test_lc584_bustest, test_lc584_buffer, test_lc584_init, test_lc584_calbnc, test_lc584_cal, test_lc584_acq, test_lc584_trig, test_lc584_ext,
	test_lc584_coupling, test_probus, test_lc584_zero, test_lc584_zero_plan, test_lc584_var, test_lc584_rate, test_lc584_use, test_lc584_cross, test_lc584_seq, test_ui_seq, test_ui_peak, test_ui_burst, test_ui_hist, test_ui_cross, test_lc584_ris, test_ui_ris, test_lc584_smart, test_ui_smart, test_lc584_rec_read, test_lc584_edge, test_lc584_vert, test_init,
	test_mtb_read, test_overload, test_fe, test_acq, test_acq_read, test_trig, test_tcal, test_vcal,
	test_cal937, test_panel, test_panel_ready, test_panel_init_after_reset, test_panel_map, test_ui,
	test_ui_var, test_ui_trig_cpl, test_ui_window, test_ui_sources, test_ui_hold, test_ui_auto, test_ui_auto_rest, test_ui_coupling, test_ui_record, test_ui_roll,
	all_math, all_meas, all_demod, all_pers, all_ddcci,
};

/* tests [-v] [part parts]: all tests, or every parts-th one from `part` on, so that parts can run side by side */
int main(int argc, char **argv)
{
	unsigned i, part = 0, parts = 1;

	if (argc > 1 && strcmp(argv[1], "-v") == 0) {
		verbose = true;
		argc--;
		argv++;
	}
	if (argc == 3) {
		part = (unsigned)atoi(argv[1]);
		parts = (unsigned)atoi(argv[2]);
	}
	if ((argc != 1 && argc != 3) || part >= parts) {
		fprintf(stderr, "tests [-v] [part parts]\n");
		return 2;
	}
	for (i = part; i < sizeof(tests) / sizeof(tests[0]); i += parts)
		tests[i]();
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
