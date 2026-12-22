/*
 * Panel port (docs/20 §7): the front panel's messages for a display host such as the AI-64's sw/scopegui, one text
 * line each. One client at a time. The application owns the panel (struct net_panel_ops); this file only runs the
 * connection: a hello once the panel answers, then the events of every poll, and the client's lines back.
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "fp.h"
#include "net.h"

#define TICK_MS		40	/* the panel's poll rate: its watchdog counts polls (FP_WATCHDOG_POLLS) */
#define DRAIN_MAX	16	/* messages read per tick */
#define WAIT_MS		500	/* between tries while there is no bus or the scope screen has the panel */
#define RETRY_MS	5000	/* after the panel did not answer: a try holds the adapter lock about 1 s */

static const struct net_panel_ops *ops;

static bool sendf(int s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static bool sendf(int s, const char *fmt, ...)
{
	char line[96];
	va_list ap;
	ssize_t k;
	size_t n, off = 0;
	int len;

	va_start(ap, fmt);
	len = vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);
	if (len < 0)
		return false;
	n = (size_t)len < sizeof(line) - 1 ? (size_t)len : sizeof(line) - 2;
	line[n++] = '\n';
	while (off < n) {
		k = send(s, line + off, n - off, 0);
		if (k <= 0)
			return false;
		off += (size_t)k;
	}
	return true;
}

/* The client's lines; false when it closed the connection. *restart is set by a "restart" line. */
static bool read_client(int s, char *acc, size_t *len, size_t cap, bool *restart)
{
	char *nl;
	ssize_t k;

	for (;;) {
		k = recv(s, acc + *len, cap - 1 - *len, MSG_DONTWAIT);
		if (k == 0)
			return false;
		if (k < 0)
			return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
		*len += (size_t)k;
		acc[*len] = '\0';
		while ((nl = strchr(acc, '\n')) != NULL) {
			*nl = '\0';
			if (nl > acc && nl[-1] == '\r')
				nl[-1] = '\0';
			if (strcmp(acc, "restart") == 0)
				*restart = true;
			*len -= (size_t)(nl + 1 - acc);
			memmove(acc, nl + 1, *len + 1);
		}
		if (*len == cap - 1)	/* a line too long: drop it */
			*len = 0;
	}
}

static bool send_event(int s, const struct fp_event *ev)
{
	switch (ev->type) {
	case FP_EV_BUTTON:
		return sendf(s, "B %u %d", ev->code, ev->pressed ? 1 : 0);
	case FP_EV_KNOB:
		return sendf(s, "K %u %d", ev->code, ev->delta);
	case FP_EV_HEARTBEAT:
		return sendf(s, "H %02x", ev->code);
	case FP_EV_ALIVE:
		return sendf(s, "A %02x", ev->code);
	case FP_EV_UNKNOWN:
		return ev->len > 1 ? sendf(s, "U %02x %02x", ev->raw[0], ev->raw[1]) : sendf(s, "U %02x", ev->raw[0]);
	default:
		return true;
	}
}

static void serve(int s)
{
	char acc[64], hello[64];
	size_t acc_len = 0;
	struct fp_event ev;
	bool up = false, restart = false, said_wait = false;
	int rv, i, last_err = 0;

	while (read_client(s, acc, &acc_len, sizeof(acc), &restart)) {
		if (!up || restart) {
			rv = ops->hello(hello, sizeof(hello));
			restart = false;
			if (rv < 0) {
				/* no bus yet, or the panel does not answer, or someone else reads it: say so once */
				if ((!said_wait || rv != last_err) && !sendf(s, "W %d %s", rv, strerror(-rv)))
					break;
				said_wait = true;
				last_err = rv;
				up = false;
				usleep((rv == -ENXIO || rv == -EBUSY ? WAIT_MS : RETRY_MS) * 1000);
				continue;
			}
			if (!sendf(s, "%s", hello))
				break;
			up = true;
			said_wait = false;
		} else if (ops->rehello(hello, sizeof(hello)) && !sendf(s, "%s", hello)) {
			break;
		}
		for (i = 0; i < DRAIN_MAX; i++) {
			rv = ops->poll(&ev);
			if (rv < 0) {
				/* the panel went away or was taken over: back to waiting for it */
				up = false;
				if (!sendf(s, "W %d %s", rv, strerror(-rv)))
					goto out;
				last_err = rv;
				said_wait = true;
				break;
			}
			if (rv > 0 && !sendf(s, "W restarted by the watchdog"))
				goto out;
			if (ev.type == FP_EV_NONE)
				break;
			if (!send_event(s, &ev))
				goto out;
		}
		usleep(TICK_MS * 1000);
	}
out:
	close(s);
}

int net_panel_start(uint16_t port, const struct net_panel_ops *o)
{
	ops = o;
	return net_tcp_server("PANL", port, 1, 115, false, 1, serve);
}
