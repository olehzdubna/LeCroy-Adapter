# 17 — Firmware plan for the BBB GPMC adapter: RTEMS

Status 2026-11-13: phase 0 started. **RTEMS 7 `hello` boots on a bare BBB from µSD** (UART0 console).

- **Toolchain:** RSB `upgrade/2026-11` (upstream main + local host patches) → `/work/RTEMS/dest-2026-11`.
  Build it with miniconda removed from `PATH`, because GDB needs the system `python3-config`.
- **RTEMS:** worktree `/work/RTEMS/rtems-main`, branch `upgrade/2026-11`, configured with
  `sw/rtems/config.ini`. It has a local fix in `bsps/shared/freebsd/sys/arm/ti/ti_pinmux.c` for the
  3-cell `pinctrl-single,pins` entries of current DTBs; without it, startup takes an alignment abort.
- **libbsd:** `7-freebsd-14`, built and installed.
- **U-Boot:** v2025.10 `am335x_evm`, built with `arm-rtems7-gcc`. Config is `sw/rtems/u-boot-am335x.config`,
  with legacy images enabled and watchdog autostart off.
- **SD image:** `sw/rtems/mk-sdimage.sh` builds it, booting through `sw/rtems/boot.cmd`.
- **libbsd on the bare BBB works (2026-11-13), `media01` test:**
  - **What works:**
    - cpsw0 (100 Mbit/s, DHCP lease, ping);
    - µSD as `mmcsd0` (24 MHz, 4-bit);
    - USB host/OTG;
    - the FTP server and the shell.
  - **Device tree:** libbsd's FreeBSD 14 TI drivers need the board DTB built by `sw/rtems/mk-dtb.sh` from
    `sw/rtems/dts/am335x-boneblack-lc.dts`. That DTS is the FreeBSD stable/14 (Linux 5.19) tree plus three
    changes:
    - `simple-bus` added to the `simple-pm-bus` interconnects;
    - the legacy `ti,cpsw` + MDIO nodes enabled instead of `ti,cpsw-switch`;
    - the PHY handle set.
  - **Local libbsd fixes:**
    - `clk_bus.c` and `clk_fixed.c` added; they were missing from the BBB import;
    - the musb clock name updated;
    - DPLLs accept the 5-cell `reg`. Without this, every DPLL reported its reference clock: PER read
      24 MHz, `mmc_clk` 2.4 MHz, and the SD card select (CMD7) failed.
  - **Media:** since 2025-08, mmcsd does not use the media server unless the application calls
    `rtems_mmcsd_use_media_server()`.
  - **USB mass storage:** it automounts under `/media`. It needed two fixes:
    - **BSP:** the NOCACHE sections are mapped as Normal non-cacheable memory, not Device memory, because
      unaligned `memcpy` into DMA buffers aborted.
    - **libbsd:** the Beagle BSP was missing from `rtems-bsd-cache.h`, so `bus_dmamap_sync` did no cache
      maintenance at all. It now uses a 64-byte line, plus a `dsb` for no-cache maps.
  - **Local commits:**
    - RTEMS `upgrade/2026-11`: 5132d36ad8 (pinmux), f9e836edd2 (MMU); patches in `sw/rtems/patches/rtems/`.
    - libbsd `bbb-fixes`: da496561, cc5017d4, ff9199fb, a1504bec, 318edb78, and for the USB link (§4.7)
      627c2450, 8e8a0332, 4e888f6a, 7947e298. All nine are in `sw/rtems/patches/libbsd/`, with the base commit
      and how to apply them.
    - All are candidates to send upstream.
- **HDMI output works (phase 1, 2026-11-13):** `sw/app/hdmitest` shows the test pattern at 1280×720@60.
  The pixel clock is exactly 74.25 MHz, the TDA19988 reports 0x0301, and the EDID reads correctly; the test
  sink was a MacroSilicon HDMI capture device. The code is ours, in `sw/board/`:
  - `prcm.c`: display PLL;
  - `i2c0.c`: polled I2C0;
  - `tda19988.c` and `display.c`: LCDC raster in RGB565, after the FreeBSD drivers.
  
  It does not depend on libbsd. Build with `make` / `make images` in `sw/`.
  - Verified on the screen: colours and corners correct.
  - All five modes work: 1280×720, 1024×768, 800×600 and 640×480 at 60 Hz, and 1280×1024@60 at a
    108 MHz pixel clock.
  - The ramp banding is RGB565 quantisation: 32 steps for red and blue, 64 for green.
