#pragma once

// Frequencies: the RTL-SDR Blog V4's range and front end, the band plan
// offered in the BANDS menu, tuning steps, the frequency display and the
// typed-in frequency.

#include <stdint.h>

#include "receiver.h"

namespace sp {

// RTL-SDR Blog V4 (R828D tuner): 500 kHz .. 1766 MHz. Below 28.8 MHz the
// dongle's own upconverter (28.8 MHz LO) is used; the driver adds the
// offset, so the frequency here is always the real one.
constexpr int64_t kMinFreq = 500000;
constexpr int64_t kMaxFreq = 1766000000;

enum class Path : uint8_t { Hf, Vhf, Uhf };
// The V4's triplexer input for a frequency (the driver's own limits)
Path pathOf(int64_t hz);
const char* pathName(Path p);   // "HF", "VHF", "UHF"
// The V4's notch filters (broadcast AM, FM, DAB) are switched off by the
// driver inside those bands and on everywhere else
bool notchOn(int64_t hz);

struct Band {
    const char* name;      // upper case, short
    int64_t     lo, hi;    // Hz
    int64_t     start;     // where BANDS tunes to
    Mode        mode;
    int         step;      // Hz (8333 = 25 kHz / 3, the airband's 8.33 kHz)
    int         bw;        // Hz, 0 = the mode's default
    bool        adsb;      // opens the ADS-B screen instead of the radio
};

int         bandCount();
const Band& band(int i);
// The narrowest band containing hz, or -1
int         bandAt(int64_t hz);

// Tuning steps offered (Hz); 8333 stands for 25/3 kHz
int  stepCount();
int  stepAt(int i);
int  stepIndex(int hz);   // nearest choice
// One step up (+1) or down (-1) from hz, snapped to the step's grid
int64_t stepFrequency(int64_t hz, int step, int dir);
// "100K", "12.5K", "8.33K", "1M", "50"
void formatStep(int step, char* out, int n);

// "101.900 000": MHz with one decimal point and the Hz group after a space
// (SI digit grouping), so it reads 101.9 MHz in any locale
void formatFrequency(int64_t hz, char* out, int n);
// Short form for lists: "101.900", "7.055", "1090.000" (MHz, 3 decimals)
void formatMHz(int64_t hz, char* out, int n);
// Position (characters from the right of formatFrequency's text) of the
// digit a step changes, counting the dots: 100 kHz -> 8 ("101.9|00.000")
int  stepDigitFromRight(int step);

// A typed frequency: digits with an optional '.', in MHz unless unit is
// 'K' (kHz). Without a unit, values above 1766 are taken as kHz
// ("7055" -> 7.055 MHz). Returns 0 when it is not a valid frequency.
int64_t parseFrequency(const char* text, char unit);

int64_t clampFrequency(int64_t hz);

}  // namespace sp
