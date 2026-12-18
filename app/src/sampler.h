// Reads CPU / disk statistics straight from sysfs/procfs with persistent file
// descriptors (pread at offset 0) so each 1 s sample costs a few hundred tiny syscalls.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "gpu.h"

struct SysFile {
    int fd = -1;
    SysFile() = default;
    SysFile(const SysFile &) = delete;
    SysFile &operator=(const SysFile &) = delete;
    SysFile(SysFile &&o) noexcept : fd(o.fd) { o.fd = -1; }
    SysFile &operator=(SysFile &&o) noexcept {
        if (this != &o) { closeFd(); fd = o.fd; o.fd = -1; }
        return *this;
    }
    ~SysFile() { closeFd(); }
    void closeFd() { if (fd >= 0) { ::close(fd); fd = -1; } }
    bool open(const std::string &p) { closeFd(); fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC); return fd >= 0; }
    bool ok() const { return fd >= 0; }
    ssize_t read(char *buf, size_t n) const {
        if (fd < 0) return -1;
        ssize_t r = ::pread(fd, buf, n - 1, 0);
        if (r >= 0) buf[r] = 0;
        return r;
    }
    long long readLL(long long def = -1) const {
        char b[64];
        if (read(b, sizeof b) <= 0) return def;
        return atoll(b);
    }
};

