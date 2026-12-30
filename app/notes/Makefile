# Cross build of InkPad Notes for the InkPad One (armhf, device Qt 6.10.3).
#
# QT_HOST     : host (x86_64) Qt 6.10.3 for headers, moc and rcc
#               (`aqt install-qt linux desktop 6.10.3 linux_gcc_64 -O ~/qt`)
# DEVICE_ROOT : extracted device rootfs (debugfs -R "rdump / <dir>" rootfs_a.img)
# CROSS       : armhf toolchain prefix (Ubuntu: g++-arm-linux-gnueabihf)
#
# Same linking approach as the calendar probe: against the device's own Qt
# libraries, with libinkview.so loaded at start (it needs an executable stack,
# which glibc 2.41 refuses for libraries loaded later).

QT_HOST     ?= $(HOME)/qt/6.10.3/gcc_64
DEVICE_ROOT ?= $(HOME)/dump/fs
CROSS       ?= arm-linux-gnueabihf-

CXX  = $(CROSS)g++
CC   = $(CROSS)gcc
MOC  = $(QT_HOST)/libexec/moc
RCC  = $(QT_HOST)/libexec/rcc
QINC = $(QT_HOST)/include
DLIB = $(DEVICE_ROOT)/usr/lib
CORE = ../../core

DEFS     = -DQT_NO_DEBUG -DQT_CORE_LIB -DQT_GUI_LIB -DQT_QML_LIB -DQT_QUICK_LIB
CXXFLAGS = -std=c++17 -O2 -fPIC -march=armv7-a -mfpu=neon -mfloat-abi=hard -Wall -Wextra \
           $(DEFS) -I$(QINC) -I$(QINC)/QtCore -I$(QINC)/QtGui -I$(QINC)/QtQml -I$(QINC)/QtQuick -I$(QINC)/QtTest -I$(QINC)/QtPdf -I$(QINC)/QtNetwork \
           -I$(CORE)/include -I. -Ibuild
LDFLAGS  = -pie -rdynamic -L$(DLIB) -Wl,-rpath-link,$(DLIB) -Wl,--allow-shlib-undefined \
           -Wl,--as-needed -Wl,--hash-style=gnu
LIBS     = -lQt6Network -lQt6Pdf -lQt6Test -lQt6Quick -lQt6Qml -lQt6Gui -lQt6Core -l:libz.so.1 -Wl,--no-as-needed -linkview -Wl,--as-needed

CORE_SRC = $(wildcard $(CORE)/src/*.cpp)
APP_SRC  = main.cpp notesbackend.cpp pagecanvas.cpp inkbridge.cpp themeicons.cpp pdfpages.cpp \
           fnengine.cpp vaultnotebook.cpp markdownview.cpp livesync.cpp
MOC_HDR  = notesbackend.h pagecanvas.h fnengine.h vaultnotebook.h markdownview.h livesync.h
QJS      = quickjs libregexp libunicode dtoa
OBJS = $(patsubst %.cpp,build/%.o,$(APP_SRC)) \
       $(patsubst $(CORE)/src/%.cpp,build/core_%.o,$(CORE_SRC)) \
       $(patsubst %.h,build/moc_%.o,$(MOC_HDR)) $(QJS:%=build/qjs_%.o) build/qrc_notes.o

OUT = build/inkpad-notes.app

.DELETE_ON_ERROR:
.SECONDARY:

all: $(OUT)

build:
	mkdir -p build

build/moc_%.cpp: %.h | build
	$(MOC) $(DEFS) -I$(QINC) $< -o $@

build/qrc_notes.cpp: notes.qrc $(wildcard qml/*.qml) $(wildcard icons/*.svg) finenotes/finenotes.js | build
	$(RCC) --no-zstd -name notes notes.qrc -o $@

CORE_HDR = $(wildcard $(CORE)/include/inkcore/*.h)

build/%.o: %.cpp $(wildcard *.h) $(CORE_HDR) | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/core_%.o: $(CORE)/src/%.cpp $(CORE_HDR) | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

# third-party code, unchanged: its warnings are not ours
build/qjs_%.o: quickjs/%.c $(wildcard quickjs/*.h) | build
	$(CC) -O2 -fPIC -D_GNU_SOURCE -w -march=armv7-a -mfpu=neon -mfloat-abi=hard -c $< -o $@

build/moc_%.o: build/moc_%.cpp %.h $(CORE_HDR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/qrc_notes.o: build/qrc_notes.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OUT): $(OBJS)
	$(CXX) $^ -o $@ $(LDFLAGS) $(LIBS)
	$(CROSS)strip $@

clean:
	rm -rf build

.PHONY: all clean
