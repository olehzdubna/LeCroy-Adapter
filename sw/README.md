# Adapter firmware (RTEMS 7, BeagleBone Black)

The plan is in [docs/17](../docs/17_rtems_software_plan.md). This directory holds the code.

## Layout

| Directory | What | Runs on |
|---|---|---|
| `bus/` | Backplane access through the rev C/D adapter. Takes care of: PAGE caching, CTRL shadow, BA0F odd-byte lane, BERR probe, bit-serial engine, block transfers, access trace | BBB and host |
| `model/` | Instrument identification. 93xx: `_CCPU` level, the 6.7.0 probe sequence, buffer-memory sizing. LC584: MTC428 signature. 9304 (`m93xx_*`) and 9374 (`m937x_*`): init, front end, vertical and trigger calibration, trigger, time base, acquisition, TDC trigger position (docs/18, docs/19) | BBB and host |
| `panel/` | 68HC05 front-panel protocol: framing, init/restart/poll, watchdog, matrix-position names | BBB and host |
| `board/` | AM335x hardware: PRCM, GPIO, GPMC adapter (pin-mux, CS0/CS5 timing, `bus_port`), MMU map, panel link (McSPI0, handshake GPIOs, CK4M), HDMI display (LCDC, TDA19988, I2C0) | BBB |
| `app/hdmitest/` | HDMI test pattern, mode switching, EDID | BBB |
| `app/adaptertest/` | The adapter's firmware (it began as the bring-up shell for the docs/16 §4 tests). `init.c`: start, commands, lock, 93xx; `board.c`: the BBB's and the adapter's own parts, update, power; `clock.c`: BCK and HBCKC; `lc584_app.c`: settings, zeros, probes; `lc584_wave.c`: traces; `lc584_bench.c`: measurements for the tools; `app.h`: what they share | BBB |
| `net/` | Network command and control: libbsd + DHCP, telnet shell (vendored rtems-net-services telnetd), script command port 5000, wave port 5001 (`net_tcp_server()` serves both), `iperf3` server for link tests (vendored iperf 3.14, `net/iperf3/`) | BBB |
| `ui/` | The scope screen and controls in portable C (RGB565 drawing, fonts, menus), the wave frame format `wave_proto.h`, a simulated scope (docs/20) | BBB, host, desktop app |
| `math/` | Waveform math for the traces A–D: a mixed-radix FFT of any length, arithmetic, averages, ERES, extrema, FFT and FFT average, functions, rescale, with chaining (docs/22) | AI-64 screen, host |
| `scopepanel/` | Qt6 desktop mock-up of the 93xx front panel and screen, live over ports 5000/5001 or on the simulator (CMake, docs/20 §4) | PC |
| `scopegui/` | The LC584's screen: Qt6, full screen on the AI-64, with `ui/` and `math/` (docs/20 §7); runs on a PC with `--sim`. The class `Scope` is in `scope.cpp` (state, keys, knobs), `adapter.cpp` (frames and commands), `traces.cpp` (math), `menus.cpp`, `setup.cpp` (UTILITIES), `demod.cpp`, `measure.cpp`, `persist.cpp`, `status.cpp`; the drawing in `lcscreen.cpp` | AI-64, PC |
| `sys/` | In-place update of the firmware, `/sd` (below) | BBB |
| `install/` | `scope.sh`: installs firmware, screen and kernel on the scope through the AI-64, runs tests there | PC |
| `host/` | Host tests against a simulated main board (`mock9304.c`, all models) and a scripted panel: `test_main.c` has the list, `test_lc584.c`, `test_93xx.c`, `test_ui.c` and the others the tests | PC |
| `rtems/` | BSP `config.ini`, U-Boot config, board DTS, image and DTB scripts, RTEMS and libbsd patches (`patches/`) | PC |
| `ai64/` | Yocto layer `meta-lc-adapter` for the BeagleBone AI-64, the USB host of the adapter: kernel USB networking, link and USB-boot network setup, dnsmasq BOOTP/TFTP, test tools (`ai64/README.md`) | AI-64 (built on a PC) |

The portable code reaches the hardware only through `struct bus_port` (`bus/bus.h`) and `struct fp_link`
(`panel/fp.h`).

## Build

```
make            # build/hdmitest.exe, build/adaptertest.exe (toolchain /work/RTEMS/dest-2026-11)
make images     # /work/RTEMS/images/bbb-<app>.img, bootable µSD images (+ DTBs from rtems/dts/)
make test       # host tests (gcc, AddressSanitizer + UBSan)
make deploy     # in-place update of the running BBB over the network, no µSD swap (below)
```

RTEMS and libbsd must carry the patches in `rtems/patches/rtems/` (pinmux, MMU) and `rtems/patches/libbsd/` (clocks,
DMA cache, USB device mode). Each folder's README has the base commit and the build commands.

