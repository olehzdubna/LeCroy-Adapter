/*
 * Network command and control (docs/17 §4.5): libbsd + DHCP, a telnet shell, a line-oriented command port.
 *
 * Every RTEMS shell command (the adapter set included) is reachable three ways:
 *   UART0 console     the bring-up shell, always there
 *   telnet, port 23   interactive RTEMS shell on a pty, several sessions
 *   TCP port 5000     scripts: one command per line, its output, then the line ".rc <n>"
 * plus binary display frames on TCP port 5001 (ui/wave_proto.h).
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
 * A TCP server task: accept, TCP_NODELAY + keepalive, log the peer, serve(s) (which closes s), next client. The
 * task is named after the first four letters of name; private_env gives it its own libio environment (stdio
 * redirection). 0 or -1.
 */
int net_tcp_server(const char *name, uint16_t port, int backlog, rtems_task_priority prio, bool private_env,
    void (*serve)(int s));

/* Telnet server running rtems_shell_main_loop() per session. 0 or -1. */
int net_telnet_start(uint16_t port, int sessions);

/*
 * Command port: one client at a time; each line is split like the shell does and run with
 * rtems_shell_execute_cmd(), stdout/stderr going to the socket, followed by ".rc <exit code>".
 * "quit" closes the connection. 0 or -1.
 */
int net_cmd_start(uint16_t port);

/*
 * Wave port (ui/wave_proto.h): one client at a time; per request the frame function writes a frame (header and
 * samples) of at most max bytes into out and returns its size, or less than a header to close the link.
 */
typedef size_t (*net_wave_fn)(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max);
int net_wave_start(uint16_t port, net_wave_fn fn);

#endif
