#include "bands.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace sp {

Path pathOf(int64_t hz){
    if (hz <= 28800000) return Path::Hf;
    if (hz < 250000000) return Path::Vhf;
    return Path::Uhf;
}

const char* pathName(Path p){
    switch (p){
        case Path::Hf:  return "HF";
        case Path::Vhf: return "VHF";
        case Path::Uhf: return "UHF";
    }
    return "?";
}

bool notchOn(int64_t hz){
    const bool inside = hz <= 2200000 || (hz >= 85000000 && hz <= 112000000)
                        || (hz >= 172000000 && hz <= 242000000);
    return !inside;
}

namespace {

// By frequency. Broadcast steps follow the Americas (10 kHz AM); edit
// with care: the README's band table lists these.
const Band kBands[] = {
    {"MW AM",        530000,     1710000,    1000000,    Mode::AM,  10000,  10000, false},
    {"HAM 80M",      3500000,    4000000,    3700000,    Mode::LSB, 100,    0,     false},
    {"SW 49M",       5900000,    6200000,    6000000,    Mode::AM,  5000,   8000,  false},
    {"HAM 40M",      7000000,    7300000,    7100000,    Mode::LSB, 100,    0,     false},
    {"SW 41M",       7300000,    7450000,    7350000,    Mode::AM,  5000,   8000,  false},
    {"SW 31M",       9400000,    9900000,    9500000,    Mode::AM,  5000,   8000,  false},
    {"SW 25M",       11600000,   12100000,   11700000,   Mode::AM,  5000,   8000,  false},
    {"HAM 20M",      14000000,   14350000,   14200000,   Mode::USB, 100,    0,     false},
    {"SW 19M",       15100000,   15800000,   15200000,   Mode::AM,  5000,   8000,  false},
    {"SW 16M",       17480000,   17900000,   17600000,   Mode::AM,  5000,   8000,  false},
    {"HAM 15M",      21000000,   21450000,   21300000,   Mode::USB, 100,    0,     false},
    {"SW 13M",       21450000,   21850000,   21500000,   Mode::AM,  5000,   8000,  false},
    {"CB 11M",       26965000,   27405000,   27185000,   Mode::AM,  10000,  8000,  false},
    {"HAM 10M",      28000000,   29700000,   28500000,   Mode::USB, 100,    0,     false},
    {"FM EXTENDED",  76000000,   87500000,   80000000,   Mode::WFM, 100000, 0,     false},
    {"FM BROADCAST", 87500000,   108000000,  100100000,  Mode::WFM, 100000, 0,     false},
    {"AIRBAND",      118000000,  137000000,  121500000,  Mode::AM,  25000,  8000,  false},
    {"HAM 2M",       144000000,  148000000,  145000000,  Mode::NFM, 12500,  12500, false},
    {"MARINE VHF",   156000000,  162025000,  156800000,  Mode::NFM, 25000,  12500, false},
    {"NOAA WX",      162400000,  162550000,  162550000,  Mode::NFM, 25000,  12500, false},
    {"HAM 70CM",     430000000,  440000000,  433500000,  Mode::NFM, 12500,  12500, false},
    {"ISM 433",      433050000,  434790000,  433920000,  Mode::NFM, 25000,  25000, false},
    {"PMR446",       446000000,  446200000,  446006250,  Mode::NFM, 12500,  12500, false},
    {"FRS GMRS",     462550000,  467725000,  462562500,  Mode::NFM, 12500,  12500, false},
    {"ADS-B 1090",   1089000000, 1091000000, 1090000000, Mode::AM,  0,      0,     true},
};

const int kSteps[] = {10, 50, 100, 500, 1000, 2500, 5000, 6250, 8333, 9000, 10000, 12500, 25000,
                      50000, 100000, 200000, 1000000};

}  // namespace

int bandCount(){
    return static_cast<int>(sizeof(kBands) / sizeof(kBands[0]));
}

