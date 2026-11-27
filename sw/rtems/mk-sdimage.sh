#!/bin/sh
# Build a bootable BBB µSD image for an RTEMS executable (docs/17 §5). No root needed.
#   sw/rtems/mk-sdimage.sh <app.exe> <out.img>
# Layout: MBR, one bootable FAT16 partition at 1 MiB with MLO (first), u-boot.img, boot.scr,
# rtems.img (gzip uImage, load 0x80000000) and am335x-boneblack.dtb.
# U-Boot v2025.10 am335x_evm, built with arm-rtems7-gcc in /work/RTEMS/u-boot, config saved as
# u-boot-am335x.config: LEGACY_IMAGE_FORMAT=y (off by default because of FIT_SIGNATURE; without it
# "Wrong image format for source"), WATCHDOG_AUTOSTART off (else WDT1 resets RTEMS after 60 s). Its distro boot
# runs boot.scr, which bootm's the image with the DTB in r2 (BSP_START_COPY_FDT_FROM_U_BOOT).
set -e
exe=$1; out=$2
[ -n "$exe" ] && [ -n "$out" ] || { echo "usage: $0 app.exe out.img" >&2; exit 1; }
TOOLS=${TOOLS:-/work/RTEMS/dest-2026-11}
UBOOT=${UBOOT:-/work/RTEMS/u-boot}
# Board DTB: FreeBSD 14 (Linux 5.19) tree + dts/am335x-boneblack-lc.dts, built by mk-dtb.sh. U-Boot's own
# DTB breaks libbsd's TI clock drivers; the plain FreeBSD 14 one leaves ocp as simple-pm-bus (nothing probes).
DTB=${DTB:-/work/RTEMS/images/am335x-boneblack-lc.dtb}
here=$(cd "$(dirname "$0")" && pwd)
export PATH=$TOOLS/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT

"$here/mk-uimage.sh" "$exe" "$tmp/rtems.img"
mkimage -A arm -O linux -T script -C none -n "RTEMS boot" -d "$here/boot.cmd" "$tmp/boot.scr" >/dev/null
cp "$DTB" "$tmp/am335x-boneblack.dtb"

rm -f "$out"
dd if=/dev/zero of="$out" bs=1M count=64 status=none
echo 'start=2048, type=e, bootable' | sfdisk -q "$out"
mkfs.vfat -F 16 -n RTEMS --offset 2048 "$out" $(( 63 * 1024 )) >/dev/null
for f in "$UBOOT/MLO" "$UBOOT/u-boot.img" "$tmp/boot.scr" "$tmp/rtems.img" "$tmp/am335x-boneblack.dtb"; do
    mcopy -i "$out@@1M" "$f" ::
done
mdir -i "$out@@1M" ::
