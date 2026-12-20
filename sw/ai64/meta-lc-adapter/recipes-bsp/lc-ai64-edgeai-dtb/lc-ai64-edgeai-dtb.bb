SUMMARY = "BeagleBone AI-64 device tree with the vision apps memory map (edgeai-apps overlay)"
DESCRIPTION = "Applies k3-j721e-beagleboneai64-edgeai-apps.dtso (the reserved memory and remote core regions the \
edgeai DSP/R5F firmware is linked for) to the kernel's k3-j721e-beagleboneai64.dtb. The image boots the merged \
tree: U-Boot's EFI boot loads the device tree from the boot partition and applies no overlays."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = " \
    file://k3-j721e-beagleboneai64-edgeai-apps.dtso \
    file://k3-j721e-vision-apps-memory-map.dtsi \
"
S = "${WORKDIR}"

COMPATIBLE_MACHINE = "beaglebone-ai64"
PACKAGE_ARCH = "${MACHINE_ARCH}"
DEPENDS = "dtc-native"
inherit deploy

BASE_DTB = "k3-j721e-beagleboneai64.dtb"
OUT = "k3-j721e-beagleboneai64-edgeai-apps"

do_configure[noexec] = "1"
do_compile[depends] += "virtual/kernel:do_deploy"
do_compile() {
    dtc -@ -q -I dts -O dtb -i ${S} -o ${B}/${OUT}.dtbo ${S}/${OUT}.dtso
    fdtoverlay -i ${DEPLOY_DIR_IMAGE}/${BASE_DTB} -o ${B}/${OUT}.dtb ${B}/${OUT}.dtbo
}

do_install() {
    install -d ${D}/boot/dtb/ti
    install -m 0644 ${B}/${OUT}.dtbo ${B}/${OUT}.dtb ${D}/boot/dtb/ti/
}
FILES:${PN} = "/boot/dtb/ti"

do_deploy() {
    install -m 0644 ${B}/${OUT}.dtbo ${B}/${OUT}.dtb ${DEPLOYDIR}/
}
addtask deploy after do_compile before do_build