- **Adapter groundwork (phase 2, 2026-11-13):** code layout in `sw/README.md`.
  - **Portable code**, tested on the host: 359 checks against a simulated 9304 main board and a
    scripted panel (`make test`).
    - `bus/`: PAGE/CTRL/BA0F, BERR, serial engine, trace.
    - `model/`: 93xx `_CCPU` search, identification, memory sizing; LC584 signature.
    - `panel/`: 68HC05 protocol.
  - **Board code**, built but not run (no adapter yet):
    - GPMC CS0/CS5 per docs/12 §3.1;
    - MMU map;
    - McSPI0 panel link with CK4M.
  - **Bring-up shell:** `sw/app/adaptertest` runs the docs/16 §4 list.
- **Network command and control (2026-11-13, built, not yet run):** `adaptertest` brings up libbsd + DHCP,
  telnet port 23 (telnetd vendored from rtems-net-services ddf1eec, which RTEMS 6+ no longer ships in cpukit)
  and the script port 5000 (one command per line, `.rc <n>`; client `tools/bbbcmd.py`). Adapter commands are
  serialized by one lock (`about`, the versions and state for the scope screen, does without it: docs/26 §3). The DTB `am335x-boneblack-adapter.dts` disables eMMC and the P9_41 clkout2 hog.
  - **Finding:** the GPMC time-out must stay off with the 8 µs adapter timeout; see the note in
    docs/12 §3.1. This replaces the Linux software stack of docs/07 §6.2 and
docs/14 §5 ("one Linux image"). The layer split in docs/14 §5 still holds.
Hardware: BBB rev C board (rev D next), docs/12. First target: the 9304, per docs/16 §4.

## 1. Why RTEMS, and what changes against the Linux plan

| Topic | Linux plan (07 §6.2) | RTEMS |
|---|---|---|
| Bus access | UIO / spidev from user space, kernel in between | CS0/CS5 windows mapped directly into one address space; a bus access is one load or store |
| Bus error | GPMC timeout → external abort → SIGBUS, hard to recover | Our own data-abort handler recognises the GPMC window and returns "no DSACK", the same idea as the LC584 monitor's `exc_catch` |
| `_ITMB` / `_INT4` | gpio-cdev, latency in the ms range | GPIO bank IRQ → semaphore, latency in the µs range |
| Boot to screen | 20–40 s | U-Boot plus about 1 s |
| 32-bit future | Debian and FreeBSD are dropping armv7 | Still a supported ARMv7 target |
| Display | DRM/tilcdc ready to use | **Our own driver** (§4.4): the RTEMS framebuffer port from 2019 never reached upstream |
| GUI | Qt / LVGL | LVGL (plain C, framebuffer only) |
| Network, USB, SD | Kernel | rtems-libbsd, all upstream for the BBB (§2) |

The original scopes also ran a single-image RTOS-style program on a 68k or PowerPC CPU, so the structure
maps well.

## 2. What the local RTEMS tree gives us (checked in /work/RTEMS)

- **Toolchain:** RTEMS 7 (main, 2026-06) with `arm-rtems7-gcc` 15.2 in `/work/RTEMS/dest`. The tree is
  configured for `arm/ti-r5f` (BeagleY-AI). The BBB build gets its **own config file and build directory**, so the
  R5F work is untouched.
- **BSP `arm/beagleboneblack`** (bsps/arm/beagle) provides:
  - console (UART0), clock, IRQ (INTC), GPIO with IRQs, I2C, McSPI, PWMSS/eHRPWM, QEP and RTC;
  - the device tree copied from U-Boot.
  
  There is **no GPMC driver**, and it is not needed: it is about 20 register writes.
- **Things to change in the BSP configuration:**
  - **ABI:** the default is `-mcpu=cortex-a8`, which selects the soft-float ARM multilib. Set
    `ABI_FLAGS = -march=armv7-a -mthumb -mfpu=neon -mfloat-abi=hard` to get the existing
    `thumb/armv7-a+simd/hard` multilib. This matters for waveform math and measurements.
  - **MMU table:** the default maps only 0x4000_0000–0x4FFF_FFFF as device memory. We add:
    - **GPMC config** at 0x5000_0000;
    - the **CS0 / CS5 windows** (§3).
    
    `beagle_setup_mmu_and_cache()` is weak, so the board code overrides it without patching RTEMS.
  - **RAM:** the linkcmds use 256 MB, with a 16 MB NOCACHE region at the top. The BBB has 512 MB, so a
    project linkcmds extends RAM for waveform buffers. NOCACHE holds the framebuffers and the EDMA
    targets.
