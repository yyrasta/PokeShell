#!/bin/bash
# Capture the standard screenshot set for a build. Usage: tools/ba-shots.sh <source-tree> <outdir> [theme]
# <source-tree> must contain build/pokeshell and the data dirs. Used for before/after comparisons.
SRC=$(cd "$1" && pwd); O=$2; T=${3:-}; mkdir -p "$O"
HERE=$(cd "$(dirname "$0")/.." && pwd)
cd "$SRC"
"$HERE/tools/headless.sh" stop >/dev/null 2>&1; pkill -f fake_hyprland; pkill -f "build/pokeshell"; sleep .4
"$HERE/tools/headless.sh" start > /tmp/ps-env.sh
echo "export POKESHELL_DATA=$SRC HOME=/tmp/ps-home-$$ HYPRLAND_INSTANCE_SIGNATURE=fake" >> /tmp/ps-env.sh
source /tmp/ps-env.sh; mkdir -p "$HOME"
python3 "$HERE/tools/fake_hyprland.py" HEADLESS-1 >/tmp/fakehypr.log 2>&1 &
sleep .6
"$SRC/build/pokeshell" >/tmp/ps.out 2>&1 &
for i in $(seq 40); do grep -q READY /tmp/ps.out 2>/dev/null && break; sleep 0.1; done
C="$SRC/build/pokeshell"
[ -n "$T" ] && $C ctl theme set name=$T >/dev/null && sleep .8
for l in island dock sidebar minimal; do $C ctl layout set name=$l >/dev/null; sleep .8; grim "$O/bar-$l.png"; done
$C ctl layout set name=island >/dev/null; sleep .6
$C ctl launcher open >/dev/null; sleep .8; grim "$O/launcher.png"; $C ctl launcher close >/dev/null; sleep .3
$C ctl launcher query text=li >/dev/null; sleep .8; grim "$O/launcher-search.png"; $C ctl launcher close >/dev/null; sleep .3
$C ctl panel toggle >/dev/null; sleep .8; grim "$O/panel.png"; $C ctl panel close >/dev/null; sleep .3
for pg in 0 1 2 3 5; do $C ctl settings open page=$pg >/dev/null; sleep .7; grim "$O/settings-$pg.png"; done; $C ctl settings close >/dev/null; sleep .4
$C ctl notify app=Mail summary="Anaya sent you a file" body="design-final-v3.zip (14 MB) is ready" actions=Open >/dev/null
$C ctl notify app=System summary="Battery low" body="12% remaining, plug in soon" urgency=2 >/dev/null; sleep .9; grim "$O/toasts.png"
$C ctl notify.close id=1 >/dev/null; $C ctl notify.close id=2 >/dev/null
$C ctl osd show kind=volume value=0.62 >/dev/null; sleep .8; grim "$O/osd.png"
"$HERE/tools/headless.sh" stop >/dev/null 2>&1; pkill -f fake_hyprland; pkill -f "build/pokeshell"
