#!/bin/bash
# Installs System Status for the current user (no root needed):
#   - systemstatus      native Qt window with graphs (prebuilt binary, or built from source)
#   - systemstatus-tui  terminal dashboard
# Usage: ./install.sh [--build] [--autostart]
#   --build      build the app from source instead of using/downloading a prebuilt binary
#   --autostart  start the app minimised in the tray at login (keeps recording history)
set -e
cd "$(dirname "$(readlink -f "$0")")"

REPO="esrafilian-amir/SystemStatus"
BIN_DIR="$HOME/.local/bin"
ICON_DIR="$HOME/.local/share/icons/hicolor/scalable/apps"
APP_DIR="$HOME/.local/share/applications"
FORCE_BUILD=0; AUTOSTART=0; ASSUME_YES=0; NO_DEPS=0
for a in "$@"; do
  case "$a" in --build) FORCE_BUILD=1;; --autostart) AUTOSTART=1;; -y|--yes) ASSUME_YES=1;; --no-deps) NO_DEPS=1;; *) echo "unknown option $a"; echo "usage: ./install.sh [--build] [--autostart] [--yes] [--no-deps]"; exit 1;; esac
done
mkdir -p "$BIN_DIR" "$ICON_DIR" "$APP_DIR"

VER=$(head -n1 VERSION 2>/dev/null || echo dev)
sed "s/^VERSION=.*/VERSION=$VER/" systemstatus-tui > "$BIN_DIR/systemstatus-tui" && chmod 755 "$BIN_DIR/systemstatus-tui"
install -m 644 systemstatus.svg "$ICON_DIR/systemstatus.svg"
for n in 16 24 32 48 64 128 256 512; do   # PNG sizes: panels and window lists look these up first
  d="$HOME/.local/share/icons/hicolor/${n}x${n}/apps"; mkdir -p "$d"
  [ -f "icons/systemstatus-$n.png" ] && install -m 644 "icons/systemstatus-$n.png" "$d/systemstatus.png"
done

# ---- packages: anything that is missing is installed with the system package manager (asks before using sudo)
PM=""; for c in apt-get dnf yum pacman zypper; do command -v "$c" >/dev/null 2>&1 && { PM=$c; break; }; done
case "$PM" in
  apt-get)  RUNTIME_PKGS="libqt6widgets6"; BUILD_PKGS="cmake g++ make pkg-config qt6-base-dev" ;;
  dnf|yum)  RUNTIME_PKGS="qt6-qtbase-gui"; BUILD_PKGS="cmake gcc-c++ make pkgconf-pkg-config qt6-qtbase-devel" ;;
  pacman)   RUNTIME_PKGS="qt6-base";       BUILD_PKGS="cmake gcc make pkgconf qt6-base" ;;
  zypper)   RUNTIME_PKGS="libQt6Widgets6"; BUILD_PKGS="cmake gcc-c++ make pkg-config qt6-base-devel" ;;
esac
install_pkgs() {   # install_pkgs <packages...>: returns non-zero if nothing could be installed
  [ "$NO_DEPS" = 1 ] && { echo "(--no-deps: not installing: $*)"; return 1; }
  [ -n "$PM" ] || { echo "No supported package manager found (apt, dnf, yum, pacman, zypper). Please install: $*"; return 1; }
  echo
  echo "Missing packages needed for the app: $*"
  echo "They will be installed with sudo ($PM)."
  if [ "$ASSUME_YES" != 1 ]; then
    if [ -t 0 ]; then read -rp "Continue? [Y/n] " ans; case "$ans" in [nN]*) return 1;; esac
    else echo "(not interactive: skipping. Re-run with --yes to install automatically.)"; return 1; fi
  fi
  case "$PM" in
    apt-get) ${DRY_RUN:+echo} sudo apt-get update -qq || true; ${DRY_RUN:+echo} sudo apt-get install -y "$@" ;;
    dnf|yum) ${DRY_RUN:+echo} sudo "$PM" install -y "$@" ;;
    pacman)  ${DRY_RUN:+echo} sudo pacman -S --needed --noconfirm "$@" ;;
    zypper)  ${DRY_RUN:+echo} sudo zypper --non-interactive install "$@" ;;
  esac
}
have_build_deps() { command -v cmake >/dev/null && command -v g++ >/dev/null && pkg-config --exists Qt6Widgets 2>/dev/null; }

