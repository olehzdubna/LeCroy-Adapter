# USB networking towards the adapter BBB (files/lc-adapter-usb.cfg), and I2C over the DisplayPort link: the panel's
# controller takes DDC/CI (docs/20 §7)
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI += "file://lc-adapter-usb.cfg \
	file://0001-drm-bridge-cdns-mhdp8546-add-i2c-over-aux.patch"
KERNEL_CONFIG_FRAGMENTS += "${WORKDIR}/lc-adapter-usb.cfg"
