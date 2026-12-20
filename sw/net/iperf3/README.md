# iperf3 (vendored, server side)

The `.c` files and all `.h` files other than `iperf_config.h` and `version.h` come unchanged from iperf 3.14
(https://github.com/esnet/iperf, tag `3.14`, commit a0be8593, 2023-07-07, `src/`). `../iperfd.c` runs the server in
an RTEMS task: the shell command `iperf3 [port]` starts it, and it then loops like `iperf3 -s`. It is there to measure
the network links, the USB link to the J721E host in particular (docs/17 §4.7).

- **Why 3.14:**
  - It was the version on the AI-64's first image. Its Yocto image (`sw/ai64/`) has 3.18, and the two work together.
  - Its server is one task with a `select()` loop; from 3.16 on, iperf runs one thread per stream.
- **Written here:** `iperf_config.h` and `version.h`, in place of the configure output.
  - Only what RTEMS 7 + libbsd really has is switched on.
  - newlib has only `__getline`, so `iperf_config.h` maps `getline` onto it.
- **Left out:**
  - `main.c` (`iperfd.c` replaces it);
  - the `t_*.c` tests, the man pages and the test keys `private.pem`/`public.pem`.
- **Build (sw/Makefile):**
  - The iperf objects are compiled with `-Dexit=iperf3_exit`. A fatal error in iperf ends the server task, not the
    firmware.
  - The warnings of the vendored code (unused parameters, sign comparisons) are switched off for these files only.
  - libbsd never raises SIGPIPE under RTEMS, so a client that goes away only gives EPIPE.
- **Run time (`iperfd.c`):**
  - iperf keeps each stream's buffer in a temporary file, so the command first creates `/tmp` (an IMFS directory).
  - The server's reports go to `/tmp/iperf3.log`; `iperf3 log` prints it. `iperf3` alone prints the port and the count
    of runs and failures, with the first and last error.
  - RTEMS file descriptors belong to the system, not the task: `iperfd.c` closes the test's sockets after every run
    and when the task ends, or a failed run would keep the port taken.
  - The server stops after 5 failed runs in a row.
- **Not available on the BBB:**
  - OpenSSL authentication, SCTP, sendfile (`-Z`), CPU affinity, setting the congestion control;
  - `TCP_INFO`, so the client reports no retransmits or cwnd for the BBB end.
  - IPv4 only: the server binds 0.0.0.0.
  - Random payload: it comes from `/dev/urandom`, which RTEMS lacks, and iperf exits when it can't open it.
    The server always sends iperf's repeating pattern (`--repeating-payload`).

Licence: `LICENSE` from the iperf tree, a three-clause BSD licence (The Regents of the University of California, LBNL).
It also covers the bundled cJSON (MIT) and `queue.h` (BSD).
