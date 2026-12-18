// Multi-resolution history, kept in memory and (the two coarse tiers) saved to disk, so long ranges survive a restart:
//   tier 0:  1 s slots, last hour     (30 s ... 1 h views)
//   tier 1:  1 min slots, last day    (10 h and 24 h views)
//   tier 2: 10 min slots, last month  (1 week and 1 month views)
// A coarse slot holds the mean of the samples that fell into it. About 6 MB for 96 threads.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace hist {
constexpr int kTiers = 3;
constexpr int kBucket[kTiers] = {1, 60, 600};        // seconds per slot
constexpr int kSlots[kTiers] = {3700, 1500, 4500};   // 1 h, 25 h, 31 days (+ margin)
constexpr int kExtra = 2;   // plotted points fetched before the start of the range: the plot runs a little behind real time, so its left edge needs older data
}

// Which tier serves a range, and how many seconds one plotted point covers (about 300-720 points per plot).
inline int tierFor(int rangeSec) { return rangeSec <= 3600 ? 0 : rangeSec <= 86400 ? 1 : 2; }
inline int bucketFor(int rangeSec) {
    if (rangeSec >= 2592000) return 3600;   // 1 month: 720 points
    if (rangeSec >= 604800) return 1200;    // 1 week: 504 points
    if (rangeSec >= 86400) return 120;      // 24 h: 720 points
    if (rangeSec >= 36000) return 60;       // 10 h: 600 points
    if (rangeSec >= 3600) return 10;        // 1 h: 360 points
    if (rangeSec >= 1800) return 5;         // 30 min: 360 points
    return 1;
}

// Builds one plotted series from a tier: ring of n slots of slotSec seconds, averaged per clock-aligned bucket of `bucket`
// seconds (aligned to the wall clock so that what is already drawn does not change while the plot scrolls). No smoothing.
// get(id, slot) returns the value of the slot id (covers seconds [id * slotSec, (id + 1) * slotSec), stored at ring index
// `slot`), or NaN. The slot index and bucket are stepped along, so the loop has no divisions.
template <class Get>
inline void buildSeries(time_t now, int rangeSec, int bucket, int slotSec, int n, Get get, std::vector<float> &out) {
    bucket = std::max(1, bucket);
    slotSec = std::max(1, std::min(slotSec, bucket));
    const int per = std::max(1, bucket / slotSec);   // slots per plotted point
    const int nb = std::max(1, rangeSec / bucket);
    const int64_t last = int64_t(now) / bucket;
    const int64_t id0 = (last - nb + 1) * int64_t(per);   // = first second / slotSec, as bucket is a multiple of slotSec
    const int64_t idLast = int64_t(now) / slotSec;
    std::vector<double> sum(nb, 0.0);
    std::vector<int> cnt(nb, 0);
    int slot = int(id0 % n), k = 0, b = 0;
    if (slot < 0) slot += n;
    for (int64_t id = id0; id <= idLast && b < nb; id++) {
        const float x = id >= 0 ? get(id, slot) : float(NAN);
        if (!std::isnan(x)) { sum[b] += x; cnt[b]++; }
        if (++slot == n) slot = 0;
        if (++k == per) { k = 0; b++; }
    }
    out.assign(nb, NAN);
    for (int i = 0; i < nb; i++) if (cnt[i]) out[i] = float(sum[i] / cnt[i]);
}

namespace hist {
template <class T>
inline bool writeVec(FILE *f, const std::vector<T> &v) { return fwrite(v.data(), sizeof(T), v.size(), f) == v.size(); }
template <class T>
inline bool readVec(FILE *f, std::vector<T> &v) { return fread(v.data(), sizeof(T), v.size(), f) == v.size(); }
}