### In-place update (`sys/update.h`)
`sd mount` mounts the µSD's FAT partition (the one U-Boot boots from) at `/sd` and starts an FTP server on
port 21 (root `/`, files under `sd/`), without login. Nothing touches the card at boot: a boot-time mount crashed the BBB inside the
scope (2026-11-14, cause not found yet).

```
make deploy [APP=adaptertest] [BBB=192.168.1.42] [DEPLOY_DTB=1]
```

This runs five steps:
1. `sd mount` on the BBB;
2. builds the gzip uImage (`rtems/mk-uimage.sh`);
3. uploads it with `curl -T` as `rtems.new`;
4. `update`: checks the magic, both CRCs and the size, renames `rtems.img` to `rtems.old` and installs the new
   image;
5. `reboot`: flushes the card's block cache and resets. It does not unmount: RTEMS' `unmount()` waits for every
   file user.

With `DEPLOY_DTB=1` the board DTB goes along as `am335x-boneblack.dtb.new` and is checked for the FDT magic.

If a new image does not come up, boot the old one at the U-Boot prompt (UART0, press a key during the 2 s delay):

```
load mmc 0:1 0x82000000 rtems.old; load mmc 0:1 0x88000000 am335x-boneblack.dtb; bootm 0x82000000 - 0x88000000
```

## adaptertest, first session on the 9304

Console: UART0, 115200 baud. Numbers are hex, as in the LC584 serial monitor.

```
ad init          pin-mux, GPMC, CTRL safe, BUSEN = 1 (acquisition board held in reset)
ad reset 0       release the acquisition board
t16              docs/16 §4 steps 1-3:
                 - probe sequence, each answer printed with the expected one;
                 - 9304 identification;
                 - channel 1 buffer sizing
fp init          CK4M on, panel reset, 81 5A 0D -> expect version 0c
fp watch 30      poll for 0x30 s; press keys and turn knobs in a known order (settles docs/16 §2.5)
rb/rh/wb/wh, probe, ser, id, mem, trace on|dump: single steps
bench addr [n] [r|w|b]   back-to-back block transfer, ns per access (w writes back what it read)
```

## Network command and control

`adaptertest` starts libbsd and DHCP (hostname `lc-adapter`). The lab router reserves 192.168.1.42 for cpsw0's
factory MAC (AM335x efuse, the same on every image). When the lease is bound, the console prints
`net: cpsw0 <ip> (BOUND), telnet 23, commands 5000`. The console shell comes up with or without a network.

| Way in | Use |
|---|---|
| UART0 console | always there |
| `telnet <ip>` | interactive RTEMS shell, up to 3 sessions; `exit` ends one |
| TCP 5000 | scripts: one command per line, then its output, then the line `.rc <exit code>`; `quit` closes |
| TCP 5002 | the front panel's keys and knobs as lines of text, one client (docs/20 §7) |
| TCP 5001 | display frames: a 16-byte request, a 128-byte header plus int8 samples back (`ui/wave_proto.h`, `tools/wavecat.py`, docs/20 §2) |

The adapter commands and the wave frames share one lock: they never mix bus accesses. A long command (`fp watch`)
makes the others wait; the acquisition waits (`acq`, `acqt`, frames) let the lock go while the hardware fills
and waits for the trigger. There is no login, so use it on the lab LAN only.

The same ports answer on a USB link to a J721E host (BeagleBone AI-64, docs/17 §4.7). The BBB's mini-B port is a
USB CDC Ethernet device `ue0` with the fixed address 10.58.4.2; the host's `usb0` is 10.58.4.1. The console
prints `net: ue0 10.58.4.2, USB link to 10.58.4.1` each time the host configures the device. The cable can
stay in for a reboot or an update (since 2026-12-20): when the AM335x ROM falls back to USB boot, the AI-64 serves it U-Boot, which starts RTEMS from the
µSD card (`ai64/README.md`). With the BBB inside the scope use `install/scope.sh firmware` in place of `make deploy`.

```
tools/bbbcmd.py 192.168.1.42 'ad init' 'ad reset 0' t16     # stops at the first rc != 0
tools/bbbcmd.py <ip> - < session.txt                # one command per line, # comments
tools/bbbcmd.py <ip>                                # interactive
python3 -c "from bbbcmd import Adapter; a = Adapter('<ip>'); print(a.read16(0x2c00000, 4))"
```

The image uses `rtems/dts/am335x-boneblack-adapter.dts`. Two things are off there because libbsd now runs next
to the adapter:
- eMMC: gpmc_ad0..7 are its data lines;
- the BBB pin-mux hog, which drives `clkout2` onto P9_41 where the adapter drives SDRA.

Before connecting to an instrument, check the adapter on its own (docs/12, docs/14 §7):
- with BUSEN = 0, nothing is driven;
- BCK runs;
- `_BWT` steps 1-4 BCK after `_BAS`.

The GPMC timing and the bit-serial read timing are marked **[verify]**: check them on the logic analyser.
