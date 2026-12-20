# libbsd patches for the BBB adapter

These are the local changes to [rtems-libbsd](https://gitlab.rtems.org/rtems/pkg/rtems-libbsd) that the adapter
firmware needs (branch `bbb-fixes`). Apply them on branch `7-freebsd-14` at
`8efc40e412187d9bea4200e4f7b14fd5a38f66c2` (2026-11-10, "rtems: New watchdog API; fix sleepqueue timeout"):

```
git clone https://gitlab.rtems.org/rtems/pkg/rtems-libbsd.git && cd rtems-libbsd
git checkout -b bbb-fixes 8efc40e412187d9bea4200e4f7b14fd5a38f66c2
git submodule update --init rtems_waf
git am <this repository>/sw/rtems/patches/libbsd/*.patch
./waf configure --prefix=<RTEMS prefix> --rtems-bsps=arm/beagleboneblack --buildset=buildset/default.ini
./waf && ./waf install
```

Keep miniconda off `PATH`, as for the toolchain (docs/17). The `freebsd-org` submodule (the whole FreeBSD tree) is
not needed for a build. Applied with `git am` on that commit, the patches give the same tree as the local branch.

| Patch | What it fixes | Needed for |
|---|---|---|
| 0001 arm/beagleboneblack: OFW clock bus and fixed clocks | `clk_bus.c`, `clk_fixed.c` were missing from the BBB import | every TI clock, so all of libbsd on the BBB |
| 0002 arm/ti/clk: AM3 DPLL `reg` with SSC registers | DPLLs read their reference clock: PER at 24 MHz, `mmc_clk` 2.4 MHz, SD card select failed | µSD, all PER clocks |
| 0003 arm/ti/am335x_musb: find `usbotg_fck` by its output name | the clock lookup failed on current device trees | USB host and device |
| 0004 rtemsbsd: DMA cache maintenance for the Beagle BSP | `bus_dmamap_sync()` did no cache maintenance | USB mass storage, DMA in general |
| 0005 rtemsbsd/bus_dma: barrier for no-cache maps | buffered writes to Normal non-cacheable memory reached the DMA master late | the same |
| 0006 dev/usb/template: import the USB device templates | FreeBSD's `sys/dev/usb/template/` was not in libbsd | USB0 as a device (docs/17 §4.7) |
| 0007 dev/usb/net/if_cdce: send notifications at their length | 16 bytes of stack after each notification; Linux `cdc_ether` dropped carrier | the USB link to the AI-64 |
| 0008 dev/usb/net/if_cdce: set the link state in device mode | `ue0` stayed "no carrier", so IP output was "discarded due to no route" | the same |
| 0009 dev/usb/net/if_cdce: restart the bulk receive in device mode | when the host bound (SET_INTERFACE) after `ue0` was up, the receive ended with a stall error and was never restarted: the BBB received nothing more | the same |

0006 is FreeBSD code (FreeBSD 5982521fe3dd, BSD licence, its own copyright headers) with the include changes for
libbsd. All nine are candidates to send upstream; 0007 to 0009 apply to FreeBSD stable/14 too.
