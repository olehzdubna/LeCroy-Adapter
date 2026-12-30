SUMMARY = "Starts the LC584 adapter's BBB from the AI-64 and logs its console"
DESCRIPTION = "At the AI-64's boot it reboots the adapter's BBB, then runs the start commands (ad init, ad reset 0, \
id, lc584 init) on every freshly booted BBB over the USB link. Logs the BBB's serial console."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = "file://lc-adapterd file://lc-adapterd.service file://lc-poweroff.shutdown"
S = "${WORKDIR}"

inherit systemd allarch
SYSTEMD_SERVICE:${PN} = "lc-adapterd.service"

do_install() {
	install -D -m 0755 ${WORKDIR}/lc-adapterd ${D}${bindir}/lc-adapterd
	install -D -m 0644 ${WORKDIR}/lc-adapterd.service ${D}${systemd_system_unitdir}/lc-adapterd.service
	install -D -m 0755 ${WORKDIR}/lc-poweroff.shutdown ${D}${systemd_unitdir}/system-shutdown/lc-poweroff.shutdown
}

FILES:${PN} += "${systemd_unitdir}/system-shutdown"

RDEPENDS:${PN} = "lc-adapter-net python3-core python3-datetime python3-io python3-threading"
