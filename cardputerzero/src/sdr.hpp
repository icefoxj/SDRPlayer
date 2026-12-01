#pragma once

// The RTL-SDR dongle through librtlsdr (the RTL-SDR Blog fork, linked in
// statically: it knows the V4's upconverter, notches and triplexer). A
// thread runs rtlsdr_read_async() and copies every USB buffer into a ring
// that the DSP thread drains. Settings change only when they differ from
// what was set. Built with SP01_NO_RTLSDR, it finds no dongle (demo only).

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app.h"

namespace cz {

// Bytes of IQ between the USB callback and the DSP thread
class IqRing {
public:
    explicit IqRing(size_t bytes = 8u << 20);
    void     push(const uint8_t* d, size_t n);         // drops (and counts) what does not fit
    size_t   pop(uint8_t* d, size_t max, int timeoutMs);   // waits up to timeoutMs for data
    void     clear();
    uint64_t dropped() const { return dropped_; }

private:
    std::vector<uint8_t>    buf_;
    size_t                  head_ = 0, size_ = 0;
    std::mutex              m_;
    std::condition_variable cv_;
    std::atomic<uint64_t>   dropped_{0};
};

struct SdrState {
    uint32_t freq = 0;
    uint32_t rate = 0;
    int      gain = -1;     // tenths of a dB, -1 = AGC
    int      ppm = 0;
    bool     bias = false;
    bool     rtlAgc = false;
};

class Sdr {
public:
    Sdr();
    ~Sdr();
    static int         count();
    static std::string describeAll();   // every dongle's USB strings, for --info

    bool open(uint32_t rate, uint32_t freq);   // the first dongle; starts streaming
    void close();                              // bias tee off, then closed
    bool present() const { return dev_ != nullptr && streaming_; }
    bool isOpen() const { return dev_ != nullptr; }
    sp::DeviceInfo info() const { return info_; }
    SdrState state() const;

    void setRate(uint32_t hz);
    void setFreq(uint32_t hz);
    void setGain(int tenths);
    void setPpm(int ppm);
    void setBias(bool on);
    void setRtlAgc(bool on);
    // An rtl_tcp command (sp::TcpCmd code and parameter)
    void command(uint8_t code, uint32_t param);

    IqRing& ring() { return ring_; }

private:
    void reader();

    void*              dev_ = nullptr;   // rtlsdr_dev_t*
    std::thread        th_;
    std::atomic<bool>  streaming_{false};
    mutable std::mutex m_;
    SdrState           st_;
    sp::DeviceInfo     info_;
    IqRing             ring_;
};

}  // namespace cz