- **rtems-libbsd**: branch `7-freebsd-14` for RTEMS 7, which the RSB `7/rtems-libbsd` set builds. It is not
  built locally yet. Its beagle section of `nexus-devices.h` has:
  - `cpsw` Ethernet + `ukphy`;
  - `sdhci_ti` + `mmcsd` (µSD);
  - `musbotg` + USB mass storage (a USB stick replaces the floppy).
  
  These drivers come up from the device tree. On the FreeBSD 14 base they use the new TI clock framework
  (`ti_prcm`, `ti_clkctrl`, `ti_dpll`, …), so the DTB must be the modern am33xx one that matches libbsd's
  bundled FreeBSD 14 device-tree sources, not an old U-Boot DTB.

### 2.1 Upstream since the local tree (checked 2026-11-13)

The local tree is 9 commits of our own (ti-r5f only, nothing in beagle) on top of upstream from
2025-12-18. Upstream `main` is **949 commits** ahead. Releases 6.2 (2025-12-04) and 6.3 (2026-10-31) are
tagged. What matters for the BBB:

| Change | Date | Effect for us |
|---|---|---|
| **GCC build-key check** (`GCC_BUILD_KEY_POLICY`); required key 2026.06.12 | 2026-03 / 06 | Our `arm-rtems7-gcc` (RSB efde4af, Newlib 038afec) has **no key**, so `waf configure` warns. Newlib was bumped for a bitset/POSIX update → **rebuild the arm toolchain from RSB `main`** (GCC 15.2 + Newlib head, binutils 2.47, GDB 17.2) |
| beagle: GPIO rework + **ADC** driver, MUXMODE 7 for all GPIOs | 2026-10-31 | Pinmux helpers for our GPIOs (BUSEN, IRQs, handshake) |
| beagle: **GPIO output-clear bug fixed** (CLEARDATAOUT was read-modify-written, clearing every set pin in the bank) | 2026-09-30 | Would have hit BUSEN and CPFP_N on the old tree |
| New generic **GPIO device-node/ioctl API** (`dev/gpio`) | 2026-10-16 | Optional; the board code can keep direct register access |
| beagle: **DCAN** board support + generic DCAN driver | 2026-11-12 | Not needed |
| beagle relicensed to BSD-2 | 2026-08-31 | — |
| **FatFs R0.16** imported as a second FAT file system next to dosfs; dosfs write-failure fix | 2026-06 / 08 | µSD / USB-stick storage; libbsd's mmcsd still sits underneath |
| libdebugger fixes (≥ 32 threads, TCB info) | 2026-07 | GDB over TCP stays an option |
| Shell: `prio` command, `getenv -a`, pwd fixes | 2026-05..11 | Debug convenience |
| rtems-fdt API fixes and tests; `bsp_interrupt_vector_modify()`; ARM `_CPU_Spin_wait()`; score wait-state rework | 2026-05..11 | Background |
| libi2c and CAN drivers moved from cpukit to `bsps/shared`; legacy libnetworking references removed | 2026-07 / 09 | Use libbsd for the network; `include` paths may move |

**Plan:**
1. Rebuild the toolchain with RSB `main`.
2. Build the BBB BSP from upstream `main` in its own worktree, so the `feat/ti-r5f-*` branches are not
   rebased now.
3. Build libbsd `7-freebsd-14` against it.

## 3. Memory map and board layer

| Address | Size | What | MMU |
|---|---|---|---|
| 0x0000_0000 | 16 MB | left unmapped, so NULL pointers fault | — |
| 0x0100_0000 | 16 MB | **GPMC CS0**: backplane window (128 KB used, BA16..1) | Device |
| 0x0200_0000 | 16 MB | **GPMC CS5**: PAGE/CTRL write, STATUS read (RS = A16 → +0x20000) | Device |
| 0x4400_0000.. | | L4 peripherals | Device (BSP) |
| 0x5000_0000 | 16 MB | GPMC registers | Device |
| 0x8000_0000 | 512 MB | DDR3; top 16 MB NOCACHE | normal / uncached |

ARMv7 Device memory keeps the order of accesses to one device and does not merge them. That is the property
docs/12 §4.1 relies on, since serial bits are written to CTRL interleaved with CS0 cycles. A `dsb` is needed
before reading STATUS.BERR after a write, because Device writes can be posted.

