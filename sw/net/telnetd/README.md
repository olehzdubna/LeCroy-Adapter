# telnetd (vendored)

`telnetd.c`, `pty.c` and `include/rtems/telnetd.h` come unchanged from rtems-net-services
(https://gitlab.rtems.org/rtems/pkg/rtems-net-services, commit ddf1eec, 2026-01-26, `telnetd/`).
RTEMS 6 moved telnetd out of cpukit into that package; the RSB builds it as a separate library. Two
files are not worth a second waf build and install into the toolchain. `rtems/pty.h` is still in the
BSP headers.

Left out: `check_passwd.c`/`des.c` (DES password check). The adapter runs on a lab LAN with no login.
`rtems_shell_login_check` from cpukit can be passed in `rtems_telnetd_config_table.login_check` if one is
needed.

Licences: telnetd.c and telnetd.h are BSD-2-Clause (header in each file). pty.c carries the original
RTEMS licence text from Fernando Ruiz Casas, 2001.
