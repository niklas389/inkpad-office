#!/bin/sh
# Runs the Self-hosted LiveSync command line client beside InkPad Notes.
#
#   livesync.sh <state folder> <vault> <app's process id>
#
# Started by the app (livesync.cpp) whenever it is in use, and gone when it is
# not: an open connection keeps Wi-Fi on, and Wi-Fi keeps the device awake.
# The app says what it wants in <state>/want:
#   run    sync
#   send   the app was left after something was written: send that, then end
#   stop   end now
# First set-up: the state folder holds setup.txt (setup URI, then its
# passphrase); it is deleted once used. What this script is doing is one line
# in <state>/status: "<word> <seconds since 1970>".
here=$(cd "$(dirname "$0")" && pwd)
state=$1 vault=$2 app=$3
log=$state/livesync.log
umask 077
mkdir -p "$state/db" || exit 1
echo "$app" > "$state/app.pid"

# one at a time; a copy that still runs reads the same wishes. The name is
# checked because the number may belong to something else after a restart.
if [ -f "$state/pid" ] && tr '\0' ' ' < "/proc/$(cat "$state/pid")/cmdline" 2>/dev/null | grep -q livesync.sh; then exit 0; fi
echo $$ > "$state/pid"
# clients without a script: left by v21, or by a script that was killed
for p in /proc/[0-9]*; do
    if tr '\0' ' ' < "$p/cmdline" 2>/dev/null | grep -qF "index.cjs $state/db "; then kill -TERM "${p#/proc/}"; fi
done

say() { echo "$1 $(date +%s)" > "$state/status"; }
# These end the shell they run in (exec), so call them with & or in ( ). With
# & the shell becomes the client itself; without exec $! would only be a shell
# in between, and ending that leaves the client running for good (as in v21).
client() { export LD_LIBRARY_PATH= HOME="$state"; exec "$here/node" --max-old-space-size=${LIVESYNC_MB:-384} "$here/client/dist/index.cjs" "$@"; }
cli() { client "$state/db" --settings "$state/settings.json" --vault "$vault" "$@"; }
alive() { kill -0 "$(cat "$state/app.pid" 2>/dev/null)" 2>/dev/null; }
want() {
    w=stop
    read -r w < "$state/want"
    # the app crashed or was killed: it could not say so
    if [ "$w" = run ] && ! alive; then w=send; fi
}
child=
end_child() {  # at most 10 s, whatever the network does
    [ -n "$child" ] || return
    kill -TERM "$child" 2>/dev/null
    n=0; while [ $n -lt 10 ] && kill -0 "$child" 2>/dev/null; do sleep 1; n=$((n + 1)); done
    kill -KILL "$child" 2>/dev/null
    wait "$child"; child=
}
quit() { end_child; say stopped; rm -f "$state/pid"; echo "ended"; exit 0; }
pause_for() { n=0; while [ $n -lt "$1" ]; do want; [ "$w" = run ] || quit; sleep 1; n=$((n + 1)); done; }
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
    mkdir -p "$state/db" "$vault"
    (client init-settings "$state/settings.json" > /dev/null) &&
        sed -n 2p "$state/setup.txt" | tr -d '\r' | (cli setup "$uri" > /dev/null)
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
    while kill -0 $child 2>/dev/null; do
        sleep 1
        want; [ "$w" = run ] || quit   # starts again the next time
    done
    if wait $child; then child=; touch "$state/ready"; else child=; say retry; pause_for 20; fi
done

after=12   # s of normal running in which the client finds and sends a new file
limit=45   # s to get there at all once the app has been left
pause=5
while :; do
    want; [ "$w" = stop ] && quit
    say starting
    from=$(($(wc -c < "$log") + 1))
    echo "[Daemon] starting"   # what the app reads until the client says more
    # each file is watched on its own, and the system allows only so many
    # watches: then look every 10 s instead (more work, so only if needed)
    if [ -f "$state/polling" ]; then export CHOKIDAR_USEPOLLING=1 CHOKIDAR_INTERVAL=10000; fi
    cli daemon --interval 5 & child=$!
    up=0 left=0 sending=0
    while kill -0 $child 2>/dev/null; do
        sleep 2
        up=$((up + 2))
        want
        case $w in
        run) left=0 sending=0 ;;
        send)
            left=$((left + 2))
            if [ $sending -gt 0 ] || tail -c +$from "$log" | grep -q "Polling mode"; then sending=$((sending + 2)); fi
            if [ $sending -gt $after ]; then
                # a poll that failed meanwhile leaves the note for the next time
                tail -n 3 "$log" | grep -q "Poll error" || rm -f "$state/unsent"
                echo "sent, $left s after the app was left"; quit
            fi
            if [ $left -ge $limit ]; then echo "could not send within $left s"; quit; fi ;;
        *) quit ;;
        esac
        [ -d "$vault" ] || quit   # the storage was handed to a computer
    done
    wait $child; child=
    echo "client ended after $up s"
    if [ ! -f "$state/polling" ] && tail -c +$from "$log" | grep -q ENOSPC; then touch "$state/polling"; echo "too many files to watch"; continue; fi
    [ $up -gt 60 ] && pause=5
    say retry
    pause_for $pause
    [ $pause -lt 60 ] && pause=$((pause * 2))
done
