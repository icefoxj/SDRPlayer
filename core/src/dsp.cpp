#include "dsp.h"

#include <math.h>
#include <string.h>

namespace sp {

// ---------------------------------------------------------------- design

namespace {
constexpr double kStopDb = 60.0;   // Kaiser design target: 60 dB of stop band
                                   // (the 8-bit ADC has about 48 dB)

double besselI0(double x){
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; k++){
        term *= (0.5 * x / k) * (0.5 * x / k);
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}
}  // namespace

int lowpassLength(double fpass, double fstop, double rate, int maxTaps){
    double tw = fstop - fpass;
    if (tw <= 0.0) tw = rate * 0.01;
    // Kaiser's estimate: (A - 7.95) / (2.285 * 2 pi * tw / rate)
    int n = static_cast<int>(ceil((kStopDb - 7.95) / (2.285 * 2.0 * kPiD * tw / rate))) + 1;
    if (n < 5) n = 5;
    if (n > maxTaps) n = maxTaps;
    if ((n & 1) == 0) n++;
    if (n > maxTaps) n -= 2;
    return n;
}

std::vector<float> designLowpass(double fpass, double fstop, double rate, int maxTaps){
    const int n = lowpassLength(fpass, fstop, rate, maxTaps);
    const double fc = 0.5 * (fpass + fstop) / rate;   // cycles per sample
    const double beta = 0.1102 * (kStopDb - 8.7);
    const double i0b = besselI0(beta);
    std::vector<double> h(n);
    const int m = n - 1;
    double sum = 0.0;
    for (int i = 0; i < n; i++){
        const double k = i - 0.5 * m;
        const double s = k == 0.0 ? 2.0 * fc : sin(2.0 * kPiD * fc * k) / (kPiD * k);
        const double r = 2.0 * i / m - 1.0;
        const double w = besselI0(beta * sqrt(1.0 - r * r > 0.0 ? 1.0 - r * r : 0.0)) / i0b;
        h[i] = s * w;
        sum += h[i];
    }
    std::vector<float> out(n);
    for (int i = 0; i < n; i++) out[i] = static_cast<float>(h[i] / sum);
    return out;
}

void designBandpass(double lo, double hi, double transition, double rate, int maxTaps,
                    std::vector<cf>& taps){
    if (hi < lo){
        const double t = lo;
        lo = hi;
        hi = t;
    }
    const double half = 0.5 * (hi - lo);
    const double centre = 0.5 * (hi + lo);
    const std::vector<float> lp = designLowpass(half, half + transition, rate, maxTaps);
    const int n = static_cast<int>(lp.size());
    taps.resize(n);
    for (int i = 0; i < n; i++){
        const double ph = 2.0 * kPiD * centre * (i - 0.5 * (n - 1)) / rate;
        taps[i] = {static_cast<float>(lp[i] * cos(ph)), static_cast<float>(lp[i] * sin(ph))};
    }
}

std::vector<int> factorize(int n){
    std::vector<int> f;
    for (int p = 2; p * p <= n; p++){
        while (n % p == 0){
            f.push_back(p);
            n /= p;
        }
    }
    if (n > 1) f.push_back(n);
    // largest first
    for (size_t i = 0; i < f.size(); i++){
        for (size_t j = i + 1; j < f.size(); j++){
            if (f[j] > f[i]){
                const int t = f[i];
                f[i] = f[j];
                f[j] = t;
            }
        }
    }
    return f;
}

// ---------------------------------------------------------------- CDecimator

void CDecimator::init(const std::vector<float>& taps, int decim){
    h_ = taps;
    l_ = static_cast<int>(taps.size());
    d_ = decim < 1 ? 1 : decim;
    z_.assign(2 * l_, cf{0.0f, 0.0f});
    pos_ = 0;
    phase_ = 0;
}

void CDecimator::reset(){
    for (cf& z : z_) z = {0.0f, 0.0f};
    pos_ = 0;
    phase_ = 0;
}

bool CDecimator::push(cf x, cf* out){
    pos_ = pos_ == 0 ? l_ - 1 : pos_ - 1;
    z_[pos_] = x;
    z_[pos_ + l_] = x;
    if (++phase_ < d_) return false;
    phase_ = 0;
    const cf* z = &z_[pos_];
    const float* h = h_.data();
    float re = 0.0f, im = 0.0f;
    for (int k = 0; k < l_; k++){
        re += h[k] * z[k].re;
        im += h[k] * z[k].im;
    }
    *out = {re, im};
    return true;
}

int CDecimator::process(const cf* in, int n, cf* out){
    int m = 0;
    for (int i = 0; i < n; i++){
        if (push(in[i], &out[m])) m++;
    }
    return m;
}

// ---------------------------------------------------------------- RDecimator

void RDecimator::init(const std::vector<float>& taps, int decim){
    h_ = taps;
    l_ = static_cast<int>(taps.size());
    d_ = decim < 1 ? 1 : decim;
    z_.assign(2 * l_, 0.0f);
    pos_ = 0;
    phase_ = 0;
}

void RDecimator::reset(){
    for (float& z : z_) z = 0.0f;
    pos_ = 0;
    phase_ = 0;
}

bool RDecimator::push(float x, float* out){
    pos_ = pos_ == 0 ? l_ - 1 : pos_ - 1;
    z_[pos_] = x;
    z_[pos_ + l_] = x;
    if (++phase_ < d_) return false;
    phase_ = 0;
    const float* z = &z_[pos_];
    const float* h = h_.data();
    float acc = 0.0f;
    for (int k = 0; k < l_; k++) acc += h[k] * z[k];
    *out = acc;
    return true;
}

int RDecimator::process(const float* in, int n, float* out){
    int m = 0;
    for (int i = 0; i < n; i++){
        if (push(in[i], &out[m])) m++;
    }
    return m;
}

// ---------------------------------------------------------------- RDecimator2

void RDecimator2::init(const std::vector<float>& taps, int decim){
    h_ = taps;
    l_ = static_cast<int>(taps.size());
    d_ = decim < 1 ? 1 : decim;
    za_.assign(2 * l_, 0.0f);
    zb_.assign(2 * l_, 0.0f);
    pos_ = 0;
    phase_ = 0;
}

void RDecimator2::reset(){
    for (float& z : za_) z = 0.0f;
    for (float& z : zb_) z = 0.0f;
    pos_ = 0;
    phase_ = 0;
}

bool RDecimator2::push(float a, float b, float* outA, float* outB){
    pos_ = pos_ == 0 ? l_ - 1 : pos_ - 1;
    za_[pos_] = za_[pos_ + l_] = a;
    zb_[pos_] = zb_[pos_ + l_] = b;
    if (++phase_ < d_) return false;
    phase_ = 0;
    const float* h = h_.data();
    const float* p = &za_[pos_];
    const float* q = &zb_[pos_];
    float sa = 0.0f, sb = 0.0f;
    for (int k = 0; k < l_; k++){
        sa += h[k] * p[k];
        sb += h[k] * q[k];
    }
    *outA = sa;
    *outB = sb;
    return true;
}

// ---------------------------------------------------------------- CFilter

void CFilter::init(const std::vector<cf>& taps){
    h_ = taps;
    l_ = static_cast<int>(taps.size());
    z_.assign(2 * l_, cf{0.0f, 0.0f});
    pos_ = 0;
}

void CFilter::reset(){
    for (cf& z : z_) z = {0.0f, 0.0f};
    pos_ = 0;
}

void CFilter::process(const cf* in, int n, cf* out){
    const cf* h = h_.data();
    for (int i = 0; i < n; i++){
        pos_ = pos_ == 0 ? l_ - 1 : pos_ - 1;
        z_[pos_] = in[i];
        z_[pos_ + l_] = in[i];
        const cf* z = &z_[pos_];
        float re = 0.0f, im = 0.0f;
        for (int k = 0; k < l_; k++){
            re += h[k].re * z[k].re - h[k].im * z[k].im;
            im += h[k].re * z[k].im + h[k].im * z[k].re;
        }
        out[i] = {re, im};
    }
}

// ---------------------------------------------------------------- DecimChain

void DecimChain::init(double inRate, int total, double fpass){
    total_ = total < 1 ? 1 : total;
    st_.clear();
    double rate = inRate;
    for (int d : factorize(total_)){
        const double outRate = rate / d;
        // What lands above outRate - fpass folds back outside |f| <= fpass,
        // where a later stage (or the channel filter) removes it
        double fstop = outRate - fpass;
        if (fstop < fpass * 1.05) fstop = fpass * 1.05;
        CDecimator c;
        c.init(designLowpass(fpass, fstop, rate, 511), d);
        st_.push_back(c);
        rate = outRate;
    }
}

void DecimChain::reset(){
    for (CDecimator& c : st_) c.reset();
}

int DecimChain::tapsPerInput() const {
    double cost = 0.0, rateDiv = 1.0;
    for (const CDecimator& c : st_){
        cost += static_cast<double>(c.taps()) / c.decim() / rateDiv;
        rateDiv *= c.decim();
    }
    return static_cast<int>(cost + 0.5);
}

int DecimChain::process(const cf* in, int n, cf* out){
    if (st_.empty()){
        memcpy(out, in, sizeof(cf) * n);
        return n;
    }
    if (st_.size() == 1) return st_[0].process(in, n, out);
    if (static_cast<int>(a_.size()) < n) a_.resize(n);
    if (static_cast<int>(b_.size()) < n) b_.resize(n);
    const cf* src = in;
    int m = n;
    for (size_t s = 0; s < st_.size(); s++){
        cf* dst = s + 1 == st_.size() ? out : (s % 2 == 0 ? a_.data() : b_.data());
        m = st_[s].process(src, m, dst);
        src = dst;
    }
    return m;
}

// ---------------------------------------------------------------- NCO

void Nco::setFrequency(double hz, double rate){
    hz_ = hz;
    rate_ = rate;
    const double w = 2.0 * kPiD * hz / rate;
    rot_ = {static_cast<float>(cos(w)), static_cast<float>(sin(w))};
}

cf Nco::next(){
    const cf c = cur_;
    cur_ = cmul(cur_, rot_);
    if (++count_ >= 1024){
        count_ = 0;
        cur_ = cur_ * (1.0f / sqrtf(mag2(cur_)));
    }
    return c;
}

void Nco::mix(const cf* in, int n, cf* out){
    cf c = cur_;
    const cf r = rot_;
    for (int i = 0; i < n; i++){
        out[i] = cmul(in[i], c);
        c = cmul(c, r);
    }
    // Keep |c| = 1 against rounding
    const float k = 1.0f / sqrtf(mag2(c));
    cur_ = c * k;
}

namespace {
constexpr int kTab = 4096;
struct SinTable {
    float v[kTab];
    SinTable(){
        for (int i = 0; i < kTab; i++) v[i] = static_cast<float>(sin(2.0 * kPiD * i / kTab));
    }
};
const SinTable& sinTab(){
    static const SinTable t;
    return t;
}
}  // namespace

float sinCycles(float cycles){
    const float f = cycles - floorf(cycles);
    int i = static_cast<int>(f * kTab + 0.5f);
    return sinTab().v[i & (kTab - 1)];
}

float cosCycles(float cycles){
    return sinCycles(cycles + 0.25f);
}

void sinCosCycles(float cycles, float* s, float* c){
    const float f = cycles - floorf(cycles);
    const int i = static_cast<int>(f * kTab + 0.5f);
    const float* v = sinTab().v;
    *s = v[i & (kTab - 1)];
    *c = v[(i + kTab / 4) & (kTab - 1)];
}

// ---------------------------------------------------------------- small filters

void DcBlock::process(cf* x, int n){
    cf x1 = x1_, y1 = y1_;
    const float r = r_;
    for (int i = 0; i < n; i++){
        const cf in = x[i];
        const cf y = {in.re - x1.re + r * y1.re, in.im - x1.im + r * y1.im};
        x1 = in;
        y1 = y;
        x[i] = y;
    }
    x1_ = x1;
    y1_ = y1;
}

void Deemphasis::init(double tauS, double rate){
    a_ = tauS > 0.0 ? static_cast<float>(1.0 - exp(-1.0 / (rate * tauS))) : 1.0f;
    y_ = 0.0f;
}

void HighPass::init(double cornerHz, double rate){
    a_ = static_cast<float>(1.0 - exp(-2.0 * kPiD * cornerHz / rate));
    lp_ = 0.0f;
}

void Agc::init(double rate, float target, float maxGain){
    attack_ = static_cast<float>(1.0 - exp(-1.0 / (0.002 * rate)));
    release_ = static_cast<float>(1.0 - exp(-1.0 / (0.6 * rate)));
    holdLen_ = static_cast<int>(0.25 * rate);
    target_ = target;
    maxGain_ = maxGain;
    peak_ = 0.0f;
    hold_ = 0;
}

float Agc::gain() const {
    const float g = peak_ > 1e-9f ? target_ / peak_ : maxGain_;
    return g > maxGain_ ? maxGain_ : g;
}

float Agc::step(float x){
    const float a = fabsf(x);
    if (a > peak_){
        peak_ += attack_ * (a - peak_);
        hold_ = holdLen_;
    } else if (hold_ > 0){
        hold_--;
    } else {
        peak_ += release_ * (a - peak_);
    }
    float y = x * gain();
    if (y > 1.0f) y = 1.0f;
    if (y < -1.0f) y = -1.0f;
    return y;
}

namespace {
struct U8Table {
    float v[256];
    U8Table(){
        for (int i = 0; i < 256; i++) v[i] = (i - 127.4f) / 128.0f;
    }
};
}  // namespace

void u8ToFloat(const uint8_t* iq, int pairs, cf* out){
    static const U8Table t;
    const float* lut = t.v;
    for (int i = 0; i < pairs; i++) out[i] = {lut[iq[2 * i]], lut[iq[2 * i + 1]]};
}

}  // namespace sp
