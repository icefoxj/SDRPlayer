#include "fft.h"

#include <algorithm>
#include <math.h>
#include <string.h>

namespace sp {

void Fft::init(int n){
    n_ = n;
    tw_.resize(n / 2);
    for (int k = 0; k < n / 2; k++){
        const double a = -2.0 * kPiD * k / n;
        tw_[k] = {static_cast<float>(cos(a)), static_cast<float>(sin(a))};
    }
    rev_.resize(n);
    int bits = 0;
    while ((1 << bits) < n) bits++;
    for (int i = 0; i < n; i++){
        int r = 0;
        for (int b = 0; b < bits; b++){
            if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        }
        rev_[i] = r;
    }
}

void Fft::forward(cf* x) const {
    const int n = n_;
    for (int i = 0; i < n; i++){
        const int r = rev_[i];
        if (r > i){
            const cf t = x[i];
            x[i] = x[r];
            x[r] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1){
        const int half = len >> 1;
        const int step = n / len;
        for (int i = 0; i < n; i += len){
            for (int k = 0; k < half; k++){
                const cf w = tw_[k * step];
                const cf a = x[i + k];
                const cf b = cmul(x[i + k + half], w);
                x[i + k] = a + b;
                x[i + k + half] = a - b;
            }
        }
    }
}

// ---------------------------------------------------------------- Spectrum

float Spectrum::enbw(){
    return 2.0044f;   // 4-term Blackman-Harris
}

void Spectrum::init(int n, double rate, double framesPerSecond, int average){
    n_ = n;
    fft_.init(n);
    win_.resize(n);
    double sum = 0.0;
    for (int i = 0; i < n; i++){
        const double a = 2.0 * kPiD * i / (n - 1);
        const double w = 0.35875 - 0.48829 * cos(a) + 0.14128 * cos(2 * a) - 0.01168 * cos(3 * a);
        win_[i] = static_cast<float>(w);
        sum += w;
    }
    norm_ = static_cast<float>(1.0 / (sum * sum));
    buf_.assign(n, cf{0, 0});
    work_.assign(n, cf{0, 0});
    acc_.assign(n, 0.0f);
    average_ = average < 1 ? 1 : average;
    hop_ = static_cast<int>(rate / (framesPerSecond * average_));
    if (hop_ < n) hop_ = n;
    frame_.db.assign(n, -120.0f);
    frame_.rate = rate;
    frame_.binHz = static_cast<float>(rate / n);
    reset();
}

void Spectrum::reset(){
    fill_ = 0;
    sinceFft_ = 0;
    done_ = 0;
    primed_ = false;
    for (float& a : acc_) a = 0.0f;
}

bool Spectrum::feed(const cf* x, int count, int64_t center, uint32_t gen){
    if (!n_) return false;
    if (gen != frame_.gen && primed_){
        // Retuned: what was averaged belongs to the old frequency
        fill_ = 0;
        sinceFft_ = hop_;   // start collecting at once
        done_ = 0;
        for (float& a : acc_) a = 0.0f;
        primed_ = false;
    }
    frame_.center = center;
    frame_.gen = gen;
    bool ready = false;
    int i = 0;
    while (i < count){
        if (sinceFft_ < hop_ - n_){
            int skip = hop_ - n_ - sinceFft_;
            if (skip > count - i) skip = count - i;
            sinceFft_ += skip;
            i += skip;
            continue;
        }
        int take = n_ - fill_;
        if (take > count - i) take = count - i;
        memcpy(&buf_[fill_], x + i, sizeof(cf) * take);
        fill_ += take;
        sinceFft_ += take;
        i += take;
        if (fill_ == n_){
            compute();
            fill_ = 0;
            sinceFft_ = 0;
            if (++done_ >= average_){
                const int half = n_ / 2;
                const float inv = 1.0f / done_;
                for (int k = 0; k < n_; k++){
                    const int b = (k + half) & (n_ - 1);
                    const float p = acc_[b] * inv;
                    const float d = 10.0f * log10f(p > 1e-20f ? p : 1e-20f);
                    frame_.db[k] = primed_ ? 0.5f * (frame_.db[k] + d) : d;
                    acc_[b] = 0.0f;
                }
                done_ = 0;
                primed_ = true;
                frame_.floorDb = noiseFloor(frame_.db);
                frame_.seq++;
                ready = true;
            }
        }
    }
    return ready;
}

void Spectrum::compute(){
    for (int i = 0; i < n_; i++) work_[i] = buf_[i] * win_[i];
    fft_.forward(work_.data());
    for (int k = 0; k < n_; k++) acc_[k] += mag2(work_[k]) * norm_;
}

float channelSnr(const SpectrumFrame& f, double hz, double bw){
    const int n = static_cast<int>(f.db.size());
    if (!n || f.binHz <= 0.0f) return -100.0f;
    const double f0 = static_cast<double>(f.center) - 0.5 * f.rate;   // bin 0
    int a = static_cast<int>(ceil((hz - 0.5 * bw - f0) / f.binHz));
    int b = static_cast<int>(floor((hz + 0.5 * bw - f0) / f.binHz));
    if (b < a){
        a = b = static_cast<int>(floor((hz - f0) / f.binHz + 0.5));
    }
    if (a < 0) a = 0;
    if (b > n - 1) b = n - 1;
    if (b < a) return -100.0f;
    double sum = 0.0;
    for (int k = a; k <= b; k++) sum += pow(10.0, f.db[k] / 10.0);
    // Summed bins hold the channel's power times the window's ENBW
    const double noise = (b - a + 1) * pow(10.0, (f.floorDb + kFloorBiasDb) / 10.0);
    return static_cast<float>(10.0 * log10(sum / noise));
}

float noiseFloor(const std::vector<float>& db, float quantile){
    const int n = static_cast<int>(db.size());
    if (n < 8) return -120.0f;
    const int a = n / 20, b = n - n / 20;
    std::vector<float> v(db.begin() + a, db.begin() + b);
    int k = static_cast<int>(quantile * (v.size() - 1));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[k];
}

}  // namespace sp
