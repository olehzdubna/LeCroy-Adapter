#!/bin/bash
# install.sh: the driver and the tools of linux-gpib for a National Instruments GPIB-USB-HS on Debian 12. Run it as the user who will work with it;
# it asks for the sudo password. It also brings the kernel up to date, because Debian has the headers of the newest one only. Restart afterwards.
set -e
cd "$(dirname "$(readlink -f "$0")")"
V=4.3.7
SUM=b3ff812606865c85b58b012a4218a6fe3b82d177c8c0abc795cb22db41f3ad68
T=linux-gpib-$V.tar.gz
export PATH=$PATH:/usr/sbin:/sbin
step() { echo; echo "== $*"; }

step "packages and the newest kernel"
sudo apt-get update -q
sudo apt-get install -y -q linux-image-amd64 linux-headers-amd64 dkms build-essential bison flex libreadline-dev curl

step "sources"
[ -e $T ] || curl -fL -o $T "https://downloads.sourceforge.net/project/linux-gpib/linux-gpib%20for%203.x.x%20and%202.6.x%20kernels/$V/$T"
echo "$SUM  $T" | sha256sum -c
rm -rf build && mkdir -p build/kernel build/user
tar xzf $T -C build --strip-components=1
tar xzf build/linux-gpib-kernel-$V.tar.gz -C build/kernel --strip-components=1
tar xzf build/linux-gpib-user-$V.tar.gz -C build/user --strip-components=1

step "driver, built again by itself after each kernel update"
if [ -n "$(sudo dkms status linux-gpib/$V)" ]; then sudo dkms remove linux-gpib/$V --all; fi
sudo rm -rf /usr/src/linux-gpib-$V
sudo cp -r build/kernel /usr/src/linux-gpib-$V
sudo cp dkms.conf /usr/src/linux-gpib-$V/
sudo dkms add linux-gpib/$V
K=$(ls -d /lib/modules/*/build | cut -d/ -f4 | sort -V | tail -1)
sudo dkms install linux-gpib/$V -k "$K"

step "library and tools"
(cd build/user && ./configure -q --sysconfdir=/etc --disable-python-binding --disable-guile-binding --disable-perl-binding --disable-php-binding \
	--disable-tcl-binding && make -s -j4 && sudo make -s install) > build/user.log 2>&1 || { tail -20 build/user.log; exit 1; }
sudo cp gpib.conf /etc/gpib.conf
sudo ldconfig
getent group gpib > /dev/null || sudo groupadd --system gpib
sudo usermod -aG gpib "$USER"

step "done: driver for kernel $K"
dkms status linux-gpib
echo "Now restart this computer with the adapter plugged in."