// Every scalar metric (CPU average, memory, network, disks ...) as float, one value per slot.
class History {
public:
    void init(int metrics, int gpuMetrics = 0) {
        m_ = metrics;
        gpuM_ = gpuMetrics;
        for (int t = 0; t < hist::kTiers; t++) {
            stamp_[t].assign(hist::kSlots[t], 0);
            val_[t].assign(size_t(m_) * hist::kSlots[t], NAN);
            sum_[t].assign(m_, 0.0);
            cnt_[t].assign(m_, 0);
            cur_[t] = -1;
        }
    }
    int metrics() const { return m_; }
    int gpuMetrics() const { return gpuM_; }   // the last gpuMetrics() metrics belong to GPUs

    void add(time_t now, const std::vector<float> &v) {
        for (int t = 0; t < hist::kTiers; t++) {
            const int n = hist::kSlots[t];
            const int64_t id = int64_t(now) / hist::kBucket[t];
            const int slot = int(id % n);
            stamp_[t][slot] = uint32_t(id + 1);   // bucket id + 1 stored in each slot (0 = empty), so stale slots are recognised
            if (t == 0) {
                for (int m = 0; m < m_; m++) val_[0][size_t(m) * n + slot] = m < int(v.size()) ? v[m] : float(NAN);
                continue;
            }
            if (id != cur_[t]) { cur_[t] = id; std::fill(sum_[t].begin(), sum_[t].end(), 0.0); std::fill(cnt_[t].begin(), cnt_[t].end(), 0); }
            for (int m = 0; m < m_; m++) {
                const float x = m < int(v.size()) ? v[m] : float(NAN);
                if (!std::isnan(x)) { sum_[t][m] += x; cnt_[t][m]++; }
                val_[t][size_t(m) * n + slot] = cnt_[t][m] ? float(sum_[t][m] / cnt_[t][m]) : float(NAN);   // running mean of the open slot
            }
        }
    }

    // Plotted values of metric m for the last rangeSec seconds, NaN where nothing was recorded.
    void fetch(int m, time_t now, int rangeSec, std::vector<float> &out) const {
        const int t = tierFor(rangeSec), n = hist::kSlots[t];
        const uint32_t *stamp = stamp_[t].data();
        const float *val = val_[t].data() + size_t(m) * n;
        const int bucket = bucketFor(rangeSec);
        buildSeries(now, rangeSec + hist::kExtra * bucket, bucket, hist::kBucket[t], n, [&](int64_t id, int slot) -> float {
            return stamp[slot] == uint32_t(id + 1) ? val[slot] : float(NAN);
        }, out);
    }

    bool saveTier(FILE *f, int t) const { return hist::writeVec(f, stamp_[t]) && hist::writeVec(f, val_[t]); }
    // fileMetrics < metrics(): a file written when fewer metrics existed. Values are stored metric by metric, so the old ones are
    // simply the first part of the array and the new (GPU) metrics stay empty.
    bool loadTier(FILE *f, int t, int fileMetrics = -1) {
        if (fileMetrics < 0) fileMetrics = m_;
        return hist::readVec(f, stamp_[t]) && fread(val_[t].data(), sizeof(float), size_t(fileMetrics) * hist::kSlots[t], f) == size_t(fileMetrics) * hist::kSlots[t];
    }

private:
    int m_ = 0, gpuM_ = 0;
    std::vector<uint32_t> stamp_[hist::kTiers];
    std::vector<float> val_[hist::kTiers];   // val_[tier][metric * slots + slot]
    std::vector<double> sum_[hist::kTiers];  // open coarse slot: running sums and counts per metric
    std::vector<int> cnt_[hist::kTiers];
    int64_t cur_[hist::kTiers] = {-1, -1, -1};
};

// Per-thread CPU usage / temperature / frequency in compact form (4 bytes per thread and slot).
class UsageRing {
public:
    enum Metric { Usage = 0, Temp = 1, Freq = 2 };

    void init(int threads) {
        t_ = threads;
        for (int t = 0; t < hist::kTiers; t++) {
            const size_t n = size_t(t_) * hist::kSlots[t];
            stamp_[t].assign(hist::kSlots[t], 0);
            use_[t].assign(n, 0);
            temp_[t].assign(n, 255);
            freq_[t].assign(n, 0);
            accU_[t].assign(t_, 0.f); accT_[t].assign(t_, 0.f); accF_[t].assign(t_, 0.f);
            nT_[t].assign(t_, 0); nF_[t].assign(t_, 0);
            nU_[t] = 0;
            cur_[t] = -1;
        }
    }
    int threads() const { return t_; }

