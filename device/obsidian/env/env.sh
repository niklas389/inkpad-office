#!/bin/sh
# Obsidian environment for the InkPad One. Run as root on the device:
#   sh /mnt/ext1/applications/obsidian/env.sh start | stop | status | install | info
# Nothing outside this folder and /tmp is changed. `stop` (or a reboot)
# removes every mount again.
APP=$(cd "$(dirname "$0")" && pwd)
M=/tmp/obs/root
RUN=/tmp/obs/run
LOG=$APP/env.log
HOME_MB=${HOME_MB:-2048}

say() { echo "$*"; echo "$(date '+%H:%M:%S') $*" >>"$LOG"; }
mounted() { grep -q " $1 " /proc/mounts; }

loopmount() { # type options image dir
    mount -t "$1" -o "loop,$2" "$3" "$4" 2>>"$LOG" && return 0
    L=$(losetup -f) && losetup "$L" "$3" && mount -t "$1" -o "$2" "$L" "$4"
}

mount_all() {
    mkdir -p "$M" "$RUN"
    chmod 777 "$RUN"
    if ! mounted "$M"; then
        loopmount squashfs ro "$APP/system.sqfs" "$M" || { say "cannot mount system.sqfs"; return 1; }
    fi
    if [ ! -f "$APP/home.img" ]; then
        say "creating home.img (${HOME_MB} MB), this takes a minute"
        dd if=/dev/zero of="$APP/home.img" bs=1M count="$HOME_MB" 2>>"$LOG" || return 1
        mkfs.ext4 -F -q -L obshome "$APP/home.img" >>"$LOG" 2>&1 || { say "mkfs.ext4 failed"; return 1; }
    fi
    mounted "$M/home" || loopmount ext4 noatime "$APP/home.img" "$M/home" || { say "cannot mount home.img"; return 1; }
    mounted "$M/proc" || mount -t proc proc "$M/proc"
    mounted "$M/sys" || mount -t sysfs sysfs "$M/sys"
    mounted "$M/dev" || mount -o bind /dev "$M/dev"
    mounted "$M/dev/pts" || mount -o bind /dev/pts "$M/dev/pts"
    mounted "$M/dev/shm" || mount -o bind /dev/shm "$M/dev/shm"
    mounted "$M/tmp" || mount -t tmpfs -o mode=1777 tmpfs "$M/tmp"
    mounted "$M/run" || { mount -t tmpfs -o mode=755 tmpfs "$M/run"; mkdir -p "$M/run/obs"; }
    mounted "$M/run/obs" || mount -o bind "$RUN" "$M/run/obs"
    mounted "$M/ext" || mount -o bind "$APP" "$M/ext"
    # name servers of the device, for sync and updates
    for f in /etc/resolv.conf /var/etc/resolv.conf /tmp/resolv.conf; do
        if [ -s "$f" ] && ! mounted "$M/etc/resolv.conf"; then
            mount -o bind "$(readlink -f "$f")" "$M/etc/resolv.conf" 2>>"$LOG"
        fi
    done
    return 0
}

umount_all() {
    for d in etc/resolv.conf ext run/obs run tmp dev/shm dev/pts dev sys proc home ""; do
        mounted "$M${d:+/$d}" && umount "$M${d:+/$d}" 2>>"$LOG"
    done
    if mounted "$M"; then say "some mounts are still busy:"; grep " $M" /proc/mounts | tee -a "$LOG"; return 1; fi
    return 0
}

stop_procs() {
    # everything that runs inside the environment has its root there
    for sig in TERM KILL; do
        found=0
        for p in /proc/[0-9]*; do
            r=$(readlink "$p/root" 2>/dev/null)
            if [ "$r" = "$M" ]; then kill -$sig "${p#/proc/}" 2>/dev/null; found=1; fi
        done
        [ $found = 0 ] && break
        sleep 2
    done
}

