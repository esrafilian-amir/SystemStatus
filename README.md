# System Status

![System Status: live CPU, memory, network and disk graphs (dark theme, 96-thread machine)](docs/screenshot.png)

**Version 1.0** (see `VERSION`; `systemstatus-tui --version` and `systemstatus --version` print it)

Lightweight live monitor for Linux: **CPU** (per-thread usage, temperature, frequency), **NVIDIA GPUs** (utilization, video memory, temperature, fan, power, clock), **memory**, **network** and **disks**
(read/write MB/s, active time, capacity, temperature), with smooth, scrolling graphs for any range from 30 seconds to 1 month (drop-down at the top right). The icon in the corner of each graph expands it to the full window; **Esc** or the icon goes back.

* `systemstatus` – "System Status", a native Qt 6 window that follows the desktop dark/light theme, with a switchable top plot (usage / temperature / frequency) and a mean line, drawn by hand (no QtCharts/QML/OpenGL). Light on resources: about 18 MB of private memory (including a full hour of history for 96 threads), no leaks (checked with the address/leak/undefined-behaviour sanitizers), ~0.4% of one core when hidden in the system tray, and roughly 10–15% of one core while the window is open and animating on a 96-thread machine (less on smaller CPUs).
* `systemstatus-tui` – the same idea as a terminal dashboard.

Both read `/sys` and `/proc` directly: no root, no daemon, no database.

## Install

### Option 1: apt repository (recommended: `apt upgrade` keeps it current)

```bash
curl -fsSL https://esrafilian-amir.github.io/SystemStatus/key.gpg | sudo gpg --dearmor -o /etc/apt/keyrings/systemstatus.gpg
echo "deb [signed-by=/etc/apt/keyrings/systemstatus.gpg] https://esrafilian-amir.github.io/SystemStatus stable main" | sudo tee /etc/apt/sources.list.d/systemstatus.list
sudo apt update && sudo apt install systemstatus
```

After that, every `sudo apt update && sudo apt upgrade` installs the newest build (every push to `main` publishes one). Remove with `sudo apt remove systemstatus`.

### Option 2: a single `.deb`

```bash
curl -fsSL -o /tmp/systemstatus.deb https://github.com/esrafilian-amir/SystemStatus/releases/latest/download/systemstatus_amd64.deb
sudo apt install /tmp/systemstatus.deb
```

To update later, run `systemstatus-update` (installed with the package). It compares the newest release with the installed version and installs it if it is newer
(`--check` only reports, `--yes` skips the question).

Both options install `systemstatus` (the window), `systemstatus-tui` (terminal version) and the menu entry **System Status** system-wide. Packages are built on Ubuntu 24.04 (Qt 6.4) for x86-64: they work on Ubuntu 24.04+ and current Linux Mint; older distributions need Option 3. The `pkexec` package (Recommends) is needed only for the Turbo Boost button.

### Option 3: from source or without root (any distribution)

```bash
git clone https://github.com/esrafilian-amir/SystemStatus.git
cd SystemStatus
./install.sh
```

The installer uses, in this order: a binary next to the script → the latest prebuilt GitHub release → a build from source.
It installs anything that is missing (Qt runtime or build tools, curl) with your package manager (apt, dnf, pacman, zypper); it asks before using sudo. Options: `--yes` (no questions), `--no-deps` (never install packages), `--build` (force a source build).
`./install.sh --autostart` starts the app minimised in the tray at login so history keeps recording.
It installs into `~/.local`. Uninstall: `./uninstall.sh`. Do not combine it with the apt package (two copies of the command).

Then run `systemstatus` or open **System Status** from the menu and pin it to the taskbar.

## Releases and the apt repository (for maintainers)

GitHub Actions (`.github/workflows/build.yml`) runs on every push to `main` (except documentation-only changes), on the 1st of every month (03:00 UTC) and by hand from the **Actions** tab. It builds the app, publishes the `latest` release
(tarball plus `systemstatus_amd64.deb`) and, once the one-time setup below is done, also publishes the signed apt repository to GitHub Pages.
The package version is `<VERSION>+<YYYYMMDD>` (for example `1.0+20270101`), so every build is newer than the last and `apt upgrade` picks it up. Change `VERSION` for a new feature release.

One-time setup for the apt repository (the workflow skips it until the secret exists):

