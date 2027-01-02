#!/bin/bash
# Installs on the scope and checks it, from the development PC. The adapter's BBB is reached through the AI-64.
#
#   scope.sh status              what is installed and how it runs; changes nothing
#   scope.sh firmware [IMAGE]    the BBB's firmware; without IMAGE builds sw/ first. Reboots the BBB, waits until the scope is ready
#   scope.sh build-gui TEXT      the lc-scopegui package, on the build PC, into sw/build/pkg/. TEXT must be in the new program: a
#                                string of the change, so that no old code goes out
#   scope.sh package IPK...      packages on the AI-64; lc-scopegui restarts the screen
#   scope.sh kernel IMAGE MD5    the AI-64's kernel; MD5 is that of the one there now, which stays as "old" in the boot menu.
#                                Same version and options for modules only. Then: scope.sh reboot
#   scope.sh reboot              the AI-64; its lc-adapterd reboots the BBB, too
#   scope.sh rate                pictures a second on the screen, and whether the graphics chip draws them
#   scope.sh run COMMAND...      COMMAND with the screen stopped and the adapter's ports 5000 and 5001 on 127.0.0.1 here; then the
#                                screen starts again
#
# Everything but status and rate disturbs whoever uses the scope, and a start of the screen resets its settings: ask first.
# Addresses: lab/hosts.sh (see hosts.example). Installs are noted in lab/scope.log.
set -eu -o pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
[ -f "$ROOT/lab/hosts.sh" ] || { echo "no $ROOT/lab/hosts.sh: copy sw/install/hosts.example there and fill it in"; exit 1; }
. "$ROOT/lab/hosts.sh"
O=(-o "UserKnownHostsFile=$SCREEN_KEYS" -o StrictHostKeyChecking=yes -o BatchMode=yes -o ConnectTimeout=5)
BBB=10.58.4.2                           # on the USB link, from the AI-64
on() { ssh "${O[@]}" "$SCREEN" "$@"; }
note() { echo "$(date '+%F %H:%M') $*" | tee -a "$ROOT/lab/scope.log"; }
packages='opkg list-installed | grep -E "^lc-(scopegui|adapterd) "'

# the scope is ready after something the AI-64's service started at $1 (its clock); on the AI-64
ready='T=$1; ok=; for i in $(seq 90); do journalctl -u lc-adapterd --since "$T" --no-pager -o cat | grep -q "the scope is ready" && ok=1 && break; sleep 1; done
journalctl -u lc-adapterd --since "$T" --no-pager -o cat | cut -c1-140 | tail -6
[ -n "$ok" ] || { echo "SCOPE NOT READY"; exit 1; }'

status() {
	scp -q "${O[@]}" "$ROOT/tools/bbbcmd.py" "$SCREEN:/tmp/"
	on "uptime; uname -r; $packages; echo scopegui: \$(systemctl is-active scopegui), lc-adapterd: \$(systemctl is-active lc-adapterd)
journalctl -b -u scopegui --no-pager | grep -q 'software rasterizer' && echo 'DRAWN IN SOFTWARE since the boot, or for a while: scope.sh rate'
timeout 30 python3 /tmp/bbbcmd.py $BBB about"
}

firmware() {
	local img=${1:-} what
	if [ -z "$img" ]; then
		img=$ROOT/sw/build/adaptertest.img
		make -C "$ROOT/sw" build/adaptertest.exe
		(cd "$ROOT/sw" && rtems/mk-uimage.sh build/adaptertest.exe build/adaptertest.img)
	fi
	what=$(mkimage -l "$img" | sed -n 's/^Image Name: *//p'); [ -n "$what" ] || { echo "$img is no firmware image"; exit 1; }
	echo "installing: $what"
	scp -q "${O[@]}" "$img" "$SCREEN:/tmp/rtems.new"; scp -q "${O[@]}" "$ROOT/tools/bbbcmd.py" "$SCREEN:/tmp/"
	on "bash -s $BBB" <<-E || { note "FAILED: firmware $what"; exit 1; }
		set -e
		B="timeout 30 python3 /tmp/bbbcmd.py \$1"
		\$B "sd mount" || true
		curl -sS --fail -m 30 -T /tmp/rtems.new ftp://\$1/sd/rtems.new
		\$B update
		set -- "\$(date '+%F %T')"
		\$B reboot || true
		$ready
		sleep 5; timeout 30 python3 /tmp/bbbcmd.py $BBB about
	E
	mkdir -p "$ROOT/sw/build/installed"; cp "$img" "$ROOT/sw/build/installed/$(echo "$what" | tr -c 'A-Za-z0-9.\n-' _).img"
	note "firmware $what"
}