inline std::string readSmall(const std::string &path) {
    char b[256];
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    ssize_t r = ::read(fd, b, sizeof b - 1);
    ::close(fd);
    if (r <= 0) return {};
    b[r] = 0;
    std::string s(b);
    // squeeze whitespace, trim
    std::string o;
    bool sp = true;
    for (char c : s) {
        if (c == '\n' || c == '\t') c = ' ';
        if (c == ' ') { if (sp) continue; sp = true; } else sp = false;
        o += c;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

inline std::vector<std::string> globPaths(const std::string &pattern) {
    std::vector<std::string> out;
    glob_t g;
    if (::glob(pattern.c_str(), 0, nullptr, &g) == 0)
        for (size_t i = 0; i < g.gl_pathc; i++) out.push_back(g.gl_pathv[i]);
    globfree(&g);
    return out;
}

inline std::string realPath(const std::string &p) {
    char b[PATH_MAX];
    if (!::realpath(p.c_str(), b)) return {};
    return b;
}

inline std::string baseName(const std::string &p) {
    auto i = p.find_last_of('/');
    return i == std::string::npos ? p : p.substr(i + 1);
}

// Difference of two ever-growing kernel counters; 0 if the counter went backwards (device reset, CPU re-plugged).
inline uint64_t counterDelta(uint64_t now, uint64_t before) { return now >= before ? now - before : 0; }

inline double monoNow() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

struct Sensor {
    SysFile f;
    int pkg = 0, core = 0;
    double tempC = NAN;
};

struct ThreadState {
    int id = 0, pkg = 0, core = 0, sensor = -1;
    SysFile freq;
    double tempC = NAN, freqMHz = NAN, usage = 0;
    uint64_t pTot = 0, pIdle = 0;
};

struct DiskState {
    std::string name, model, type;
    uint64_t sizeBytes = 0;
    SysFile stat, tempF;
    uint64_t pr = 0, pw = 0, pt = 0;
    bool primed = false;
    double readMBs = 0, writeMBs = 0, busy = 0, tempC = NAN, respMs = 0;
    uint64_t pRio = 0, pRms = 0, pWio = 0, pWms = 0;
    uint64_t usedBytes = 0, totalBytes = 0;
    std::vector<std::string> mounts;
};

class Sampler {
public:
    // Layout of the scalar history (shared by the writer here and the readers in the window). The numbers are stored in the
    // history file, so the order must not change: the CPU / memory / network metrics, then kPerDisk per disk, then kGpuMetrics per GPU.
    enum Metric { TempAvg, TempMax, TempSock0, TempSock1, CpuUsage, AvgFreq, MemPct, SwapPct, NetRx, NetTx, kBaseMetrics };
    enum DiskMetric { DiskBusy, DiskRead, DiskWrite, DiskTemp, kPerDisk };
    enum GpuMetric { GpuUtil, GpuMem, GpuTemp, GpuFan, GpuPower, GpuClock, kGpuMetrics };   // memory and fan in %, power in W, clock in MHz
    static_assert(kBaseMetrics == 10 && kPerDisk == 4 && kGpuMetrics == 6 && CpuUsage == 4 && MemPct == 6 && NetTx == 9 && DiskTemp == 3 && GpuClock == 5,
                  "this layout is stored in the history file: changing it needs a new file version");
    std::vector<ThreadState> threads;
    std::vector<Sensor> sensors;
    std::vector<DiskState> disks;
    std::vector<GpuState> gpus;   // NVIDIA, empty when there is no driver
    std::string cpuModel;
    double tmaxC = 94, maxFreqMHz = 0, baseFreqMHz = 0, minFreqMHz = 0, curMaxFreqMHz = 0;
    double avgTemp = NAN, maxTemp = NAN, avgFreq = NAN, usage = 0;
    double sockTemp[4] = {NAN, NAN, NAN, NAN};
    // memory (bytes) and network
    uint64_t memTotal = 0, memUsed = 0, memCached = 0, swapTotal = 0, swapUsed = 0;
    double memPct = 0, swapPct = 0;
    double rxMBs = 0, txMBs = 0;
    uint64_t rxTotal = 0, txTotal = 0;

    Sampler() {
        initCpu();
        initDisks();
        gpus = nvml_.open();
        refreshMounts();
        sample();  // primes counters
    }

    int metricCount() const { return kBaseMetrics + kPerDisk * int(disks.size()) + kGpuMetrics * int(gpus.size()); }
    int diskMetric(int disk) const { return kBaseMetrics + kPerDisk * disk; }
    int gpuMetric(int gpu) const { return kBaseMetrics + kPerDisk * int(disks.size()) + kGpuMetrics * gpu; }

    void metrics(std::vector<float> &out) const {
        out.assign(metricCount(), NAN);
        out[TempAvg] = float(avgTemp); out[TempMax] = float(maxTemp);
        out[TempSock0] = float(sockTemp[0]); out[TempSock1] = float(sockTemp[1]);
        out[CpuUsage] = float(usage); out[AvgFreq] = float(avgFreq);
        out[MemPct] = float(memPct); out[SwapPct] = float(swapPct); out[NetRx] = float(rxMBs); out[NetTx] = float(txMBs);
        for (size_t i = 0; i < disks.size(); i++) {
            const int b = diskMetric(int(i));
            out[b + DiskBusy] = float(disks[i].busy); out[b + DiskRead] = float(disks[i].readMBs);
            out[b + DiskWrite] = float(disks[i].writeMBs); out[b + DiskTemp] = float(disks[i].tempC);
        }
        for (size_t i = 0; i < gpus.size(); i++) {
            const int b = gpuMetric(int(i));
            const GpuState &g = gpus[i];
            out[b + GpuUtil] = float(g.util); out[b + GpuMem] = float(g.memPct); out[b + GpuTemp] = float(g.tempC);
            out[b + GpuFan] = float(g.fanPct); out[b + GpuPower] = float(g.powerW); out[b + GpuClock] = float(g.clockMHz);
        }
    }

    // Turbo/boost switch: Intel intel_pstate/no_turbo ("1" = boost off) or the generic cpufreq/boost ("0" = boost off;
    // acpi-cpufreq on AMD/Intel, amd-pstate). Neither present (VMs, some ARM boards): no turbo control is offered.
    std::string turboPath;
    bool turboInverted = false;   // true: file holds 1 for "boost on"
    void detectTurbo() {
        if (access("/sys/devices/system/cpu/intel_pstate/no_turbo", R_OK) == 0) { turboPath = "/sys/devices/system/cpu/intel_pstate/no_turbo"; turboInverted = false; }
        else if (access("/sys/devices/system/cpu/cpufreq/boost", R_OK) == 0) { turboPath = "/sys/devices/system/cpu/cpufreq/boost"; turboInverted = true; }
    }
    bool turboAvailable() const { return !turboPath.empty(); }
    bool turboOff() const { return turboAvailable() && readSmall(turboPath) == (turboInverted ? "0" : "1"); }
    const char *turboOffValue() const { return turboInverted ? "0" : "1"; }
    const char *turboOnValue() const { return turboInverted ? "1" : "0"; }
    static constexpr const char *kTurboConf = "/etc/tmpfiles.d/systemstatus-no-turbo.conf";

    void sample() {
        double now = monoNow();
        double dt = lastT_ > 0 ? now - lastT_ : 1.0;
        if (dt < 0.05) dt = 0.05;
        lastT_ = now;
        sampleCpu();
        sampleDisks(dt);
        sampleMem();
        sampleNet(dt);
        for (GpuState &g : gpus) nvml_.sample(g);
        if (++mountTick_ >= 15) { mountTick_ = 0; refreshMounts(); }
    }

private:
    Nvml nvml_;
    SysFile procStat_, meminfo_, netdev_;
    uint64_t pRx_ = 0, pTx_ = 0, pAllTot_ = 0, pAllIdle_ = 0;
    bool netPrimed_ = false;
    double lastT_ = 0;
    int mountTick_ = 0;
    std::vector<int> idToIdx_;

    void initCpu() {
        std::string info;
        {
            FILE *f = fopen("/proc/cpuinfo", "r");
            char line[512];
            while (f && fgets(line, sizeof line, f)) {
                if (!strncmp(line, "model name", 10)) {
                    char *c = strchr(line, ':');
                    if (c) {
                        info = c + 1;
                        while (!info.empty() && (info.back() == '\n' || info.back() == ' ')) info.pop_back();
                        size_t s = info.find_first_not_of(' ');
                        info = s == std::string::npos ? "" : info.substr(s);
                    }
                    break;
                }
            }
            if (f) fclose(f);
        }
        for (const char *r : {"(R)", "(TM)", "(tm)"}) {
            size_t p;
            while ((p = info.find(r)) != std::string::npos) info.erase(p, strlen(r));
        }
        cpuModel = info;
        procStat_.open("/proc/stat");
        meminfo_.open("/proc/meminfo");
        netdev_.open("/proc/net/dev");

        // sensors
        for (const std::string &h : globPaths("/sys/class/hwmon/hwmon*")) {
            std::string name = readSmall(h + "/name");
            if (name == "coretemp") {
                std::string dev = realPath(h + "/device");
                int pkg = 0;
                size_t dot = dev.find_last_of('.');
                if (dot != std::string::npos) pkg = atoi(dev.c_str() + dot + 1);
                for (const std::string &lab : globPaths(h + "/temp*_label")) {
                    std::string l = readSmall(lab);
                    if (l.rfind("Core ", 0) != 0) continue;
                    Sensor s;
                    s.pkg = pkg;
                    s.core = atoi(l.c_str() + 5);
                    std::string in = lab.substr(0, lab.size() - 6) + "_input";
                    if (!s.f.open(in)) continue;
                    std::string mx = lab.substr(0, lab.size() - 6) + "_max";
                    std::string m = readSmall(mx);
                    if (!m.empty()) tmaxC = atof(m.c_str()) / 1000.0;
                    sensors.push_back(std::move(s));
                }
            }
        }
        if (sensors.empty()) {  // AMD fallback: one package sensor
            for (const std::string &h : globPaths("/sys/class/hwmon/hwmon*")) {
                std::string name = readSmall(h + "/name");
                if (name == "k10temp" || name == "zenpower") {
                    Sensor s;
                    s.pkg = 0; s.core = -1;
                    if (s.f.open(h + "/temp1_input")) { sensors.push_back(std::move(s)); break; }
                }
            }
        }

        // threads
        int maxId = -1;
        for (const std::string &p : globPaths("/sys/devices/system/cpu/cpu[0-9]*")) {
            std::string bn = baseName(p);
            const char *b = bn.c_str() + 3;
            char *end;
            long id = strtol(b, &end, 10);
            if (*end) continue;
            ThreadState t;
            t.id = int(id);
            t.pkg = atoi(readSmall(p + "/topology/physical_package_id").c_str());
            t.core = atoi(readSmall(p + "/topology/core_id").c_str());
            if (!t.freq.open(p + "/cpufreq/scaling_cur_freq")) t.freq.open(p + "/cpufreq/cpuinfo_cur_freq");
            threads.push_back(std::move(t));
            maxId = std::max<int>(maxId, int(id));
        }
        std::sort(threads.begin(), threads.end(), [](const ThreadState &a, const ThreadState &b) { return a.id < b.id; });
        idToIdx_.assign(maxId + 1, -1);
        for (size_t i = 0; i < threads.size(); i++) {
            idToIdx_[threads[i].id] = int(i);
            for (size_t s = 0; s < sensors.size(); s++)
                if (sensors[s].core == -1 || (sensors[s].pkg == threads[i].pkg && sensors[s].core == threads[i].core)) {
                    threads[i].sensor = int(s);
                    break;
                }
        }
        detectTurbo();
        if (!threads.empty()) {
            const std::string cf = "/sys/devices/system/cpu/cpu" + std::to_string(threads[0].id) + "/cpufreq/";
            auto readMHz = [&](const char *file) { const long long khz = atoll(readSmall(cf + file).c_str()); return khz > 0 ? khz / 1000.0 : 0.0; };
            maxFreqMHz = readMHz("cpuinfo_max_freq");
            minFreqMHz = readMHz("cpuinfo_min_freq");     // lowest clock this CPU can run at: the frequency axes start here, not at 0
            baseFreqMHz = readMHz("base_frequency");      // anything above this is turbo
            if (baseFreqMHz <= 0) {                   // no base_frequency file (AMD, older kernels): use the "@ 2.40GHz" of the model name
                size_t at = cpuModel.find('@');
                if (at != std::string::npos) { double g = atof(cpuModel.c_str() + at + 1); if (g > 0.3 && g < 10) baseFreqMHz = g * 1000.0; }
            }
            maxFreqMHz = std::max(maxFreqMHz, readMHz("amd_pstate_max_freq"));   // AMD: the real boost maximum, independent of the boost switch
            // cpuinfo_max_freq drops to the base clock while turbo is disabled, so derive the real maximum from the
            // intel_pstate turbo range: base + (turbo share of the P-states) x 100 MHz bus-clock steps
            long long tp = atoll(readSmall("/sys/devices/system/cpu/intel_pstate/turbo_pct").c_str());
            long long np = atoll(readSmall("/sys/devices/system/cpu/intel_pstate/num_pstates").c_str());
            if (baseFreqMHz > 0 && tp > 0 && np > 0) maxFreqMHz = std::max(maxFreqMHz, baseFreqMHz + std::round(tp * np / 100.0) * 100.0);
        }
    }

    void initDisks() {
        for (const std::string &b : globPaths("/sys/block/*")) {
            std::string n = baseName(b);
            if (n.rfind("loop", 0) == 0 || n.rfind("ram", 0) == 0 || n.rfind("zram", 0) == 0 || n.rfind("dm-", 0) == 0 ||
                n.rfind("sr", 0) == 0 || n.rfind("md", 0) == 0 || n.rfind("nbd", 0) == 0 || n.rfind("fd", 0) == 0)
                continue;
            DiskState d;
            d.name = n;
            d.model = readSmall(b + "/device/model");
            if (d.model.empty()) d.model = n;
            d.sizeBytes = strtoull(readSmall(b + "/size").c_str(), nullptr, 10) * 512ULL;
            bool rot = readSmall(b + "/queue/rotational") == "1";
            d.type = n.rfind("nvme", 0) == 0 ? "NVMe" : (rot ? "HDD" : "SSD");
            d.stat.open(b + "/stat");
            // temperature: NVMe controller hwmon, or drivetemp hwmon on SATA
            std::vector<std::string> cand;
            if (n.rfind("nvme", 0) == 0) {
                size_t p = n.find('n', 4);
                std::string ctrl = p == std::string::npos ? n : n.substr(0, p);
                cand = globPaths("/sys/class/nvme/" + ctrl + "/hwmon*/temp1_input");
            } else {
                cand = globPaths(b + "/device/hwmon/hwmon*/temp1_input");
            }
            if (!cand.empty()) d.tempF.open(cand[0]);
            disks.push_back(std::move(d));
        }
        std::sort(disks.begin(), disks.end(), [](const DiskState &a, const DiskState &b) {
            auto key = [](const std::string &s) { return std::make_pair(s.rfind("nvme", 0) == 0 ? 0 : 1, s); };
            return key(a.name) < key(b.name);
        });
    }

    void sampleCpu() {
        static char buf[65536];
        std::vector<uint64_t> tot(threads.size(), 0), idle(threads.size(), 0);
        uint64_t allTot = 0, allIdle = 0;
        if (procStat_.read(buf, sizeof buf) > 0) {
            for (char *line = buf; line && *line; ) {
                char *nl = strchr(line, '\n');
                if (nl) *nl = 0;
                if (!strncmp(line, "cpu", 3)) {
                    int id = -1;
                    char *p = line + 3;
                    if (*p != ' ') id = int(strtol(p, &p, 10));
                    unsigned long long v[8] = {0};
                    sscanf(p, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
                    uint64_t t = 0;
                    for (int i = 0; i < 8; i++) t += v[i];
                    uint64_t idl = v[3] + v[4];
                    if (id < 0) { allTot = t; allIdle = idl; }
                    else if (id < int(idToIdx_.size()) && idToIdx_[id] >= 0) { tot[idToIdx_[id]] = t; idle[idToIdx_[id]] = idl; }
                }
                line = nl ? nl + 1 : nullptr;
            }
        }
        for (Sensor &s : sensors) {
            long long v = s.f.readLL(-1);
            s.tempC = v >= 0 ? v / 1000.0 : NAN;
        }
        double sumF = 0, curMaxF = 0; int nF = 0;
        for (size_t i = 0; i < threads.size(); i++) {
            ThreadState &t = threads[i];
            t.tempC = t.sensor >= 0 ? sensors[t.sensor].tempC : NAN;
            long long f = t.freq.ok() ? t.freq.readLL(-1) : -1;
            t.freqMHz = f >= 0 ? f / 1000.0 : NAN;
            if (!std::isnan(t.freqMHz)) { sumF += t.freqMHz; nF++; curMaxF = std::max(curMaxF, t.freqMHz); }
            const uint64_t dT = counterDelta(tot[i], t.pTot), dI = counterDelta(idle[i], t.pIdle);
            t.usage = (t.pTot && dT) ? 100.0 * double(dT - std::min(dT, dI)) / double(dT) : 0;
            t.pTot = tot[i]; t.pIdle = idle[i];
        }
        const uint64_t dT = counterDelta(allTot, pAllTot_), dI = counterDelta(allIdle, pAllIdle_);
        usage = (pAllTot_ && dT) ? 100.0 * double(dT - std::min(dT, dI)) / double(dT) : 0;
        pAllTot_ = allTot; pAllIdle_ = allIdle;
        avgFreq = nF ? sumF / nF : NAN;
        curMaxFreqMHz = curMaxF;

        double sum = 0, mx = -1; int n = 0;
        double ss[4] = {0, 0, 0, 0}; int sn[4] = {0, 0, 0, 0};
        for (const Sensor &s : sensors) {
            if (std::isnan(s.tempC)) continue;
            sum += s.tempC; n++;
            mx = std::max(mx, s.tempC);
            int p = std::min(3, std::max(0, s.pkg));
            ss[p] += s.tempC; sn[p]++;
        }
        avgTemp = n ? sum / n : NAN;
        maxTemp = n ? mx : NAN;
        for (int i = 0; i < 4; i++) sockTemp[i] = sn[i] ? ss[i] / sn[i] : NAN;
    }

    void sampleMem() {
        char buf[4096];
        if (meminfo_.read(buf, sizeof buf) <= 0) return;
        uint64_t total = 0, avail = 0, cached = 0, sTotal = 0, sFree = 0;
        for (char *line = buf; line && *line;) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            unsigned long long v = 0;
            if (!strncmp(line, "MemTotal:", 9)) { sscanf(line + 9, "%llu", &v); total = v; }
            else if (!strncmp(line, "MemAvailable:", 13)) { sscanf(line + 13, "%llu", &v); avail = v; }
            else if (!strncmp(line, "Cached:", 7)) { sscanf(line + 7, "%llu", &v); cached = v; }
            else if (!strncmp(line, "SwapTotal:", 10)) { sscanf(line + 10, "%llu", &v); sTotal = v; }
            else if (!strncmp(line, "SwapFree:", 9)) { sscanf(line + 9, "%llu", &v); sFree = v; }
            line = nl ? nl + 1 : nullptr;
        }
        memTotal = total * 1024; memUsed = (total - std::min(total, avail)) * 1024; memCached = cached * 1024;
        swapTotal = sTotal * 1024; swapUsed = (sTotal - std::min(sTotal, sFree)) * 1024;
        memPct = total ? 100.0 * double(memUsed) / double(memTotal) : 0;
        swapPct = sTotal ? 100.0 * double(swapUsed) / double(swapTotal) : 0;
    }

    void sampleNet(double dt) {
        static char buf[16384];
        if (netdev_.read(buf, sizeof buf) <= 0) return;
        uint64_t rx = 0, tx = 0;
        char *line = strchr(buf, '\n');           // skip 2 header lines
        line = line ? strchr(line + 1, '\n') : nullptr;
        line = line ? line + 1 : nullptr;
        while (line && *line) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            char *colon = strchr(line, ':');
            if (colon) {
                *colon = 0;
                const char *name = line;
                while (*name == ' ') name++;
                bool skip = !strcmp(name, "lo") || !strncmp(name, "veth", 4) || !strncmp(name, "docker", 6) ||
                            !strncmp(name, "br-", 3) || !strncmp(name, "virbr", 5);
                if (!skip) {
                    unsigned long long v[16] = {0};
                    sscanf(colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]);
                    rx += v[0]; tx += v[8];
                }
            }
            line = nl ? nl + 1 : nullptr;
        }
        if (netPrimed_) {
            rxMBs = rx >= pRx_ ? double(rx - pRx_) / 1048576.0 / dt : 0;
            txMBs = tx >= pTx_ ? double(tx - pTx_) / 1048576.0 / dt : 0;
        }
        pRx_ = rx; pTx_ = tx; netPrimed_ = true;
        rxTotal = rx; txTotal = tx;
    }

    void sampleDisks(double dt) {
        char buf[512];
        for (DiskState &d : disks) {
            if (d.stat.read(buf, sizeof buf) <= 0) continue;
            unsigned long long a[11] = {0};
            sscanf(buf, "%llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7], &a[8], &a[9], &a[10]);
            uint64_t rs = a[2], ws = a[6], tk = a[9];
            if (d.primed) {
                d.readMBs = double(counterDelta(rs, d.pr)) * 512.0 / 1048576.0 / dt;
                d.writeMBs = double(counterDelta(ws, d.pw)) * 512.0 / 1048576.0 / dt;
                d.busy = std::min(100.0, double(counterDelta(tk, d.pt)) / (dt * 10.0));
                // average response time = (ms spent reading + writing) / (reads + writes completed), as in Task Manager
                const uint64_t ios = counterDelta(a[0], d.pRio) + counterDelta(a[4], d.pWio), ms = counterDelta(a[3], d.pRms) + counterDelta(a[7], d.pWms);
                d.respMs = ios ? double(ms) / double(ios) : 0.0;
            }
            d.pRio = a[0]; d.pRms = a[3]; d.pWio = a[4]; d.pWms = a[7];
            d.pr = rs; d.pw = ws; d.pt = tk; d.primed = true;
            if (d.tempF.ok()) {
                long long v = d.tempF.readLL(-1);
                d.tempC = v >= 0 ? v / 1000.0 : NAN;
            }
        }
    }

    void refreshMounts() {
        for (DiskState &d : disks) { d.usedBytes = d.totalBytes = 0; d.mounts.clear(); }
        FILE *f = fopen("/proc/mounts", "r");
        if (!f) return;
        char line[1024];
        std::vector<std::string> seen;
        while (fgets(line, sizeof line, f)) {
            char src[512], mp[512];
            if (sscanf(line, "%511s %511s", src, mp) != 2) continue;
            if (strncmp(src, "/dev/", 5) != 0) continue;
            std::string real = realPath(src);
            if (real.empty()) continue;
            std::string part = baseName(real);
            std::string sys = realPath("/sys/class/block/" + part);
            if (sys.empty()) continue;
            std::string disk = part;
            if (access((sys + "/partition").c_str(), F_OK) == 0) {
                std::string parent = sys.substr(0, sys.find_last_of('/'));
                disk = baseName(parent);
            }
            DiskState *dp = nullptr;
            for (DiskState &d : disks) if (d.name == disk) { dp = &d; break; }
            if (!dp) continue;
            // unescape \040 in mountpoints
            std::string m;
            for (char *c = mp; *c; c++) {
                if (c[0] == '\\' && c[1] == '0' && c[2] == '4' && c[3] == '0') { m += ' '; c += 3; }
                else m += *c;
            }
            dp->mounts.push_back(m);
            if (std::find(seen.begin(), seen.end(), real) != seen.end()) continue;
            seen.push_back(real);
            struct statvfs sv;
            if (statvfs(m.c_str(), &sv) != 0) continue;
            dp->totalBytes += uint64_t(sv.f_blocks) * sv.f_frsize;
            dp->usedBytes += uint64_t(sv.f_blocks - sv.f_bfree) * sv.f_frsize;
        }
        fclose(f);
    }
};
