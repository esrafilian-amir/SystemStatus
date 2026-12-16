#!/bin/bash
# Installs cpustat for the current user (no root needed):
#   - cpustat      terminal dashboard
#   - cpustat-app  native Qt window with graphs (prebuilt binary, or built from source)
# Usage: ./install.sh [--build] [--autostart]
#   --build      build the app from source instead of using/downloading a prebuilt binary
#   --autostart  start the app minimised in the tray at login (keeps recording history)
set -e
cd "$(dirname "$(readlink -f "$0")")"

REPO="esrafilian-amir/cpustat"
BIN_DIR="$HOME/.local/bin"
ICON_DIR="$HOME/.local/share/icons/hicolor/scalable/apps"
APP_DIR="$HOME/.local/share/applications"
FORCE_BUILD=0; AUTOSTART=0
for a in "$@"; do
  case "$a" in --build) FORCE_BUILD=1;; --autostart) AUTOSTART=1;; *) echo "unknown option $a"; exit 1;; esac
done
mkdir -p "$BIN_DIR" "$ICON_DIR" "$APP_DIR"

install -m 755 cpustat "$BIN_DIR/cpustat"
install -m 644 cpustat.svg "$ICON_DIR/cpustat.svg"
for n in 16 24 32 48 64 128 256 512; do   # PNG sizes: panels and window lists look these up first
  d="$HOME/.local/share/icons/hicolor/${n}x${n}/apps"; mkdir -p "$d"
  [ -f "icons/cpustat-$n.png" ] && install -m 644 "icons/cpustat-$n.png" "$d/cpustat.png"
done

# ---- native app: 1) binary shipped next to this script (release tarball)  2) latest prebuilt release  3) build from source
HAVE_APP=0
runnable() { [ -x "$1" ] && ! ldd "$1" 2>/dev/null | grep -q "not found"; }
if [ "$FORCE_BUILD" = 0 ]; then
  if [ -x ./cpustat-app ] && runnable ./cpustat-app; then
    install -m 755 ./cpustat-app "$BIN_DIR/cpustat-app"; HAVE_APP=1
  elif command -v curl >/dev/null; then
    tmp=$(mktemp -d)
    if curl -fsSL "https://github.com/$REPO/releases/latest/download/cpustat-linux-x86_64.tar.gz" -o "$tmp/r.tar.gz" 2>/dev/null \
       && tar -xzf "$tmp/r.tar.gz" -C "$tmp" && [ -x "$tmp/cpustat/cpustat-app" ] && runnable "$tmp/cpustat/cpustat-app"; then
      install -m 755 "$tmp/cpustat/cpustat-app" "$BIN_DIR/cpustat-app"; HAVE_APP=1
      echo "Installed prebuilt cpustat-app from the latest GitHub release."
    fi
    rm -rf "$tmp"
  fi
fi
if [ "$HAVE_APP" = 0 ] && command -v cmake >/dev/null && command -v g++ >/dev/null && pkg-config --exists Qt6Widgets 2>/dev/null; then
  echo "Building cpustat-app from source..."
  cmake -S app -B app/build -DCMAKE_BUILD_TYPE=Release >/dev/null
  cmake --build app/build -j"$(nproc)" >/dev/null
  install -m 755 app/build/cpustat-app "$BIN_DIR/cpustat-app"; HAVE_APP=1
fi

# ---- launcher
if [ "$HAVE_APP" = 1 ]; then
  sed "s|@APP@|$BIN_DIR/cpustat-app|" cpustat-app.desktop.in > "$APP_DIR/cpustat.desktop"
  if [ "$AUTOSTART" = 1 ]; then
    mkdir -p "$HOME/.config/autostart"
    sed "s|@APP@|$BIN_DIR/cpustat-app --minimized|" cpustat-app.desktop.in > "$HOME/.config/autostart/cpustat.desktop"
  fi
else
  # terminal fallback launcher
  if   command -v gnome-terminal >/dev/null; then T="gnome-terminal --class=cpustat --title=\"System Status\" --geometry=101x54 --"
  elif command -v xfce4-terminal >/dev/null; then T="xfce4-terminal --title=\"System Status\" --geometry=101x54 -x"
  elif command -v konsole        >/dev/null; then T="konsole -e"
  elif command -v kitty          >/dev/null; then T="kitty --class cpustat"
  elif command -v alacritty      >/dev/null; then T="alacritty --class cpustat -e"
  elif command -v xterm          >/dev/null; then T="xterm -class cpustat -geometry 101x54 -e"
  else T="x-terminal-emulator -e"; fi
  sed -e "s|@TERMINAL@|$T|" -e "s|@BIN@|$BIN_DIR/cpustat|" cpustat-terminal.desktop.in > "$APP_DIR/cpustat.desktop"
  echo
  echo "Note: the graphical app was NOT installed (no prebuilt release reachable, and no Qt 6 build tools found)."
  echo "      To get it, either install the runtime libs and re-run, or build from source:"
  echo "        sudo apt install qt6-base-dev cmake g++   &&   ./install.sh --build"
fi

command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
command -v update-desktop-database >/dev/null && update-desktop-database "$APP_DIR" 2>/dev/null || true

echo
echo "Installed."
echo "  Terminal:  cpustat"
[ "$HAVE_APP" = 1 ] && echo "  App:       cpustat-app   (or 'System Status' in your application menu; pin it to the taskbar)"
case ":$PATH:" in
  *":$BIN_DIR:"*) ;;
  *) echo "  Note: $BIN_DIR is not on your PATH. Add to ~/.bashrc:  export PATH=\"\$HOME/.local/bin:\$PATH\"" ;;
esac
if [ "$HAVE_APP" = 1 ] && ldd "$BIN_DIR/cpustat-app" 2>/dev/null | grep -q "not found"; then
  echo "  Missing runtime libraries: sudo apt install libqt6widgets6"
fi
