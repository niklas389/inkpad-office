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

# Direct mode: the app is the display server (Wayland) itself; see wlc.h.
# Needs ./get-wayland.sh once (device library) and wayland-scanner output in proto/.
WLSRC := wlc.c keymap.c $(wildcard proto/*.c)
obsidian-direct.app: bridge.c iv.h wlc.h $(WLSRC)
	$(CROSS)gcc $(CFLAGS) $(ARMFLAGS) -DWAYLAND -Iproto -Iwl-armhf/include -o $@ bridge.c $(WLSRC) $(LDFLAGS) \
		-Wl,-rpath,/mnt/ext1/applications/obsidian/lib wl-armhf/lib/libwayland-server.so.0 \
		$(SYSROOT)/usr/lib/libinkview.so -lm

sim-direct: bridge-sim-direct
bridge-sim-direct: bridge.c ivstub.c iv.h wlc.h $(WLSRC)
	gcc $(CFLAGS) -g -DWAYLAND -Iproto -o $@ bridge.c ivstub.c $(WLSRC) -lwayland-server -lm

wltest: wltest.c wlc.h $(WLSRC)
	gcc $(CFLAGS) -g -Iproto -o $@ wltest.c $(WLSRC) -lwayland-server -lm

clean:
	rm -f obsidian.app obsidian-direct.app bridge-sim bridge-sim-direct wltest
.PHONY: clean sim
