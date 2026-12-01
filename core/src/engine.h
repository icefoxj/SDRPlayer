#pragma once

// The DSP thread's work: the dongle's 8-bit IQ in, then DC removal, the
// spectrum (band scope and waterfall) and, by mode, the receiver (audio
// out) or the ADS-B decoder. Single-threaded and portable: the device runs
// it in its DSP thread, the tests and the preview tool call it directly.

#include <stdint.h>
#include <vector>

#include "adsb.h"
#include "fft.h"
#include "receiver.h"

namespace sp {

enum class EngineMode : uint8_t {
    Radio,      // receiver + spectrum
    Adsb,       // 1090 MHz decoder (2 MS/s)
    Spectrum,   // spectrum only (the rtl_tcp server shows what it sends)
};

struct EngineConfig {
    EngineMode mode = EngineMode::Radio;
    double     rate = 1200000.0;
    int64_t    center = 100000000;   // the dongle's centre frequency
    RxConfig   rx;                   // rx.offsetHz = VFO - centre
    uint32_t   gen = 0;              // bumped by every retune of the dongle
};

class Engine {
public:
    static constexpr int kFftSize = 8192;
    static constexpr double kFramesPerSecond = 15.0;

    Engine();
    void configure(const EngineConfig& c);
    const EngineConfig& config() const { return cfg_; }

    // Interleaved unsigned 8-bit IQ; audio (stereo int16, 48 kHz) appended
    // in radio mode
    void process(const uint8_t* iq, int pairs, std::vector<int16_t>& audio, uint32_t nowMs);
    // Same with float samples (tests)
    void processFloat(const cf* x, int n, std::vector<int16_t>& audio, uint32_t nowMs);

    // True once per new spectrum frame
    bool takeSpectrumFlag();
    const SpectrumFrame& spectrum() const { return spec_.frame(); }
    const RxStatus& rx() const { return rx_.status(); }
    Receiver& receiver() { return rx_; }
    AdsbTracker& tracker() { return tracker_; }
    const AdsbDemod& adsbDemod() const { return adsb_; }
    uint64_t samples() const { return samples_; }

private:
    void runFloat(cf* x, int n, std::vector<int16_t>& audio);

    EngineConfig cfg_;
    bool         configured_ = false;
    DcBlock      dc_;
    Spectrum     spec_;
    double       specRate_ = 0.0;
    Receiver     rx_;
    int64_t      lastVfo_ = 0;
    AdsbDemod    adsb_;
    AdsbTracker  tracker_;
    std::vector<AdsbMessage> msgs_;
    std::vector<cf> buf_;
    bool         newFrame_ = false;
    uint64_t     samples_ = 0;
};

}  // namespace sp
