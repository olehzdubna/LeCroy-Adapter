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

**KiCad.** The schematics and boards in `hw/` contain symbols and footprints from the KiCad libraries. Those are
CC-BY-SA 4.0, with an exception that leaves designs made with them under their own licence.

**LeCroy.** No LeCroy firmware, manual text or schematics are here. The docs describe the instruments' hardware
and firmware behaviour in our own words, from our own analysis. They cite addresses and register values for
interoperability. LeCroy is a trademark of Teledyne LeCroy; this project is not affiliated with or endorsed by
Teledyne LeCroy.
