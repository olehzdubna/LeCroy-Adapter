SUMMARY = "BeagleBone AI-64 tools for the LC584 adapter's USB link"
inherit packagegroup

RDEPENDS:${PN} = " \
	lc-adapter-net \
	lc-adapterd \
	lc-bbb-usbboot \
	iperf3 \
	tcpdump \
	ethtool \
	usbutils \
	rsync \
	picocom \
	python3-core \
	python3-pyserial \
	tzdata \
"
# modules, if the kernel has them as modules (lc-adapter-usb.cfg); a built-in driver has no package
# the scope screen, when local.conf names the sources (LC_SW_SRC; without it lc-scopegui is skipped)
RDEPENDS:${PN} += "${@'lc-scopegui' if d.getVar('LC_SW_SRC') else ''}"
RRECOMMENDS:${PN} = "kernel-module-cdc-ether kernel-module-rndis-host kernel-module-cdc-ncm kernel-module-usbmon"
