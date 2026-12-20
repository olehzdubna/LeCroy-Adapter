/*
 * iperf_config.h for RTEMS 7 + libbsd on the BBB, written by hand in place of the configure output
 * (iperf_config.h.in of iperf 3.14). Only what the RTEMS headers really have is defined; everything
 * Linux-specific (affinity, TCP_INFO, congestion control, pacing, SCTP, sendfile, OpenSSL) stays off.
 */
#ifndef IPERF_CONFIG_H
#define IPERF_CONFIG_H

#define HAVE_CLOCK_GETTIME 1
/* newlib declares and builds only __getline (stdio.h: "getline - see __getline for now") */
#define HAVE_GETLINE 1
#define getline __getline
#define HAVE_INTTYPES_H 1
#define HAVE_POLL_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_SYS_ENDIAN_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define STDC_HEADERS 1

#define PACKAGE "iperf"
#define PACKAGE_BUGREPORT "https://github.com/esnet/iperf"
#define PACKAGE_NAME "iperf"
#define PACKAGE_STRING "iperf 3.14"
#define PACKAGE_TARNAME "iperf"
#define PACKAGE_URL "https://software.es.net/iperf/"
#define PACKAGE_VERSION "3.14"
#define VERSION "3.14"

#endif
