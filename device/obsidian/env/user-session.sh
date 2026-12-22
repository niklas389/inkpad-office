#!/bin/sh
# Runs inside the arm64 environment as uid 101.
W=$1
H=$2
export HOME=/home/obs DISPLAY=:5 XDG_RUNTIME_DIR=/run/obs OBS_RUN=/run/obs
export LANG=C.UTF-8
cd "$HOME" || exit 1
echo $$ >/run/obs/session.pid

Xvfb :5 -screen 0 "${W}x${H}x24" -fbdir /run/obs -nocursor -nolisten tcp -noreset \
    >/run/obs/xvfb.log 2>&1 &
echo $! >/run/obs/xvfb.pid
i=0
while [ ! -S /tmp/.X11-unix/X5 ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done

# the agent from the storage folder wins, so it can be updated by copying a file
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
# --no-sandbox: the kernel has no user namespaces. --disable-gpu: software
# drawing into the virtual screen. The debugging port listens on 127.0.0.1 only;
# the agent uses it for pen, touch and text input.
"$APP" --no-sandbox --disable-gpu --disable-smooth-scrolling \
    --force-prefers-reduced-motion --remote-debugging-port=${OBS_CDP_PORT:-9222} \
    --force-device-scale-factor="$OBS_SCALE" $OBS_FLAGS >/run/obs/obsidian.log 2>&1
echo "Obsidian ended with status $?" >>/run/obs/obsidian.log
kill "$(cat /run/obs/agent.pid)" "$(cat /run/obs/xvfb.pid)" 2>/dev/null
