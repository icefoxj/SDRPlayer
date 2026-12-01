#include "rtltcp.h"

#include <string.h>

namespace sp {

namespace {
void put32(uint8_t* p, uint32_t v){
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}
}  // namespace

void tcpHeader(uint8_t out[12], uint32_t tunerType, uint32_t gainCount){
    memcpy(out, "RTL0", 4);
    put32(out + 4, tunerType);
    put32(out + 8, gainCount);
}

TcpCommand tcpParse(const uint8_t in[5]){
    TcpCommand c;
    c.code = in[0];
    c.param = (static_cast<uint32_t>(in[1]) << 24) | (static_cast<uint32_t>(in[2]) << 16)
              | (static_cast<uint32_t>(in[3]) << 8) | in[4];
    return c;
}

void tcpEncode(const TcpCommand& c, uint8_t out[5]){
    out[0] = c.code;
    put32(out + 1, c.param);
}

const char* tcpCommandName(uint8_t code){
    switch (static_cast<TcpCmd>(code)){
        case TcpCmd::Frequency:      return "FREQ";
        case TcpCmd::SampleRate:     return "RATE";
        case TcpCmd::GainMode:       return "GAIN MODE";
        case TcpCmd::Gain:           return "GAIN";
        case TcpCmd::FreqCorrection: return "PPM";
        case TcpCmd::IfGain:         return "IF GAIN";
        case TcpCmd::TestMode:       return "TEST MODE";
        case TcpCmd::AgcMode:        return "RTL AGC";
        case TcpCmd::DirectSampling: return "DIRECT SAMPLING";
        case TcpCmd::OffsetTuning:   return "OFFSET TUNING";
        case TcpCmd::RtlXtal:        return "RTL XTAL";
        case TcpCmd::TunerXtal:      return "TUNER XTAL";
        case TcpCmd::GainIndex:      return "GAIN INDEX";
        case TcpCmd::BiasTee:        return "BIAS TEE";
    }
    return "UNKNOWN";
}

int TcpCommandReader::feed(const uint8_t* data, int n){
    for (int i = 0; i < n; i++){
        part_[have_++] = data[i];
        if (have_ == 5){
            have_ = 0;
            if (count_ < 32){
                q_[(head_ + count_) % 32] = tcpParse(part_);
                count_++;
            }
        }
    }
    return count_;
}

bool TcpCommandReader::next(TcpCommand* c){
    if (!count_) return false;
    *c = q_[head_];
    head_ = (head_ + 1) % 32;
    count_--;
    return true;
}

}  // namespace sp