const Band& band(int i){
    return kBands[i < 0 ? 0 : (i >= bandCount() ? bandCount() - 1 : i)];
}

int bandAt(int64_t hz){
    int best = -1;
    for (int i = 0; i < bandCount(); i++){
        if (hz >= kBands[i].lo && hz <= kBands[i].hi){
            if (best < 0 || kBands[i].hi - kBands[i].lo < kBands[best].hi - kBands[best].lo) best = i;
        }
    }
    return best;
}

int stepCount(){
    return static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));
}

int stepAt(int i){
    return kSteps[i < 0 ? 0 : (i >= stepCount() ? stepCount() - 1 : i)];
}

int stepIndex(int hz){
    int best = 0;
    for (int i = 1; i < stepCount(); i++){
        if (labs(kSteps[i] - hz) < labs(kSteps[best] - hz)) best = i;
    }
    return best;
}

int64_t clampFrequency(int64_t hz){
    return hz < kMinFreq ? kMinFreq : (hz > kMaxFreq ? kMaxFreq : hz);
}

int64_t stepFrequency(int64_t hz, int step, int dir){
    if (step <= 0) return hz;
    const double g = step == 8333 ? 25000.0 / 3.0 : static_cast<double>(step);
    const double k = static_cast<double>(hz) / g;
    const double kr = floor(k + 0.5);
    double kn;
    if (fabs(k - kr) * g < 1.0){
        kn = kr + (dir > 0 ? 1.0 : -1.0);   // on the grid (within the 1 Hz rounding)
    } else {
        kn = dir > 0 ? ceil(k) : floor(k);  // off it: to the next grid line
    }
    return clampFrequency(static_cast<int64_t>(floor(kn * g + 0.5)));
}

void formatStep(int step, char* out, int n){
    if (step == 8333){
        snprintf(out, n, "8.33K");
    } else if (step < 1000){
        snprintf(out, n, "%d", step);
    } else if (step < 1000000){
        if (step % 1000 == 0) snprintf(out, n, "%dK", step / 1000);
        else if (step % 100 == 0) snprintf(out, n, "%d.%dK", step / 1000, (step % 1000) / 100);
        else snprintf(out, n, "%d.%02dK", step / 1000, (step % 1000) / 10);
    } else {
        snprintf(out, n, "%dM", step / 1000000);
    }
}

void formatFrequency(int64_t hz, char* out, int n){
    if (hz < 0) hz = 0;
    const long mhz = static_cast<long>(hz / 1000000);   // < 2^31: fits a 32-bit long too
    const int khz = static_cast<int>((hz / 1000) % 1000);
    const int h = static_cast<int>(hz % 1000);
    snprintf(out, n, "%ld.%03d %03d", mhz, khz, h);
}

void formatMHz(int64_t hz, char* out, int n){
    if (hz < 0) hz = 0;
    snprintf(out, n, "%ld.%03d", static_cast<long>(hz / 1000000), static_cast<int>((hz / 1000) % 1000));
}

int stepDigitFromRight(int step){
    int d = 0;
    for (long v = step; v >= 10; v /= 10) d++;
    return d + (d >= 3 ? 1 : 0) + (d >= 6 ? 1 : 0);
}

int64_t parseFrequency(const char* text, char unit){
    if (!text || !*text) return 0;
    int dots = 0, digits = 0;
    for (const char* p = text; *p; p++){
        if (*p == '.') dots++;
        else if (*p >= '0' && *p <= '9') digits++;
        else return 0;
    }
    if (dots > 1 || digits == 0) return 0;
    const double v = strtod(text, nullptr);
    double hz;
    if (unit == 'K' || unit == 'k') hz = v * 1e3;
    else if (unit == 0 && v > kMaxFreq / 1e6) hz = v * 1e3;
    else hz = v * 1e6;
    const int64_t r = static_cast<int64_t>(floor(hz + 0.5));
    if (r < kMinFreq || r > kMaxFreq) return 0;
    return r;
}

}  // namespace sp
