# BeagleBone AI-64 image: the adapter's USB host

The BeagleBone AI-64 (TI J721E) is the USB host of the LC584 adapter's BBB (docs/17 §4.7). Its Linux image is a TI
Processor SDK Yocto build for the `beaglebone-ai64` machine, plus our layer `meta-lc-adapter`. Since 2026-12-19 that
is TI's analytics (Edge AI) SDK 11.02.02 for J721E on Yocto scarthgap, for the GUI and the DSP/AI accelerators; it
matches TI's J721E RTOS SDK 11.02.02.04, whose firmware runs on those cores. The earlier image (SDK 11.02.08.02,
the plain SDK without Edge AI) was built from this layer as of commit a03514b.

## What the layer adds

| Recipe | What |
|---|---|
| `linux-bb.org_6.12.bbappend` | Kernel fragment `lc-adapter-usb.cfg`: `cdc_ether` (the RTEMS link), `rndis_host` (the BBB's USB boot), `cdc_ncm`, `usbmon`. Patch `0001-drm-bridge-cdns-mhdp8546-add-i2c-over-aux.patch`: the DisplayPort output's I²C bus works, for the panel's controller board (DDC/CI, docs/20 §7) |
| `lc-adapter-net` | systemd-networkd: `50-lc-adapter.network` gives the link 10.58.4.1/24 (matched on the host-side MAC of FreeBSD's CDC template); `51-lc-usbboot.network` gives every RNDIS device 10.58.5.1/24. dnsmasq `lc-usbboot.conf`: BOOTP and TFTP from `/srv/tftp/bbb` on 10.58.5.0/24 only, no DNS |
| `lc-adapterd` | The adapter service (below): reboots the BBB at the AI-64's boot, runs the start commands, logs the BBB's console |
| `dnsmasq_%.bbappend` | Leaves out the recipe's drop-in that switches off systemd-resolved's stub listener (our dnsmasq has no DNS) |
| `packagegroup-lc-adapter` | The above plus iperf3, tcpdump, ethtool, usbutils, rsync, picocom, python3 with pyserial, and `lc-scopegui` when `LC_SW_SRC` is set |
| `u-boot-bbb` | The adapter BBB's U-Boot: v2025.10 `am335x_evm` plus `files/bbb.cfg`, the same as on its µSD card (full config `sw/rtems/u-boot-am335x.config`). Built in meta-ti's `k3r5` multiconfig, whose 32-bit ARM toolchain suits the AM335x; deploys `bbb/u-boot-spl.bin`, `bbb/u-boot.img` and `bbb/MLO` |
| `lc-bbb-usbboot` | Installs `u-boot-spl.bin` and `u-boot.img` from there in `/srv/tftp/bbb` (`mcdepends` on `u-boot-bbb`) |
| `lc-ai64-edgeai-image` | `tisdk-edgeai-image` (TI's full SDK image with the GUI, GStreamer, TIDL and the accelerator firmware) plus the package group and `lc-ai64-edgeai-dtb`. Written with `wic/lc-ai64-sdimage-extlinux.wks.in`: U-Boot boots the kernel itself from `extlinux/extlinux.conf` and the merged device tree, no GRUB. (Booted over EFI, GRUB faulted: U-Boot's memory map offers it 0x9e780000–0x9e800000 below OP-TEE, which U-Boot's own page tables leave unmapped, and with the vision apps regions reserved GRUB's heap lands there) |
| `wic/lc-ai64-sdimage-extlinux.wks.in` | meta-ti's two-partition SD card layout with `bootimg-partition` in place of `bootimg-efi`: wic writes `extlinux.conf` with the root partition's PARTUUID |
| `lc-ai64-edgeai-dtb` | The vision apps memory map for the AI-64: `k3-j721e-beagleboneai64-edgeai-apps.dtso` switches off the IPC carveouts of the kernel's `k3-j721e-ti-ipc-firmware.dtsi`, reserves the 25 regions of `k3-j721e-vision-apps-memory-map.dtsi` and gives the nine remote cores theirs, like TI's `k3-j721e-edgeai-apps.dtbo`. Merged into the kernel's dtb with `fdtoverlay` at build time, since U-Boot's EFI boot applies no overlays. Also installs both files in `/boot/dtb/ti` |
| `lc-scopegui` | The scope's screen, `sw/scopegui` (docs/20 §7): Qt6, an OpenGL window, built from a copy of the repository's `sw/` tree that `LC_SW_SRC` names (externalsrc), since the image's Qt has no moc on the board. `scopegui.service` starts it full screen at boot (eglfs) |
| `edgeai-init.bbappend`, `emptty_%.bbappend`, `psplash_%.bbappend` | With `LC_SW_SRC` set, TI's Edge AI demo, Weston's display manager and the boot splash stay installed but are not started at boot, so the scope screen has the display (psplash, quitting at the end of the boot, would hand the display back to the kernel console) |
| `ti-vision-apps.bbappend` | The edgeai brand would fetch the 11.01 vision apps: builds the J721E ones at `REL.PSDK.ANALYTICS.11.02.02.06` from our manifest instead (Edge AI parts below), with `nlohmann-json` and `stb`, which the edgeai brand leaves out |
| `ti-edgeai-firmware.bbappend` | The DSP/R5F firmware from our own RTOS SDK build instead of TI's prebuilt one, plus the links for the main R5F cluster 1 (`j7-main-r5f1_*`) |
| `edgeai-dl-inferer.bbappend` | Two patches from the BeagleY-AI build: the TIDL execution provider options and no graph optimisation with ONNX Runtime 1.23 |
| `edgeai-apps-utils.bbappend` | TI's GRAY8 pre-processing (am62ax_sdk branch, `7d7ed84`) on the pinned main: `edgeai-gst-plugins` calls it |
| `websocketd_0.4.1.bbappend` | The upstream branch is now `main` |
| `lc-ai64-image` | `tisdk-base-image` plus the package group. Puts the kernel's device tree on the boot partition as `dtb/ti/k3-j721e-beagleboneai64.dtb`: U-Boot boots GRUB over EFI, and without that file it gives the kernel its own control tree, which lacks the GPU, video codecs, DSI, PWM and the header aliases |

USB boot of the BBB, served by dnsmasq: the AM335x boot ROM asks with vendor class `AM335x ROM` and gets
`u-boot-spl.bin`; U-Boot SPL asks with `AM335x U-Boot SPL` and gets `u-boot.img`. U-Boot then loads RTEMS from the
µSD card as usual. That catches the boots where the ROM fails on the card after a software reset (docs/17 §4.7).

## Build

TI Processor SDK analytics 11.02.02, the J721E release (Yocto scarthgap), on a Linux PC with about 400 GB free.
oe-layersetup's `processor-sdk-analytics-11.02.02-config.txt` holds one chip family's release at a time: the J721E one
is the file as of oe-layersetup commit `ff8359f` (2026-10-05); `c4eaca4` replaced it with J722S pins.

```sh
git clone https://git.ti.com/git/arago-project/oe-layersetup.git tisdk
cd tisdk
git show ff8359f:configs/processor-sdk-analytics/processor-sdk-analytics-11.02.02-config.txt > ../analytics-11.02.02-j721e-config.txt
./oe-layertool-setup.sh -f ../analytics-11.02.02-j721e-config.txt
cp -r <this repo>/sw/ai64/meta-lc-adapter sources/
echo 'BBLAYERS += "<tisdk>/sources/meta-lc-adapter"' >> build/conf/bblayers.conf
cat <this repo>/sw/ai64/local.conf.append >> build/conf/local.conf
cd build && . conf/setenv
bitbake lc-ai64-edgeai-image
```

git.ti.com refused full clones of meta-tisdk and meta-edgeai (HTTP 501 on the pack transfer) while shallow ones
worked. Then take meta-tisdk from TI's GitHub copy, and meta-edgeai from a shallow mirror that holds the pinned commit,
in the config copy:

```sh
git clone --bare --depth 30 --branch scarthgap https://git.ti.com/git/edgeai/meta-edgeai.git mirrors/meta-edgeai-11.02.git
sed -i 's#^meta-tisdk,https://git.ti.com/git/ti-sdk-linux/meta-tisdk.git,#meta-tisdk,https://github.com/TexasInstruments/meta-tisdk.git,#;
        s#^meta-edgeai,https://git.ti.com/git/edgeai/meta-edgeai.git,#meta-edgeai,file://<abs>/mirrors/meta-edgeai-11.02.git,#' \
    ../analytics-11.02.02-j721e-config.txt
```

Recipes that fetch from git.ti.com hit the same 501 in bitbake's git fetcher, which always makes full clones. `shallow-git2.sh DL_DIR URL BRANCH REV...` puts a shallow bare clone holding the recipe's SRCREV where the fetcher looks for its clone (`DL_DIR/git2/`), and bitbake then fetches nothing.

`local.conf.append` sets `MACHINE = "beaglebone-ai64"` (meta-ti's `meta-beagle`: BeagleBoard.org kernel 6.12, U-Boot
2025), `rm_work` and `ARAGO_BRAND = "edgeai"`, and has the two settings of the Edge AI parts below. The TI config limits the build to 8 threads; on a bigger PC raise `BB_NUMBER_THREADS` and
`PARALLEL_MAKE` in `local.conf`.

The image is `build/deploy-ti/images/beaglebone-ai64/lc-ai64-edgeai-image-beaglebone-ai64.rootfs.wic.xz` (1.2 GB, 14.5 GB
unpacked, so a 16 GB µSD card), with its `.wic.bmap` for `bmaptool copy`. The first build took about four hours with
16 threads.

## Edge AI parts

TI ships the J721E analytics SDK as the `adas` brand; we build it as `edgeai`, as for BeagleY-AI. Two parts then come
from our side, each set by a variable in `local.conf` (the recipes stop with a note when it is missing):

- `LC_AI64_FW_ROOT`: the folder holding `j721e/vision_apps_eaik`, the DSP/R5F firmware of our RTOS SDK 11.02.02.04
  build (edgeai variant). The memory map in `lc-ai64-edgeai-dtb` is that build's
  `vision_apps/platform/j721e/rtos/k3-j721e-rtos-memory-map.dtsi`: copy it again when the firmware's memory map changes.
- `LC_AI64_MANIFEST_REPO`: a local git repository with our `repo` manifest for the vision apps,
  `manifests/vision_apps_yocto_lc_11.02.02.06.xml` (every project at `REL.PSDK.ANALYTICS.11.02.02.06`, psdk_include at
  .05, the newest it has; all shallow, which git.ti.com allows when it refuses full clones). Make or update it with

  ```sh
  sw/ai64/make-manifest-repo.sh /path/to/psdk_repo_manifests_lc.git
  ```

  bitbake keeps its `repo` checkout under the manifest's file name, so a new version gets a new file name.

## The adapter service

`lc-adapterd` (`recipes-connectivity/lc-adapterd`) puts the AI-64 in charge of the adapter's BBB:

- **At the AI-64's boot** it reboots the BBB, over telnet, or on the serial console when telnet does not answer. That
  clears what the previous run left, such as connections an AI-64 that lost its power never closed. Once per boot:
  a restart of the service finds `/run/lc-adapterd.rebooted`. `--no-reboot` in the unit switches it off.
- **Start commands:** when the BBB appears on USB with its bus off (freshly booted, also after a firmware update), it
  runs `ad init`, `ad reset 0`, `id` and `lc584 init`, three tries at most, and goes on after `id` only for an LC584.
  With the bus already on it does nothing. It sees a BBB reboot by the USB link's new interface index and does not
  poll the BBB. If only the scope was switched off and on, reboot the BBB (`reboot` in its telnet shell).
- **Clock:** once the AI-64 has the network's time, the adapter's clock chip gets it after each BBB boot and once a day. Without a
  network the AI-64 takes the chip's time (docs/26 §4).
- **Console log:** the BBB's serial console (115200 baud, the PL2303 cable; another cable: `--console PATTERN`) goes to
  `/var/lib/lc-adapter/bbb-console.log` with times, and to `.1` from 4 MB on.
- **Power off:** `lc-poweroff.shutdown` (in systemd's `system-shutdown` directory) runs `lc-adapterd --off-now` as the
  last step of a shutdown: a BBB that the scope screen's POWER OFF has armed then switches the supply off (docs/20 §7).
- Its messages: `journalctl -u lc-adapterd`. Stop it (`systemctl stop lc-adapterd`) for work on a 93xx or to use the
  console with picocom: two readers would share the characters.

## The scope screen

`lc-scopegui` builds `sw/scopegui` from a copy of the repository's `sw/` directory (it needs `scopegui`, `scopepanel`, `ui`,
`panel` and `math`). Name the copy in `local.conf`:

```
LC_SW_SRC = "/path/to/lc-src/sw"
```

Without it the recipe is skipped, and the image keeps TI's Edge AI demo on the display.

With it, the image starts the scope screen at boot in place of TI's demo:
- `scopegui.service` runs `/usr/bin/scopegui` full screen on eglfs and restarts it if it exits.
- `edgeai-init` (the demo) and `emptty` (Weston) are installed but disabled. `systemctl start edgeai-init` still runs
  the demo; the unit's `Conflicts=` stops the scope screen meanwhile, and `systemctl start scopegui` swaps back.
- Its log, including every front-panel key and knob event, is `journalctl -u scopegui`.
- It waits up to 15 s for the graphics chip's node, `/dev/dri/renderD128` (`ExecStartPre`). On 2026-12-31 the program started at 9.5 s, the
  driver `pvrsrvkm` was ready at 11.7 s, and the screen ran at 18 frames/s in place of 50 until a restart: Mesa had found no graphics chip and drew in
  software. The sign of it: "Running on a software rasterizer (LLVMpipe)" in the log and two threads `llvmpipe` in `top -H`.
- The screen mode is in `/etc/scopegui/kms.json` (Qt's eglfs KMS configuration, which the unit names in
  `QT_QPA_EGLFS_KMS_CONFIG`): 1600x1200 on the DisplayPort output. The iPad 3 panel's controller board (RTD2556VD)
  prefers 2048x1536 at 205 MHz, but behind the active DP-to-HDMI adapter (Parade PS176) it shows nothing at that
  clock; 1600x1200 (162 MHz), 1920x1080 and 1024x768 work (2026-12-21). The DP link itself trains at 4 lanes HBR2
  in every mode. Without the file eglfs takes the monitor's preferred mode. A change takes effect with
  `systemctl restart scopegui`.
- Brightness and contrast (DISPLAY SETUP, Screen Setup; docs/20 §7) are kept in `/var/lib/scopegui/screen.ini`, which the program writes. Without
  the file they are 100 % and 50 %, the picture as drawn.

After a change, copy the five folders again and run `bitbake lc-scopegui`. On a running board, install the new
package instead of rebuilding the image: copy `deploy/ipk/aarch64/lc-scopegui_*.ipk` over and
`opkg install --force-reinstall` it; the package script restarts the service. `sw/install/scope.sh build-gui` and
`scope.sh package` do both.

**Time zone:** the image has the zone files (`tzdata`). `DEFAULT_TIMEZONE = "<area>/<city>"` in `local.conf` sets the zone; without it the
image runs in UTC, which the screen then shows. On a running board: `timedatectl set-timezone <area>/<city>`, then restart `scopegui`.
The time itself comes from the network (NTP) or from the adapter's clock chip ("The adapter service").
