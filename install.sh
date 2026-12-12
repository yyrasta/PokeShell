#!/usr/bin/env bash
# PokeShell installer. Builds from this checkout and installs; never touches your existing
# Hyprland/Noctalia config. Run:  ./install.sh [options]
#   --prefix DIR      install prefix (default /usr/local)
#   --no-deps         skip installing build dependencies
#   --no-config       skip installing the Hyprland test config
#   --debug           build with debug info instead of Release
#   --uninstall       remove everything this script installed
#   -h, --help
set -euo pipefail

PREFIX=/usr/local
DEPS=1
CONFIG=1
BUILD_TYPE=Release
UNINSTALL=0
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HYPR_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/hypr"
CONF_NAME=hyprland-pokeshell.lua

c_b=$'\e[1m'; c_g=$'\e[32m'; c_y=$'\e[33m'; c_r=$'\e[31m'; c_0=$'\e[0m'
say()  { printf '%s==>%s %s\n' "$c_b" "$c_0" "$*"; }
warn() { printf '%swarn:%s %s\n' "$c_y" "$c_0" "$*" >&2; }
die()  { printf '%serror:%s %s\n' "$c_r" "$c_0" "$*" >&2; exit 1; }

while [[ $# -gt 0 ]]; do
  case "$1" in
    --prefix) PREFIX="${2:?--prefix needs a value}"; shift 2 ;;
    --no-deps) DEPS=0; shift ;;
    --no-config) CONFIG=0; shift ;;
    --debug) BUILD_TYPE=Debug; shift ;;
    --uninstall) UNINSTALL=1; shift ;;
    -h|--help) sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown option: $1" ;;
  esac
done

[[ $EUID -eq 0 ]] && die "do not run as root; the script uses sudo only where needed"
SUDO=sudo; command -v sudo >/dev/null || die "sudo is required"

if [[ $UNINSTALL -eq 1 ]]; then
  say "Uninstalling from $PREFIX"
  if [[ -f "$HERE/build/install_manifest.txt" ]]; then
    xargs -a "$HERE/build/install_manifest.txt" $SUDO rm -fv
    $SUDO rmdir --ignore-fail-on-non-empty "$PREFIX/share/pokeshell" 2>/dev/null || true
  else
    $SUDO rm -fv "$PREFIX/bin/pokeshell" /etc/pam.d/pokeshell
    $SUDO rm -rfv "$PREFIX/share/pokeshell"
  fi
  rm -fv "$HYPR_DIR/$CONF_NAME"
  say "Done. Your own configs (~/.config/pokeshell, other Hyprland files) were left alone."
  exit 0
fi

# ---------------------------------------------------------------- dependencies
install_deps() {
  . /etc/os-release 2>/dev/null || die "cannot detect distro (no /etc/os-release); rerun with --no-deps"
  local id="${ID:-} ${ID_LIKE:-}"
  case "$id" in
    *fedora*|*rhel*)
      say "Fedora-family: installing build dependencies with dnf"
      $SUDO dnf install -y cmake gcc-c++ ninja-build pkgconf-pkg-config git \
        wayland-devel wayland-protocols-devel libxkbcommon-devel pango-devel cairo-devel \
        fontconfig-devel systemd-devel pulseaudio-libs-devel pam-devel tomlplusplus-devel stb_image-devel librsvg2-devel ;;
    *suse*)
      say "openSUSE-family: installing build dependencies with zypper"
      $SUDO zypper --non-interactive install cmake gcc-c++ ninja pkgconf-pkg-config git \
        wayland-devel wayland-protocols-devel libxkbcommon-devel pango-devel cairo-devel \
        fontconfig-devel systemd-devel libpulse-devel pam-devel tomlplusplus-devel stb-devel librsvg-devel ;;
    *arch*)
      say "Arch-family: installing build dependencies with pacman"
      $SUDO pacman -S --needed --noconfirm base-devel cmake ninja git wayland wayland-protocols \
        libxkbcommon pango cairo fontconfig systemd-libs libpulse pam tomlplusplus stb librsvg ;;
    *debian*|*ubuntu*)
      say "Debian-family: installing build dependencies with apt"
      $SUDO apt-get update
      $SUDO apt-get install -y build-essential cmake ninja-build pkg-config git libwayland-dev \
        wayland-protocols libxkbcommon-dev libpango1.0-dev libcairo2-dev libfontconfig-dev \
        libsystemd-dev libpulse-dev libpam0g-dev libtomlplusplus-dev libstb-dev librsvg2-dev ;;
    *) warn "unknown distro '$id'. Install the equivalents of: cmake ninja pkg-config wayland(-protocols)"
       warn "xkbcommon pango cairo fontconfig libsystemd libpulse pam tomlplusplus stb librsvg (dev packages), then rerun with --no-deps." ;
       return 1 ;;
  esac
}
if [[ $DEPS -eq 1 ]]; then install_deps || die "dependency install failed"; fi

# ----------------------------------------------------------------------- build
GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)
say "Configuring ($BUILD_TYPE)"
cmake -S "$HERE" -B "$HERE/build" "${GEN[@]}" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DCMAKE_INSTALL_PREFIX="$PREFIX"
say "Building"
cmake --build "$HERE/build" -j"$(nproc)"
if [[ -f "$HERE/build/tests/ps_tests" ]]; then
  say "Running unit tests"
  ctest --test-dir "$HERE/build" --output-on-failure
else
  warn "unit tests skipped (doctest not installed); the shell itself built fine"
fi

# --------------------------------------------------------------------- install
say "Installing to $PREFIX (sudo)"
$SUDO cmake --install "$HERE/build"
if [[ $CONFIG -eq 1 ]]; then
  mkdir -p "$HYPR_DIR"
  dest="$HYPR_DIR/$CONF_NAME"
  [[ -f "$dest" ]] && { cp -v "$dest" "$dest.bak.$(date +%s)"; }
  install -m644 "$HERE/packaging/hyprland/$CONF_NAME" "$dest"
  say "Installed test config: $dest"
fi

command -v pokeshell >/dev/null || warn "$PREFIX/bin is not in your PATH"
command -v Hyprland >/dev/null || warn "Hyprland is not installed yet (needed to actually run the shell)"

cat <<MSG

${c_g}PokeShell installed.${c_0}

Try it WITHOUT touching Noctalia or your main Hyprland config:

  A) From a TTY (log out of your current session first, or switch with Ctrl+Alt+F3):
         Hyprland -c $HYPR_DIR/$CONF_NAME

  B) Nested, as a window inside your current session (niri etc.):
         Hyprland -c $HYPR_DIR/$CONF_NAME
     (Noctalia keeps owning notifications there; PokeShell will log a warning and skip its daemon.)

Keys: SUPER+SPACE launcher, SUPER+N control center, SUPER+SHIFT+L lock, SUPER+ALT+1..4 layouts.
Uninstall: ./install.sh --uninstall
MSG
