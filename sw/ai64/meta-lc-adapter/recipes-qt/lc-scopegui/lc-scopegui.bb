SUMMARY = "Scope screen for the LC584 adapter"
DESCRIPTION = "sw/scopegui: the scope's screen in the LC-series layout on the AI-64, driven by the front panel's \
keys and knobs from the adapter's panel port over the USB link (docs/20 §7). Built from the repository's sw/ tree, \
which LC_SW_SRC in local.conf names (README)."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

DEPENDS = "qtbase"

inherit qt6-cmake externalsrc systemd

# started at boot in place of TI's Edge AI demo (edgeai-init.bbappend, emptty_%.bbappend)
SRC_URI = "file://scopegui.service file://kms.json"
CONFFILES:${PN} = "${sysconfdir}/scopegui/kms.json"
SYSTEMD_SERVICE:${PN} = "scopegui.service"

# sw/scopegui with its neighbours sw/ui, sw/panel, sw/math and sw/scopepanel, which it compiles in
EXTERNALSRC = "${LC_SW_SRC}"
EXTERNALSRC_BUILD = "${WORKDIR}/build"
OECMAKE_SOURCEPATH = "${S}/scopegui"

python () {
    if not d.getVar('LC_SW_SRC'):
        raise bb.parse.SkipRecipe('set LC_SW_SRC in local.conf to a copy of the repository\'s sw/ directory')
}

RDEPENDS:${PN} = "qtbase-plugins liberation-fonts"

do_install:append() {
	install -D -m 0644 ${WORKDIR}/scopegui.service ${D}${systemd_system_unitdir}/scopegui.service
	install -D -m 0644 ${WORKDIR}/kms.json ${D}${sysconfdir}/scopegui/kms.json
}