**Board init sequence**, run before any task starts:
1. pinmux per docs/12 §5;
2. GPMC CS0/CS5 timing per docs/12 §3.1;
3. CTRL = safe (BERR_CLR_N 0 → 1), PAGE = 0, both while BUSEN = 0;
4. BCK running, BUSEN = 1;
5. release `_RESET` (CTRL bit 6).

The board init also:
- starts CK4M on eHRPWM1A;
- arms the AM335x WDT1 watchdog;
- sets up the data-abort hook for the GPMC window.

## 4. Software structure

```
 tasks:   fp_link (prio high)   acq (high)   ui (mid)   remote/net (mid-low)   shell (low)
            │                     │            │           │                     │
 core:    panel events ──► instrument state + command tree (SCPI-style) ◄────────┘
            │                     │
 model:   key/knob maps     m93xx driver | lc584 driver   (selected by probe at boot)
 bus:     fp SPI0+GPIO      bus_rd/wr 8/16, PAGE cache, probe+BERR, serial frames, poll, block read, trace
 board:   pinmux, GPMC timing, CTRL shadow, BUSEN, abort hook, IRQ → semaphores, LCDC/TDA19988, EEPROM/RTC
 RTEMS 7 + libbsd (cpsw, sdhci, usb)        BSP arm/beagleboneblack (hard-float)
```

### 4.1 Bus layer (shared by every model)
- `bus_rd8/16`, `bus_wr8/16`:
  - take a full 68k address and write PAGE only when BA31..17 changes;
  - handle the even/odd byte lane, setting BA0F as docs/12 §3 and docs/14 §4 describe.
- `bus_probe()`: reads or writes and reports DSACK vs BERR. Needed for the 93xx probe sequence and for
  model detection (firmware service 0x180 behaviour).
- Bit-serial engine (docs/12 §4.1):
  - frames of 8, 16, 24, 32, 40 or 80 bits, MSB- or LSB-first;
  - write-then-strobe, strobe-then-read, and exchange.
- `bus_poll(addr, mask, value, timeout)` and `bus_block_read16()` for waveform readout. The first version
  was a CPU loop; the LC584's samples come by an EDMA memory-to-memory transfer from CS0 since 2026-12-30, a 128 KB page
  at a time (docs/12 §11.40).
  Speed is bounded by `_DSACK`: at about 0.3–0.5 µs per word, that is 4–6 MB/s, so a full 2 M-point
  LC584 channel takes about 1 s. Read out only the displayed span, as the original firmware did.
- **One bus mutex** with priority inheritance. The panel control bits (FPRT, RESET, SLED) and the LED are in
  CTRL, so the panel task takes it too.
- **Trace ring:** every access logged as (time, address, size, R/W, data, BERR). It can be dumped over
  telnet or UART and compared with golden traces of the original firmware: the LC584 9.3.0 run under
  the monitor, and the docs/08 emulator track.

### 4.2 Model layer
One interface:
- `identify`, `init`, `calibrate`, `set_channel`, `set_timebase`, `set_trigger`;
- `arm`, `wait_done`, `readout`, `status`.

There are two implementations, per docs/14 §5:
- **m93xx:** the 9304 first, then the 9374 and 9314. Register map from docs/14 and docs/15.
- **lc584:** docs/01–05.

Detection at boot, using bus probes:
- status 0x0140_4000 `& 0xF0` = 0xC0 → 930x (docs/16 §3.1);
- otherwise, MTC428 signature 0x96 together with the Ser_SDRPJ DIP switch → LC584.

The calibration data stays on the acquisition board's EEPROM. Re-measured values live in RAM, as in the
original.

### 4.3 Front-panel task
SPI0 (mode 3, ≤ 2 MHz) plus the FPCP_N/CPFP_N handshake on GPIO, as in docs/16 §2:
- send `81 5A 0D`, then poll every 30 ms;
- watch for the `5F 0C` heartbeat (resend init if it is lost) and the `5E 07` alive message;
- decode button and knob codes through a per-model matrix-position table.

Events go to a message queue. Mapping from an event to an action is a table, so the 9300-5 panel and the
LC584 panel differ only in data.

### 4.4 Display
- **Hardware path:** LCDC raster DMA from a NOCACHE framebuffer, the pixel clock from the display PLL,
  and the **TDA19988** HDMI framer set up over I2C0. The TDA setup is about 200 lines, ported from the BSD-licensed
  FreeBSD `tda19988.c` or from Linux `tda998x` as a reference.
- **Start at 800×600 or 1024×768, RGB565, double-buffered** (1.5 MB per buffer). The LCDC tops out near
  1280×1024@60.
