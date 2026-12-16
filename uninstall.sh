#!/bin/bash
pkill -x systemstatus 2>/dev/null
rm -f "$HOME/.local/bin/systemstatus-tui" "$HOME/.local/bin/systemstatus" \
      "$HOME/.local/share/icons/hicolor/scalable/apps/systemstatus.svg" \
      $HOME/.local/share/icons/hicolor/*x*/apps/systemstatus.png \
      "$HOME/.local/share/applications/systemstatus.desktop" \
      "$HOME/.config/autostart/systemstatus.desktop"
echo "System Status removed."