1. Create a signing key without a passphrase and print the private key:
   ```bash
   gpg --batch --passphrase '' --quick-generate-key "SystemStatus Repo <esrafilian-amir@users.noreply.github.com>" rsa4096 sign never
   gpg --armor --export-secret-keys "SystemStatus Repo"
   ```
2. GitHub → repository **Settings → Secrets and variables → Actions → New repository secret**: name `GPG_PRIVATE_KEY`, value = the whole printed key. Keep a private backup of the key; if it is lost, users have to add a new public key.
3. **Settings → Pages → Source: GitHub Actions.**
4. Run the workflow once (or just push: every push to `main` runs it). The repository then lives at `https://esrafilian-amir.github.io/SystemStatus/` (`packaging/make-apt-repo.sh` builds and signs it).

## Notes

* History: the last hour is kept at 1 s resolution (30 s … 1 h views), 1 minute means for the last day (10 h and 24 h views) and
  10 minute means for the last month (1 week and 1 month views). All of it is saved to `~/.local/share/systemstatus/history.bin`
  (about 5–6 MB for a 96-thread machine with two GPUs, fixed size) every 30 minutes and when the app quits, so every view continues after a restart
  (the time the app was closed shows as a gap). Delete the file to start over.
  The file is read again at the next start, also after a reboot, and recording continues from there; the **Clear history** button in the
  header deletes the history (in memory and the file) after a confirmation.
  Closing the window hides it to the tray (menu → *Quit* to exit), so history keeps recording. History is only recorded while the app runs:
  to start it minimised at every login, run
  `mkdir -p ~/.config/autostart && sed 's|^Exec=.*|Exec=systemstatus --minimized|' /usr/share/applications/systemstatus.desktop > ~/.config/autostart/systemstatus.desktop`
  (or install with `./install.sh --autostart`).
* Turbo Boost can be switched off permanently from the app (button) or terminal (key **T**). It asks for your password via polkit and writes
  `/etc/tmpfiles.d/systemstatus-no-turbo.conf`; switching it back on removes that file.
* NVIDIA GPUs are read through NVML (`libnvidia-ml.so.1`, part of the NVIDIA driver; nothing to install). It is loaded at run time, so on a machine without an NVIDIA driver the Graphics section simply does not appear. Each GPU has a plot with buttons for utilization, VRAM, temperature, fan, power and clock; a button is greyed out when the card does not report that value (some do not report power or fan). AMD and Intel GPUs are not supported yet.
* Intel temperatures use the `coretemp` driver; AMD `k10temp` is read as a single package sensor.
* NVMe temperatures work out of the box. SATA drive temperatures need the `drivetemp` kernel module: `sudo modprobe drivetemp`.

## Tuning and testing (environment variables)

| Variable | Effect |
|---|---|
| `SYSTEMSTATUS_FPS` | Animation frame rate of the scrolling plots (default 30; lower it to save CPU) |
| `SYSTEMSTATUS_DELAY_MS` | Display buffer in milliseconds (default 500): the plots run this far behind real time so late samples never leave a gap |
| `SYSTEMSTATUS_THEME` | `light` or `dark`: override the desktop theme |
| `SYSTEMSTATUS_RANGE`, `SYSTEMSTATUS_METRIC` | Start on a given range in seconds (30, 60, 300, 1800, 3600, 36000, 86400, 604800, 2592000) or top plot (0 usage, 1 temperature, 2 frequency) |
| `SYSTEMSTATUS_GPU_METRIC` | Start the GPU plots on a metric (0 utilization, 1 VRAM, 2 temperature, 3 fan, 4 power, 5 clock) |
| `SYSTEMSTATUS_CORES` | `1` starts with the per-core list under the CPU plot expanded (it starts collapsed) |
| `SYSTEMSTATUS_HISTORY_FILE` | Use this file for the saved history (default `~/.local/share/systemstatus/history.bin`; screenshot runs use none unless this is set) |
| `SYSTEMSTATUS_EXPAND` | Start with plot number N expanded (0 = CPU, 1 = memory, 2 = network, then the disks, then the GPUs) |
| `SYSTEMSTATUS_SHOT=/path/prefix` | Save screenshots (`-window.png`, `-full.png`) after 20 s and quit (used for testing; runs next to a normal instance) |
| `SYSTEMSTATUS_SHOT_SECS`, `SYSTEMSTATUS_SHOT_SIZE` | With `SYSTEMSTATUS_SHOT`: seconds to wait before the capture (default 20) and window size, for example `1900x1310` |