- **LVGL** draws the menus, soft keys and readouts. Traces go to their own canvas: min/max decimation per
  pixel column and an optional persistence layer, kept outside LVGL's widget tree for speed.
- **Risk:** this is the one large driver we write ourselves. It can be brought up on a **bare BBB with no
  adapter** before the board exists.

### 4.5 Instrument core and remote control
All settings live in one instrument-state structure, changed only through a **command tree** in the
LeCroy remote-command style (`C1:VDIV`, `TDIV`, `TRMD`, `ARM`, `WF?`…). The panel, the UI and the network all
call the same commands. As a result:
- remote test automation comes for free;
- regressions can be scripted from the host, much as `mon.py` drives the LC584 today.

Network, via libbsd:
- SCPI over TCP (port 5025);
- telnet shell;
- FTP or TFTP for screenshots, waveforms and settings;
- a raw TCP/UDP waveform stream to the J721E (multi-model-target).
- Option: LeCroy VICP (port 1861) for old LeCroy PC software.

### 4.6 Storage and housekeeping
- **µSD (FAT):** boot files, `lecroy.cfg` (forced model, display mode), saved setups, screenshots and
  waveforms. The 24LC256 cape EEPROM keeps a copy of the last setup.
- **DS3231 on I2C2:** wall clock, read into RTEMS time at boot (docs/26 §4).
- **Shell commands:** RTEMS shell plus the LC584 monitor command set (`rb/rh/rw`, `wb/wh/ww`, `probe`,
  `ser`, `page`, `ctrl`, `trace`, `fp`). The docs/16 §4 test list then runs as typed commands or as
  host-side scripts.

### 4.7 USB link to the J721E host (2026-12-18, works)
The J721E end of multi-model-target is a BeagleBone AI-64, linked to the adapter by USB. The BBB's mini-B
port (USB0) is the device and the AI-64 is the host.

- **What runs on the link:**
  - The BBB is a USB CDC Ethernet (ECM) device, `ue0`, at 10.58.4.2/24 (`NET_USB_*` in `sw/net/net.h`).
  - The AI-64's `cdc_ether` driver makes it `usb0` (renamed `enu1u1` by systemd on the Yocto image), at
    10.58.4.1/24.
  - Telnet, the command port 5000 and FTP all answer on 10.58.4.2 (tested from the AI-64).
- **Enumeration:**
  - It shows up as `16c0:27e1` "USB Ethernet Adapter", at high speed.
  - Endpoints: interrupt IN 0x88 with 8-byte packets, bulk OUT 0x02 and bulk IN 0x82 with 512-byte packets.
- **Firmware (`sw/net/net.c`):**
  - It selects the CDC Ethernet device template (`_bsd_usb_template = 1`) before `rtems_bsd_initialize()`.
    Under RTEMS this global takes the place of FreeBSD's `hw.usb.template` sysctl, which isn't there.
  - The `USBL` task watches `ue0`. cdce attaches when the host sets the configuration and detaches when the
    host drops it, so the task gives `ue0` its address again each time. Re-authorizing the device on the
    host showed this.
  - dhcpcd leaves `ue0` alone (`--denyinterfaces`).
  - `app/adaptertest/init.c` links the template SYSINIT and the cdce driver.
- **libbsd (`bbb-fixes` 627c2450, 8e8a0332, 4e888f6a, 7947e298; patches 0006–0009 in `sw/rtems/patches/libbsd/`):**
  - **Device templates:** FreeBSD's `sys/dev/usb/template/` is imported from FreeBSD 5982521fe3dd as module
    `dev_usb_template`; it was missing from libbsd.
  - **Fix 1, notification length (`if_cdce.c`):** each notification went out as
    `sizeof(struct usb_cdc_notification)`, 24 bytes. Only the first 8 bytes are the notification; the other
    16 were leftover stack.
    - Linux reads the 8-byte interrupt endpoint one packet at a time and took each leftover piece for a new
      notification: "CDC: unexpected notification fe!".
    - A zero piece reads as "disconnected", so carrier came up and dropped at once.
    - The fix sends 8 bytes (connection) and 16 bytes (speed change), from a zeroed buffer.
  - **Fix 2, link state (`if_cdce.c`):** cdce sets `IFCAP_LINKSTATE`, but only host mode sets the link
    state, from the device's notifications.
    - In device mode `ue0` stayed "no carrier", and FreeBSD ignores routes through an interface whose link is
      down. Every IP packet out of `ue0` counted as "output packets discarded due to no route"; only ARP
      replies, which skip routing, got out.
    - Device mode now sets the link up in `cdce_init` and down in `cdce_stop`.
  - **Fix 3, receive restart (`if_cdce.c`, 2026-12-20):** in device mode the bulk receive was not submitted
    again after an error (see "Gotcha, AI-64 reboot" below for what that did and when).
  - FreeBSD stable/14 has the same code for all three bugs, so all three fixes are upstream candidates.
