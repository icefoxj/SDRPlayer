#pragma once

// RDS (EN 50067) for broadcast FM: the station name (PS), the radio text,
// the programme type and the clock, from the 57 kHz subcarrier of the
// stereo multiplex.
//
// RdsDemod turns the multiplex into data bits. It uses the stereo pilot:
// the subcarrier is locked to the pilot's third harmonic and one RDS bit
// lasts exactly 16 pilot cycles, so the carrier and the bit clock come
// straight from the pilot PLL. The bit's start inside those 16 cycles and
// the carrier's phase are unknown constants: the demodulator integrates
// each pilot cycle, tries all 16 bit alignments and keeps the one with the
// most biphase energy.
//
// RdsDecoder finds the 26-bit blocks (16 data + 10 check bits with the
// offset words A, B, C, C', D), groups them and keeps the station's data.

#include <stdint.h>

#include "dsp.h"

namespace sp {

class RdsDemod {
public:
    // rate: the multiplex sample rate (240 kHz in the receiver)
    void init(double rate);
    void reset();
    // One multiplex sample and the pilot phase in cycles, counted modulo
    // 16 (0..16). Returns 0 (no bit), or 1 / 2 for a data bit 0 / 1 after
    // the differential decoding.
    int  step(float mpx, float pilotCycles16);
    // How clearly the best alignment stands out (0..1); > 0.5 is a signal
    float quality() const { return quality_; }

private:
    void slotDone(int slot);

    CDecimator dec_;        // 240 kHz -> 48 kHz around the subcarrier
    CDecimator lp_;         // the data's low-pass at 48 kHz
    int   curSlot_ = -1;
    cf    acc_ = {0, 0};
    cf    slots_[16];       // the last 16 pilot-cycle sums, by slot index
    float energy_[16];      // biphase energy per alignment
    cf    sq_[16];          // mean of the squared metric (carrier phase)
    int   best_ = 0;
    int   bitsSinceChoice_ = 0;
    int   lastSym_ = 0;
    int   pendingBit_ = 0;
    float quality_ = 0.0f;
};

struct RdsInfo {
    uint16_t pi = 0;
    bool     havePi = false;
    uint8_t  pty = 0;
    bool     tp = false;
    char     ps[9] = "";         // station name, 8 characters (spaces kept)
    bool     psReady = false;    // all four segments seen
    char     rt[65] = "";        // radio text
    bool     rtReady = false;
    int      ctHour = -1, ctMinute = -1;   // local clock from group 4A
    uint32_t groups = 0;         // groups decoded
    uint32_t blockErrors = 0;
    bool     synced = false;
};

class RdsDecoder {
public:
    void reset();
    void bit(int b);             // 0 or 1
    const RdsInfo& info() const { return info_; }

    // Checkword for 16 data bits and an offset word (encoder side, tests)
    static uint16_t checkword(uint16_t data, uint16_t offset);
    // Remainder of a 26-bit block modulo the generator polynomial
    static uint16_t syndrome(uint32_t block26);

    static constexpr uint16_t kOffA  = 0x0FC;
    static constexpr uint16_t kOffB  = 0x198;
    static constexpr uint16_t kOffC  = 0x168;
    static constexpr uint16_t kOffCp = 0x350;
    static constexpr uint16_t kOffD  = 0x1B4;

private:
    void group();
    int  blockType(uint32_t reg) const;   // 0 A, 1 B, 2 C, 3 D, 4 C', -1 none

    RdsInfo  info_;
    uint32_t reg_ = 0;
    uint32_t bitCount_ = 0;
    bool     synced_ = false;
    int      expect_ = 0;          // next block position 0..3
    int      sinceBlock_ = 0;
    int      lastType_ = -1;
    uint32_t lastAt_ = 0;
    uint16_t blk_[4] = {0, 0, 0, 0};
    bool     ok_[4] = {false, false, false, false};
    int      recentBad_ = 0, recentCount_ = 0;
    char     ps_[8];
    uint8_t  psMask_ = 0;
    char     rt_[64];
    uint16_t rtMask_ = 0;
    int      rtAb_ = -1;
};

// The programme type's name (RDS, Europe), upper case
const char* ptyName(uint8_t pty);

}  // namespace sp
