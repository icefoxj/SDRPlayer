#include "sdr.hpp"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>

#include "rtltcp.h"

#ifndef SP01_NO_RTLSDR
#include <rtl-sdr.h>
#endif

namespace cz {

// ---------------------------------------------------------------- ring

IqRing::IqRing(size_t bytes) : buf_(bytes) {}

void IqRing::push(const uint8_t* d, size_t n){
    {
        std::lock_guard<std::mutex> l(m_);
        if (n > buf_.size() - size_){
            dropped_++;
            return;
        }
        const size_t cap = buf_.size();
        size_t tail = (head_ + size_) % cap;
        const size_t first = n < cap - tail ? n : cap - tail;
        memcpy(&buf_[tail], d, first);
        if (n > first) memcpy(&buf_[0], d + first, n - first);
        size_ += n;
    }
    cv_.notify_one();
}

size_t IqRing::pop(uint8_t* d, size_t max, int timeoutMs){
    std::unique_lock<std::mutex> l(m_);
    if (!size_) cv_.wait_for(l, std::chrono::milliseconds(timeoutMs), [this]{ return size_ > 0; });
    size_t n = size_ < max ? size_ : max;
    n &= ~static_cast<size_t>(1);   // whole IQ pairs
    const size_t cap = buf_.size();
    const size_t first = n < cap - head_ ? n : cap - head_;
    memcpy(d, &buf_[head_], first);
    if (n > first) memcpy(d + first, &buf_[0], n - first);
    head_ = (head_ + n) % cap;
    size_ -= n;
    return n;
}

void IqRing::clear(){
    std::lock_guard<std::mutex> l(m_);
    head_ = size_ = 0;
}

// ---------------------------------------------------------------- dongle

Sdr::Sdr() = default;

Sdr::~Sdr(){
    close();
}

SdrState Sdr::state() const {
    std::lock_guard<std::mutex> l(m_);
    return st_;
}

#ifdef SP01_NO_RTLSDR

int Sdr::count(){ return 0; }
std::string Sdr::describeAll(){ return "built without librtlsdr\n"; }
bool Sdr::open(uint32_t, uint32_t){ return false; }
void Sdr::close(){}
void Sdr::reader(){}
void Sdr::setRate(uint32_t hz){ st_.rate = hz; }
void Sdr::setFreq(uint32_t hz){ st_.freq = hz; }
void Sdr::setGain(int t){ st_.gain = t; }
void Sdr::setPpm(int p){ st_.ppm = p; }
void Sdr::setBias(bool on){ st_.bias = on; }
void Sdr::setRtlAgc(bool on){ st_.rtlAgc = on; }
void Sdr::command(uint8_t, uint32_t){}

#else

namespace {

rtlsdr_dev_t* D(void* p){
    return static_cast<rtlsdr_dev_t*>(p);
}

const char* tunerName(enum rtlsdr_tuner t){
    switch (t){
        case RTLSDR_TUNER_E4000:  return "E4000";
        case RTLSDR_TUNER_FC0012: return "FC0012";
        case RTLSDR_TUNER_FC0013: return "FC0013";
        case RTLSDR_TUNER_FC2580: return "FC2580";
        case RTLSDR_TUNER_R820T:  return "R820T";
        case RTLSDR_TUNER_R828D:  return "R828D";
        default:                  return "UNKNOWN";
    }
}

void upper(char* s){
    for (; *s; s++) *s = static_cast<char>(toupper(static_cast<unsigned char>(*s)));
}

void onSamples(unsigned char* buf, uint32_t len, void* ctx){
    static_cast<IqRing*>(ctx)->push(buf, len);
}

}  // namespace

int Sdr::count(){
    return static_cast<int>(rtlsdr_get_device_count());
}

std::string Sdr::describeAll(){
    std::string out;
    const uint32_t n = rtlsdr_get_device_count();
    for (uint32_t i = 0; i < n; i++){
        char m[256] = "", p[256] = "", s[256] = "";
        rtlsdr_get_device_usb_strings(i, m, p, s);
        char line[900];
        snprintf(line, sizeof(line), "rtl-sdr %u: %s / %s / %s / SN %s\n", i, rtlsdr_get_device_name(i), m, p, s);
        out += line;
    }
    if (!n) out = "no rtl-sdr found\n";
    return out;
}

bool Sdr::open(uint32_t rate, uint32_t freq){
    close();
    if (rtlsdr_get_device_count() == 0) return false;
    rtlsdr_dev_t* dev = nullptr;
    if (rtlsdr_open(&dev, 0) != 0 || !dev) return false;
    dev_ = dev;
    sp::DeviceInfo d;
    char m[256] = "", p[256] = "", s[256] = "";
    rtlsdr_get_usb_strings(dev, m, p, s);
    d.v4 = strstr(p, "Blog V4") != nullptr;
    const bool lite = strstr(p, "Blog V4L") != nullptr;
    if (d.v4) snprintf(d.name, sizeof(d.name), lite ? "RTL-SDR BLOG V4 LITE" : "RTL-SDR BLOG V4");
    else snprintf(d.name, sizeof(d.name), "%s", p[0] ? p : "RTL2832U");
    upper(d.name);
    snprintf(d.tuner, sizeof(d.tuner), "%s", tunerName(rtlsdr_get_tuner_type(dev)));
    snprintf(d.serial, sizeof(d.serial), "%s", s);
    const int ng = rtlsdr_get_tuner_gains(dev, nullptr);
    if (ng > 0){
        d.gains.resize(ng);
        rtlsdr_get_tuner_gains(dev, d.gains.data());
    }
    d.present = true;
    info_ = d;

    st_ = SdrState();
    rtlsdr_set_sample_rate(dev, rate);
    rtlsdr_set_center_freq(dev, freq);
    rtlsdr_set_tuner_gain_mode(dev, 0);
    rtlsdr_set_agc_mode(dev, 0);
    rtlsdr_set_bias_tee(dev, 0);
    st_.rate = rate;
    st_.freq = freq;
    rtlsdr_reset_buffer(dev);
    ring_.clear();
    streaming_ = true;
    th_ = std::thread(&Sdr::reader, this);
    fprintf(stderr, "sp01: %s, tuner %s, %d gains, SN %s\n", d.name, d.tuner, ng, d.serial);
    return true;
}

void Sdr::reader(){
    // 15 transfers of 32 KB: 13.6 ms each at 1.2 MS/s
    const int r = rtlsdr_read_async(D(dev_), onSamples, &ring_, 15, 32768);
    streaming_ = false;
    fprintf(stderr, "sp01: the dongle stopped streaming (%d)\n", r);
}

void Sdr::close(){
    if (!dev_) return;
    rtlsdr_cancel_async(D(dev_));
    if (th_.joinable()) th_.join();
    rtlsdr_set_bias_tee(D(dev_), 0);   // never leave 4.5 V on the antenna
    rtlsdr_close(D(dev_));
    dev_ = nullptr;
    streaming_ = false;
    info_ = sp::DeviceInfo();
}

void Sdr::setRate(uint32_t hz){
    std::lock_guard<std::mutex> l(m_);
    if (!dev_ || hz == st_.rate) return;
    if (rtlsdr_set_sample_rate(D(dev_), hz) == 0) st_.rate = hz;
}

void Sdr::setFreq(uint32_t hz){
    std::lock_guard<std::mutex> l(m_);
    if (!dev_ || hz == st_.freq) return;
    if (rtlsdr_set_center_freq(D(dev_), hz) == 0) st_.freq = hz;
}

void Sdr::setGain(int tenths){
    std::lock_guard<std::mutex> l(m_);
    if (!dev_ || tenths == st_.gain) return;
    if (tenths < 0){
        rtlsdr_set_tuner_gain_mode(D(dev_), 0);
    } else {
        rtlsdr_set_tuner_gain_mode(D(dev_), 1);
        rtlsdr_set_tuner_gain(D(dev_), tenths);
    }
    st_.gain = tenths;
}

void Sdr::setPpm(int ppm){
    std::lock_guard<std::mutex> l(m_);
    if (!dev_ || ppm == st_.ppm) return;
    rtlsdr_set_freq_correction(D(dev_), ppm);
    st_.ppm = ppm;
}

void Sdr::setBias(bool on){
    std::lock_guard<std::mutex> l(m_);
    if (!dev_ || on == st_.bias) return;
    if (rtlsdr_set_bias_tee(D(dev_), on ? 1 : 0) == 0) st_.bias = on;
}

void Sdr::setRtlAgc(bool on){
    std::lock_guard<std::mutex> l(m_);
    if (!dev_ || on == st_.rtlAgc) return;
    rtlsdr_set_agc_mode(D(dev_), on ? 1 : 0);
    st_.rtlAgc = on;
}

void Sdr::command(uint8_t code, uint32_t param){
    const int v = static_cast<int>(param);
    switch (static_cast<sp::TcpCmd>(code)){
        case sp::TcpCmd::Frequency:  setFreq(param); return;
        case sp::TcpCmd::SampleRate: setRate(param); return;
        case sp::TcpCmd::GainMode: {
            std::lock_guard<std::mutex> l(m_);
            if (!dev_) return;
            rtlsdr_set_tuner_gain_mode(D(dev_), v ? 1 : 0);
            if (!v) st_.gain = -1;
            return;
        }
        case sp::TcpCmd::Gain: {
            std::lock_guard<std::mutex> l(m_);
            if (!dev_) return;
            rtlsdr_set_tuner_gain(D(dev_), v);
            st_.gain = v;
            return;
        }
        case sp::TcpCmd::FreqCorrection: setPpm(v); return;
        case sp::TcpCmd::IfGain: {
            std::lock_guard<std::mutex> l(m_);
            if (dev_) rtlsdr_set_tuner_if_gain(D(dev_), static_cast<int16_t>(param >> 16), static_cast<int16_t>(param & 0xFFFF));
            return;
        }
        case sp::TcpCmd::TestMode: {
            std::lock_guard<std::mutex> l(m_);
            if (dev_) rtlsdr_set_testmode(D(dev_), v);
            return;
        }
        case sp::TcpCmd::AgcMode: setRtlAgc(v != 0); return;
        case sp::TcpCmd::DirectSampling: {
            std::lock_guard<std::mutex> l(m_);
            if (dev_) rtlsdr_set_direct_sampling(D(dev_), v);
            return;
        }
        case sp::TcpCmd::OffsetTuning: {
            std::lock_guard<std::mutex> l(m_);
            if (dev_) rtlsdr_set_offset_tuning(D(dev_), v);
            return;
        }
        case sp::TcpCmd::RtlXtal: {
            std::lock_guard<std::mutex> l(m_);
            if (dev_) rtlsdr_set_xtal_freq(D(dev_), param, 0);
            return;
        }
        case sp::TcpCmd::TunerXtal: {
            std::lock_guard<std::mutex> l(m_);
            if (dev_) rtlsdr_set_xtal_freq(D(dev_), 0, param);
            return;
        }
        case sp::TcpCmd::GainIndex: {
            const std::vector<int>& g = info_.gains;
            if (param < g.size()){
                std::lock_guard<std::mutex> l(m_);
                if (!dev_) return;
                rtlsdr_set_tuner_gain_mode(D(dev_), 1);
                rtlsdr_set_tuner_gain(D(dev_), g[param]);
                st_.gain = g[param];
            }
            return;
        }
        case sp::TcpCmd::BiasTee: setBias(v != 0); return;
    }
}

#endif

}  // namespace cz
