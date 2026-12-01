#pragma once

// What SP-01 remembers between runs (~/.config/sp01/sp01.conf, key=value
// lines) and the small file formats it writes (WAV headers).

#include <stdint.h>
#include <string>
#include <vector>

#include "receiver.h"

namespace sp {

// Sample rates offered: multiples of 240 kHz, so the audio comes out at
// exactly 48 kHz; the V4 is stable up to 2.56 MS/s
constexpr int kRateCount = 5;
extern const int kRates[kRateCount];
constexpr int kDefaultRateIdx = 1;   // 1.2 MS/s

// The R828D's gain steps (tenths of a dB), as librtlsdr lists them; the
// device's own list replaces it when the dongle reports one
extern const int kDefaultGains[29];

constexpr int kMaxMemories = 50;

struct Memory {
    int64_t freq = 0;
    Mode    mode = Mode::NFM;
    int     bw = 0;
    char    name[13] = "";
};

struct Settings {
    int64_t freq = 100100000;
    Mode    mode = Mode::WFM;
    int     bw[kModeCount] = {0, 0, 0, 0, 0, 0};            // 0: the mode's default
    int     step[kModeCount] = {100000, 12500, 10000, 100, 100, 50};
    int     volume = 60;       // 0..100
    int     squelch = 0;       // SNR in dB to open; 0 = off
    int     gain = -1;         // tenths of a dB; -1 = the tuner's AGC
    int     ppm = 0;
    bool    rtlAgc = false;
    int     rateIdx = kDefaultRateIdx;
    int     deemphUs = 75;     // Brazil and the Americas; 50 in Europe
    bool    stereo = true;
    int     zoom = 0;          // 0..3: x1, x2, x4, x8
    int     tcpPort = 1234;
    bool    haveLoc = false;   // the receiver's position, for ADS-B ranges
    double  lat = 0.0, lon = 0.0;
    int     adsbRange = 1;     // index into the radar ranges
    std::vector<Memory> memories;
    // Not saved: the bias tee always starts off (it feeds 4.5 V to the
    // antenna port)
};

std::string saveSettings(const Settings& s);
void        loadSettings(const std::string& text, Settings& s);

// 44-byte header of a PCM WAV file (16-bit samples)
void wavHeader(uint8_t out[44], int rate, int channels, uint32_t dataBytes);

}  // namespace sp
