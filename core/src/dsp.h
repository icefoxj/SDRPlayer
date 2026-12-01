#pragma once

// DSP building blocks for the receiver: complex samples, windowed-sinc FIR
// design, decimating filters (complex and real), a multi-stage decimation
// chain, a numerically controlled oscillator, DC blocking, de-emphasis and
// an audio AGC. Plain C++14, no OS headers: the same code runs on the
// CardputerZero and in the host tests.

#include <stdint.h>
#include <vector>

namespace sp {

constexpr double kPiD = 3.14159265358979323846;
constexpr float  kPi  = 3.14159265358979f;
constexpr float  kTwoPi = 6.28318530717959f;

struct cf {
    float re;
    float im;
};

inline cf operator+(cf a, cf b){ return {a.re + b.re, a.im + b.im}; }
inline cf operator-(cf a, cf b){ return {a.re - b.re, a.im - b.im}; }
inline cf operator*(cf a, float k){ return {a.re * k, a.im * k}; }
inline cf cmul(cf a, cf b){ return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re}; }
// a * conj(b)
inline cf cmulConj(cf a, cf b){ return {a.re * b.re + a.im * b.im, a.im * b.re - a.re * b.im}; }
inline float mag2(cf a){ return a.re * a.re + a.im * a.im; }

// ---------------------------------------------------------------- design

// Length of a Kaiser-windowed sinc low-pass with this transition band and
// 60 dB of stop band: about 3.6 * rate / (fstop - fpass) taps, odd, at
// most maxTaps
int lowpassLength(double fpass, double fstop, double rate, int maxTaps = 1023);

// Low-pass taps: cutoff halfway between fpass and fstop, Kaiser window
// (60 dB in the stop band), DC gain exactly 1
std::vector<float> designLowpass(double fpass, double fstop, double rate, int maxTaps = 1023);

// Complex band-pass taps: the low-pass for a band of width (hi - lo) moved
// to the band's centre. lo / hi in Hz, either sign (LSB: both negative).
// Unity gain at the centre.
void designBandpass(double lo, double hi, double transition, double rate, int maxTaps,
                    std::vector<cf>& taps);

// ---------------------------------------------------------------- filters

// Complex input, real taps, every decim-th output kept (decim 1: a plain
// FIR). The delay line is doubled so each output is one contiguous dot
// product.
class CDecimator {
public:
    void init(const std::vector<float>& taps, int decim);
    void reset();
    // Returns the number of outputs written; out holds at least n / decim + 1
    int  process(const cf* in, int n, cf* out);
    // One sample in; true (and *out set) when an output falls due
    bool push(cf x, cf* out);
    int  decim() const { return d_; }
    int  taps() const { return l_; }

private:
    std::vector<float> h_;
    std::vector<cf>    z_;
    int l_ = 0, d_ = 1, pos_ = 0, phase_ = 0;
};

// Real input, real taps, decimating
class RDecimator {
public:
    void init(const std::vector<float>& taps, int decim);
    void reset();
    int  process(const float* in, int n, float* out);
    bool push(float x, float* out);
    int  taps() const { return l_; }

private:
    std::vector<float> h_;
    std::vector<float> z_;
    int l_ = 0, d_ = 1, pos_ = 0, phase_ = 0;
};

// Two real inputs through the same taps in lockstep (the stereo
// multiplex's sum and difference): one pass over the taps for both
class RDecimator2 {
public:
    void init(const std::vector<float>& taps, int decim);
    void reset();
    bool push(float a, float b, float* outA, float* outB);
    int  taps() const { return l_; }

private:
    std::vector<float> h_;
    std::vector<float> za_, zb_;
    int l_ = 0, d_ = 1, pos_ = 0, phase_ = 0;
};

// Complex input, complex taps, no decimation (the SSB / CW channel filter)
class CFilter {
public:
    void init(const std::vector<cf>& taps);
    void reset();
    void process(const cf* in, int n, cf* out);
    int  taps() const { return l_; }

private:
    std::vector<cf> h_;
    std::vector<cf> z_;
    int l_ = 0, pos_ = 0;
};

