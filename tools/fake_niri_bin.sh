#!/bin/bash
# Stand-in for `niri validate -c FILE` in the sandbox (real niri is not installable here): checks that braces balance
# and that the file does not contain the marker BADCONFIG. The real binary is used on a real system.
[ "$1" = validate ] && [ "$2" = -c ] || { echo "usage" >&2; exit 2; }
f=$3
grep -q BADCONFIG "$f" && { echo "error: fake parse error (BADCONFIG)" >&2; exit 1; }
o=$(tr -cd '{' < "$f" | wc -c); c=$(tr -cd '}' < "$f" | wc -c)
[ "$o" = "$c" ] || { echo "error: unbalanced braces" >&2; exit 1; }
echo "Config is valid"
