#!/bin/bash
# Installs cpustat for the current user (no root needed).
set -e
cd "$(dirname "$(readlink -f "$0")")"

BIN_DIR="$HOME/.local/bin"
ICON_DIR="$HOME/.local/share/icons/hicolor/scalable/apps"
APP_DIR="$HOME/.local/share/applications"
mkdir -p "$BIN_DIR" "$ICON_DIR" "$APP_DIR"

install -m 755 cpustat "$BIN_DIR/cpustat"
install -m 644 cpustat.svg "$ICON_DIR/cpustat.svg"

# Pick a terminal emulator for the launcher
if   command -v gnome-terminal >/dev/null; then TERM_CMD="gnome-terminal --class=cpustat --title=\"CPU Stat\" --geometry=101x44 --"
elif command -v xfce4-terminal >/dev/null; then TERM_CMD="xfce4-terminal --title=\"CPU Stat\" --geometry=101x44 -x"
elif command -v konsole        >/dev/null; then TERM_CMD="konsole -e"
elif command -v kitty          >/dev/null; then TERM_CMD="kitty --class cpustat"
elif command -v alacritty      >/dev/null; then TERM_CMD="alacritty --class cpustat -e"
elif command -v xterm          >/dev/null; then TERM_CMD="xterm -class cpustat -geometry 101x44 -e"
else TERM_CMD="x-terminal-emulator -e"; fi

sed -e "s|@TERMINAL@|$TERM_CMD|" -e "s|@BIN@|$BIN_DIR/cpustat|" cpustat.desktop.in > "$APP_DIR/cpustat.desktop"

command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
command -v update-desktop-database >/dev/null && update-desktop-database "$APP_DIR" 2>/dev/null || true

echo "Installed."
echo "  Run:      cpustat"
echo "  Or open:  'CPU Stat' from your application menu (pin it to the taskbar)."
case ":$PATH:" in
  *":$BIN_DIR:"*) ;;
  *) echo "  Note: $BIN_DIR is not on your PATH. Add this to ~/.bashrc:"
     echo "        export PATH=\"\$HOME/.local/bin:\$PATH\"" ;;
esac
