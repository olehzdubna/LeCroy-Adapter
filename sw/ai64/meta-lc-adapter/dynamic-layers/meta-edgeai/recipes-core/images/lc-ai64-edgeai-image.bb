SUMMARY = "BeagleBone AI-64 image for the LC584 adapter: TI's Edge AI image plus the USB-link tools"
DESCRIPTION = "tisdk-edgeai-image (TI SDK full image with the GUI, GStreamer, TIDL and the DSP/accelerator firmware) \
plus packagegroup-lc-adapter: the adapter BBB's USB link, its USB boot, and the test tools."
require recipes-core/images/tisdk-edgeai-image.bb

IMAGE_INSTALL:append = " packagegroup-lc-adapter lc-ai64-edgeai-dtb"
export IMAGE_BASENAME = "lc-ai64-edgeai-image"

# U-Boot boots the kernel itself from extlinux/extlinux.conf on the boot partition, which wic writes; no GRUB (with
# GRUB, U-Boot's EFI memory map offers GRUB the window 0x9e780000-0x9e800000 below OP-TEE, which U-Boot's own page
# tables leave unmapped, and GRUB faults there once the vision apps regions make that the largest free block).
WKS_FILE = "lc-ai64-sdimage-extlinux.wks.in"
# The device tree is the AI-64 one with the edgeai-apps overlay applied (lc-ai64-edgeai-dtb): the DSP/R5F firmware
# needs the vision apps memory map. U-Boot looks for "<fdtdir>/${fdtfile}", fdtfile being ti/k3-j721e-beagleboneai64.dtb,
# and wic takes fdtdir from the folder of the first .dtb listed here: hence the copy in dtb/ first.
IMAGE_BOOT_FILES:append = " Image \
    k3-j721e-beagleboneai64-edgeai-apps.dtb;dtb/k3-j721e-beagleboneai64-edgeai-apps.dtb \
    k3-j721e-beagleboneai64-edgeai-apps.dtb;dtb/ti/k3-j721e-beagleboneai64.dtb \
"
do_image_wic[depends] += "lc-ai64-edgeai-dtb:do_deploy"
