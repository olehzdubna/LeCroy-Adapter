# With the scope screen in the image (LC_SW_SRC set, packagegroup-lc-adapter), TI's Edge AI demo stays installed
# but does not start at boot: scopegui (eglfs) needs the display to itself. `systemctl start edgeai-init` still
# runs the demo, and stops scopegui while it runs.
python () {
    if d.getVar('LC_SW_SRC'):
        d.setVar('SYSTEMD_AUTO_ENABLE:' + d.getVar('PN'), 'disable')
}
