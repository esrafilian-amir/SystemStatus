# System Status (cpustat)

Lightweight live monitor for Linux: **CPU** (per-thread usage, temperature, frequency), **memory**, **network** and **disks**
(read/write MB/s, active time, capacity, temperature), with smooth graphs of the last 30 s – 5 min.

* `cpustat-app` – "System Status", a native Qt 6 window that follows the desktop dark/light theme, with a switchable top plot (usage / temperature / frequency) and a mean line, drawn by hand (no QtCharts/QML/OpenGL). About 3% of *one* core while the window is open and ~0.3% when hidden in the system tray; roughly 12 MB of private memory.
* `cpustat` – the same idea as a terminal dashboard.

Both read `/sys` and `/proc` directly: no root, no daemon, no database.

## Install

```bash
git clone https://github.com/esrafilian-amir/cpustat.git
cd cpustat
./install.sh
```

The installer uses, in this order: a binary next to the script → the latest prebuilt GitHub release → a build from source.
Runtime library for the prebuilt app: `sudo apt install libqt6widgets6`.
The installer installs anything that is missing (Qt runtime or build tools, curl) with your package manager (apt, dnf, pacman, zypper); it asks before using sudo. Options: `--yes` (no questions), `--no-deps` (never install packages), `--build` (force a source build).
`./install.sh --autostart` starts the app minimised in the tray at login so history keeps recording.

Then run `cpustat-app` or open **System Status** from the menu and pin it to the taskbar. Uninstall: `./uninstall.sh`.

## Prebuilt releases

GitHub Actions builds the app once a month (1st, 03:00 UTC) and publishes it as the `latest` release
(`.github/workflows/build.yml`). Run the workflow once from the **Actions** tab to create the first release.

## Notes

* History is kept in memory for 5.5 minutes at 1 s resolution; closing the window hides it to the tray (menu → *Quit* to exit).
* Turbo Boost can be switched off permanently from the app (button) or terminal (key **T**). It asks for your password via polkit and writes
  `/etc/tmpfiles.d/cpustat-no-turbo.conf`; switching it back on removes that file.
* Intel temperatures use the `coretemp` driver; AMD `k10temp` is read as a single package sensor.
* NVMe temperatures work out of the box. SATA drive temperatures need the `drivetemp` kernel module: `sudo modprobe drivetemp`.
