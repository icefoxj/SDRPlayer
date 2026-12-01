#pragma once

// Radix-2 complex FFT (in place, decimation in time) and the spectrum
// estimator behind the band scope and the waterfall: windowed FFTs of the
// IQ stream, averaged in power, in dB relative to a full-scale tone.

#include <stdint.h>
#include <vector>

#include "dsp.h"

namespace sp {

class Fft {
public:
    explicit Fft(int n = 0){ if (n) init(n); }
    void init(int n);                  // n: a power of two
    void forward(cf* x) const;         // in place
    int  size() const { return n_; }

private:
    int n_ = 0;
    std::vector<cf>  tw_;
    std::vector<int> rev_;
};

// One spectrum frame: bins from -rate/2 to +rate/2 (DC in the middle),
// power in dBFS per bin, plus the noise floor and what it was measured on
struct SpectrumFrame {
    std::vector<float> db;
    double   rate = 0.0;     // samples per second of the IQ it came from
    int64_t  center = 0;     // the dongle's centre frequency, Hz
    float    floorDb = -100.0f;   // noise floor per bin
    float    binHz = 0.0f;
    uint32_t seq = 0;        // frame counter
    uint32_t gen = 0;        // the tuning generation it was measured in
};

// Collects FFTs of the stream and publishes an averaged frame every
// `hop` samples
class Spectrum {
public:
    // n: FFT size; frames per second at this rate; ffts averaged per frame
    void init(int n, double rate, double framesPerSecond, int average = 2);
    // Feeds DC-blocked samples; returns true when a new frame is ready
    bool feed(const cf* x, int count, int64_t center, uint32_t gen);
    const SpectrumFrame& frame() const { return frame_; }
    int  size() const { return n_; }
    // Equivalent noise bandwidth of the window, in bins
    static float enbw();
    void reset();

private:
    void compute();

    int    n_ = 0;
    Fft    fft_;
    std::vector<float> win_;
    std::vector<cf>    buf_, work_;
    std::vector<float> acc_;
    int    fill_ = 0;        // samples in buf_
    int    hop_ = 0;         // samples between FFTs
    int    sinceFft_ = 0;
    int    average_ = 2, done_ = 0;
    float  norm_ = 1.0f;
    bool   primed_ = false;
    SpectrumFrame frame_;
};

// Noise floor of a dB spectrum: the given quantile (0..1) of the bins in
// the central 90 %
float noiseFloor(const std::vector<float>& db, float quantile = 0.3f);

// The floor (a low quantile of dB values) sits below the mean noise power
// by about this much: measured on white noise (test squelch_noise_and_signal)
constexpr float kFloorBiasDb = 1.6f;

// SNR of a channel from a spectrum frame: the bins' power within +-bw/2
// of hz against the noise floor over the same width (the same scale as
// the receiver's SNR)
float channelSnr(const SpectrumFrame& f, double hz, double bw);

}  // namespace sp
