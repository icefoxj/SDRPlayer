#include "rds.h"

#include <math.h>
#include <string.h>

namespace sp {

// ---------------------------------------------------------------- demodulator

void RdsDemod::init(double rate){
    const int d = static_cast<int>(rate / 48000.0 + 0.5);
    const double r48 = rate / d;
    dec_.init(designLowpass(3000.0, r48 - 3000.0, rate, 255), d);
    // Nearest unwanted energy after the mix: the top of the stereo
    // difference signal (53 kHz) at 4 kHz
    lp_.init(designLowpass(2400.0, 4000.0, r48, 255), 1);
    reset();
}

void RdsDemod::reset(){
    dec_.reset();
    lp_.reset();
    curSlot_ = -1;
    acc_ = {0, 0};
    for (int i = 0; i < 16; i++){
        slots_[i] = {0, 0};
        energy_[i] = 0.0f;
        sq_[i] = {0, 0};
    }
    best_ = 0;
    bitsSinceChoice_ = 0;
    lastSym_ = 0;
    pendingBit_ = 0;
    quality_ = 0.0f;
}

int RdsDemod::step(float mpx, float pilotCycles16){
    float s3, c3;
    sinCosCycles(3.0f * pilotCycles16, &s3, &c3);
    const cf x = {mpx * c3, -mpx * s3};
    cf y48;
    if (dec_.push(x, &y48)){
        cf y;
        lp_.push(y48, &y);
        int slot = static_cast<int>(pilotCycles16);
        if (slot > 15) slot = 15;
        if (slot < 0) slot = 0;
        if (slot != curSlot_){
            if (curSlot_ >= 0) slotDone(curSlot_);
            curSlot_ = slot;
            acc_ = {0, 0};
        }
        acc_ = acc_ + y;
    }
    const int b = pendingBit_;
    pendingBit_ = 0;
    return b;
}

void RdsDemod::slotDone(int slot){
    slots_[slot] = acc_;
    const int a = (slot + 1) & 15;   // a bit would end after this slot
    cf first = {0, 0}, second = {0, 0};
    for (int k = 0; k < 8; k++){
        first = first + slots_[(a + k) & 15];
        second = second + slots_[(a + k + 8) & 15];
    }
    const cf m = first - second;
    const float k = 0.02f;
    energy_[a] += k * (mag2(m) - energy_[a]);
    const cf m2 = {m.re * m.re - m.im * m.im, 2.0f * m.re * m.im};
    sq_[a] = sq_[a] + (m2 - sq_[a]) * k;
    if (a != best_) return;

    const float phi = 0.5f * atan2f(sq_[a].im, sq_[a].re);
    const float soft = m.re * cosf(phi) + m.im * sinf(phi);
    const int sym = soft > 0.0f ? 1 : 0;
    pendingBit_ = (sym ^ lastSym_) + 1;
    lastSym_ = sym;

    if (++bitsSinceChoice_ >= 32){
        bitsSinceChoice_ = 0;
        int top = 0;
        float sum = 0.0f;
        for (int i = 0; i < 16; i++){
            sum += energy_[i];
            if (energy_[i] > energy_[top]) top = i;
        }
        if (energy_[top] > 1.3f * energy_[best_]) best_ = top;
        quality_ = energy_[best_] > 0.0f ? 1.0f - (sum / 16.0f) / energy_[best_] : 0.0f;
        if (quality_ < 0.0f) quality_ = 0.0f;
    }
}

// ---------------------------------------------------------------- blocks

uint16_t RdsDecoder::syndrome(uint32_t block26){
    uint32_t r = block26 & 0x3FFFFFFu;
    for (int i = 25; i >= 10; i--){
        if (r & (1u << i)) r ^= 0x5B9u << (i - 10);
    }
    return static_cast<uint16_t>(r & 0x3FF);
}

uint16_t RdsDecoder::checkword(uint16_t data, uint16_t offset){
    return static_cast<uint16_t>(syndrome(static_cast<uint32_t>(data) << 10) ^ offset);
}

int RdsDecoder::blockType(uint32_t reg) const {
    const uint16_t s = syndrome(reg);
    if (s == kOffA) return 0;
    if (s == kOffB) return 1;
    if (s == kOffC) return 2;
    if (s == kOffD) return 3;
    if (s == kOffCp) return 4;
    return -1;
}

void RdsDecoder::reset(){
    info_ = RdsInfo();
    reg_ = 0;
    bitCount_ = 0;
    synced_ = false;
    expect_ = 0;
    sinceBlock_ = 0;
    lastType_ = -1;
    lastAt_ = 0;
    for (int i = 0; i < 4; i++) ok_[i] = false;
    recentBad_ = recentCount_ = 0;
    memset(ps_, ' ', sizeof(ps_));
    psMask_ = 0;
    memset(rt_, ' ', sizeof(rt_));
    rtMask_ = 0;
    rtAb_ = -1;
}

void RdsDecoder::bit(int b){
    reg_ = ((reg_ << 1) | (b & 1)) & 0x3FFFFFFu;
    bitCount_++;
    if (!synced_){
        const int t = blockType(reg_);
        if (t < 0) return;
        const int pos = t == 4 ? 2 : t;
        if (lastType_ >= 0){
            const int lastPos = lastType_ == 4 ? 2 : lastType_;
            int dpos = (pos - lastPos + 4) % 4;
            if (dpos == 0) dpos = 4;
            if (bitCount_ - lastAt_ == 26u * dpos){
                synced_ = true;
                info_.synced = true;
                for (int i = 0; i < 4; i++) ok_[i] = false;
                blk_[pos] = static_cast<uint16_t>(reg_ >> 10);
                ok_[pos] = true;
                expect_ = (pos + 1) % 4;
                sinceBlock_ = 0;
                recentBad_ = recentCount_ = 0;
                if (pos == 3){
                    group();
                    for (int i = 0; i < 4; i++) ok_[i] = false;
                }
                return;
            }
        }
        lastType_ = t;
        lastAt_ = bitCount_;
        return;
    }
    if (++sinceBlock_ < 26) return;
    sinceBlock_ = 0;
    const int t = blockType(reg_);
    const int pos = expect_;
    const bool good = t == pos || (pos == 2 && t == 4);
    blk_[pos] = static_cast<uint16_t>(reg_ >> 10);
    ok_[pos] = good;
    recentCount_++;
    if (!good){
        recentBad_++;
        info_.blockErrors++;
    }
    if (recentCount_ >= 40){
        if (recentBad_ > 30){
            synced_ = false;
            info_.synced = false;
            lastType_ = -1;
        }
        recentBad_ = recentCount_ = 0;
    }
    expect_ = (pos + 1) % 4;
    if (pos == 3){
        group();
        for (int i = 0; i < 4; i++) ok_[i] = false;
    }
}

namespace {
char rdsChar(uint8_t c){
    return c >= 0x20 && c < 0x7F ? static_cast<char>(c) : ' ';
}
}  // namespace

void RdsDecoder::group(){
    if (!ok_[1]) return;
    if (ok_[0]){
        if (info_.havePi && blk_[0] != info_.pi){
            // Another station: forget the old one's name and text
            memset(ps_, ' ', sizeof(ps_));
            psMask_ = 0;
            memset(rt_, ' ', sizeof(rt_));
            rtMask_ = 0;
            rtAb_ = -1;
            info_.ps[0] = 0;
            info_.psReady = false;
            info_.rt[0] = 0;
            info_.rtReady = false;
            info_.ctHour = info_.ctMinute = -1;
        }
        info_.pi = blk_[0];
        info_.havePi = true;
    }
    const uint16_t b = blk_[1];
    const int type = b >> 12;
    const bool verB = ((b >> 11) & 1) != 0;
    info_.tp = ((b >> 10) & 1) != 0;
    info_.pty = static_cast<uint8_t>((b >> 5) & 31);
    info_.groups++;

    if (type == 0 && ok_[3]){
        const int addr = b & 3;
        ps_[addr * 2] = rdsChar(static_cast<uint8_t>(blk_[3] >> 8));
        ps_[addr * 2 + 1] = rdsChar(static_cast<uint8_t>(blk_[3] & 0xFF));
        psMask_ |= static_cast<uint8_t>(1 << addr);
        if (psMask_ == 15){
            memcpy(info_.ps, ps_, 8);
            info_.ps[8] = 0;
            info_.psReady = true;
        }
    } else if (type == 2){
        const int ab = (b >> 4) & 1;
        if (rtAb_ >= 0 && ab != rtAb_){
            memset(rt_, ' ', sizeof(rt_));
            rtMask_ = 0;
        }
        rtAb_ = ab;
        const int addr = b & 15;
        bool got = false;
        if (!verB && ok_[2] && ok_[3]){
            const uint8_t c[4] = {static_cast<uint8_t>(blk_[2] >> 8), static_cast<uint8_t>(blk_[2] & 0xFF),
                                  static_cast<uint8_t>(blk_[3] >> 8), static_cast<uint8_t>(blk_[3] & 0xFF)};
            for (int i = 0; i < 4; i++) rt_[addr * 4 + i] = c[i] == 0x0D ? '\r' : rdsChar(c[i]);
            got = true;
        } else if (verB && ok_[3] && addr < 16){
            const uint8_t c[2] = {static_cast<uint8_t>(blk_[3] >> 8), static_cast<uint8_t>(blk_[3] & 0xFF)};
            for (int i = 0; i < 2; i++) rt_[addr * 2 + i] = c[i] == 0x0D ? '\r' : rdsChar(c[i]);
            got = true;
        }
        if (got){
            rtMask_ |= static_cast<uint16_t>(1 << addr);
            int n = 0;
            for (; n < 64 && rt_[n] != '\r'; n++) info_.rt[n] = rt_[n];
            while (n > 0 && info_.rt[n - 1] == ' ') n--;
            info_.rt[n] = 0;
            info_.rtReady = n > 0;
        }
    } else if (type == 4 && !verB && ok_[2] && ok_[3]){
        const uint16_t c = blk_[2], d = blk_[3];
        const int hour = ((c & 1) << 4) | (d >> 12);
        const int minute = (d >> 6) & 0x3F;
        const int off = (d & 0x1F) * 30 * (((d >> 5) & 1) ? -1 : 1);
        if (hour < 24 && minute < 60){
            const int local = ((hour * 60 + minute + off) % 1440 + 1440) % 1440;
            info_.ctHour = local / 60;
            info_.ctMinute = local % 60;
        }
    }
}

const char* ptyName(uint8_t pty){
    static const char* const kNames[32] = {
        "NONE",     "NEWS",     "AFFAIRS",  "INFO",     "SPORT",    "EDUCATE",  "DRAMA",    "CULTURE",
        "SCIENCE",  "VARIED",   "POP M",    "ROCK M",   "EASY M",   "LIGHT M",  "CLASSICS", "OTHER M",
        "WEATHER",  "FINANCE",  "CHILDREN", "SOCIAL",   "RELIGION", "PHONE IN", "TRAVEL",   "LEISURE",
        "JAZZ",     "COUNTRY",  "NATION M", "OLDIES",   "FOLK M",   "DOCUMENT", "TEST",     "ALARM"};
    return kNames[pty & 31];
}

}  // namespace sp
