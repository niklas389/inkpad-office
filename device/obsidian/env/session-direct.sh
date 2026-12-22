#!/bin/sh
# Direct mode, inside the arm64 environment. The InkPad app (obsidian-direct.app)
# is the display server: Obsidian connects to its Wayland socket. No X server.
# First run as root, then again as the unprivileged user (uid 101).
if [ "$1" != user ]; then
    export OBS_SCALE=${OBS_SCALE:-1.75}
    mkdir -p /home/obs && chown 101:101 /home/obs
    chmod 777 /run/obs
    exec setpriv --reuid 101 --regid 101 --clear-groups /bin/sh "$0" user
fi
export HOME=/home/obs XDG_RUNTIME_DIR=/run/obs OBS_RUN=/run/obs LANG=C.UTF-8
export WAYLAND_DISPLAY=wayland-0 OBS_DISPLAY=wayland GDK_BACKEND=wayland
unset DISPLAY
cd "$HOME" || exit 1
echo $$ >/run/obs/session.pid

AGENT=/opt/inkpad/agent.py
[ -f /ext/agent.py ] && AGENT=/ext/agent.py
python3 "$AGENT" >/run/obs/agent.out 2>&1 &
echo $! >/run/obs/agent.pid

APP=$HOME/obsidian-app/obsidian
if [ ! -x "$APP" ]; then
    echo "Obsidian is not installed in the home image" >/run/obs/obsidian.log
    wait
    exit 1
fi
: >/run/obs/obsidian.log
# Obsidian lives as long as the InkPad app does: it starts when the app's
# socket appears and ends when the app closes. The home gesture only puts the
# app in the background, so Obsidian keeps running then.
while :; do
    while [ ! -S /run/obs/wayland-0 ]; do sleep 0.5; done
    echo "$(date +%T) starting Obsidian" >>/run/obs/obsidian.log
    "$APP" --no-sandbox --disable-gpu --ozone-platform=wayland \
        --disable-smooth-scrolling --force-prefers-reduced-motion \
        --remote-debugging-port=${OBS_CDP_PORT:-9222} $OBS_FLAGS >>/run/obs/obsidian.log 2>&1
    echo "$(date +%T) Obsidian ended with status $?" >>/run/obs/obsidian.log
    sleep 2
done
