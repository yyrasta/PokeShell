#!/bin/bash
# Start a private headless sway (+ session dbus) for development/CI. Usage: tools/headless.sh start|stop
# Exports (printed as shell assignments when started): XDG_RUNTIME_DIR, WAYLAND_DISPLAY, DBUS_SESSION_BUS_ADDRESS
set -e
ROOT=${PS_HEADLESS_DIR:-/tmp/ps-headless}
W=${PS_W:-1366}; H=${PS_H:-768}; S=${PS_SCALE:-1}
case "$1" in
start)
  mkdir -p "$ROOT/run" && chmod 700 "$ROOT/run"
  cat > "$ROOT/sway.conf" <<CONF
output * resolution ${W}x${H} scale ${S}
default_border none
CONF
  export XDG_RUNTIME_DIR="$ROOT/run"
  eval "$(dbus-launch --sh-syntax)"
  echo "export DBUS_SESSION_BUS_ADDRESS='$DBUS_SESSION_BUS_ADDRESS'; export DBUS_SESSION_BUS_PID=$DBUS_SESSION_BUS_PID"
  WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman sway -c "$ROOT/sway.conf" >"$ROOT/sway.log" 2>&1 &
  echo $! > "$ROOT/sway.pid"
  for i in $(seq 50); do ls "$XDG_RUNTIME_DIR"/wayland-* >/dev/null 2>&1 && break; sleep 0.1; done
  echo "export XDG_RUNTIME_DIR='$XDG_RUNTIME_DIR'; export WAYLAND_DISPLAY=$(basename $(ls "$XDG_RUNTIME_DIR"/wayland-[0-9] | head -1))"
  ;;
stop)
  [ -f "$ROOT/sway.pid" ] && kill "$(cat $ROOT/sway.pid)" 2>/dev/null || true
  pkill -f "dbus-daemon.*ps-headless" 2>/dev/null || true
  rm -rf "$ROOT"
  ;;
esac