case "$1" in
start)
    if [ -S "$RUN/bridge.sock" ] && [ -f "$RUN/session.pid" ] && kill -0 "$(cat "$RUN/session.pid")" 2>/dev/null; then
        say "already running"; exit 0
    fi
    : >"$LOG"
    say "start: kernel $(uname -r) $(uname -m), page size $(getconf PAGESIZE 2>/dev/null) $(grep -m1 KernelPageSize /proc/self/smaps 2>/dev/null | tr -s " "), user $(id -u)"
    say "memory: $(grep -E 'MemTotal|MemAvailable' /proc/meminfo | tr -s ' ' | tr '\n' ' ')"
    [ "$(id -u)" = 0 ] || { say "this must run as root"; exit 1; }
    mount_all || exit 1
    if [ ! -x "$M/home/obs/obsidian-app/obsidian" ]; then
        A=$(ls "$APP"/Obsidian-*arm64.AppImage 2>/dev/null | tail -1)
        [ -n "$A" ] || { say "no Obsidian-...-arm64.AppImage in $APP"; exit 1; }
        say "installing $(basename "$A")"
        chroot "$M" /bin/sh /opt/inkpad/install-obsidian.sh "/ext/$(basename "$A")" >>"$LOG" 2>&1 || { say "install failed, see env.log"; exit 1; }
    fi
    rm -f "$RUN"/*.pid "$RUN/bridge.sock"
    [ -f "$APP/env.conf" ] && . "$APP/env.conf"
    export OBS_W OBS_H OBS_SCALE OBS_FLAGS
    TZ=$(cat /etc/timezone 2>/dev/null); [ -n "$TZ" ] && export TZ
    # "start direct" (or OBS_MODE=direct in env.conf): the InkPad app
    # obsidian-direct.app is the display server itself; otherwise the first
    # version with a virtual X screen and obsidian.app
    [ -n "$2" ] && OBS_MODE=$2
    if [ "$OBS_MODE" = direct ]; then
        [ -f "$APP/session-direct.sh" ] || { say "session-direct.sh is missing in $APP"; exit 1; }
        say "mode: direct (open Obsidian direct from the Apps list)"
        setsid chroot "$M" /bin/sh /ext/session-direct.sh >>"$LOG" 2>&1 </dev/null &
    else
        setsid chroot "$M" /bin/sh /opt/inkpad/session.sh >>"$LOG" 2>&1 </dev/null &
    fi
    i=0
    while [ ! -S "$RUN/bridge.sock" ] && [ $i -lt 40 ]; do sleep 0.5; i=$((i + 1)); done
    if [ -S "$RUN/bridge.sock" ]; then say "running. Open Obsidian from the Apps list."; else say "the agent did not start, see $RUN and env.log"; fi
    ;;
stop)
    stop_procs
    umount_all && say "stopped"
    ;;
install)
    # unpack a newer Obsidian-...-arm64.AppImage placed in this folder
    mount_all || exit 1
    A=$(ls "$APP"/Obsidian-*arm64.AppImage 2>/dev/null | tail -1)
    [ -n "$A" ] || { say "no AppImage"; exit 1; }
    chroot "$M" /bin/sh /opt/inkpad/install-obsidian.sh "/ext/$(basename "$A")" 2>&1 | tee -a "$LOG"
    ;;
status|info)
    echo "mounts:"; grep " $M" /proc/mounts
    echo "processes:"
    for p in /proc/[0-9]*; do
        [ "$(readlink "$p/root" 2>/dev/null)" = "$M" ] && echo "  ${p#/proc/} $(tr '\0' ' ' <"$p/cmdline" | cut -c1-70) rss=$(awk '/VmRSS/ {print $2 $3}' "$p/status")"
    done
    grep -E 'MemTotal|MemAvailable' /proc/meminfo
    # copy the environment's logs to the storage folder, to read them over USB
    mkdir -p "$APP/logs" && cp "$RUN"/*.log "$RUN"/agent.out "$APP/logs/" 2>/dev/null
    ;;
*)
    echo "usage: sh env.sh start|stop|status|install"
    ;;
esac
