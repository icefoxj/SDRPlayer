#pragma once

// Test signals: a band of synthetic stations as the dongle would deliver
// them (unsigned 8-bit IQ), for the closed-loop tests, the screen previews
// and `sp01 --demo` (no dongle needed).
//
// Broadcast FM follows the standard multiplex: 0.9 x [(L+R)/2 +
// (L-R)/2 sin(2 wp t)] + 0.1 sin(wp t) + RDS on sin(3 wp t), the RDS bits
// (1187.5 bit/s, 16 pilot cycles each) differentially coded, biphase, in
// groups 0A (station name) and 2A (radio text) with real checkwords.

#include <stdint.h>
#include <string>
#include <vector>

#include "dsp.h"
#include "receiver.h"

namespace sp {

struct SynthStation {
    double      offsetHz = 0.0;    // from the dongle's centre
    Mode        mode = Mode::WFM;
    float       level = 0.1f;      // carrier amplitude (1 = ADC full scale)
    float       toneHz = 1000.0f;  // left / mono audio tone (0 = silent)
    float       tone2Hz = 0.0f;    // right channel tone (WFM stereo)
    bool        stereo = false;    // WFM: send the pilot and L-R
    float       depth = 0.5f;      // audio level (WFM / NFM: of full deviation; AM: modulation)
    std::string ps;                // WFM: RDS station name ("" = no RDS)
    std::string rt;                // WFM: RDS radio text
    uint16_t    pi = 0xE123;
    uint8_t     pty = 10;
    float       keyHz = 0.0f;      // CW: keying rate (0 = steady carrier)
};

class Synth {
public:
    void init(double rate, uint32_t seed = 12345);
    void add(const SynthStation& s);
    void clear(){ st_.clear(); }
    void setNoise(float sigma){ noise_ = sigma; }   // per I and Q, ADC units
    void generate(cf* out, int n);                  // floats (the receiver's input)
    void generateU8(uint8_t* iq, int pairs);        // what the dongle sends
    double rate() const { return rate_; }

private:
    struct Live {
        SynthStation s;
        double carrier = 0.0;     // cycles
        double fmPhase = 0.0;     // cycles
        double audio = 0.0, audio2 = 0.0;   // cycles
        double pilot = 0.0;       // pilot cycles, unwrapped
        std::vector<uint8_t> bits;   // RDS bits after differential coding
        size_t bit = 0;
        long   bitCycle = -1;
        float  key = 0.0f;
    };
    float gauss();
    static void rdsBits(const SynthStation& s, std::vector<uint8_t>& out);

    double rate_ = 1.0;
    float  noise_ = 0.0f;
    uint32_t rng_ = 1;
    std::vector<Live> st_;
    std::vector<cf> buf_;
};

// Fills a Synth with a demo scene for a band: FM stations around 100 MHz,
// airband AM, 2 m NFM, 40 m SSB... centre and rate as the radio uses them;
// a strong station sits on vfo when it is inside the band (0: none)
void demoScene(Synth& s, int64_t center, double rate, int64_t vfo = 0);

}  // namespace sp
