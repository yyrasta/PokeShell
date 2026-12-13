#!/bin/bash
# Bring up headless sway + fake Hyprland + the shell (test build). Writes env to /tmp/ps-env.sh and prints it.
cd "$(dirname "$0")/.."
tools/headless.sh stop >/dev/null 2>&1; tools/headless.sh start > /tmp/ps-env.sh
if [ "$FAKE" = niri ]; then
  echo 'export POKESHELL_DATA='$PWD' HOME=/tmp/ps-home NIRI_SOCKET=/tmp/ps-headless/niri-fake.sock NIRI_CONFIG=/tmp/ps-home/.config/niri/config.kdl PS_NIRI_BIN='$PWD'/tools/fake_niri_bin.sh' >> /tmp/ps-env.sh
else
  echo 'export POKESHELL_DATA='$PWD' HOME=/tmp/ps-home HYPRLAND_INSTANCE_SIGNATURE=fake' >> /tmp/ps-env.sh
fi
source /tmp/ps-env.sh; rm -rf $HOME/.config/niri $HOME/.local/state/pokeshell/backups; mkdir -p $HOME
pkill -f fake_niri.py; pkill -f fake_hyprland.py; rm -f $XDG_RUNTIME_DIR/niri-fake.log
if [ "$FAKE" = niri ]; then python3 tools/fake_niri.py HEADLESS-1 >/tmp/fakeniri.log 2>&1 &
else python3 tools/fake_hyprland.py HEADLESS-1 >/tmp/fakehypr.log 2>&1 & fi
sleep 0.6
${PS_BIN:-build/pokeshell} >/tmp/ps.out 2>&1 &
echo $! > /tmp/ps.pid
for i in $(seq 30); do grep -q READY /tmp/ps.out 2>/dev/null && break; sleep 0.1; done
cat /tmp/ps-env.sh
