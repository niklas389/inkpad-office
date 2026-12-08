# InkPad launcher build.
#
#   make        device binary (armhf), build/device/bookshelf.app
#   make host   x86_64 build against the host Qt, for UI screenshots
#   make dist   build/inkpad-launcher.zip with the folder layout for the device drive
#
# Variables: see device/probe/Makefile.

QT_HOST     ?= $(HOME)/qt/6.10.3/gcc_64
DEVICE_ROOT ?= $(HOME)/dump/r
CROSS       ?= arm-linux-gnueabihf-

MOC  = $(QT_HOST)/libexec/moc
RCC  = $(QT_HOST)/libexec/rcc
QINC = $(QT_HOST)/include
DLIB = $(DEVICE_ROOT)/usr/lib

SRCS = src/main.cpp src/launcher.cpp src/diag.cpp src/weather.cpp src/planner/calendarstore.cpp src/planner/taskstore.cpp src/planner/icsparser.cpp
MOCS = launcher weather planner/calendarstore planner/taskstore
QT_INCS = -I$(QINC) -I$(QINC)/QtCore -I$(QINC)/QtGui -I$(QINC)/QtQml -I$(QINC)/QtQuick -I$(QINC)/QtNetwork
ICAL_INC    ?= /usr/include/libical
COMMON_FLAGS = -std=c++17 -O2 -fPIC -DQT_NO_DEBUG $(QT_INCS) -I$(ICAL_INC) -Isrc

# -U_TIME_BITS: the device libical uses a 32-bit time_t (see device/planner/Makefile).
DEV_FLAGS = $(COMMON_FLAGS) -DINKPAD_DEVICE -march=armv7-a -mfpu=neon -mfloat-abi=hard -U_TIME_BITS
DEV_LDFLAGS = -pie -L$(DLIB) -Wl,-rpath-link,$(DLIB) -Wl,--allow-shlib-undefined -Wl,--as-needed
# libinkview must be loaded at start (executable stack, see docs/phase0.md).
DEV_LIBS = -lQt6Quick -lQt6Qml -lQt6Network -lQt6Gui -lQt6Core -lical -Wl,--no-as-needed -linkview -Wl,--as-needed

HOST_LDFLAGS = -L$(QT_HOST)/lib -Wl,-rpath,$(QT_HOST)/lib
HOST_LIBS = -lQt6Quick -lQt6Qml -lQt6Network -lQt6Gui -lQt6Core -lical

DEV_OUT  = build/device/bookshelf.app
HOST_OUT = build/host/inkpad-launcher

all: $(DEV_OUT)
host: $(HOST_OUT)

build/gen/moc_%.cpp: src/%.h
	@mkdir -p $(dir $@)
	$(MOC) $(QT_INCS) $< -o $@

build/gen/qrc_launcher.cpp: launcher.qrc $(wildcard qml/*.qml) $(wildcard icons/*.png icons/weather/*.png icons/tags/*.svg icons/ui/*.png)
	@mkdir -p build/gen
	$(RCC) --compress-algo zlib -name launcher launcher.qrc -o $@  # device Qt has no zstd

GEN = $(MOCS:%=build/gen/moc_%.cpp) build/gen/qrc_launcher.cpp

$(DEV_OUT): $(SRCS) $(GEN) $(wildcard src/*.h src/planner/*.h)
	@mkdir -p $(dir $@)
	$(CROSS)g++ $(DEV_FLAGS) $(SRCS) $(GEN) -o $@ $(DEV_LDFLAGS) $(DEV_LIBS)
	$(CROSS)strip $@

$(HOST_OUT): $(SRCS) $(GEN) $(wildcard src/*.h src/planner/*.h)
	@mkdir -p $(dir $@)
	g++ $(COMMON_FLAGS) -I$(QINC)/QtGui/6.10.3 -I$(QINC)/QtGui/6.10.3/QtGui $(SRCS) $(GEN) -o $@ $(HOST_LDFLAGS) $(HOST_LIBS)

dist: $(DEV_OUT)
	rm -rf build/dist && mkdir -p build/dist/system/bin build/dist/system/config
	cp $(DEV_OUT) build/dist/system/bin/bookshelf.app
	cp config/inkpad-launcher.json.example build/dist/system/config/inkpad-launcher.json.example
	cp README.md build/dist/README.md
	cd build/dist && rm -f ../inkpad-launcher.zip && zip -qr ../inkpad-launcher.zip .

clean:
	rm -rf build

.PHONY: all host dist clean
