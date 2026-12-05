# Cross build for the InkPad One (armhf, glibc 2.41 on device).
# Prerequisites: arm-linux-gnueabihf-gcc (Debian/Ubuntu: gcc-arm-linux-gnueabihf)
# and a sysroot from ../sysroot/make-sysroot.sh.
CROSS   ?= arm-linux-gnueabihf-
CC      := $(CROSS)gcc
SYSROOT ?= ../sysroot/root
CFLAGS  ?= -O2 -Wall -Wextra -std=gnu11 -mcpu=cortex-a55 -mfpu=neon-fp-armv8 -mfloat-abi=hard
# Link against the device's libinkview. Our own code uses the toolchain's
# older glibc, which the device's newer glibc runs.
LDFLAGS += -Wl,-rpath-link,$(SYSROOT)/usr/lib -Wl,--allow-shlib-undefined
LDLIBS  += $(SYSROOT)/usr/lib/libinkview.so -lpthread

inktest.app: inktest.c ivmin.h
	$(CC) $(CFLAGS) -o $@ inktest.c $(LDFLAGS) $(LDLIBS)

clean:
	rm -f inktest.app
.PHONY: clean
