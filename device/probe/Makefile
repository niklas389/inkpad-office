# Cross build of the probe for the InkPad One (32-bit ARM userspace, Qt 6.10.3 on the device).
#
# QT_HOST     : a host (x86_64) Qt 6.10.3 install; provides headers, moc and rcc.
#               e.g. `aqt install-qt linux desktop 6.10.3 linux_gcc_64 -O ~/qt`
# DEVICE_ROOT : the extracted rootfs of the device (contains usr/lib/libQt6*.so).
# CROSS       : armhf GNU toolchain prefix (Ubuntu: g++-arm-linux-gnueabihf).
#
# The binary is linked against the device's own Qt libraries. Headers come from the
# host Qt of the same version; the C++ API and ABI of a Qt release do not depend on
# the CPU architecture, except for qconfig feature flags (see docs/phase0.md).

QT_HOST     ?= $(HOME)/qt/6.10.3/gcc_64
DEVICE_ROOT ?= $(HOME)/dump/r
CROSS       ?= arm-linux-gnueabihf-

CXX  = $(CROSS)g++
MOC  = $(QT_HOST)/libexec/moc
RCC  = $(QT_HOST)/libexec/rcc
QINC = $(QT_HOST)/include
DLIB = $(DEVICE_ROOT)/usr/lib

CXXFLAGS = -std=c++17 -O2 -fPIC -march=armv7-a -mfpu=neon -mfloat-abi=hard \
           -DQT_NO_DEBUG -DQT_CORE_LIB -DQT_GUI_LIB -DQT_QML_LIB -DQT_QUICK_LIB \
           -I$(QINC) -I$(QINC)/QtCore -I$(QINC)/QtGui -I$(QINC)/QtQml -I$(QINC)/QtQuick -Ibuild
LDFLAGS  = -pie -L$(DLIB) -Wl,-rpath-link,$(DLIB) -Wl,--allow-shlib-undefined \
           -Wl,--as-needed -Wl,--hash-style=gnu \
           -Wl,--export-dynamic-symbol=sigaction -Wl,--export-dynamic-symbol=signal
# libinkview.so is marked as needing an executable stack. glibc 2.41 refuses to
# dlopen() such a library later (the pocketbook2 platform plugin needs it), so it
# must be loaded at program start, as the built-in apps do.
LIBS     = -lQt6Quick -lQt6Qml -lQt6Gui -lQt6Core -Wl,--no-as-needed -linkview -Wl,--as-needed

OUT = build/inkpad-probe.app

all: $(OUT)

build/main.moc: main.cpp | build
	$(MOC) $(filter -D%,$(CXXFLAGS)) -I$(QINC) main.cpp -o $@

build/qrc_probe.cpp: probe.qrc Main.qml | build
	$(RCC) -name probe probe.qrc -o $@

build/%.o: %.cpp build/main.moc | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/qrc_probe.o: build/qrc_probe.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OUT): build/main.o build/qrc_probe.o
	$(CXX) $^ -o $@ $(LDFLAGS) $(LIBS)
	$(CROSS)strip $@

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: all clean
