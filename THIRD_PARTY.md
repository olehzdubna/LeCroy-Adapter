# Third-party material

Everything in this repository is under the MIT licence (`LICENSE`), except the files below. Each one keeps its
own licence; the headers in the files are the authoritative text.

| Files | Origin | Licence |
|---|---|---|
| `sw/net/telnetd/telnetd.c`, `sw/net/telnetd/include/rtems/telnetd.h` | rtems-net-services `telnetd/` (Fernando Ruiz Casas; embedded brains GmbH & Co. KG), unchanged; see `sw/net/telnetd/README.md` | BSD-2-Clause |
| `sw/net/telnetd/pty.c` | the same package (Fernando Ruiz Casas, Till Straumann), unchanged | the RTEMS licence text in the file |
| `sw/board/tda19988.c`, `sw/board/tda19988.h` | register map and sequences after FreeBSD `sys/arm/ti/am335x/tda19988.c` (Oleksandr Tymoshenko) | BSD-2-Clause, notice in `tda19988.c` |
| `sw/board/display.c` | LCDC programming after FreeBSD `sys/arm/ti/am335x/am335x_lcd.c` (Oleksandr Tymoshenko) | BSD-2-Clause, notice in the file |
| `sw/rtems/dts/*.dts` | BeagleBone Black device trees, based on the Linux / FreeBSD `am335x-boneblack` sources | GPL-2.0-only (SPDX line in each file) |
| `sw/rtems/u-boot-am335x.config` | a U-Boot configuration | U-Boot is GPL-2.0+; the file only lists options |
| `sw/ui/font_6x12.c`, `sw/ui/font_8x16.c` | glyph bitmaps rendered from DejaVu Sans Mono by `tools/font/mkfont.py` | the Bitstream Vera / DejaVu font licence, which allows embedding |
| `sw/net/iperf3/` | iperf 3.14 (ESnet; The Regents of the University of California, through LBNL), unchanged except `iperf_config.h` and `version.h`; see its `README.md`. `cjson.c` and `cjson.h` in it are cJSON (Dave Gamble and cJSON contributors) | BSD-3-Clause (`LICENSE` in the folder); cJSON MIT, notice in the files |
| `sw/rtems/patches/` | patches against RTEMS and rtems-libbsd; most change FreeBSD files in rtems-libbsd, and `libbsd/0006` imports FreeBSD's USB device templates | each changed file keeps its project's licence (BSD-2-Clause for most) |
| `sw/ai64/meta-lc-adapter/recipes-bsp/lc-ai64-edgeai-dtb/files/k3-j721e-vision-apps-memory-map.dtsi` | the reserved-memory part of the memory map that TI's vision apps (Processor SDK RTOS J721E 11.02.02.04) generate for their firmware: node names, addresses and sizes | TI's vision apps licence (Texas Instruments Limited License) |
| `sw/ai64/meta-lc-adapter/dynamic-layers/meta-edgeai/recipes-tisdk/edgeai-apps-utils/edgeai-apps-utils/0001-*.patch` | TI's commit `7d7ed84` of edgeai-apps-utils (am62ax_sdk branch), carried over to main | TI's licence header in the files it changes |
| `sw/ai64/meta-lc-adapter/dynamic-layers/meta-edgeai/recipes-tisdk/edgeai-dl-inferer/edgeai-dl-inferer/*.patch` | our changes to TI's edgeai-dl-inferer | the changed files keep TI's licence header |
| `sw/ai64/meta-lc-adapter/recipes-kernel/linux/files/0001-drm-bridge-cdns-mhdp8546-add-i2c-over-aux.patch` | our change to the Linux driver `cdns-mhdp8546-core.c` (Cadence) | GPL-2.0, as the file it changes |

**KiCad.** The schematics and boards in `hw/` contain symbols and footprints from the KiCad libraries. Those are
CC-BY-SA 4.0, with an exception that leaves designs made with them under their own licence.

**LeCroy.** No LeCroy firmware, manual text or schematics are here. The docs describe the instruments' hardware
and firmware behaviour in our own words, from our own analysis. They cite addresses and register values for
interoperability. LeCroy is a trademark of Teledyne LeCroy; this project is not affiliated with or endorsed by
Teledyne LeCroy.
