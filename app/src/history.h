// Fixed-size multi-resolution history: 1 s x 1 h, 10 s x 24 h, 60 s x 7 d per metric.
// ~3 MB total for 30 metrics, no database, saved to one binary file.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

class History {
public:
    struct Tier {
        int step = 1, n = 1;
        std::vector<uint32_t> stamp;  // bucket+1 stored in each slot (0 = empty)
        std::vector<float> val;       // val[m * n + slot]
        int64_t curB = -1;
        std::vector<double> sum;
        std::vector<int> cnt;
    };

    void init(int metrics) {
        m_ = metrics;
        const int steps[3] = {1, 10, 60}, ns[3] = {330, 8640, 10080};   // only tier 0 (1 s x 5.5 min) is used
        for (int i = 0; i < kTiers; i++) {
            Tier &t = tiers_[i];
            t.step = steps[i]; t.n = ns[i];
            t.stamp.assign(t.n, 0);
            t.val.assign(size_t(m_) * t.n, NAN);
            t.sum.assign(m_, 0);
            t.cnt.assign(m_, 0);
            t.curB = -1;
        }
    }

    int metrics() const { return m_; }

    void add(time_t now, const std::vector<float> &v) {
        for (int i = 0; i < kTiers; i++) {
            Tier &t = tiers_[i];
            int64_t b = now / t.step;
            if (i == 0) {
                int slot = int(b % t.n);
                t.stamp[slot] = uint32_t(b + 1);
                for (int m = 0; m < m_; m++) t.val[size_t(m) * t.n + slot] = v[m];
                continue;
            }
            if (t.curB >= 0 && b != t.curB) flush(t);
            t.curB = b;
            for (int m = 0; m < m_; m++)
                if (!std::isnan(v[m])) { t.sum[m] += v[m]; t.cnt[m]++; }
        }
        dirty_ = true;
    }

    static constexpr int kTiers = 1;
    static int tierFor(int) { return 0; }
    int stepOf(int tier) const { return tiers_[tier].step; }

    // Fills out with range/step values ending at `now`, NaN where nothing was recorded.
    void fetch(int tier, int m, time_t now, int rangeSec, std::vector<float> &out) const {
        const Tier &t = tiers_[tier];
        int nb = std::min(rangeSec / t.step, t.n);
        out.assign(nb, NAN);
        int64_t last = now / t.step;
        for (int k = 0; k < nb; k++) {
            int64_t b = last - nb + 1 + k;
            if (b < 0) continue;
            int slot = int(b % t.n);
            if (t.stamp[slot] == uint32_t(b + 1)) out[k] = t.val[size_t(m) * t.n + slot];
        }
    }

    bool dirty() const { return dirty_; }

    bool save(const std::string &path) {
        std::string tmp = path + ".tmp";
        FILE *f = fopen(tmp.c_str(), "wb");
        if (!f) return false;
        uint32_t hdr[3] = {0x31485343u, uint32_t(m_), 3};  // "CSH1"
        bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1;
        for (int i = 0; ok && i < 3; i++) {
            const Tier &t = tiers_[i];
            int32_t sn[2] = {t.step, t.n};
            ok = fwrite(sn, sizeof sn, 1, f) == 1 &&
                 fwrite(t.stamp.data(), sizeof(uint32_t), t.stamp.size(), f) == t.stamp.size() &&
                 fwrite(t.val.data(), sizeof(float), t.val.size(), f) == t.val.size();
        }
        ok = (fclose(f) == 0) && ok;
        if (ok) ok = rename(tmp.c_str(), path.c_str()) == 0;
        if (ok) dirty_ = false;
        return ok;
    }

    bool load(const std::string &path) {
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) return false;
        uint32_t hdr[3];
        bool ok = fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == 0x31485343u && int(hdr[1]) == m_ && hdr[2] == 3;
        for (int i = 0; ok && i < 3; i++) {
            Tier &t = tiers_[i];
            int32_t sn[2];
            ok = fread(sn, sizeof sn, 1, f) == 1 && sn[0] == t.step && sn[1] == t.n &&
                 fread(t.stamp.data(), sizeof(uint32_t), t.stamp.size(), f) == t.stamp.size() &&
                 fread(t.val.data(), sizeof(float), t.val.size(), f) == t.val.size();
        }
        fclose(f);
        if (!ok) init(m_);
        return ok;
    }

private:
    int m_ = 0;
    Tier tiers_[3];
    bool dirty_ = false;

    void flush(Tier &t) {
        int slot = int(t.curB % t.n);
        t.stamp[slot] = uint32_t(t.curB + 1);
        for (int m = 0; m < m_; m++) {
            t.val[size_t(m) * t.n + slot] = t.cnt[m] ? float(t.sum[m] / t.cnt[m]) : NAN;
            t.sum[m] = 0; t.cnt[m] = 0;
        }
    }
};

// Per-thread CPU usage for the last hour at 1 s resolution, one byte per sample (~340 KB for 96 threads).
class UsageRing {
public:
    static constexpr int kN = 330;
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
        int nb = std::min(rangeSec, kN);
        out.assign(nb, NAN);
        for (int k = 0; k < nb; k++) {
            int64_t b = int64_t(now) - nb + 1 + k;
            int slot = int(b % kN);
            if (b < 0 || stamp_[slot] != uint32_t(b + 1)) continue;
            size_t i = size_t(thread) * kN + slot;
            if (m == Usage) out[k] = float(use_[i]) / 2.55f;
            else if (m == Temp) { if (temp_[i] != 255) out[k] = float(temp_[i]); }
            else if (freq_[i]) out[k] = float(freq_[i]);
        }
    }
private:
    int t_ = 0;
    std::vector<uint32_t> stamp_;
    std::vector<uint8_t> use_, temp_;
    std::vector<uint16_t> freq_;
};
