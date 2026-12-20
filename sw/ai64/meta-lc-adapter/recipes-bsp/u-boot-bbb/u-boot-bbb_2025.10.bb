SUMMARY = "U-Boot for the LC584 adapter's BBB (AM335x), served by the AI-64 when the BBB boots over USB"
DESCRIPTION = "U-Boot v2025.10 am335x_evm with the adapter's config changes (files/bbb.cfg), the same U-Boot as on \
the BBB's µSD card. Built in the k3r5 multiconfig, whose 32-bit ARM toolchain can build it. Deploys u-boot-spl.bin \
(the MLO without its 520-byte header), u-boot.img and MLO to ${DEPLOY_DIR_IMAGE}/bbb; lc-bbb-usbboot installs the \
first two in the AI-64's /srv/tftp/bbb."
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://Licenses/README;md5=2ca5f2c35c8cc335f0a19756634782f1"

COMPATIBLE_MACHINE = "k3r5"

SRC_URI = "git://source.denx.de/u-boot/u-boot.git;protocol=https;nobranch=1 file://bbb.cfg"
SRCREV = "e50b1e8715011def8aff1588081a2649a2c6cd47"
S = "${WORKDIR}/git"

DEPENDS = "bc-native bison-native flex-native openssl-native"

inherit deploy nopackages

B = "${WORKDIR}/build"

# U-Boot sets its own CPU and float flags, so CC carries no tune flags. Host tools build against the native sysroot.
EXTRA_OEMAKE = 'O=${B} CROSS_COMPILE=${TARGET_PREFIX} CC="${TARGET_PREFIX}gcc ${TOOLCHAIN_OPTIONS}" V=1'
EXTRA_OEMAKE += 'HOSTCC="${BUILD_CC} ${BUILD_CFLAGS} ${BUILD_LDFLAGS}"'
EXTRA_OEMAKE += 'STAGING_INCDIR=${STAGING_INCDIR_NATIVE} STAGING_LIBDIR=${STAGING_LIBDIR_NATIVE}'

do_configure() {
	oe_runmake -C ${S} am335x_evm_defconfig
	cat ${WORKDIR}/bbb.cfg >> ${B}/.config
	oe_runmake -C ${S} olddefconfig
}

do_compile() {
	unset LDFLAGS CFLAGS CPPFLAGS
	oe_runmake -C ${S}
}

do_install[noexec] = "1"

do_deploy() {
	install -d ${DEPLOYDIR}/bbb
	install -m 0644 ${B}/spl/u-boot-spl.bin ${B}/u-boot.img ${B}/MLO ${DEPLOYDIR}/bbb/
}
addtask deploy after do_compile before do_build
