SUMMARY = "The adapter BBB's U-Boot SPL and u-boot.img in /srv/tftp/bbb, for its USB boot"
DESCRIPTION = "When the BBB's boot ROM can't read the µSD card, it boots over USB: dnsmasq (lc-usbboot.conf) hands \
the ROM u-boot-spl.bin and the SPL u-boot.img, and U-Boot then loads RTEMS from the card."
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-or-later;md5=fed54355545ffd980b814dab4a3b312c"

INHIBIT_DEFAULT_DEPS = "1"
PACKAGE_ARCH = "${MACHINE_ARCH}"

# Built by u-boot-bbb in the k3r5 multiconfig, which deploys to the same folder as this one
do_install[mcdepends] = "mc::k3r5:u-boot-bbb:do_deploy"
do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
	install -d ${D}/srv/tftp/bbb
	install -m 0644 ${DEPLOY_DIR_IMAGE}/bbb/u-boot-spl.bin ${DEPLOY_DIR_IMAGE}/bbb/u-boot.img ${D}/srv/tftp/bbb/
}

FILES:${PN} = "/srv/tftp/bbb"
