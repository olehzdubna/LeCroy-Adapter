/*
 * Command port for host scripts (docs/17 §4.5). Plain TCP, no telnet negotiation, no echo, no prompt:
 *
 *   -> rh 2c00000 4\n
 *   <- 02c00000: 1234 ffff 0000 5a5a\n
 *   <- .rc 0\n
 *
 * Each request line is one shell command. The reply is the command's stdout and stderr, then ".rc <n>"
 * with its exit code (127: no such command). An empty line gives ".rc 0" alone, so a client can check the
 * link. "quit" or "exit" closes. NET_CMD_CLIENTS clients at a time, the next one waits in the listen backlog. The
 * adapter commands take one lock, so two clients' commands run one after the other.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <rtems.h>
#include <rtems/shell.h>

#include "net.h"

#define LINE_MAX_CMD	512
#define ARGS_MAX	32

static void serve(int s)
{
	FILE *in, *out, *old_in = stdin, *old_out = stdout, *old_err = stderr;
	char line[LINE_MAX_CMD], *argv[ARGS_MAX + 1], *p;
	int argc, rc, s2;

	s2 = dup(s);
	in = fdopen(s, "r");
	out = s2 >= 0 ? fdopen(s2, "w") : NULL;
	if (in == NULL || out == NULL) {
		if (in != NULL)
			fclose(in);
		else
			close(s);
		if (out != NULL)
			fclose(out);
		else if (s2 >= 0)
			close(s2);
		return;
	}
	setvbuf(out, NULL, _IOLBF, 0);
	stdin = in;
	stdout = out;
	stderr = out;
	while (fgets(line, sizeof(line), in) != NULL) {
		p = strchr(line, '\n');
		if (p == NULL && !feof(in)) {
			/* longer than a command can be: drop the rest of the line */
			while (fgets(line, sizeof(line), in) != NULL && strchr(line, '\n') == NULL)
				;
			fprintf(out, "line too long\n.rc -1\n");
			continue;
		}
		line[strcspn(line, "\r\n")] = '\0';
		if (strcmp(line, "quit") == 0 || strcmp(line, "exit") == 0)
			break;
		rc = 0;
		if (rtems_shell_make_args(line, &argc, argv, ARGS_MAX) != 0) {
			fprintf(out, "bad arguments\n");
			rc = -1;
		} else if (argc > 0) {
			if (rtems_shell_lookup_cmd(argv[0]) == NULL) {
				fprintf(out, "%s: command not found\n", argv[0]);
				rc = 127;
			} else {
				rc = rtems_shell_execute_cmd(argv[0], argc, argv);
			}
		}
		fflush(stdout);
		fprintf(out, ".rc %d\n", rc);
		fflush(out);
	}
	stdin = old_in;
	stdout = old_out;
	stderr = old_err;
	fclose(in);
	fclose(out);
}

int net_cmd_start(uint16_t port)
{
	return net_tcp_server("CMDP", port, 2, 100, true, NET_CMD_CLIENTS, serve);
}
