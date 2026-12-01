#pragma once

// The radio: IQ from the dongle in, stereo audio at 48 kHz out.
//
//   IQ (rate) -> NCO (VFO offset) -> decimation chain ->
//     WFM: 240 kHz -> FM discriminator -> multiplex at 240 kHz ->
//          pilot PLL (19 kHz), mono / stereo (38 kHz), RDS (57 kHz),
//          15 kHz low-pass, / 5 -> de-emphasis -> 48 kHz L / R
//     NFM, AM: 48 kHz -> channel filter -> discriminator / envelope
//     USB, LSB, CW: 48 kHz -> / 4 -> 12 kHz -> sharp channel filter ->
//          product detector + AGC -> x 4 -> 48 kHz
//
// The channel's power against the spectrum's noise floor gives the SNR
// that the squelch and the scanner use. See docs/design.md.

#include <stdint.h>
#include <vector>

#include "dsp.h"
#include "rds.h"

namespace sp {

enum class Mode : uint8_t { WFM, NFM, AM, USB, LSB, CW };
constexpr int kModeCount = 6;
const char* modeName(Mode m);
// Default channel bandwidth (Hz) and the choices offered, per mode
int  defaultBandwidth(Mode m);
const int* bandwidthChoices(Mode m, int* count);

struct RxConfig {
    double rate = 1200000.0;   // dongle sample rate: a multiple of 240 kHz
    double offsetHz = 0.0;     // VFO minus the dongle's centre
    Mode   mode = Mode::WFM;
    int    bandwidth = 0;      // Hz, 0 = the mode's default
    bool   stereo = true;      // WFM: decode stereo when the pilot is there
    int    deemphUs = 75;      // WFM de-emphasis: 75 (Americas) or 50 (Europe)
    int    squelchDb = 0;      // SNR to open; 0 = always open
    float  volume = 0.5f;      // 0..1
    bool   mute = false;
    int    cwPitch = 700;      // Hz
};

struct RxStatus {
    float   powerDb = -120.0f;   // channel power, dBFS
    float   snrDb = 0.0f;        // against the noise floor in the channel's width
    bool    squelchOpen = true;
    bool    stereo = false;      // pilot locked and stereo decoded
    float   pilot = 0.0f;        // pilot amplitude (multiplex units, ~0.09 on air)
    float   rdsQuality = 0.0f;
    RdsInfo rds;
    float   audioPeak = 0.0f;    // 0..1, before the volume
};

class Receiver {
public:
    static constexpr int kIfRate = 240000;
    static constexpr int kAudioRate = 48000;

    Receiver();
    void configure(const RxConfig& c);
    // DC-blocked IQ at the configured rate in; interleaved stereo int16 at
    // 48 kHz appended to `out`
    void process(const cf* iq, int n, std::vector<int16_t>& out);
    // The noise floor per FFT bin (dBFS) and the bin width, for the SNR
    void setNoiseFloor(float floorBinDb, float binHz);
    const RxStatus& status() const { return st_; }
    const RxConfig& config() const { return cfg_; }
    // Forget the RDS station (after a retune)
    void resetRds();
    // Multiply-adds per input sample, for the docs and the CPU budget test
    int  costPerSample() const;

private:
    void rebuild();
    void runWfm(const cf* x, int n, std::vector<int16_t>& out);
    void runNarrow(const cf* x, int n, std::vector<int16_t>& out);
    void runSsb(const cf* x, int n, std::vector<int16_t>& out);
    void emit(float l, float r, std::vector<int16_t>& out);
    void measure(const cf* x, int n, int bandwidth);

    RxConfig cfg_;
    RxStatus st_;
    bool     built_ = false;
    double   builtRate_ = 0.0;
    Mode     builtMode_ = Mode::WFM;
    int      builtBw_ = 0;
    int      bw_ = 0;

    Nco        nco_;
    DecimChain chain_;
    std::vector<cf>    mixed_, base_, chan_, ssb_;
    std::vector<float> fbuf_;

    // WFM
    cf          lastIq_ = {1.0f, 0.0f};
    RDecimator2 stereoLp_;   // sum and difference, in lockstep
    Deemphasis  deL_, deR_;
    float       ph_ = 0.0f, freq_ = 0.0f;   // pilot PLL, cycles
    int         cycles_ = 0;                // pilot cycles modulo 16
    float       pi1_ = 0, pq1_ = 0, pi2_ = 0, pq2_ = 0;
    float       pilotAvg_ = 0.0f;
    bool        stereoOn_ = false;
    float       pendingMono_ = 0.0f, pendingDiff_ = 0.0f;
    RdsDemod    rdsDemod_;
    RdsDecoder  rdsDec_;

    // NFM / AM
    CFilter     chanFilter_;
    RDecimator  audioLp_;
    HighPass    hp1_, hp2_;
    float       carrier_ = 0.0f;

    // SSB / CW at 12 kHz
    CDecimator  ssbDec_;
    CFilter     ssbFilter_;
    RDecimator  interp_;
    Nco         bfo_;
    Agc         agc_;

    // Squelch
    float  floorBinDb_ = -200.0f, binHz_ = 0.0f;
    bool   haveFloor_ = false;
    float  powAvg_ = 0.0f;
    int    tail_ = 0;
    float  peak_ = 0.0f;
};

}  // namespace sp
