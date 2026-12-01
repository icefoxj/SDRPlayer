#pragma once

// rtl_tcp over Wi-Fi: SDR++, SDR#, GQRX and the like connect to
// <cardputerzero>:1234 and get the dongle's raw IQ; their commands (tune,
// rate, gain, ppm, bias tee...) go straight to the dongle. One client at a
// time; it listens only while the RTL-TCP screen is open. Like rtl_tcp
// itself it has no password: use it on a network you trust.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "app.h"
#include "sdr.hpp"

namespace cz {

class RtlTcpServer {
public:
    ~RtlTcpServer();
    bool start(uint16_t port, Sdr* sdr);
    void stop();
    bool running() const { return run_; }
    // The dongle's bytes, from the DSP thread
    void push(const uint8_t* iq, size_t n);
    sp::ServerStatus status();

private:
    void loop();
    void serve(int fd);

    int                   listen_ = -1;
    uint16_t              port_ = 1234;
    Sdr*                  sdr_ = nullptr;
    std::thread           th_;
    std::atomic<bool>     run_{false};
    std::atomic<bool>     client_{false};
    std::mutex            m_;
    std::vector<uint8_t>  q_;
    size_t                head_ = 0, size_ = 0;
    uint64_t              sent_ = 0, sentMark_ = 0;
    uint32_t              markMs_ = 0;
    float                 mbps_ = 0.0f;
    uint32_t              drops_ = 0;
    char                  clientIp_[24] = "";
    char                  lastCmd_[24] = "";
};

}  // namespace cz
