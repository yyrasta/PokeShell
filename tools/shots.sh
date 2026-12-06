#!/bin/bash
# Take screenshots of every UI state in the running dev session. Usage: tools/shots.sh <outdir> <prefix>
source /tmp/ps-env.sh; cd "$(dirname "$0")/.."
O=${1:-/tmp/shots}; P=${2:-ember}; mkdir -p $O; C=build/pokeshell
sleep 0.4; grim $O/$P-bar.png
$C ctl launcher query text=li >/dev/null; sleep 0.5; grim $O/$P-launcher.png; $C ctl launcher close >/dev/null
$C ctl panel toggle >/dev/null; sleep 0.5; grim $O/$P-panel.png; $C ctl panel close >/dev/null
$C ctl notify app=Mail summary="Anaya sent you a file" body="design-final-v3.zip (14 MB) is ready to download" actions=Open >/dev/null
$C ctl notify app=System summary="Battery low" body="12% remaining, plug in soon" urgency=2 >/dev/null; sleep 0.6; grim $O/$P-toasts.png
$C ctl notify.close id=1 >/dev/null; $C ctl notify.close id=2 >/dev/null
$C ctl osd show kind=volume value=0.62 >/dev/null; sleep 0.5; grim $O/$P-osd.png
