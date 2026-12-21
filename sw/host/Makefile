# Host tests for the portable firmware code (docs/17 §5): make -C sw/host [VERBOSE=-v]

CC ?= cc
CFLAGS := -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I../bus -I../model -I../panel -I../ui -I../math -I.
SRC := test_main.c test_math.c test_demod.c mock9304.c ../bus/bus.c ../model/m93xx.c ../model/m93xx_init.c ../model/m93xx_fe.c ../model/m93xx_acq.c ../model/m93xx_tcal.c ../model/m93xx_vcal.c ../model/m93xx_iic.c ../model/m937x.c ../model/m937x_vcal.c ../model/m93xx_wdadc.c ../model/m937x_tcal.c ../model/model.c ../model/lc584.c ../panel/fp.c ../panel/fp_map.c \
	../ui/ui.c ../ui/ui_draw.c ../ui/font_8x16.c ../ui/font_6x12.c ../ui/wave_sim.c \
	../math/fft.c ../math/wmath.c ../math/demod.c

test: build/tests
	./build/tests $(VERBOSE)

build/tests: $(SRC) $(wildcard ../bus/*.h ../model/*.h ../panel/*.h ../ui/*.h ../math/*.h *.h)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

clean:
	rm -rf build

.PHONY: test clean
