# Host tests for the portable firmware code (docs/17 §5): make -C sw/host [VERBOSE=-v]

CC ?= cc
CFLAGS := -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I../bus -I../model -I../panel -I../ui -I../math -I../board -I.
SRC := test_main.c test_bus.c test_lc584.c test_93xx.c test_panel.c test_ui.c test_math.c test_meas.c test_demod.c test_pers.c test_ddcci.c mock9304.c ../bus/bus.c ../model/m93xx.c ../model/m93xx_init.c ../model/m93xx_fe.c ../model/m93xx_acq.c ../model/m93xx_tcal.c ../model/m93xx_vcal.c ../model/m93xx_iic.c ../model/probus.c ../model/m937x.c ../model/m937x_vcal.c ../model/m93xx_wdadc.c ../model/m937x_tcal.c ../model/model.c ../model/lc584.c ../panel/fp.c ../panel/fp_map.c \
	../ui/ui.c ../ui/autoset.c ../ui/ddcci.c ../ui/ui_draw.c ../ui/font_8x16.c ../ui/font_6x12.c ../ui/wave_sim.c \
	../math/fft.c ../math/wmath.c ../math/wmeas.c ../math/demod.c ../math/wpers.c ../board/clkgen.c ../board/ds3231.c

OBJ := $(patsubst %.c,build/%.o,$(notdir $(SRC)))
PARTS := 0 1 2 3
VPATH := ../bus ../model ../panel ../ui ../math ../board

# the parts run side by side with make -j; together they are all the tests
test: $(PARTS:%=test-%)

test-%: build/tests
	./build/tests $(VERBOSE) $* $(words $(PARTS))

build/tests: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) -lm

build/%.o: %.c $(wildcard ../bus/*.h ../model/*.h ../panel/*.h ../ui/*.h ../math/*.h ../board/clkgen.h ../board/ds3231.h *.h) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -rf build

.PHONY: test clean
