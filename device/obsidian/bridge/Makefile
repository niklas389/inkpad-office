# Cross build for the InkPad One (armhf). Needs gcc-arm-linux-gnueabihf and a
# sysroot from ../../sysroot/make-sysroot.sh. `make sim` builds a host test
# binary that runs the same code against a fake InkView (ivstub.c).
CROSS   ?= arm-linux-gnueabihf-
SYSROOT ?= ../../sysroot/root
CFLAGS  ?= -O2 -Wall -Wextra -std=gnu11
ARMFLAGS := -mcpu=cortex-a55 -mfpu=neon-fp-armv8 -mfloat-abi=hard
LDFLAGS += -Wl,-rpath-link,$(SYSROOT)/usr/lib -Wl,--allow-shlib-undefined

obsidian.app: bridge.c iv.h
	$(CROSS)gcc $(CFLAGS) $(ARMFLAGS) -o $@ bridge.c $(LDFLAGS) $(SYSROOT)/usr/lib/libinkview.so

sim: bridge-sim
bridge-sim: bridge.c ivstub.c iv.h
	gcc $(CFLAGS) -g -o $@ bridge.c ivstub.c -lm

clean:
	rm -f obsidian.app bridge-sim
.PHONY: clean sim
