SUMMARY = "Network setup for the LC584 adapter's USB link and USB boot"
DESCRIPTION = "systemd-networkd files for the adapter BBB's CDC Ethernet link (10.58.4.1/24) and its \
RNDIS USB-boot devices (10.58.5.1/24), and a dnsmasq configuration serving BOOTP and TFTP on the latter."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = "file://50-lc-adapter.network file://51-lc-usbboot.network file://lc-usbboot.conf"
S = "${WORKDIR}"

do_install() {
	install -d ${D}${sysconfdir}/systemd/network ${D}${sysconfdir}/dnsmasq.d ${D}/srv/tftp/bbb
	install -m 0644 ${WORKDIR}/50-lc-adapter.network ${WORKDIR}/51-lc-usbboot.network ${D}${sysconfdir}/systemd/network/
	install -m 0644 ${WORKDIR}/lc-usbboot.conf ${D}${sysconfdir}/dnsmasq.d/
}

FILES:${PN} = "${sysconfdir}/systemd/network ${sysconfdir}/dnsmasq.d /srv/tftp"
RDEPENDS:${PN} = "dnsmasq"
