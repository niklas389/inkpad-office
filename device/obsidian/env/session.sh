#!/bin/sh
# Runs inside the arm64 environment as root: prepares it, then starts the
# display, the agent and Obsidian as the unprivileged user (uid 101, the same
# user PocketBook apps run as).
W=${OBS_W:-1404}
H=${OBS_H:-1672}
export OBS_SCALE=${OBS_SCALE:-1.75}
mkdir -p /tmp/.X11-unix && chmod 1777 /tmp/.X11-unix
mkdir -p /home/obs && chown 101:101 /home/obs
chmod 777 /run/obs
exec setpriv --reuid 101 --regid 101 --clear-groups /bin/sh /opt/inkpad/user-session.sh "$W" "$H"
