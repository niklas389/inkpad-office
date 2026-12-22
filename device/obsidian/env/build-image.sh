#!/bin/sh
# Builds system.sqfs: the arm64 Debian environment Obsidian runs in.
# Needs root, mmdebstrap, qemu-user-static with binfmt (on a non-arm64 host)
# and squashfs-tools. Usage: build-image.sh <outdir>
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?output directory}
work=$(mktemp -d)
mmdebstrap --architectures=arm64 --variant=minbase --include=xvfb,libgtk-3-0t64,libnss3,\
libasound2t64,libgbm1,libxss1,libxtst6,libatspi2.0-0t64,libdrm2,libsecret-1-0,libnotify4,\
fonts-dejavu-core,fonts-noto-core,ca-certificates,dbus,libx11-xcb1,libxdamage1,libxfixes3,\
libxcomposite1,libxrandr2,libxkbcommon0,xkb-data,x11-xkb-utils,procps,strace,python3-minimal,\
python3-xlib,squashfs-tools,curl trixie "$work/root" http://deb.debian.org/debian
chroot "$work/root" useradd -u 101 -m -s /bin/sh obs || true
mkdir -p "$work/root/opt/inkpad" "$work/root/ext" "$work/root/run/obs"
: >"$work/root/etc/resolv.conf"
cp "$here/session.sh" "$here/user-session.sh" "$here/install-obsidian.sh" "$here/../agent/agent.py" "$work/root/opt/inkpad/"
chmod 755 "$work/root/opt/inkpad/"*
find "$work/root/usr/share/locale" "$work/root/usr/share/man" -mindepth 1 -delete
mkdir -p "$out"
# gzip: the device kernel's squashfs has no other decompressor
mksquashfs "$work/root" "$out/system.sqfs" -comp gzip -noappend -quiet -e var/cache/apt -e var/lib/apt/lists
echo "built $out/system.sqfs"
