# Our dnsmasq serves no DNS (port=0 in lc-usbboot.conf), so systemd-resolved keeps its stub listener on port 53:
# leave out the recipe's drop-in that switches it off.
do_install:append() {
	rm -f ${D}${sysconfdir}/systemd/resolved.conf.d/dnsmasq-resolved.conf
}
