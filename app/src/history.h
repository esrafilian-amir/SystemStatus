// Fixed-size history at 1 s resolution for the last hour (3700 samples) per metric, saved to one binary file.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <vector>

// Builds one plotted series from the raw 1 s samples: the raw values, averaged per clock-aligned bucket for long ranges
// (aligned to the wall clock so that what is already drawn does not change while the plot scrolls). No smoothing.
template <class Get>
inline void buildSeries(time_t now, int rangeSec, int bucket, Get get, std::vector<float> &out) {
    bucket = std::max(1, bucket);
    const int nb = std::max(1, rangeSec / bucket);
    const int64_t last = int64_t(now) / bucket;
    const int64_t first = (last - nb + 1) * bucket;
    std::vector<double> sum(nb, 0.0);
    std::vector<int> cnt(nb, 0);
    for (int64_t s = first; s <= int64_t(now); s++) {
        const float x = get(s);
        if (std::isnan(x)) continue;
        const int b = int((s - first) / bucket);
        if (b >= nb) break;
        sum[b] += x; cnt[b]++;
    }
    out.assign(nb, NAN);
    for (int b = 0; b < nb; b++) if (cnt[b]) out[b] = float(sum[b] / cnt[b]);
}

// The last hour of every metric at 1 s resolution (kN samples each). Kept in memory only.
class History {
public:
    static constexpr int kN = 3700;

    void init(int metrics) {
        m_ = metrics;
        stamp_.assign(kN, 0);
        val_.assign(size_t(m_) * kN, NAN);
    }

    void add(time_t now, const std::vector<float> &v) {
        const int slot = int(now % kN);
        stamp_[slot] = uint32_t(now + 1);   // second + 1 stored in each slot (0 = empty), so stale slots are recognised
        for (int m = 0; m < m_ && m < int(v.size()); m++) val_[size_t(m) * kN + slot] = v[m];
    }

    // Seconds covered by one plotted point: 1 s up to 5 min, 5 s for 30 min, 10 s for 1 h (about 360 points at most).
    static int bucketFor(int rangeSec) { return rangeSec >= 3600 ? 10 : rangeSec >= 1800 ? 5 : 1; }

    // Plotted values of metric m for the last rangeSec seconds, NaN where nothing was recorded.
    void fetch(int m, time_t now, int rangeSec, std::vector<float> &out) const {
        buildSeries(now, rangeSec, bucketFor(rangeSec), [&](int64_t s) -> float {
            if (s < 0) return NAN;
            const int slot = int(s % kN);
            return stamp_[slot] == uint32_t(s + 1) ? val_[size_t(m) * kN + slot] : float(NAN);
        }, out);
    }

private:
    int m_ = 0;
    std::vector<uint32_t> stamp_;
    std::vector<float> val_;   // val_[metric * kN + slot]
};

// Per-thread CPU usage / temperature / frequency for the last hour at 1 s resolution (~1.4 MB for 96 threads).
class UsageRing {
public:
    static constexpr int kN = 3700;
    enum Metric { Usage = 0, Temp = 1, Freq = 2 };
    void init(int threads) {
        t_ = threads;
        stamp_.assign(kN, 0);
        use_.assign(size_t(t_) * kN, 0);
        temp_.assign(size_t(t_) * kN, 255);
        freq_.assign(size_t(t_) * kN, 0);
    }
    template <class T>
    void add(time_t now, const std::vector<T> &threads) {
        int slot = int(now % kN);
        stamp_[slot] = uint32_t(now / 1 + 1);
        for (int i = 0; i < t_ && i < int(threads.size()); i++) {
            size_t k = size_t(i) * kN + slot;
            use_[k] = uint8_t(std::min(255.0, std::max(0.0, threads[i].usage * 2.55 + 0.5)));
            double t = threads[i].tempC, f = threads[i].freqMHz;
            temp_[k] = std::isnan(t) ? 255 : uint8_t(std::min(254.0, std::max(0.0, t + 0.5)));
            freq_[k] = std::isnan(f) ? 0 : uint16_t(std::min(65535.0, std::max(1.0, f + 0.5)));
        }
    }
    // usage in %, temperature in deg C, frequency in MHz
    void fetch(int thread, time_t now, int rangeSec, std::vector<float> &out, Metric m = Usage) const {
        buildSeries(now, rangeSec, History::bucketFor(rangeSec), [&](int64_t b) -> float {
            const int slot = int(b % kN);
            if (b < 0 || stamp_[slot] != uint32_t(b + 1)) return NAN;
            const size_t i = size_t(thread) * kN + slot;
            if (m == Usage) return float(use_[i]) / 2.55f;
            if (m == Temp) return temp_[i] != 255 ? float(temp_[i]) : float(NAN);
            return freq_[i] ? float(freq_[i]) : float(NAN);
        }, out);
    }
private:
    int t_ = 0;
    std::vector<uint32_t> stamp_;
    std::vector<uint8_t> use_, temp_;
    std::vector<uint16_t> freq_;
};
