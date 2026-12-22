/*
 * libbsd bring-up, telnet shell sessions (docs/17 §4.5). The command port is in cmdport.c.
 */
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <errno.h>
#include <ifaddrs.h>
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
#include <machine/rtems-bsd-commands.h>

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

/* the USB link has a fixed address; without a DHCP server on it, dhcpcd would only put a link-local one on ue0 */
static char *dhcpcd_argv[] = { "dhcpcd", "--denyinterfaces", NET_USB_IF, NULL };
static const rtems_dhcpcd_config dhcpcd_cfg = { .argc = 3, .argv = dhcpcd_argv };

/*
 * USB0 as a CDC Ethernet device (net.h): FreeBSD's device-side template USB_TEMP_CDCE (1 in dev/usb/usb_ioctl.h, a
 * kernel header in libbsd) gives the descriptors, and the cdce driver attaches to them as ue0. init.c links both
 * in. libbsd has no hw.usb.template sysctl, so the template is set here, before the USB stack starts. The host
 * sees the MAC 2a:02:03:04:05:06 (the template's default); ue0's own MAC differs in the last byte.
 */
#define USB_TEMP_CDCE	1
extern int _bsd_usb_template;		/* usb_template in dev/usb/usb_device.c */

/* -1: no ue0; 0: ue0 without an IPv4 address; 1: with one */
static int usb_link_state(void)
{
	struct ifaddrs *ifa, *p;
	int st = -1;

	if (getifaddrs(&ifa) != 0)
		return -1;
	for (p = ifa; p != NULL; p = p->ifa_next)
		if (strcmp(p->ifa_name, NET_USB_IF) == 0) {
			if (st < 0)
				st = 0;
			if (p->ifa_addr != NULL && p->ifa_addr->sa_family == AF_INET)
				st = 1;
		}
	freeifaddrs(ifa);
	return st;
}

/*
 * ue0 appears once the USB stack has set up the device side, and may come back new after the host resets the bus,
 * so this checks twice a second and gives every ue0 without an address NET_USB_ADDR.
 */
static void usb_link_task(rtems_task_argument arg)
{
	(void)arg;
	for (;;) {
		if (usb_link_state() == 0) {
			char *argv[] = { "ifconfig", NET_USB_IF, "inet", NET_USB_ADDR, "netmask", NET_USB_MASK, "up", NULL };
			int rc = rtems_bsd_command_ifconfig(7, argv);

			printf("net: %s %s, USB link to %s%s\n", NET_USB_IF, NET_USB_ADDR, NET_USB_PEER,
			    rc == 0 ? "" : " (ifconfig failed)");
			if (rc != 0)
				rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(5000));
		}
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(500));
	}
}

int net_start(const char *hostname, void (*on_bound)(void))
{
	rtems_status_code sc;
	rtems_id id;

	bound_cb = on_bound;
	rtems_bsd_setlogpriority("info");
	_bsd_usb_template = USB_TEMP_CDCE;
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
	sc = rtems_dhcpcd_start(&dhcpcd_cfg);
	if (sc != RTEMS_SUCCESSFUL) {
		printf("net: dhcpcd: %s\n", rtems_status_text(sc));
		return -1;
	}
	/* below the shells (100) and the overload watch (90): it only polls */
	if (rtems_task_create(rtems_build_name('U', 'S', 'B', 'L'), 150, 16 * 1024, RTEMS_DEFAULT_MODES,
	    RTEMS_DEFAULT_ATTRIBUTES, &id) == RTEMS_SUCCESSFUL)
		rtems_task_start(id, usb_link_task, 0);
	else
		printf("net: no task for the USB link\n");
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

/*
 * A client that lost its power never closes its connection, and with the default keepalive (2 h) it would hold its
 * place all that time: with every place held, the host cannot get back in. Probes after 5 s of silence, 2 s apart,
 * drop it after about 11 s. The host's side does the same (sw/scopepanel/link.cpp).
 */
static void keepalive_short(int s)
{
	int on = 1, idle = 5, intvl = 2, cnt = 3;

	if (setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on)) != 0 ||
	    setsockopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle)) != 0 ||
	    setsockopt(s, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl)) != 0 ||
	    setsockopt(s, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt)) != 0)
		syslog(LOG_DAEMON | LOG_WARNING, "keepalive: %s", strerror(errno));
}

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
		keepalive_short(s);
		a = ntohl(peer.sin_addr.s_addr);
		syslog(LOG_DAEMON | LOG_INFO, "%s: connection from %u.%u.%u.%u", t->name, (unsigned)(a >> 24),
		    (unsigned)(a >> 16) & 0xff, (unsigned)(a >> 8) & 0xff, (unsigned)a & 0xff);
		t->serve(s);
	}
}

int net_tcp_server(const char *name, uint16_t port, int backlog, rtems_task_priority prio, bool private_env,
    unsigned tasks, void (*serve)(int s))
{
	struct tcp_server *t = calloc(1, sizeof(*t));
	struct sockaddr_in a;
	rtems_status_code sc;
	rtems_id id;
	unsigned started = 0;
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
	while (started < tasks) {
		sc = rtems_task_create(rtems_build_name(name[0], name[1], name[2], name[3]), prio, 32 * 1024,
		    RTEMS_DEFAULT_MODES, RTEMS_FLOATING_POINT, &id);
		if (sc == RTEMS_SUCCESSFUL)
			sc = rtems_task_start(id, tcp_server_task, (rtems_task_argument)t);
		if (sc != RTEMS_SUCCESSFUL)
			break;
		started++;
	}
	if (started != 0)
		return 0;	/* the socket and t stay with the tasks */
fail:
	printf("net: %s port %u failed\n", name, port);
	if (t != NULL && t->fd >= 0)
		close(t->fd);
	free(t);
	return -1;
}
