# cpustat

Live, colour-coded CPU dashboard for the terminal: per-thread temperature and
frequency in three columns, summary line (avg/max temp, avg freq, CPU usage),
and temperature colours derived from the CPU's own thermal limit.

## Install
```bash
git clone <your-repo-url>
cd cpustat
./install.sh
```
Then run `cpustat`, or launch **CPU Stat** from the app menu and pin it to the taskbar.

## Uninstall
```bash
./uninstall.sh
```

## Requirements
- Linux with `/sys` (no extra packages; `lm-sensors` not needed)
- Press **T** in the dashboard to permanently disable/re-enable Intel Turbo Boost (uses sudo; writes `/etc/tmpfiles.d/cpustat-no-turbo.conf`)
- Intel CPU temperatures via the `coretemp` driver (AMD `k10temp` not yet supported: temps show N/A)
- A Unicode-capable terminal
