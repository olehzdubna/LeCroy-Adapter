/*
 * libbsd bring-up, telnet shell sessions (docs/17 §4.5). The command port is in cmdport.c.
 */
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#include <rtems.h>
#include <rtems/libio.h>
#include <rtems/userenv.h>
#include <rtems/bsd/bsd.h>
#include <rtems/dhcpcd.h>
#include <rtems/shell.h>
#include <rtems/telnetd.h>

#include "net.h"

static const char *env_get(char *const *env, const char *name)
{
	size_t n = strlen(name);

	for (; *env != NULL; env++)
		if (strncmp(*env, name, n) == 0 && (*env)[n] == '=')
			return *env + n + 1;
	return NULL;
}

static void (*bound_cb)(void);

/* dhcpcd hook: print the lease on the console so the address is known without a shell command */
static void dhcp_hook(rtems_dhcpcd_hook *hook, char *const *env)
{
	const char *reason = env_get(env, "reason"), *ifc = env_get(env, "interface");
	const char *ip = env_get(env, "new_ip_address");

	(void)hook;
	if (reason == NULL || ip == NULL)
		return;
	if (strcmp(reason, "BOUND") == 0 || strcmp(reason, "REBOOT") == 0 || strcmp(reason, "RENEW") == 0) {
		printf("net: %s %s (%s), telnet %u, commands %u\n", ifc ? ifc : "?", ip, reason,
		    NET_TELNET_PORT, NET_CMD_PORT);
		if (bound_cb != NULL)
			bound_cb();
	}
}

static rtems_dhcpcd_hook dhcp_print = { .name = "print", .handler = dhcp_hook };

int net_start(const char *hostname, void (*on_bound)(void))
{
	rtems_status_code sc;

	bound_cb = on_bound;
	rtems_bsd_setlogpriority("info");
	sc = rtems_bsd_initialize();
	if (sc != RTEMS_SUCCESSFUL) {
		printf("net: rtems_bsd_initialize: %s\n", rtems_status_text(sc));
		return -1;
	}
	rtems_task_wake_after(2);	/* let the callout timer allocate its resources */
	if (rtems_bsd_ifconfig_lo0() != 0)
		printf("net: lo0 failed\n");
	if (hostname != NULL)
		sethostname(hostname, strlen(hostname));
	rtems_dhcpcd_add_hook(&dhcp_print);
	sc = rtems_dhcpcd_start(NULL);
	if (sc != RTEMS_SUCCESSFUL) {
		printf("net: dhcpcd: %s\n", rtems_status_text(sc));
		return -1;
	}
	return 0;
}

static void telnet_shell(char *devname, void *arg)
{
	rtems_shell_env_t env;

	(void)arg;
	rtems_shell_dup_current_env(&env);
	env.devname = devname;
	env.taskname = "TLNT";
	env.login_check = NULL;
	env.forever = false;
	rtems_shell_main_loop(&env);
}

int net_telnet_start(uint16_t port, int sessions)
{
	static rtems_telnetd_config_table cfg;
	rtems_status_code sc;

	cfg.command = telnet_shell;
	cfg.priority = 100;			/* same as the console shell */
	cfg.stack_size = 32 * 1024;
	cfg.client_maximum = (uint16_t)sessions;
	cfg.port = port;
	sc = rtems_telnetd_start(&cfg);
	if (sc != RTEMS_SUCCESSFUL) {
		printf("net: telnetd: %s\n", rtems_status_text(sc));
		return -1;
	}
	return 0;
}

struct tcp_server {
	int fd;
	const char *name;
	bool private_env;
	void (*serve)(int s);
};

static void tcp_server_task(rtems_task_argument arg)
{
	struct tcp_server *t = (struct tcp_server *)arg;
	struct sockaddr_in peer;
	socklen_t len;
	uint32_t a;
	int s, one = 1;

	if (t->private_env && rtems_libio_set_private_env() != RTEMS_SUCCESSFUL)
		syslog(LOG_DAEMON | LOG_ERR, "%s: no private environment", t->name);
	for (;;) {
		len = sizeof(peer);
		s = accept(t->fd, (struct sockaddr *)&peer, &len);
		if (s < 0) {
			rtems_task_wake_after(rtems_clock_get_ticks_per_second());
			continue;
		}
		setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
		setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
		a = ntohl(peer.sin_addr.s_addr);
		syslog(LOG_DAEMON | LOG_INFO, "%s: connection from %u.%u.%u.%u", t->name, (unsigned)(a >> 24),
		    (unsigned)(a >> 16) & 0xff, (unsigned)(a >> 8) & 0xff, (unsigned)a & 0xff);
		t->serve(s);
	}
}

int net_tcp_server(const char *name, uint16_t port, int backlog, rtems_task_priority prio, bool private_env,
    void (*serve)(int s))
{
	struct tcp_server *t = calloc(1, sizeof(*t));
	struct sockaddr_in a;
	rtems_status_code sc;
	rtems_id id;
	int one = 1;

	if (t == NULL)
		goto fail;
	t->name = name;
	t->private_env = private_env;
	t->serve = serve;
	t->fd = socket(PF_INET, SOCK_STREAM, 0);
	if (t->fd < 0)
		goto fail;
	setsockopt(t->fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	if (bind(t->fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(t->fd, backlog) != 0)
		goto fail;
	sc = rtems_task_create(rtems_build_name(name[0], name[1], name[2], name[3]), prio, 32 * 1024,
	    RTEMS_DEFAULT_MODES, RTEMS_FLOATING_POINT, &id);
	if (sc == RTEMS_SUCCESSFUL)
		sc = rtems_task_start(id, tcp_server_task, (rtems_task_argument)t);
	if (sc == RTEMS_SUCCESSFUL)
		return 0;
fail:
	printf("net: %s port %u failed\n", name, port);
	if (t != NULL && t->fd >= 0)
		close(t->fd);
	free(t);
	return -1;
}
