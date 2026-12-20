SUMMARY = "BeagleBone AI-64 image for the LC584 adapter: TI SDK base image plus the USB-link tools"
require recipes-core/images/tisdk-base-image.bb

IMAGE_INSTALL:append = " packagegroup-lc-adapter"
export IMAGE_BASENAME = "lc-ai64-image"

# U-Boot boots GRUB (EFI) from the boot partition. Without a device tree there it hands the kernel its own control
# tree, which lacks the GPU, video codecs, DSI, PWM and more. U-Boot's EFI boot looks for ${fdtfile} under /dtb first.
IMAGE_EFI_BOOT_FILES:append = " k3-j721e-beagleboneai64.dtb;dtb/ti/k3-j721e-beagleboneai64.dtb"