build_gui() {
	local text=${1:?TEXT is missing} state ipk dir
	state=$(git -C "$ROOT" rev-parse --short HEAD)$(git -C "$ROOT" diff --quiet HEAD -- sw || echo +)
	cd "$ROOT/sw"
	rsync -a --exclude=build scopegui scopepanel ui panel math "$BUILD:$BUILD_SRC/"
	# every file is compiled anew: bitbake does not see all changes in LC_SW_SRC
	ipk=$(ssh -o BatchMode=yes "$BUILD" "cd $BUILD_SRC && find scopegui scopepanel ui panel math -type f \( -name '*.c' -o -name '*.cpp' -o -name '*.h' \) -exec touch {} +
cd $BUILD_TREE && . conf/setenv > /dev/null 2>&1; bitbake lc-scopegui > /tmp/lc-pkg.log 2>&1 || { tail -20 /tmp/lc-pkg.log >&2; exit 1; }
ls -t $BUILD_TREE/arago-tmp-default-glibc/deploy/ipk/aarch64/lc-scopegui_*.ipk | head -1" < /dev/null)
	dir=$ROOT/sw/build/pkg/$state; rm -rf "$dir/content"; mkdir -p "$dir/content"
	scp -q -o BatchMode=yes "$BUILD:$ipk" "$dir/"; ipk=$dir/$(basename "$ipk")
	(cd "$dir/content" && ar x "$ipk" && tar xf data.tar.*)
	LC_ALL=C grep -aqF -- "$text" "$dir/content/usr/bin/scopegui" || { echo "$ipk: OLD CODE, \"$text\" is not in it"; exit 1; }
	rm -rf "$dir/content"; echo "$ipk"
}

package() {
	[ $# -gt 0 ] || { echo "no package given"; exit 1; }
	local i
	scp -q "${O[@]}" "$@" "$SCREEN:/tmp/"
	for i; do on "opkg install --force-reinstall /tmp/$(basename "$i") 2>&1 | tail -1"; done
	on "$packages; sync; sleep 5; systemctl is-active scopegui lc-adapterd"
	for i; do note "package $(basename "$i") from $(basename "$(dirname "$(realpath "$i")")")"; done
}

kernel() {
	local img=${1:?IMAGE is missing} old=${2:?MD5 of the kernel that is there now is missing} new
	new=$(md5sum < "$img" | cut -d' ' -f1)
	scp -q "${O[@]}" "$img" "$SCREEN:/run/media/boot-mmcblk0p1/Image.new"
	on "bash -s $new $old" <<-'E'
		set -e
		cd /run/media/boot-mmcblk0p1
		sync; echo 3 > /proc/sys/vm/drop_caches
		is() { [ "$(md5sum < $1 | cut -d' ' -f1)" = "$2" ]; }
		is Image.new "$1" || { echo "the copy is wrong"; rm Image.new; exit 1; }
		is Image "$2" || { echo "the kernel there is not the one expected: $(md5sum < Image)"; rm Image.new; exit 1; }
		mv Image Image.old; mv Image.new Image
		grep -q Image.old extlinux/extlinux.conf || { A=$(grep '^ *append' extlinux/extlinux.conf); printf '\nlabel old\n   kernel /Image.old\n   fdtdir /dtb\n%s\n' "$A" >> extlinux/extlinux.conf; }
		sync; ls -la Image*; cat extlinux/extlinux.conf
	E
	note "kernel $new in place of $old"
}

reboot() {
	local was now i
	was=$(on cat /proc/sys/kernel/random/boot_id); now=$was
	on systemctl reboot || true
	sleep 15
	for i in $(seq 40); do now=$(on cat /proc/sys/kernel/random/boot_id 2> /dev/null) || now=$was; [ "$now" != "$was" ] && break; sleep 2; done
	[ "$now" != "$was" ] || { echo "THE AI-64 IS NOT BACK"; exit 1; }
	on "bash -s" <<< "set -- '2000-01-01'; $(sed 's/--since "$T"/-b/g' <<< "$ready")"
	on "uptime; systemctl is-active scopegui lc-adapterd"
}

rate() {
	on "bash -s" <<-'E'
		T=/sys/kernel/tracing; P=$(pidof scopegui); E=$T/events/drm/drm_vblank_event_delivered/enable
		echo > $T/trace; echo 1 > $E; a=$(date +%s%N); sleep 5; echo 0 > $E; b=$(date +%s%N)
		n=$(grep -c drm_vblank_event_delivered: $T/trace); echo > $T/trace
		echo "$(( n * 1000000000 / (b - a) )) pictures/s; threads that draw in software: $(cat /proc/$P/task/*/comm | grep -c llvmpipe)"
	E
}

run() {
	[ $# -gt 0 ] || { echo "no command given"; exit 1; }
	local i
	T=				# not local: the trap runs after the function
	trap 'kill $T 2> /dev/null || true; on "systemctl start scopegui; echo screen: \$(systemctl is-active scopegui)"' EXIT
	on systemctl stop scopegui
	ssh "${O[@]}" -N -o ExitOnForwardFailure=yes -L 127.0.0.1:5000:$BBB:5000 -L 127.0.0.1:5001:$BBB:5001 "$SCREEN" & T=$!
	for i in $(seq 50); do ss -ltnH 'sport = :5001' | grep -q . && break; sleep 0.1; done     # no test connection: the adapter has two places
	kill -0 $T
	"$@"
}

case ${1:-} in
status|firmware|package|kernel|reboot|rate|run) "$@" ;;
build-gui) shift; build_gui "$@" ;;
*) sed -n '2,/^set /{/^set /d;s/^# \{0,1\}//;p}' "$0"; exit 1 ;;
esac
