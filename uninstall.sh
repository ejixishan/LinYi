#!/system/bin/sh
MODDIR="${0%/*}"
if [ -f "$MODDIR/daemon.pid" ]; then
  PID="$(cat "$MODDIR/daemon.pid")"
  [ -n "$PID" ] && kill "$PID" 2>/dev/null
  rm -f "$MODDIR/daemon.pid"
fi
