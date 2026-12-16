#!/bin/bash
pkill -x cpustat-app 2>/dev/null
rm -f "$HOME/.local/bin/cpustat" "$HOME/.local/bin/cpustat-app" \
      "$HOME/.local/share/icons/hicolor/scalable/apps/cpustat.svg" \
      $HOME/.local/share/icons/hicolor/*x*/apps/cpustat.png \
      "$HOME/.local/share/applications/cpustat.desktop" \
      "$HOME/.config/autostart/cpustat.desktop"
echo "cpustat removed."
