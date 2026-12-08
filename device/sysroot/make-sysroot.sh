#!/bin/sh
# Build a link-time sysroot for armhf apps from a PocketBook rootfs dump.
# Usage: make-sysroot.sh <rootfs_a.img | rootfs_a.7z.001> [outdir]
# Needs: debugfs (e2fsprogs), and 7z if given the split archive.
# Only libraries are copied; nothing here is committed (see .gitignore).
set -eu
src=$1
out=${2:-$(dirname "$0")/root}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

case "$src" in
  *.7z.001)
    base=${src%.001}
    cat "$base".0* > "$work/rootfs.7z"
    7z x -y -o"$work" "$work/rootfs.7z" >/dev/null
    rm "$work/rootfs.7z"
    img=$(ls "$work"/*.img | head -1)
    ;;
  *) img=$src ;;
esac

mkdir -p "$out/usr"
# /lib is a symlink to usr/lib on the device
debugfs -R "rdump /usr/lib $out/usr" "$img" 2>/dev/null
ln -sfn usr/lib "$out/lib"
echo "sysroot ready: $out ($(du -sh "$out" | cut -f1))"