# ---- native app: 1) binary shipped next to this script (release tarball)  2) latest prebuilt release  3) build from source
HAVE_APP=0
runnable() { [ -x "$1" ] && ! ldd "$1" 2>/dev/null | grep -q "not found"; }
# a prebuilt binary that only lacks shared libraries: install the Qt runtime and test again
runnable_after_deps() { runnable "$1" || { [ -x "$1" ] && install_pkgs $RUNTIME_PKGS && runnable "$1"; }; }
if [ "$FORCE_BUILD" = 0 ]; then
  if [ -x ./systemstatus ] && runnable_after_deps ./systemstatus; then
    install -m 755 ./systemstatus "$BIN_DIR/systemstatus"; HAVE_APP=1
  else
    command -v curl >/dev/null || install_pkgs curl || true
    if command -v curl >/dev/null; then
      tmp=$(mktemp -d)
      if curl -fsSL "https://github.com/$REPO/releases/latest/download/systemstatus-linux-x86_64.tar.gz" -o "$tmp/r.tar.gz" 2>/dev/null \
         && tar -xzf "$tmp/r.tar.gz" -C "$tmp" && runnable_after_deps "$tmp/systemstatus/systemstatus"; then
        install -m 755 "$tmp/systemstatus/systemstatus" "$BIN_DIR/systemstatus"; HAVE_APP=1
        echo "Installed prebuilt systemstatus from the latest GitHub release."
      fi
      rm -rf "$tmp"
    fi
  fi
fi
if [ "$HAVE_APP" = 0 ]; then
  have_build_deps || install_pkgs $BUILD_PKGS || true
  if have_build_deps; then
    echo "Building systemstatus from source..."
    cmake -S app -B app/build -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build app/build -j"$(nproc)" >/dev/null
    install -m 755 app/build/systemstatus "$BIN_DIR/systemstatus"; HAVE_APP=1
  fi
fi

# ---- launcher
if [ "$HAVE_APP" = 1 ]; then
  sed "s|@APP@|$BIN_DIR/systemstatus|" systemstatus.desktop.in > "$APP_DIR/systemstatus.desktop"
  if [ "$AUTOSTART" = 1 ]; then
    mkdir -p "$HOME/.config/autostart"
    sed "s|@APP@|$BIN_DIR/systemstatus --minimized|" systemstatus.desktop.in > "$HOME/.config/autostart/systemstatus.desktop"
  fi
else
  # terminal fallback launcher
  if   command -v gnome-terminal >/dev/null; then T="gnome-terminal --class=systemstatus-tui --title=\"System Status\" --geometry=101x54 --"
  elif command -v xfce4-terminal >/dev/null; then T="xfce4-terminal --title=\"System Status\" --geometry=101x54 -x"
  elif command -v konsole        >/dev/null; then T="konsole -e"
  elif command -v kitty          >/dev/null; then T="kitty --class systemstatus-tui"
  elif command -v alacritty      >/dev/null; then T="alacritty --class systemstatus-tui -e"
  elif command -v xterm          >/dev/null; then T="xterm -class systemstatus-tui -geometry 101x54 -e"
  else T="x-terminal-emulator -e"; fi
  sed -e "s|@TERMINAL@|$T|" -e "s|@BIN@|$BIN_DIR/systemstatus-tui|" systemstatus-tui.desktop.in > "$APP_DIR/systemstatus.desktop"
  echo
  echo "Note: the graphical app was NOT installed (no prebuilt release reachable, and the Qt 6 build tools could not be installed)."
  echo "      Re-run  ./install.sh --yes  to let the installer install the needed packages (it uses sudo), or install them yourself:"
  echo "        ${BUILD_PKGS:-cmake g++ make qt6 development files}"
fi

command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
command -v update-desktop-database >/dev/null && update-desktop-database "$APP_DIR" 2>/dev/null || true

echo
echo "Installed System Status v$VER."
echo "  Terminal:  systemstatus-tui"
[ "$HAVE_APP" = 1 ] && echo "  App:       systemstatus   (or 'System Status' in your application menu; pin it to the taskbar)"
case ":$PATH:" in
  *":$BIN_DIR:"*) ;;
  *) echo "  Note: $BIN_DIR is not on your PATH. Add to ~/.bashrc:  export PATH=\"\$HOME/.local/bin:\$PATH\"" ;;
esac
if [ "$HAVE_APP" = 1 ] && ldd "$BIN_DIR/systemstatus" 2>/dev/null | grep -q "not found"; then
  echo "  Missing runtime libraries: sudo apt install libqt6widgets6"
fi
