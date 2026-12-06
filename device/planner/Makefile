# InkPad planner build.
#
#   make                 device binary (armhf), build/device/inkpad-planner.app
#   make host            x86_64 build against the host Qt, for quick UI tests
#   make test            parser tests on the host (tests/)
#
# Variables: see device/probe/Makefile. ICAL_INC must hold libical 3.0 headers
# (Ubuntu: apt install libical-dev).

QT_HOST     ?= $(HOME)/qt/6.10.3/gcc_64
DEVICE_ROOT ?= $(HOME)/dump/r
CROSS       ?= arm-linux-gnueabihf-
ICAL_INC    ?= /usr/include/libical

MOC  = $(QT_HOST)/libexec/moc
RCC  = $(QT_HOST)/libexec/rcc
QINC = $(QT_HOST)/include
DLIB = $(DEVICE_ROOT)/usr/lib

SRCS = src/main.cpp src/calendarstore.cpp src/icsparser.cpp src/taskstore.cpp src/settings.cpp
MOCS = calendarstore taskstore settings
QT_INCS = -I$(QINC) -I$(QINC)/QtCore -I$(QINC)/QtGui -I$(QINC)/QtQml -I$(QINC)/QtQuick -I$(QINC)/QtNetwork
COMMON_FLAGS = -std=c++17 -O2 -fPIC -DQT_NO_DEBUG $(QT_INCS) -I$(ICAL_INC) -Isrc

# Device: the device's libical uses a 32-bit time_t; Ubuntu's armhf compiler defaults
# to 64-bit time_t, so -U_TIME_BITS is required for an ABI match.
DEV_FLAGS = $(COMMON_FLAGS) -march=armv7-a -mfpu=neon -mfloat-abi=hard -U_TIME_BITS
DEV_LDFLAGS = -pie -L$(DLIB) -Wl,-rpath-link,$(DLIB) -Wl,--allow-shlib-undefined -Wl,--as-needed
# libinkview must be loaded at start (executable stack, see docs/phase0.md).
DEV_LIBS = -lQt6Quick -lQt6Qml -lQt6Network -lQt6Gui -lQt6Core -lical \
           -Wl,--no-as-needed -linkview -Wl,--as-needed

HOST_LDFLAGS = -L$(QT_HOST)/lib -Wl,-rpath,$(QT_HOST)/lib
HOST_LIBS = -lQt6Quick -lQt6Qml -lQt6Network -lQt6Gui -lQt6Core -lical

DEV_OUT  = build/device/inkpad-planner.app
HOST_OUT = build/host/inkpad-planner

all: $(DEV_OUT)
host: $(HOST_OUT)

build/gen/moc_%.cpp: src/%.h
	@mkdir -p build/gen
	$(MOC) $(QT_INCS) $< -o $@

build/gen/qrc_planner.cpp: planner.qrc $(wildcard qml/*.qml)
	@mkdir -p build/gen
	$(RCC) --compress-algo zlib -name planner planner.qrc -o $@  # device Qt has no zstd

GEN = $(MOCS:%=build/gen/moc_%.cpp) build/gen/qrc_planner.cpp

$(DEV_OUT): $(SRCS) $(GEN) $(wildcard src/*.h)
	@mkdir -p $(dir $@)
	$(CROSS)g++ $(DEV_FLAGS) $(SRCS) $(GEN) -o $@ $(DEV_LDFLAGS) $(DEV_LIBS)
	$(CROSS)strip $@

$(HOST_OUT): $(SRCS) $(GEN) $(wildcard src/*.h)
	@mkdir -p $(dir $@)
	g++ $(COMMON_FLAGS) $(SRCS) $(GEN) -o $@ $(HOST_LDFLAGS) $(HOST_LIBS)

build/host/tasksynctest: tests/tasksynctest.cpp src/taskstore.cpp src/taskstore.h build/gen/moc_taskstore.cpp
	@mkdir -p $(dir $@)
	g++ $(COMMON_FLAGS) tests/tasksynctest.cpp src/taskstore.cpp build/gen/moc_taskstore.cpp -o $@ $(HOST_LDFLAGS) -lQt6Network -lQt6Core -lical

# Needs a CalDAV server, see tests/run-tasksync.sh
tasksync: build/host/tasksynctest
	./tests/run-tasksync.sh

build/host/icstest: tests/icstest.cpp src/icsparser.cpp src/icsparser.h
	@mkdir -p $(dir $@)
	g++ $(COMMON_FLAGS) tests/icstest.cpp src/icsparser.cpp -o $@ $(HOST_LDFLAGS) -lQt6Core -lical

test: build/host/icstest
	TZ=Europe/Berlin ./build/host/icstest tests/sample.ics

clean:
	rm -rf build

.PHONY: all host test tasksync clean
