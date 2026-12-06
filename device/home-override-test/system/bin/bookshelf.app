#!/bin/sh
# Home screen override test. Logs how monitor.app starts the home screen,
# then runs the stock home screen unchanged. Delete this file to undo.
LOG=/mnt/ext1/system/bin/home-override.log
{
  echo "---- $(date '+%Y-%m-%d %H:%M:%S') pid $$ ppid $PPID $(id)"
  echo "args: $*"
  echo "parent: $(cat /proc/$PPID/comm 2>/dev/null)"
  env | sort
} >> "$LOG" 2>&1
exec /ebrmain/bin/bookshelf.app "$@"