- **AI-64:**
  - `/etc/systemd/network/50-lc-adapter.network` matches the template's fixed host-side MAC (from
    `usb_template_cdce.c`) and sets `Address=10.58.4.1/24`. Matching on the MAC makes the interface name
    irrelevant.
  - udev loads `cdc_ether` by itself.
  - First on TI's Processor SDK 9.01 image (kernel 6.1), which lacks the RNDIS host driver and has a broken
    D-Bus (`networkctl reload` fails; use `systemctl restart systemd-networkd`).
  - Since 2026-12-18 on our own Yocto image, `sw/ai64/` (TI SDK 11.02, `beaglebone-ai64`, kernel 6.12.43-ti):
    it carries the network file, `cdc_ether` and `rndis_host`, dnsmasq for the BBB's USB boot, iperf3 and
    tcpdump. Its boot partition must hold the kernel's device tree (`dtb/ti/k3-j721e-beagleboneai64.dtb`):
    U-Boot boots GRUB over EFI, and without the file it hands the kernel U-Boot's own control tree, without
    GPU, video codecs, DSI or PWM.
  - Since 2026-12-20 the Edge AI image (`lc-ai64-edgeai-image`, `sw/ai64/README.md`): U-Boot boots the kernel
    itself from `extlinux/extlinux.conf`, no GRUB, with the device tree carrying TI's vision apps memory map
    for the DSP and R5F firmware. The link and the BBB's USB-boot fallback work the same on it.
