# RTEMS patches for the BBB adapter

These are the local changes to [RTEMS](https://gitlab.rtems.org/rtems/rtos/rtems) that the adapter firmware needs
(branch `upgrade/2026-11`). Apply them on `main` at `53d56d9494b25ddaf22d6c2868bdcb51d66ae545` (2026-11-12,
"bsps/arm/beagle: Add AM335x DCAN board support"), then build and install the BSP with `sw/rtems/config.ini`:

```
git clone https://gitlab.rtems.org/rtems/rtos/rtems.git && cd rtems
git checkout -b upgrade/2026-11 53d56d9494b25ddaf22d6c2868bdcb51d66ae545
git am <this repository>/sw/rtems/patches/rtems/*.patch
./waf configure --rtems-config=<this repository>/sw/rtems/config.ini --prefix=<RTEMS prefix>
./waf && ./waf install
```

Build libbsd next, against the same prefix, with the patches in `../libbsd/`. Applied with `git am` on that
commit, these patches give the same `bsps/` and `cpukit/` trees as the local branch.

| Patch | What it fixes | Needed for |
|---|---|---|
| 0001 bsps/shared/ti_pinmux: support `#pinctrl-cells = <2>` | current device trees use 3-cell `pinctrl-single,pins` entries; without the patch, startup takes an alignment abort | booting with libbsd on any recent BBB DTB |
| 0002 bsps/arm/beagle: map the no-cache sections as Normal memory | they were Device memory, and an unaligned `memcpy` into a DMA buffer aborted | USB mass storage, DMA buffers in general |

The local branch has one more commit, left out here: Eclipse/CCS project files and host-tool build patches (mostly
macOS fixes for the RSB). It changes nothing in the BSP. Both patches are candidates to send upstream.
