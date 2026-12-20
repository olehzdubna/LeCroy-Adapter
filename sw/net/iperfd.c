/*
 * iperf3 server for measuring the network links (docs/17 §4.7), iperf 3.14 (net/iperf3/README.md).
 *   iperf3 [port]   start the server task, which loops like `iperf3 -s` (default port 5201); when it runs: its state
 *   iperf3 log      print its log, /tmp/iperf3.log: iperf's reports and errors, and the task's own messages
 * The server runs until the BBB reboots. IPv4 only.
 */
#include <rtems.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "iperf.h"
#include "iperf_api.h"
#include "net.h"

#define IPERF_PRIO	150			/* below the shells (100), libbsd (96..100) and OVLD (90) */
#define IPERF_STACK	(128 * 1024)
#define IPERF_ERRORS	5			/* consecutive failed runs before the task gives up, as iperf3 -s */
#define IPERF_LOG	"/tmp/iperf3.log"	/* the console is not reachable from the network */

static rtems_id iperf_task_id;
static struct iperf_test *iperf_cur;
static int iperf_port, iperf_runs, iperf_fails;
static char iperf_first[160], iperf_last[160];	/* the first and the last failed run */

static void
iperf_log(const char *fmt, ...)
{
	va_list ap;
	FILE *f = fopen(IPERF_LOG, "a");

	if (f == NULL)
		return;
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	fclose(f);
}

/*
 * Close what a run left open, as iperf's cleanup_server() does: on RTEMS the descriptors belong to the whole system,
 * so a listener left behind by a failed run or by the end of the task keeps the port taken (EADDRINUSE). iperf sets
 * every descriptor it closes to -1, so this never closes a reused one.
 */
static void
iperf_close_fds(struct iperf_test *test)
{
	struct iperf_stream *sp;

	SLIST_FOREACH(sp, &test->streams, streams)
		if (sp->socket > -1) {
			close(sp->socket);
			sp->socket = -1;
		}
	if (test->ctrl_sck > -1) {
		close(test->ctrl_sck);
		test->ctrl_sck = -1;
	}
	if (test->listener > -1) {
		close(test->listener);
		test->listener = -1;
	}
	if (test->prot_listener > -1) {
		close(test->prot_listener);
		test->prot_listener = -1;
	}
}

/*
 * iperf calls exit() on fatal errors (iperf_errexit, -h/-v). The iperf objects are built with -Dexit=iperf3_exit
 * (Makefile), so such a call ends only the server task and not the firmware.
 */
_Noreturn void iperf3_exit(int status);

_Noreturn void
iperf3_exit(int status)
{
	iperf_log("iperf3: server ends (exit %d, i_errno %d: %s)\n", status, i_errno, iperf_strerror(i_errno));
	if (iperf_cur != NULL)
		iperf_close_fds(iperf_cur);
	iperf_cur = NULL;
	iperf_task_id = 0;
	rtems_task_exit();
}

static rtems_task
iperf_task(rtems_task_argument arg)
{
	struct iperf_test *test;
	int errors = 0;

	(void)arg;
	test = iperf_new_test();
	if (test == NULL || iperf_defaults(test) < 0)
		iperf3_exit(1);
	iperf_set_test_role(test, 's');
	iperf_set_test_server_port(test, iperf_port);
	iperf_set_test_bind_address(test, "0.0.0.0");	/* IPv4: no dual-stack IPv6 socket */
	iperf_set_test_logfile(test, IPERF_LOG);	/* iperf_run_server() opens it for each run */
	/*
	 * Fill the stream buffers with iperf's repeating pattern (--repeating-payload). Random data comes from
	 * /dev/urandom, which RTEMS does not have: readentropy() then calls iperf_errexit() and the run dies.
	 * iperf_reset_test() keeps the setting, and a client can only switch it on.
	 */
	iperf_set_test_repeating_payload(test, 1);
	iperf_cur = test;
	while (errors < IPERF_ERRORS) {
		int rc = iperf_run_server(test);

		iperf_runs++;
		if (rc < 0) {
			snprintf(iperf_last, sizeof(iperf_last), "%s", iperf_strerror(i_errno));
			if (iperf_first[0] == '\0')
				memcpy(iperf_first, iperf_last, sizeof(iperf_first));
			iperf_log("iperf3: run %d failed (%d): %s\n", iperf_runs, rc, iperf_last);
			iperf_fails++;
			errors++;
		} else
			errors = 0;
		iperf_close_fds(test);
		iperf_reset_test(test);
	}
	iperf_log("iperf3: %d failed runs in a row\n", IPERF_ERRORS);
	iperf_cur = NULL;
	iperf_free_test(test);
	iperf3_exit(1);
}

static int
iperf_print_log(void)
{
	char line[160];
	FILE *f = fopen(IPERF_LOG, "r");

	if (f == NULL) {
		printf("iperf3: no log (%s)\n", strerror(errno));
		return 1;
	}
	line[0] = '\0';
	while (fgets(line, sizeof(line), f) != NULL)
		fputs(line, stdout);
	fclose(f);
	/* the server's next banner may still sit half in its stdio buffer: end the output with a line break, so the
	 * command port's ".rc" comes on a line of its own */
	if (line[0] != '\0' && line[strlen(line) - 1] != '\n')
		putchar('\n');
	return 0;
}

int
net_iperf3_cmd(int argc, char **argv)
{
	rtems_id id;
	FILE *f;
	int port = 5201;

	if (argc == 2 && strcmp(argv[1], "log") == 0)
		return iperf_print_log();
	if (argc > 2 || (argc == 2 && (port = atoi(argv[1])) <= 0)) {
		printf("usage: iperf3 [port] | iperf3 log\n");
		return 1;
	}
	if (iperf_task_id != 0) {
		printf("iperf3: server on port %d, %d runs, %d failed; first error: %s; last: %s\n", iperf_port,
		    iperf_runs, iperf_fails, iperf_first[0] != '\0' ? iperf_first : "none",
		    iperf_last[0] != '\0' ? iperf_last : "none");
		return 0;
	}
	/* iperf 3.14 keeps each stream's buffer in a temporary file in /tmp (mkstemp, mmap); the IMFS root has none */
	if (mkdir("/tmp", 0777) != 0 && errno != EEXIST) {
		printf("iperf3: no /tmp: %s\n", strerror(errno));
		return 1;
	}
	f = fopen(IPERF_LOG, "w");			/* a new log for each server */
	if (f != NULL)
		fclose(f);
	iperf_port = port;
	iperf_runs = iperf_fails = 0;
	iperf_first[0] = iperf_last[0] = '\0';
	if (rtems_task_create(rtems_build_name('I', 'P', 'R', 'F'), IPERF_PRIO, IPERF_STACK, RTEMS_DEFAULT_MODES,
	    RTEMS_FLOATING_POINT, &id) != RTEMS_SUCCESSFUL) {
		printf("iperf3: no task\n");
		return 1;
	}
	iperf_task_id = id;
	iperf_log("iperf3: server on port %d\n", port);
	rtems_task_start(id, iperf_task, 0);
	printf("iperf3: server on port %d (iperf3 log: its reports)\n", port);
	return 0;
}
