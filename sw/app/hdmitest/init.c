/*
 * hdmitest: bring up the BBB HDMI output and show a test pattern (docs/17 phase 1).
 * Console (UART0, 115200): 1..5 select a mode, e = EDID, s = LCDC status, h = help.
 *
 * The pattern is display_test_pattern() (board/display.c).
 */
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

#include <rtems.h>

#include "display.h"

static struct display disp;

static void set_mode(size_t i)
{
	int rv;

	printf("mode %s: ", display_modes[i].name);
	fflush(stdout);
	rv = display_init(&disp, &display_modes[i]);
	if (rv != 0) {
		printf("failed (%d)\n", rv);
		return;
	}
	display_test_pattern(&disp);
	printf("ok, pixel clock %lu kHz (want %lu), TDA19988 version %04x\n",
	    (unsigned long)disp.pclk_khz, (unsigned long)display_modes[i].pclk_khz,
	    disp.tda_version);
}

static void help(void)
{
	size_t i;

	printf("keys:");
	for (i = 0; i < display_mode_count; i++)
		printf(" %zu=%s", i + 1, display_modes[i].name);
	printf(" e=EDID s=LCDC status h=help\n");
}

static rtems_task Init(rtems_task_argument arg)
{
	struct termios t;
	uint32_t st;
	int c;

	(void)arg;
	printf("\nhdmitest (BBB LCDC + TDA19988, docs/17)\n");
	/* raw keys: without VMIN = 1 read() returns at once and stdio latches EOF */
	tcgetattr(STDIN_FILENO, &t);
	t.c_lflag &= ~(ICANON | ECHO);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(STDIN_FILENO, TCSANOW, &t);

	set_mode(0);
	display_print_edid();
	help();

	for (;;) {
		unsigned char ch;

		if (read(STDIN_FILENO, &ch, 1) != 1)
			continue;
		c = ch;
		if (c >= '1' && c < '1' + (int)display_mode_count) {
			set_mode((size_t)(c - '1'));
		} else if (c == 'e') {
			display_print_edid();
		} else if (c == 's') {
			st = display_lcdc_status();
			printf("LCDC IRQSTATUS_RAW %03lx:%s%s%s%s\n", (unsigned long)st,
			    st & (1u << 0) ? " frame-done" : "", st & (1u << 2) ? " SYNC-LOST" : "",
			    st & (1u << 5) ? " FIFO-UNDERFLOW" : "", st & (3u << 8) ? " eof" : "");
		} else if (c == 'h') {
			help();
		}
	}
}

#define CONFIGURE_APPLICATION_NEEDS_CLOCK_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_CONSOLE_DRIVER
#define CONFIGURE_MAXIMUM_TASKS 4
#define CONFIGURE_MICROSECONDS_PER_TICK 1000
#define CONFIGURE_INIT_TASK_STACK_SIZE (32 * 1024)
#define CONFIGURE_RTEMS_INIT_TASKS_TABLE
#define CONFIGURE_INIT
#include <rtems/confdefs.h>
