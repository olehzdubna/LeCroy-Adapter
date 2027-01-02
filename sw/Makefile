# Adapter firmware build (docs/17 §5-6). Uses the BSP's pkg-config file.
#   make            build all apps into build/
#   make images     also pack µSD images into $(IMAGES)

RTEMS_PREFIX ?= /work/RTEMS/dest-2026-11
IMAGES ?= /work/RTEMS/images
BSP := arm-rtems7-beagleboneblack
PKG := PKG_CONFIG_PATH=$(RTEMS_PREFIX)/lib/pkgconfig pkg-config $(BSP)
CC := $(RTEMS_PREFIX)/bin/arm-rtems7-gcc

CFLAGS := $(shell $(PKG) --cflags) -std=gnu11 -O2 -g -Wall -Wextra -ffunction-sections -fdata-sections \
	-Iboard -Ibus -Imodel -Ipanel -Inet -Inet/telnetd/include -Isys -Iui -Imath
LDLIBS := $(shell $(PKG) --libs)
LDLIBS_NET := -lftpd -lbsd -lz -lm

BUILD := build
# in the image and its name (mk-uimage.sh), and what "about" says: date, time, commit, + with changes to it in sw/
FW_BUILD := $(shell date '+%F %H:%M') $(shell git rev-parse --short HEAD 2>/dev/null)$(shell git diff --quiet HEAD -- . 2>/dev/null || echo +)
BOARD_DISPLAY := board/i2c.c board/prcm.c board/tda19988.c board/display.c
BOARD_ADAPTER := board/prcm.c board/edma.c board/i2c.c board/gpio.c board/leds.c board/adapter.c board/clkgen.c board/ds3231.c board/mmu.c board/fp_board.c board/tda19988.c board/display.c
PORTABLE := bus/bus.c model/m93xx.c model/m93xx_init.c model/m93xx_fe.c model/m93xx_acq.c model/m93xx_tcal.c model/m93xx_vcal.c model/m93xx_iic.c model/probus.c model/m937x.c model/m937x_vcal.c model/m93xx_wdadc.c model/m937x_tcal.c model/model.c model/lc584.c panel/fp.c panel/fp_map.c math/wmeas.c
UI := ui/ui.c ui/autoset.c ui/ui_draw.c ui/font_8x16.c ui/font_6x12.c
ADAPTERTEST := $(wildcard app/adaptertest/*.c)
NET := net/net.c net/cmdport.c net/waveport.c net/panelport.c sys/update.c
# vendored rtems-net-services telnetd (net/telnetd/README.md), built as is
TELNETD := $(BUILD)/telnetd/telnetd.o $(BUILD)/telnetd/pty.o
# vendored iperf 3.14, the server side (net/iperf3/README.md); exit() ends only its task (net/iperfd.c)
IPERF_SRC := cjson dscp iperf_api iperf_auth iperf_client_api iperf_error iperf_locale iperf_sctp \
	iperf_server_api iperf_tcp iperf_time iperf_udp iperf_util net tcp_info timer units
IPERF := $(IPERF_SRC:%=$(BUILD)/iperf3/%.o) $(BUILD)/iperfd.o

APPS := hdmitest adaptertest

all: $(APPS:%=$(BUILD)/%.exe)

$(BUILD)/hdmitest.exe: app/hdmitest/init.c $(BOARD_DISPLAY) $(wildcard board/*.h)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

$(BUILD)/adaptertest.exe: $(ADAPTERTEST) $(BOARD_ADAPTER) $(PORTABLE) $(UI) $(NET) $(TELNETD) $(IPERF) \
	$(wildcard app/adaptertest/*.h board/*.h bus/*.h model/*.h panel/*.h net/*.h sys/*.h ui/*.h math/*.h)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DFW_BUILD='"$(FW_BUILD)"' -o $@ $(filter %.c %.o,$^) $(LDLIBS_NET) $(LDLIBS)

$(BUILD)/telnetd/%.o: net/telnetd/%.c net/telnetd/include/rtems/telnetd.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wno-unused-parameter -c -o $@ $<

$(BUILD)/iperf3/%.o: net/iperf3/%.c $(wildcard net/iperf3/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Dexit=iperf3_exit -Wno-unused-parameter -Wno-unused-variable -Wno-sign-compare \
	    -Wno-calloc-transposed-args -c -o $@ $<

$(BUILD)/iperfd.o: net/iperfd.c net/net.h $(wildcard net/iperf3/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Inet/iperf3 -c -o $@ $<

test:
	$(MAKE) -C host

# adaptertest runs libbsd next to the adapter: its DTB keeps eMMC and the P9_41 clkout2 hog off
DTB_hdmitest := $(IMAGES)/am335x-boneblack-lc.dtb
DTB_adaptertest := $(IMAGES)/am335x-boneblack-adapter.dtb

$(IMAGES)/am335x-boneblack-%.dtb: rtems/dts/am335x-boneblack-%.dts rtems/dts/am335x-boneblack-lc.dts
	rtems/mk-dtb.sh $@ $<

images: all $(foreach a,$(APPS),$(DTB_$(a)))
	$(foreach a,$(APPS),DTB=$(DTB_$(a)) rtems/mk-sdimage.sh $(BUILD)/$(a).exe $(IMAGES)/bbb-$(a).img &&) true

# In-place update over the network (sys/update.h): upload to the running BBB's µSD, install, reboot.
#   make deploy [APP=adaptertest] [BBB=192.168.1.42] [DEPLOY_DTB=1]
APP ?= adaptertest
BBB ?= 192.168.1.42
deploy: $(BUILD)/$(APP).exe $(if $(DEPLOY_DTB),$(DTB_$(APP)))
	rtems/mk-uimage.sh $< $(BUILD)/$(APP).img
	python3 ../tools/bbbcmd.py $(BBB) 'sd mount'
	curl -sS --fail -T $(BUILD)/$(APP).img ftp://$(BBB)/sd/rtems.new
	$(if $(DEPLOY_DTB),curl -sS --fail -T $(DTB_$(APP)) ftp://$(BBB)/sd/am335x-boneblack.dtb.new)
	python3 ../tools/bbbcmd.py $(BBB) update reboot

clean:
	rm -rf $(BUILD)

.PHONY: all images clean test deploy
