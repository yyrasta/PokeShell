#!/usr/bin/env bash
# Installs the PokeShell niri binds next to your config and tells you the one line to add. Never edits config.kdl.
# (To let PokeShell add its managed settings file include for you, use Settings -> Backups -> Enable.)
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
dir="${NIRI_CONFIG:+$(dirname "$NIRI_CONFIG")}"; dir="${dir:-${XDG_CONFIG_HOME:-$HOME/.config}/niri}"
mkdir -p "$dir"
[[ -f "$dir/pokeshell-binds.kdl" ]] && cp -v "$dir/pokeshell-binds.kdl" "$dir/pokeshell-binds.kdl.bak.$(date +%s)"
install -m644 "$here/pokeshell-binds.kdl" "$dir/pokeshell-binds.kdl"
if command -v niri >/dev/null; then
  tmp="$(mktemp)"; trap 'rm -f "$tmp"' EXIT
  { [[ -f "$dir/config.kdl" ]] && cat "$dir/config.kdl"; echo 'include "pokeshell-binds.kdl"'; } > "$tmp"
  echo "Checking that your config plus the include still validates..."
  cp "$tmp" "$dir/.pokeshell-check.kdl"
  if niri validate -c "$dir/.pokeshell-check.kdl"; then echo "OK: validates."; else echo "niri rejected it; do NOT add the include yet."; fi
  rm -f "$dir/.pokeshell-check.kdl"
fi
echo
echo "Installed: $dir/pokeshell-binds.kdl"
echo "Now add this as the LAST line of $dir/config.kdl:"
echo '    include "pokeshell-binds.kdl"'
echo "niri reloads on save. If a bind clashes you'll see it in the niri log."
