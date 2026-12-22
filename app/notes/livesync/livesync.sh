#!/bin/sh
# Runs the Self-hosted LiveSync command line client beside InkPad Notes.
#
#   livesync.sh <state folder> <vault> <app's process id>
#
# Started by the app (livesync.cpp). First set-up: the state folder holds
# setup.txt (setup URI, then its passphrase); it is deleted once used. After
# that the client runs until the app has been closed for half a minute, so
# that the last strokes still leave the device. What it is doing is one line
# in <state>/status: "<word> <seconds since 1970>".
here=$(cd "$(dirname "$0")" && pwd)
state=$1 vault=$2 app=$3
log=$state/livesync.log
umask 077
mkdir -p "$state/db" || exit 1
echo "$app" > "$state/app.pid"

# one at a time; a copy that still runs has just been told about the new app
if [ -f "$state/pid" ] && kill -0 "$(cat "$state/pid")" 2>/dev/null; then exit 0; fi
echo $$ > "$state/pid"

say() { echo "$1 $(date +%s)" > "$state/status"; }
cli() {
    LD_LIBRARY_PATH= HOME="$state" "$here/node" --max-old-space-size=${LIVESYNC_MB:-384} "$here/client/dist/index.cjs" \
        "$state/db" --settings "$state/settings.json" --vault "$vault" "$@"
}
alive() { kill -0 "$(cat "$state/app.pid" 2>/dev/null)" 2>/dev/null; }
child=
quit() { [ -n "$child" ] && kill -TERM "$child" 2>/dev/null && wait "$child"; say stopped; rm -f "$state/pid"; exit 0; }
trap quit TERM INT HUP

[ -f "$log" ] && [ "$(wc -c < "$log")" -gt 1000000 ] && mv -f "$log" "$log.old"
exec >> "$log" 2>&1
echo "==== $(date) app $app"

fail() { say "$1"; rm -f "$state/pid"; exit 1; }

if [ -f "$state/setup.txt" ]; then
    # The first copy makes the folder equal to the server: never over existing files.
    if [ ! -f "$state/settings.json" ] && [ -n "$(ls -A "$vault" 2>/dev/null)" ]; then rm -f "$state/setup.txt"; fail notempty; fi
    say setup
    uri=$(sed -n 1p "$state/setup.txt" | tr -d '\r\n ')
    rm -rf "$state/settings.json" "$state/ready" "$state/db"
    mkdir -p "$state/db"
    LD_LIBRARY_PATH= HOME="$state" "$here/node" "$here/client/dist/index.cjs" init-settings "$state/settings.json" > /dev/null &&
        sed -n 2p "$state/setup.txt" | tr -d '\r' | cli setup "$uri" > /dev/null
    done=$?
    rm -f "$state/setup.txt"   # holds the passphrase
    [ $done = 0 ] || { rm -f "$state/settings.json"; fail badsetup; }
fi
[ -f "$state/settings.json" ] || fail unset

# The first copy of the vault: the server's state wins, so only into a new folder.
until [ -f "$state/ready" ]; do
    say first
    mkdir -p "$vault"
    cli fetch --force --write-settings & child=$!
    if wait $child; then touch "$state/ready"
    else
        say retry
        n=0; while [ $n -lt 20 ]; do alive || quit; sleep 1; n=$((n + 1)); done
    fi
    child=
    alive || quit
done

pause=5
while :; do
    say starting
    cli daemon --interval 5 & child=$!
    up=0 gone=0
    while kill -0 $child 2>/dev/null; do
        sleep 2
        up=$((up + 2))
        if alive; then gone=0; else gone=$((gone + 2)); [ $gone -ge 30 ] && quit; fi
        [ -d "$vault" ] || quit   # the storage was handed to a computer
    done
    wait $child; child=
    echo "client ended after $up s"
    [ $up -gt 60 ] && pause=5
    say retry
    n=0; while [ $n -lt $pause ]; do alive || quit; sleep 1; n=$((n + 1)); done
    [ $pause -lt 60 ] && pause=$((pause * 2))
done