// Decimation by `total` in stages (its prime factors, largest first), each
// stage's filter passing |f| <= fpass and stopping what would alias into
// it. Output rate = inRate / total.
class DecimChain {
public:
    void init(double inRate, int total, double fpass);
    void reset();
    // out holds at least n / total + stages
    int  process(const cf* in, int n, cf* out);
    int  total() const { return total_; }
    int  stages() const { return static_cast<int>(st_.size()); }
    int  tapsPerInput() const;   // cost estimate: multiply-adds per input sample

private:
    std::vector<CDecimator> st_;
    std::vector<cf>         a_, b_;
    int total_ = 1;
};

// ---------------------------------------------------------------- oscillators

// Complex oscillator by a rotating phasor, renormalised every block
class Nco {
public:
    void setFrequency(double hz, double rate);
    // out = in * exp(j * phase), the phase advancing per sample
    void mix(const cf* in, int n, cf* out);
    cf   next();

private:
    cf  rot_ = {1.0f, 0.0f};
    cf  cur_ = {1.0f, 0.0f};
    double hz_ = 0.0, rate_ = 1.0;
    int count_ = 0;
};

// sin / cos from a 4096-entry table (phase in cycles, any value)
float sinCycles(float cycles);
float cosCycles(float cycles);
void  sinCosCycles(float cycles, float* s, float* c);

// atan2 by a polynomial (Abramowitz & Stegun 4.4.49 on [0, 1], folded into
// the octants): |error| < 1e-6 rad, several times faster than atan2f
inline float fastAtan2(float y, float x){
    const float ax = x < 0.0f ? -x : x, ay = y < 0.0f ? -y : y;
    const bool swap = ay > ax;
    const float mx = swap ? ay : ax, mn = swap ? ax : ay;
    if (mx == 0.0f) return 0.0f;
    const float a = mn / mx, t = a * a;
    float r = ((((((((0.0028662257f * t - 0.0161657367f) * t + 0.0429096138f) * t - 0.0752896400f) * t
                   + 0.1065626393f) * t - 0.1420889944f) * t + 0.1999355085f) * t - 0.3333314528f) * t + 1.0f) * a;
    if (swap) r = 1.57079633f - r;
    if (x < 0.0f) r = 3.14159265f - r;
    return y < 0.0f ? -r : r;
}

// ---------------------------------------------------------------- small filters

// Removes the ADC's DC offset: y = x - x1 + r * y1
class DcBlock {
public:
    explicit DcBlock(float r = 0.9995f) : r_(r) {}
    void process(cf* x, int n);
    void reset(){ x1_ = {0, 0}; y1_ = {0, 0}; }

private:
    float r_;
    cf    x1_ = {0, 0}, y1_ = {0, 0};
};

// One-pole low-pass: the FM de-emphasis (tau in seconds)
class Deemphasis {
public:
    void init(double tauS, double rate);
    float step(float x){ y_ += a_ * (x - y_); return y_; }
    void reset(){ y_ = 0.0f; }

private:
    float a_ = 1.0f, y_ = 0.0f;
};

// One-pole high-pass (audio DC and sub-audio tones)
class HighPass {
public:
    void init(double cornerHz, double rate);
    float step(float x){ lp_ += a_ * (x - lp_); return x - lp_; }
    void reset(){ lp_ = 0.0f; }

private:
    float a_ = 0.0f, lp_ = 0.0f;
};

// Audio AGC for AM / SSB / CW: peak follower with fast attack and slow
// release, gain limited to maxGain
class Agc {
public:
    void init(double rate, float target = 0.35f, float maxGain = 3000.0f);
    float step(float x);
    void reset(){ peak_ = 0.0f; hold_ = 0; }
    float gain() const;

private:
    float attack_ = 0.0f, release_ = 0.0f, target_ = 0.35f, maxGain_ = 3000.0f;
    float peak_ = 0.0f;
    int   hold_ = 0, holdLen_ = 0;
};

// The RTL2832U's unsigned 8-bit samples to floats: (v - 127.4) / 128
void u8ToFloat(const uint8_t* iq, int pairs, cf* out);

// Prime factors of n, largest first (decimation stages)
std::vector<int> factorize(int n);

}  // namespace sp
