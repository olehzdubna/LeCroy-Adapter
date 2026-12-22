/*
 * Network command and control (docs/17 §4.5): libbsd + DHCP, a telnet shell, a line-oriented command port.
 *
 * Every RTEMS shell command (the adapter set included) is reachable three ways:
 *   UART0 console     the bring-up shell, always there
 *   telnet, port 23   interactive RTEMS shell on a pty, several sessions
 *   TCP port 5000     scripts: one command per line, its output, then the line ".rc <n>"
 * plus binary display frames on TCP port 5001 (ui/wave_proto.h) and the front panel's messages on TCP port 5002.
 * No login: lab LAN only.
 */
#ifndef NET_NET_H
#define NET_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <rtems.h>

#include "wave_proto.h"

#define NET_TELNET_PORT		23
#define NET_CMD_PORT		5000

/*
 * USB link to a J721E host (BeagleBone AI-64), docs/17 §4.7. The BBB's mini-B port (USB0) is a USB CDC Ethernet
 * device, ue0, with a fixed address; the host's end of the link is NET_USB_PEER. All the ports above answer on it.
 */
#define NET_USB_IF		"ue0"
#define NET_USB_ADDR		"10.58.4.2"
#define NET_USB_PEER		"10.58.4.1"
#define NET_USB_MASK		"255.255.255.0"

/*
 * libbsd (cpsw0, µSD, USB), lo0, hostname, dhcpcd in the background (on cpsw0; ue0 gets NET_USB_ADDR). Prints the
 * address on the console when the lease is bound, and calls on_bound (may be NULL). 0 or -1.
 */
int net_start(const char *hostname, void (*on_bound)(void));

/*
 * TCP server tasks: accept, TCP_NODELAY + keepalive, log the peer, serve(s) (which closes s), next client. tasks
 * of them accept on the one socket, so as many clients are served at once. The tasks are named after the first
 * four letters of name; private_env gives each its own libio environment (stdio redirection). 0 or -1 (none
 * started).
 */
int net_tcp_server(const char *name, uint16_t port, int backlog, rtems_task_priority prio, bool private_env,
    unsigned tasks, void (*serve)(int s));

/* Telnet server running rtems_shell_main_loop() per session. 0 or -1. */
int net_telnet_start(uint16_t port, int sessions);

/*
 * Command port: NET_CMD_CLIENTS clients at a time (a screen's settings link and a script); each line is split like
 * the shell does and run with rtems_shell_execute_cmd(), stdout/stderr going to the socket, followed by
 * ".rc <exit code>". "quit" closes the connection. 0 or -1.
 */
#define NET_CMD_CLIENTS	2
int net_cmd_start(uint16_t port);

/*
 * Wave port (ui/wave_proto.h): one client at a time; per request the frame function writes a frame (header and
 * samples) of at most max bytes into out and returns its size, or less than a header to close the link.
 */
typedef size_t (*net_wave_fn)(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max);
int net_wave_start(uint16_t port, net_wave_fn fn);
/*
 * Panel port (docs/20 §7): the front panel's messages as text lines for a display host, one client at a time.
 *   <- LCPANEL 1 <model> <version>   once the panel answers, again after a "restart" and when the model changes
 *                                    ("id" ran after the panel came up); model lc584, 937x, 9304 or unknown (the
 *                                    key map to use), version the 68HC05's, hex
 *   <- B <code> <1|0>                button code (scan line * 8 + data line, decimal), pressed / released
 *   <- K <knob> <delta>              knob 0..19, signed steps, + = clockwise
 *   <- H <ver>, A <code>             the panel's heartbeat and alive messages, hex
 *   <- U <hex> [<hex>]               a message the parser does not know
 *   <- W <text>                      not ready (no bus, no panel, the scope screen reads it) or an error, for logs
 *   -> restart                       panel reset and init, then a new LCPANEL line
 * The application owns the panel. hello() starts it and fills the LCPANEL line, or returns -errno: -ENXIO (no bus
 * yet) or -EBUSY (panel in use) are tried again every 500 ms, others every 5 s. poll() reads one message: 0, 1 when
 * the watchdog restarted the panel, or -errno. rehello() fills a new LCPANEL line and returns true if the model is no
 * longer the one of the last line; it leaves the panel alone.
 */
#define NET_PANEL_PORT		5002
struct fp_event;
struct net_panel_ops {
	int (*hello)(char *line, size_t n);
	int (*poll)(struct fp_event *ev);
	bool (*rehello)(char *line, size_t n);
};
int net_panel_start(uint16_t port, const struct net_panel_ops *ops);

/* Shell command `iperf3 [port]`: starts an iperf3 server task (iperfd.c, iperf 3.14 in net/iperf3/). */
int net_iperf3_cmd(int argc, char **argv);

#endif