- **Measured:**
  - Ping round trip: 0.13 ms average from the AI-64, 0.63 ms from the BBB; no loss either way.
  - FTP from the µSD card: 2.8 MB/s over USB against 3.2 MB/s over cpsw0 (100 Mbit/s). Both are probably
    limited by the card.
  - **iperf3** (2026-12-18; server `iperf3` on the BBB, `sw/net/iperfd.c`; client iperf 3.14 on the AI-64; one
    TCP stream, 10 s; the server sends iperf's repeating payload, as RTEMS has no `/dev/urandom`):

    | Direction | Throughput | BBB CPU |
    |---|---|---|
    | AI-64 → BBB (USB OUT) | 82.2 Mbit/s (10.3 MB/s), 0 retransmits | `usb` thread 70 %, interrupts 10 %, iperf 5 %, idle 15 % |
    | BBB → AI-64 (USB IN) | 164 Mbit/s (20.5 MB/s) | interrupts 38 %, `usb` thread 39 %, iperf 14 %, idle 7 % |

    Both directions are CPU-bound on the BBB, not by USB 2.0: FreeBSD's `musb_otg` moves every byte through the
    endpoint FIFOs by PIO, without the CPPI 4.1 DMA. Receiving costs about twice as much as sending. DMA is the
    way to more, if the waveform stream ever needs it.

    From the Yocto image (iperf 3.18 client): 83.1 Mbit/s to the BBB, 166 Mbit/s back, the same.
- **Gotcha, BBB reboot:** a warm reboot of the BBB with the cable on the powered host can end in the AM335x
  ROM's USB boot (`0451:6141` "AM335x USB", RNDIS, full speed, 3.3 s after the reset) instead of the µSD. That
  happened on 4 of the 6 deploys done that way on 2026-12-18; the other 2 booted normally. So the µSD boot
  after a warm reset fails at times, and the waiting host only makes it visible. Why is open, but the
  cable can stay in: since the dnsmasq fix below (2026-12-18) the boot recovers over USB, some 10 s later.
  - Two failure modes, seen with the AI-64's Yocto image (rndis_host, dnsmasq) watching:
    - **ROM:** the ROM gives up on eMMC and µSD at once and is on USB 3.3 s after the reset.
    - **Hang:** the boot gets past the ROM (the early high-speed device appears 2.2 s after the reset, as on
      every good boot), then stops before RTEMS's USB stack. Watchdog 1 resets the BBB about 4 minutes later
      (`resetcause`: "watchdog 1").
  - The AM335x global cold software reset (`reboot`, default since firmware 1218-2004; `reboot warm` is the
    old one) doesn't help: of 5 cold reboots on 2026-12-18, 2 were clean, 2 started in the ROM mode and 1
    hung. The card runs at 3.3 V, 24 MHz, 4 bits, so no 1.8 V signalling is left behind.
  - **USB fallback:** the AI-64 serves the BBB's `u-boot-spl.bin` (MLO minus its 520-byte header) and
    `u-boot.img` from `/srv/tftp/bbb`. Once the whole chain ran (ROM → SPL over USB → U-Boot over USB →
    rtems.img from the µSD); U-Boot reads the card even right after the ROM failed on it. Once the SPL got
    its address but never asked for `u-boot.img`, and the watchdog ended it; once the ROM got its BOOTP
    answer but no TFTP followed, and it went on to boot from the µSD itself.
  - **2 s wait after the flush, before the reset** (firmware 1218-2031): 1 failure in 5 cold reboots, against
    7 in 14 without it. In that failure the ROM failed on the card again after the watchdog reset, and
    U-Boot, once loaded over USB, read the card fine. The two series below ran with the wait too:
    8 of 25 failed with it, so it doesn't cure it. It stays, at 2 s per reboot.
  - **Without the Ethernet cable** (10 cold reboots sent over the USB link, BBB console logged): 5 of 10
    had the ROM fail on the µSD on its first pass. Each time it sent XMODEM `C` on UART0 for 3 s, then
    went to USB. So the LAN plays no part, and neither the SPL nor U-Boot ever used the Ethernet port.
    A power-on with the button was clean.
  - **The fallback failures were the AI-64's.** Every TFTP request in them got ICMP "udp port 69
    unreachable": with `bind-dynamic`, dnsmasq opens a TFTP socket per interface address and missed
    the RNDIS interfaces, which come and go within a second. When the ROM's TFTP fails, the ROM runs its
    boot list again, and the µSD then works, 13 s after the reset. When the SPL's fails, it prints
    "SPL: failed to boot from all boot devices" and hangs until watchdog 1 resets the BBB, about
    4 minutes later. U-Boot itself doesn't start the watchdog ("WDT: Not starting"). Fix:
    `lc-usbboot.conf` without `bind-dynamic`, so dnsmasq listens on 0.0.0.0, with `interface=enu*`.
  - When the USB chain worked (4 times), the SPL loaded `u-boot.img` at 2.2 MiB/s, and U-Boot
    loaded rtems.img from the µSD. The whole boot took 20–25 s, against 12 s from the µSD.
  - **With the dnsmasq fix**, 10 more cold reboots without the cable: the ROM failed on the µSD in 2,
    and both recovered over USB in 21–23 s. No watchdog resets. Why the ROM fails on the card after a
    software reset but not after a power-on is still open. The fallback hides it at about 10 s per
    failed boot. The AI-64's `/srv/tftp/bbb` files are still copied by hand (MLO minus its 520-byte
    header, and `u-boot.img`, from the same U-Boot build as the card).
- **Gotcha, AI-64 reboot (fixed 2026-12-20, firmware 1220-1148):** when the AI-64 rebooted with the BBB
  running, the BBB enumerated again and `ue0` kept its address, but it received nothing: its input counter
  stayed at 0 and the AI-64's ARP requests went unanswered. The AI-64 sent 2 frames, then its transmit
  queue stalled. Replugging the cable brought the link back. After a BBB reboot it happened about every
  second time (2 of 4).
  - **Cause:** when Linux `cdc_ether` binds, it selects the data interface's alternate setting
    (SET_INTERFACE). On the device side, FreeBSD's `usb_reset_iface_endpoints()` then resets the interface's
    endpoints, and the transfers running on them end with `USB_ERR_STALLED`. `if_cdce` submitted its bulk
    write and interrupt transfers again in device mode, but the bulk receive only in host mode. So if
    `ue0` was up, its receive running, before the host's driver bound, the BBB never received again, and
    the host's first two frames sat in the double-buffered OUT FIFO. After an AI-64 boot `cdc_ether`
    binds about 10 s after enumeration, so that case always failed; after a BBB reboot it binds about
    120 ms after enumeration, a race with the BBB bringing `ue0` up.
  - **Fix:** libbsd 7947e298 (patch 0009) submits the receive again after such an error in device mode.
    Deployed over the USB link from the AI-64; then 7 BBB boots (4 of them through the USB-boot fallback)
    and an AI-64 reboot with the BBB running all had the link up.

## 5. Boot and development loop

```
AM335x ROM ─► µSD: MLO ─► u-boot.img ─► (dev) tftp lc.img + dtb ─► bootm
                                         (field) fatload lc.img from µSD
```

