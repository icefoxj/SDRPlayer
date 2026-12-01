#pragma once

// The rtl_tcp protocol (osmocom rtl_tcp, also the RTL-SDR Blog fork), so
// SDR++, SDR#, GQRX, SDRangel and others can use the dongle over Wi-Fi:
//
//   server -> client: 12-byte header "RTL0", tuner type (u32 BE), gain
//                     count (u32 BE), then raw unsigned 8-bit IQ, forever
//   client -> server: 5-byte commands, 1 byte code + u32 BE parameter
//
// The socket side lives in cardputerzero/src/server.cpp; this is the part
// that can be tested.

#include <stdint.h>

namespace sp {

enum class TcpCmd : uint8_t {
    Frequency = 0x01,
    SampleRate = 0x02,
    GainMode = 0x03,        // 0 auto, 1 manual
    Gain = 0x04,            // tenths of a dB
    FreqCorrection = 0x05,  // ppm (signed)
    IfGain = 0x06,          // stage << 16 | gain (tenths of a dB)
    TestMode = 0x07,
    AgcMode = 0x08,         // the RTL2832's digital AGC
    DirectSampling = 0x09,
    OffsetTuning = 0x0A,
    RtlXtal = 0x0B,
    TunerXtal = 0x0C,
    GainIndex = 0x0D,
    BiasTee = 0x0E,
};

struct TcpCommand {
    uint8_t  code = 0;
    uint32_t param = 0;
};

constexpr int kTcpHeaderBytes = 12;
constexpr int kTcpCommandBytes = 5;
constexpr uint32_t kTunerR828D = 6;   // enum rtlsdr_tuner

void        tcpHeader(uint8_t out[12], uint32_t tunerType, uint32_t gainCount);
TcpCommand  tcpParse(const uint8_t in[5]);
void        tcpEncode(const TcpCommand& c, uint8_t out[5]);   // the client side (tests)
const char* tcpCommandName(uint8_t code);

// Collects command bytes from a stream (any chunking) and hands out whole
// commands
class TcpCommandReader {
public:
    // Returns the number of complete commands now available
    int  feed(const uint8_t* data, int n);
    bool next(TcpCommand* c);

private:
    uint8_t    part_[5];
    int        have_ = 0;
    TcpCommand q_[32];
    int        head_ = 0, count_ = 0;
};

}  // namespace sp
