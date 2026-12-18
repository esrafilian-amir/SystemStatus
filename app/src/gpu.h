// NVIDIA GPU statistics through NVML (libnvidia-ml.so.1, installed with the NVIDIA driver).
// The library is loaded at run time with dlopen, so the app has no build or run dependency on it: without an NVIDIA driver
// the GPU list is simply empty and the Graphics section does not appear. One sample costs a handful of cheap NVML calls.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <dlfcn.h>

struct GpuState {
    std::string name;
    void *handle = nullptr;
    uint64_t memTotal = 0, memUsed = 0;
    double util = NAN, memPct = NAN, tempC = NAN, powerW = NAN, powerLimitW = NAN, clockMHz = NAN, maxClockMHz = NAN, fanPct = NAN;
};

class Nvml {
public:
    Nvml() = default;
    Nvml(const Nvml &) = delete;             // owns the loaded library
    Nvml &operator=(const Nvml &) = delete;
    ~Nvml() {
        if (lib_) { if (shutdown_) shutdown_(); dlclose(lib_); }
    }

    // Finds every NVIDIA GPU; returns an empty list when there is no driver or no device.
    std::vector<GpuState> open() {
        std::vector<GpuState> out;
        lib_ = dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!lib_) return out;
        auto sym = [&](const char *n) { return dlsym(lib_, n); };
        auto init = reinterpret_cast<Fn0>(sym("nvmlInit_v2"));
        shutdown_ = reinterpret_cast<Fn0>(sym("nvmlShutdown"));
        auto count = reinterpret_cast<FnCount>(sym("nvmlDeviceGetCount_v2"));
        auto byIndex = reinterpret_cast<FnByIndex>(sym("nvmlDeviceGetHandleByIndex_v2"));
        auto name = reinterpret_cast<FnName>(sym("nvmlDeviceGetName"));
        util_ = reinterpret_cast<FnUtil>(sym("nvmlDeviceGetUtilizationRates"));
        mem_ = reinterpret_cast<FnMem>(sym("nvmlDeviceGetMemoryInfo"));
        temp_ = reinterpret_cast<FnTemp>(sym("nvmlDeviceGetTemperature"));
        power_ = reinterpret_cast<FnU>(sym("nvmlDeviceGetPowerUsage"));
        limit_ = reinterpret_cast<FnU>(sym("nvmlDeviceGetEnforcedPowerLimit"));
        clock_ = reinterpret_cast<FnClock>(sym("nvmlDeviceGetClockInfo"));
        maxClock_ = reinterpret_cast<FnClock>(sym("nvmlDeviceGetMaxClockInfo"));
        fan_ = reinterpret_cast<FnFan>(sym("nvmlDeviceGetFanSpeed"));
        if (!init || !count || !byIndex || !util_ || !mem_ || init() != 0) { dlclose(lib_); lib_ = nullptr; shutdown_ = nullptr; return out; }
        unsigned n = 0;
        if (count(&n) != 0) n = 0;
        for (unsigned i = 0; i < n; i++) {
            GpuState g;
            if (byIndex(i, &g.handle) != 0 || !g.handle) continue;
            char buf[96] = {0};
            if (name && name(g.handle, buf, sizeof buf) == 0) g.name = buf;
            for (const char *p : {"NVIDIA ", "Generation"}) {   // "NVIDIA RTX 5000 Ada Generation" -> "RTX 5000 Ada"
                size_t at = g.name.find(p);
                if (at != std::string::npos) g.name.erase(at, strlen(p));
            }
            while (!g.name.empty() && g.name.back() == ' ') g.name.pop_back();
            if (g.name.empty()) g.name = "GPU " + std::to_string(i);
            unsigned mhz = 0;   // highest graphics clock this card supports: the clock axis ends here
            g.maxClockMHz = maxClock_ && maxClock_(g.handle, 0 /* NVML_CLOCK_GRAPHICS */, &mhz) == 0 && mhz ? double(mhz) : double(NAN);
            out.push_back(std::move(g));
        }
        return out;
    }

    void sample(GpuState &g) const {
        struct { unsigned gpu, memory; } u;
        struct { unsigned long long total, free, used; } m;
        unsigned v = 0;
        g.util = util_ && util_(g.handle, &u) == 0 ? double(u.gpu) : double(NAN);
        if (mem_ && mem_(g.handle, &m) == 0) {
            g.memTotal = m.total; g.memUsed = m.used;
            g.memPct = m.total ? 100.0 * double(m.used) / double(m.total) : double(NAN);
        } else { g.memPct = NAN; }
        g.tempC = temp_ && temp_(g.handle, 0 /* NVML_TEMPERATURE_GPU */, &v) == 0 ? double(v) : double(NAN);
        g.powerW = power_ && power_(g.handle, &v) == 0 ? v / 1000.0 : double(NAN);        // some cards report N/A
        g.powerLimitW = limit_ && limit_(g.handle, &v) == 0 ? v / 1000.0 : double(NAN);
        g.clockMHz = clock_ && clock_(g.handle, 0 /* NVML_CLOCK_GRAPHICS */, &v) == 0 ? double(v) : double(NAN);
        g.fanPct = fan_ && fan_(g.handle, &v) == 0 ? double(v) : double(NAN);
    }

private:
    using Fn0 = int (*)();
    using FnCount = int (*)(unsigned *);
    using FnByIndex = int (*)(unsigned, void **);
    using FnName = int (*)(void *, char *, unsigned);
    using FnUtil = int (*)(void *, void *);
    using FnMem = int (*)(void *, void *);
    using FnTemp = int (*)(void *, int, unsigned *);
    using FnU = int (*)(void *, unsigned *);
    using FnClock = int (*)(void *, int, unsigned *);
    using FnFan = int (*)(void *, unsigned *);
    void *lib_ = nullptr;
    Fn0 shutdown_ = nullptr;
    FnUtil util_ = nullptr;
    FnMem mem_ = nullptr;
    FnTemp temp_ = nullptr;
    FnU power_ = nullptr, limit_ = nullptr;
    FnClock clock_ = nullptr, maxClock_ = nullptr;
    FnFan fan_ = nullptr;
};
