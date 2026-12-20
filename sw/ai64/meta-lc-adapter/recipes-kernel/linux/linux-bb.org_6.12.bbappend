# USB networking towards the adapter BBB (files/lc-adapter-usb.cfg)
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI += "file://lc-adapter-usb.cfg"
KERNEL_CONFIG_FRAGMENTS += "${WORKDIR}/lc-adapter-usb.cfg"
