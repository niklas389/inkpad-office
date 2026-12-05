#!/data/data/com.termux/files/usr/bin/sh
# Copy Samsung Notes files from a rooted tablet to the server.
#
# Runs in Termux (pkg install rsync openssh) and uses `su` to read the
# Samsung Notes app storage. Read-only on the Samsung side: files are copied
# out, nothing in the app's folder is changed.
#
# Configure with environment variables or edit the defaults:
#   NOTES_SERVER   ssh target, e.g. user@server
#   NOTES_REMOTE   destination folder on the server
#   NOTES_PKG      app package (default com.samsung.android.app.notes)
#   NOTES_SERVER=local copies to NOTES_REMOTE on the tablet itself (no ssh)
#
# Schedule, e.g. every 15 minutes with termux-job-scheduler:
#   termux-job-scheduler --script ~/pull-notes.sh --period-ms 900000
set -eu

SERVER=${NOTES_SERVER:?set NOTES_SERVER, e.g. user@server}
REMOTE=${NOTES_REMOTE:-samsung-notes/mirror}
PKG=${NOTES_PKG:-com.samsung.android.app.notes}
APP=${NOTES_APPDIR:-/data/data/$PKG}
STAGE=${NOTES_STAGE:-$HOME/.samsung-notes-stage}
ME=$(id -u):$(id -g)

mkdir -p "$STAGE"

# 1. Copy .sdocx files and the note index out of the app storage.
#    The index is copied together with its -wal/-shm files so that the
#    server sees a consistent database.
su -c "
  set -e
  cd '$APP'
  find . -name '*.sdocx' -type f | while read -r f; do
    d='$STAGE'/\$(dirname \"\$f\")
    mkdir -p \"\$d\"
    if [ ! -e \"\$d/\$(basename \"\$f\")\" ] || [ \"\$f\" -nt \"\$d/\$(basename \"\$f\")\" ]; then
      cp -p \"\$f\" \"\$d/\"
    fi
  done
  mkdir -p '$STAGE/databases'
  for s in '' -wal -shm; do
    if [ -f databases/sdoc.db\$s ]; then cp -p databases/sdoc.db\$s '$STAGE/databases/'; else rm -f '$STAGE/databases/sdoc.db'\$s; fi
  done
  # remove staged files that no longer exist in the app
  cd '$STAGE'
  find . -name '*.sdocx' -type f | while read -r f; do [ -e '$APP'/\"\$f\" ] || rm -f \"\$f\"; done
  chown -R $ME '$STAGE'
"

# 2. Mirror to the server.
if [ "$SERVER" = local ]; then
  mkdir -p "$REMOTE"
  rsync -a --delete "$STAGE"/ "$REMOTE"/
else
  rsync -a --delete "$STAGE"/ "$SERVER:$REMOTE"/
fi
echo "pull-notes: $(find "$STAGE" -name '*.sdocx' | wc -l) notes mirrored to $SERVER:$REMOTE"
