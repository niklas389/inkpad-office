#!/bin/sh
# Runs inside the arm64 environment as root: unpacks an official Obsidian
# arm64 AppImage into the home image. Used for the first install and for
# installer updates (Obsidian's normal in-app updates need nothing from us).
set -e
IMG=$1
[ -f "$IMG" ] || { echo "no AppImage at $IMG"; exit 1; }
OFF=$(python3 - "$IMG" <<'PY'
import struct, sys
h = open(sys.argv[1], "rb").read(64)
shoff = struct.unpack_from("<Q", h, 0x28)[0]
shentsize, shnum = struct.unpack_from("<HH", h, 0x3A)
print(shoff + shentsize * shnum)
PY
)
mkdir -p /home/obs
rm -rf /home/obs/obsidian-app.new
unsquashfs -q -n -o "$OFF" -d /home/obs/obsidian-app.new "$IMG"
[ -x /home/obs/obsidian-app.new/obsidian ] || { echo "unpack failed"; exit 1; }
rm -rf /home/obs/obsidian-app.old
[ -d /home/obs/obsidian-app ] && mv /home/obs/obsidian-app /home/obs/obsidian-app.old
mv /home/obs/obsidian-app.new /home/obs/obsidian-app
rm -rf /home/obs/obsidian-app.old
chown -R 101:101 /home/obs
echo "Obsidian installed: $(ls /home/obs/obsidian-app/resources/ | tr '\n' ' ')"
