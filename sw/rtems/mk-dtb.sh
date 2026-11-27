#!/bin/sh
# Build the BBB device tree blob that libbsd 7-freebsd-14 expects (docs/17 §5).
#   sw/rtems/mk-dtb.sh <out.dtb> [board.dts]
# Source: FreeBSD stable/14 sys/contrib/device-tree (Linux 5.19 DTS), sparse clone in
# /work/RTEMS/freebsd14-dts. Do not use U-Boot v2025.10's DTB with libbsd: its ti,clkctrl nodes have no
# clock-output-names, so FreeBSD's ti_clkctrl names two of them "clock@0" and panics with
# "Duplicated clock registration: clock@0_0".
set -e
out=$1; dts=${2:-src/arm/am335x-boneblack.dts}
[ -n "$out" ] || { echo "usage: $0 out.dtb [board.dts]" >&2; exit 1; }
case $out in /*) ;; *) out=$(pwd)/$out ;; esac
case $dts in /*|src/*) ;; *) dts=$(pwd)/$dts ;; esac
DT=${DT:-/work/RTEMS/freebsd14-dts/sys/contrib/device-tree}
DTC=${DTC:-/work/RTEMS/u-boot/scripts/dtc/dtc}
tmp=$(mktemp); trap 'rm -f "$tmp"' EXIT
cd "$DT"
cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp -I include -I src/arm "$dts" -o "$tmp"
"$DTC" -q -I dts -O dtb -i src/arm -i include -o "$out" "$tmp"
ls -l "$out"
