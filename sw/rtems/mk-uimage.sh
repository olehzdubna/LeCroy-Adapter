#!/bin/sh
# Pack an RTEMS executable as the gzip uImage U-Boot boots (load/entry 0x80000000, docs/17 §5).
#   sw/rtems/mk-uimage.sh <app.exe> <out.img>
set -e
exe=$1; out=$2
[ -n "$exe" ] && [ -n "$out" ] || { echo "usage: $0 app.exe out.img" >&2; exit 1; }
TOOLS=${TOOLS:-/work/RTEMS/dest-2026-11}
export PATH=$TOOLS/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
arm-rtems7-objcopy -O binary "$exe" "$tmp/app.bin"
gzip -9 -c "$tmp/app.bin" > "$tmp/app.bin.gz"
# the build's own time (FW_BUILD in sw/Makefile) as MMDD-HHMM, else now
build=$(grep -aom1 'fw-build [0-9-]* [0-9:]*' "$exe" | sed 's/^fw-build ....-\(..\)-\(..\) \(..\):\(..\)$/\1\2-\3\4/')
mkimage -A arm -O linux -T kernel -C gzip -a 0x80000000 -e 0x80000000 \
        -n "RTEMS $(basename "$exe" .exe) ${build:-$(date +%m%d-%H%M)}" -d "$tmp/app.bin.gz" "$out" >/dev/null
