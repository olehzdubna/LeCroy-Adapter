# With the scope screen in the image (LC_SW_SRC set, packagegroup-lc-adapter), Weston's display manager stays
# installed but does not start at boot: scopegui (eglfs) needs the display to itself. Set here rather than as a
# plain assignment because meta-ti-foundational's bbappend sets the same variable.
python () {
    if d.getVar('LC_SW_SRC'):
        d.setVar('SYSTEMD_AUTO_ENABLE:' + d.getVar('PN'), 'disable')
}
