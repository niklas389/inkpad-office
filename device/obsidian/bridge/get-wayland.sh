#!/bin/sh
# Fetches libwayland-server for the device (32-bit ARM, from Debian trixie) and
# its headers into wl-armhf/. The device firmware has libffi but no Wayland
# library, so libwayland-server.so.0 is shipped next to the app.
set -e
cd "$(dirname "$0")"
V=1.23.1-3
mkdir -p wl-armhf/tmp
for p in libwayland-server0 libwayland-dev; do
    f=wl-armhf/tmp/$p.deb
    [ -f "$f" ] || curl -fsSLo "$f" "https://deb.debian.org/debian/pool/main/w/wayland/${p}_${V}_armhf.deb"
    dpkg-deb -x "$f" wl-armhf/tmp/x
done
mkdir -p wl-armhf/lib wl-armhf/include
cp wl-armhf/tmp/x/usr/lib/arm-linux-gnueabihf/libwayland-server.so.0.* wl-armhf/lib/libwayland-server.so.0
cp wl-armhf/tmp/x/usr/include/wayland-server*.h wl-armhf/tmp/x/usr/include/wayland-util.h wl-armhf/tmp/x/usr/include/wayland-version.h wl-armhf/include/
echo "ok: wl-armhf/lib/libwayland-server.so.0"