- **eMMC:** stays disabled, because gpmc_ad0..7 are its data lines (docs/12 §5). Boot always from µSD: erase
  the eMMC once, so the ROM falls through to µSD. A BBB with eMMC ran on rev D without interference; the loader
  leaves a 400 kHz card clock running (docs/12 §11.13).
- **Device tree:** our own `am335x-boneblack-lc.dts`:
  - eMMC (mmc2) disabled, McASP off, GPMC pins left to the board code;
  - HDMI I2C and cpsw kept.
  
  libbsd only probes what is enabled there.
- **Image:** `arm-rtems7-objcopy` → `mkimage -A arm -O rtems -T kernel -C gzip`. Load address
  0x8000_0000.
- **Debug:**
  - UART0 on the BBB J1 header carries the console and the shell;
  - telnet once the network is up;
  - GDB through the BBB JTAG pads (CTI-20, not fitted) or through RTEMS libdebugger over TCP [verify on
    am335x].
- **Host build:** the bus, model, panel-protocol and command-tree code is plain C11 with no RTEMS calls. It
  builds natively against a **mock bus** that replays recorded traces, so unit tests run on the PC before
  the hardware exists. Only the board and display code are RTEMS-only.
- **Build system:** a plain Makefile using the BSP's `pkg-config` file, as in the BeagleY-AI R5F app.

## 6. Repository layout (proposed)

```
sw/
  rtems/      config.ini (beagleboneblack, hard-float), linkcmds.lc (512 MB), dts/, build notes
  board/      pinmux.c gpmc.c ctrl.c abort.c irq.c lcdc.c tda19988.c i2c_dev.c
  bus/        bus.c serial.c trace.c                          (portable)
  model/      model.h m93xx/ lc584/                           (portable)
  panel/      fp_link.c maps_9300_5.c maps_lc584.c            (portable protocol, SPI glue in board/)
  core/       state.c cmdtree.c scpi.c                        (portable)
  ui/         lvgl/ (submodule) screen.c traces.c menus.c
  app/        init.c (confdefs), tasks, shell commands
  host/       mock_bus.c, tests, trace replay
tools/        existing: lc584_test, fp_capture; later a scope-side mon.py over telnet/SCPI
```

## 7. Phases

| # | Needs | Work | Done when |
|---|---|---|---|
| 0 | bare BBB | RSB toolchain rebuild, BSP build from upstream main (hard-float, own config), libbsd `7-freebsd-14` build, image on µSD + TFTP, shell, cpsw network | `hello` + telnet shell on a plain BBB |
| 1 | bare BBB | LCDC + TDA19988 + LVGL test screen; DS3231/EEPROM on I2C2 if a cape is at hand | test pattern on the HDMI monitor |
| 2 | PC only | portable bus/model/panel/cmdtree skeleton, mock bus, host tests; 93xx probe sequence as code | host tests pass |
| 3 | adapter + 9304 | board init, GPMC timing with LA check (docs/12 §3.1), docs/16 §4 steps 1–3: BCK/reset, probe sequence, buffer-memory sizing | expected probe answers, wrap point = memory option |
| 4 | adapter + 9304 | front panel (docs/16 §4 step 4), key/knob table, settle the code formula | every key and knob decoded |
| 5 | 9304 | m93xx acquisition: front end, timebase, trigger, arm, readout of one channel → trace on screen | live trace |
| 6 | 9304 | 4 channels, auto-cal, setups, SCPI, screenshots | usable scope |
| 7 | LC584 | lc584 driver: bit-serial engine, MCG/MTB/MST/MTC chain, EEPROM cal (docs/01–05) | LC584 live trace |
| 8 | all | 9374/9314 variants, J721E stream, math/measurements | — |

Phases 0–2 can run now, without the adapter.

## 8. Open decisions

1. **RTEMS 7 (main) or the 6.3 release** (2026-10-31, libbsd `6-freebsd-14`). Recommended: 7 (main) with
   libbsd `7-freebsd-14`, which is where the beagle GPIO/ADC fixes land. The toolchain needs a rebuild
   either way (§2.1). Pin the RTEMS, libbsd and RSB commits in `sw/rtems/`.
2. **Display panel resolution** (CRT replacement, docs/07 §9). It decides the LCDC timing and the UI layout.
   Start with 800×600 on any HDMI monitor.
3. **UI style:** a faithful copy of the LeCroy soft-key menus, or a new layout. The command tree is the same
   either way.