    template <class T>
    void add(time_t now, const std::vector<T> &threads) {
        for (int t = 0; t < hist::kTiers; t++) {
            const int n = hist::kSlots[t];
            const int64_t id = int64_t(now) / hist::kBucket[t];
            const int slot = int(id % n);
            stamp_[t][slot] = uint32_t(id + 1);
            const bool coarse = t > 0;
            if (coarse && id != cur_[t]) {
                cur_[t] = id; nU_[t] = 0;
                std::fill(accU_[t].begin(), accU_[t].end(), 0.f); std::fill(accT_[t].begin(), accT_[t].end(), 0.f); std::fill(accF_[t].begin(), accF_[t].end(), 0.f);
                std::fill(nT_[t].begin(), nT_[t].end(), 0); std::fill(nF_[t].begin(), nF_[t].end(), 0);
            }
            if (coarse) nU_[t]++;
            for (int i = 0; i < t_ && i < int(threads.size()); i++) {
                const size_t k = size_t(i) * n + slot;
                double u = threads[i].usage, tc = threads[i].tempC, fr = threads[i].freqMHz;
                if (coarse) {   // mean of the slot so far
                    accU_[t][i] += float(u);
                    if (!std::isnan(tc)) { accT_[t][i] += float(tc); nT_[t][i]++; }
                    if (!std::isnan(fr)) { accF_[t][i] += float(fr); nF_[t][i]++; }
                    u = accU_[t][i] / nU_[t];
                    tc = nT_[t][i] ? accT_[t][i] / nT_[t][i] : double(NAN);
                    fr = nF_[t][i] ? accF_[t][i] / nF_[t][i] : double(NAN);
                }
                use_[t][k] = uint8_t(std::min(255.0, std::max(0.0, u * 2.55 + 0.5)));
                temp_[t][k] = std::isnan(tc) ? 255 : uint8_t(std::min(254.0, std::max(0.0, tc + 0.5)));
                freq_[t][k] = std::isnan(fr) ? 0 : uint16_t(std::min(65535.0, std::max(1.0, fr + 0.5)));
            }
        }
    }

    // usage in %, temperature in deg C, frequency in MHz
    void fetch(int thread, time_t now, int rangeSec, std::vector<float> &out, Metric m = Usage) const {
        const int t = tierFor(rangeSec), n = hist::kSlots[t];
        const uint32_t *stamp = stamp_[t].data();
        const size_t base = size_t(thread) * n;
        const uint8_t *use = use_[t].data() + base, *temp = temp_[t].data() + base;
        const uint16_t *freq = freq_[t].data() + base;
        const int bucket = bucketFor(rangeSec);
        buildSeries(now, rangeSec + hist::kExtra * bucket, bucket, hist::kBucket[t], n, [&](int64_t id, int slot) -> float {
            if (stamp[slot] != uint32_t(id + 1)) return NAN;
            if (m == Usage) return float(use[slot]) * (1.0f / 2.55f);
            if (m == Temp) return temp[slot] != 255 ? float(temp[slot]) : float(NAN);
            return freq[slot] ? float(freq[slot]) : float(NAN);
        }, out);
    }

    bool saveTier(FILE *f, int t) const {
        return hist::writeVec(f, stamp_[t]) && hist::writeVec(f, use_[t]) && hist::writeVec(f, temp_[t]) && hist::writeVec(f, freq_[t]);
    }
    bool loadTier(FILE *f, int t) {
        return hist::readVec(f, stamp_[t]) && hist::readVec(f, use_[t]) && hist::readVec(f, temp_[t]) && hist::readVec(f, freq_[t]);
    }

private:
    int t_ = 0;
    std::vector<uint32_t> stamp_[hist::kTiers];
    std::vector<uint8_t> use_[hist::kTiers], temp_[hist::kTiers];
    std::vector<uint16_t> freq_[hist::kTiers];
    std::vector<float> accU_[hist::kTiers], accT_[hist::kTiers], accF_[hist::kTiers];   // open coarse slot: running sums
    std::vector<uint16_t> nT_[hist::kTiers], nF_[hist::kTiers];
    int nU_[hist::kTiers] = {0, 0, 0};
    int64_t cur_[hist::kTiers] = {-1, -1, -1};
};

