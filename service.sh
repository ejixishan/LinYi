#!/system/bin/sh
MODDIR="${0%/*}"
PIDFILE="$MODDIR/daemon.pid"
LOGFILE="$MODDIR/daemon.log"

[ -f "$MODDIR/disable" ] && exit 0
if [ -f "$PIDFILE" ]; then
  OLDPID="$(cat "$PIDFILE")"
  if [ -n "$OLDPID" ] && kill -0 "$OLDPID" 2>/dev/null; then
    exit 0
  fi
fi

until [ "$(getprop sys.boot_completed)" = "1" ]; do
  sleep 2
done

: > "$LOGFILE"
"$MODDIR/volume_music_daemon" "$MODDIR/config.conf" >> "$LOGFILE" 2>&1 &
printf '%s\n' "$!" > "$PIDFILE"
