# With the scope screen in the image (LC_SW_SRC set, packagegroup-lc-adapter), the boot splash stays installed but
# does not start at boot. When psplash quits at the end of the boot it sets the console back to text mode (KD_TEXT),
# and the kernel console then takes the display back from the scope screen (the fbdev helper restores its own mode
# even over a DRM master in that case). In fbcon's own mode the scope screen's next page flip took it back; in any
# other mode (1600x1200 for the iPad 3 panel, lc-scopegui's kms.json) every flip fails and the console stays.
python () {
    if d.getVar('LC_SW_SRC'):
        d.setVar('SYSTEMD_AUTO_ENABLE:' + d.getVar('PN'), 'disable')
}