// All tiers go to one file, so every view (also the last minute) continues after a restart; slots older than their tier's span
// are recognised as stale and ignored. Layout: header, the two coarse tiers (version 1), then the live 1 s tier (version 2); version 3
// adds the number of GPU metrics to the header (a file from before GPUs were recorded is still read: its metrics come first).
// The layout (metric and thread counts) is checked on load; a file from another machine or layout is ignored.
// Written to a temporary file first, then renamed into place.
namespace hist {
struct FileHeader {
    char magic[8];
    uint32_t version, metrics, threads, slots1, slots2, bucket1, bucket2;
};
struct FileHeaderExt { uint32_t gpuMetrics; };   // follows FileHeader in version 3 files
inline FileHeader headerFor(const History &h, const UsageRing &r) {
    FileHeader fh;
    memcpy(fh.magic, "SSHIST01", 8);
    fh.version = 3; fh.metrics = uint32_t(h.metrics()); fh.threads = uint32_t(r.threads());
    fh.slots1 = kSlots[1]; fh.slots2 = kSlots[2]; fh.bucket1 = kBucket[1]; fh.bucket2 = kBucket[2];
    return fh;
}
}

inline bool saveHistory(const std::string &path, const History &h, const UsageRing &r) {
    const std::string tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const hist::FileHeader fh = hist::headerFor(h, r);
    const hist::FileHeaderExt ext{uint32_t(h.gpuMetrics())};
    bool ok = fwrite(&fh, sizeof fh, 1, f) == 1 && fwrite(&ext, sizeof ext, 1, f) == 1 && h.saveTier(f, 1) && h.saveTier(f, 2) && r.saveTier(f, 1) && r.saveTier(f, 2)
              && h.saveTier(f, 0) && r.saveTier(f, 0);
    ok = (fclose(f) == 0) && ok;
    if (!ok || rename(tmp.c_str(), path.c_str()) != 0) { remove(tmp.c_str()); return false; }
    return true;
}

// true if the file was read; on any mismatch or short read everything is reset to empty.
inline bool loadHistory(const std::string &path, History &h, UsageRing &r) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    const hist::FileHeader want = hist::headerFor(h, r);
    hist::FileHeader got{};
    hist::FileHeaderExt ext{0};
    bool ok = fread(&got, sizeof got, 1, f) == 1 && got.version >= 1 && got.version <= 3;
    const uint32_t version = ok ? got.version : 0;
    if (ok && version >= 3) ok = fread(&ext, sizeof ext, 1, f) == 1;
    // Files before version 3 hold no GPU metrics: they match if the machine has the same threads and disks, and are loaded into
    // the front of the (now larger) arrays. From version 3 on the metric count must be exactly the same.
    const uint32_t fileMetrics = got.metrics;
    const bool older = ok && version < 3 && fileMetrics + uint32_t(h.gpuMetrics()) == want.metrics;
    got.version = want.version;
    if (older) got.metrics = want.metrics;
    ok = ok && memcmp(&got, &want, sizeof got) == 0 && (older || ext.gpuMetrics == uint32_t(h.gpuMetrics()));
    const int fm = older ? int(fileMetrics) : -1;
    ok = ok && h.loadTier(f, 1, fm) && h.loadTier(f, 2, fm) && r.loadTier(f, 1) && r.loadTier(f, 2)
         && (version < 2 || (h.loadTier(f, 0, fm) && r.loadTier(f, 0)));
    if (ok) { char extra; ok = fread(&extra, 1, 1, f) == 0; }   // trailing bytes: not our file
    fclose(f);
    if (!ok) { h.init(h.metrics(), h.gpuMetrics()); r.init(r.threads()); }
    return ok;
}
