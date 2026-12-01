#include "receiver.h"

#include <math.h>

#include "fft.h"

namespace sp {

namespace {

constexpr float kWfmDev = 75000.0f;       // broadcast FM peak deviation
constexpr float kNfmDev = 5000.0f;        // narrow FM: 5 kHz is full scale
constexpr float kPilotHz = 19000.0f;
constexpr float kLockLevel = 0.035f;      // pilot amplitude to call it stereo

const int kBwWfm[] = {200000};
const int kBwNfm[] = {6250, 12500, 25000};
const int kBwAm[]  = {5000, 8000, 10000};
const int kBwSsb[] = {1800, 2400, 2800, 3000};
const int kBwCw[]  = {250, 500, 1000};

int roundDiv(double a, double b){
    const int d = static_cast<int>(a / b + 0.5);
    return d < 1 ? 1 : d;
}

}  // namespace

const char* modeName(Mode m){
    switch (m){
        case Mode::WFM: return "WFM";
        case Mode::NFM: return "NFM";
        case Mode::AM:  return "AM";
        case Mode::USB: return "USB";
        case Mode::LSB: return "LSB";
        case Mode::CW:  return "CW";
    }
    return "?";
}

const int* bandwidthChoices(Mode m, int* count){
    switch (m){
        case Mode::WFM: *count = 1; return kBwWfm;
        case Mode::NFM: *count = 3; return kBwNfm;
        case Mode::AM:  *count = 3; return kBwAm;
        case Mode::USB:
        case Mode::LSB: *count = 4; return kBwSsb;
        case Mode::CW:  *count = 3; return kBwCw;
    }
    *count = 1;
    return kBwWfm;
}

int defaultBandwidth(Mode m){
    switch (m){
        case Mode::WFM: return 200000;
        case Mode::NFM: return 12500;
        case Mode::AM:  return 10000;
        case Mode::USB:
        case Mode::LSB: return 2400;
        case Mode::CW:  return 500;
    }
    return 10000;
}

Receiver::Receiver(){
    configure(RxConfig());
}

void Receiver::configure(const RxConfig& c){
    const int bw = c.bandwidth > 0 ? c.bandwidth : defaultBandwidth(c.mode);
    const bool need = !built_ || c.rate != builtRate_ || c.mode != builtMode_ || bw != builtBw_
                      || (c.mode == Mode::WFM && c.deemphUs != cfg_.deemphUs)
                      || ((c.mode == Mode::CW) && c.cwPitch != cfg_.cwPitch);
    cfg_ = c;
    bw_ = bw;
    if (need){
        rebuild();
        built_ = true;
        builtRate_ = c.rate;
        builtMode_ = c.mode;
        builtBw_ = bw;
    }
    nco_.setFrequency(-c.offsetHz, c.rate);
    if (c.squelchDb <= 0) st_.squelchOpen = true;
}

void Receiver::rebuild(){
    const double rate = cfg_.rate;
    lastIq_ = {1.0f, 0.0f};
    powAvg_ = 0.0f;
    tail_ = 0;
    carrier_ = 0.0f;
    switch (cfg_.mode){
        case Mode::WFM: {
            chain_.init(rate, roundDiv(rate, kIfRate), 100000.0);
            const std::vector<float> lp = designLowpass(15000.0, 18500.0, kIfRate, 511);
            stereoLp_.init(lp, kIfRate / kAudioRate);
            deL_.init(cfg_.deemphUs * 1e-6, kAudioRate);
            deR_.init(cfg_.deemphUs * 1e-6, kAudioRate);
            ph_ = 0.0f;
            freq_ = kPilotHz / kIfRate;
            cycles_ = 0;
            pi1_ = pq1_ = pi2_ = pq2_ = 0.0f;
            pilotAvg_ = 0.0f;
            stereoOn_ = false;
            rdsDemod_.init(kIfRate);
            rdsDec_.reset();
            break;
        }
        case Mode::NFM:
        case Mode::AM: {
            const double half = 0.5 * bw_;
            chain_.init(rate, roundDiv(rate, kAudioRate), half + 1500.0 > 4000.0 ? half + 1500.0 : 4000.0);
            std::vector<cf> taps;
            const double tw = 0.15 * bw_ > 1000.0 ? 0.15 * bw_ : 1000.0;
            designBandpass(-half, half, tw, kAudioRate, 255, taps);
            chanFilter_.init(taps);
            if (cfg_.mode == Mode::NFM){
                audioLp_.init(designLowpass(3400.0, 5000.0, kAudioRate, 255), 1);
                hp1_.init(250.0, kAudioRate);
                hp2_.init(250.0, kAudioRate);
            } else {
                double pass = half;
                if (pass > 20000.0) pass = 20000.0;
                audioLp_.init(designLowpass(pass, pass + 1500.0, kAudioRate, 255), 1);
                hp1_.init(60.0, kAudioRate);
                hp2_.init(60.0, kAudioRate);
            }
            break;
        }
        case Mode::USB:
        case Mode::LSB:
        case Mode::CW: {
            chain_.init(rate, roundDiv(rate, kAudioRate), 6000.0);
            ssbDec_.init(designLowpass(4500.0, 7500.0, kAudioRate, 255), 4);
            std::vector<cf> taps;
            const double r12 = kAudioRate / 4;
            if (cfg_.mode == Mode::USB){
                designBandpass(300.0, 300.0 + bw_, 200.0, r12, 511, taps);
            } else if (cfg_.mode == Mode::LSB){
                designBandpass(-300.0 - bw_, -300.0, 200.0, r12, 511, taps);
            } else {
                const double tw = 0.3 * bw_ > 100.0 ? 0.3 * bw_ : 100.0;
                designBandpass(-0.5 * bw_, 0.5 * bw_, tw, r12, 511, taps);
            }
            ssbFilter_.init(taps);
            bfo_.setFrequency(cfg_.cwPitch, r12);
            interp_.init(designLowpass(4000.0, 6000.0, kAudioRate, 255), 1);
            agc_.init(r12);
            break;
        }
    }
}

void Receiver::setNoiseFloor(float floorBinDb, float binHz){
    floorBinDb_ = floorBinDb;
    binHz_ = binHz;
    haveFloor_ = binHz > 0.0f;
}

void Receiver::resetRds(){
    rdsDec_.reset();
    rdsDemod_.reset();
    st_.rds = RdsInfo();
}

int Receiver::costPerSample() const {
    int c = chain_.tapsPerInput();
    const double d = cfg_.rate / (cfg_.mode == Mode::WFM ? kIfRate : kAudioRate);
    if (cfg_.mode == Mode::WFM){
        c += static_cast<int>((2.0 * stereoLp_.taps() / 5.0 + 40.0) / d);
    } else if (cfg_.mode == Mode::NFM || cfg_.mode == Mode::AM){
        c += static_cast<int>((2.0 * chanFilter_.taps() + audioLp_.taps()) / d);
    } else {
        c += static_cast<int>((ssbDec_.taps() / 4.0 + ssbFilter_.taps() / 2.0 + interp_.taps()) / d);
    }
    return c;
}

void Receiver::process(const cf* iq, int n, std::vector<int16_t>& out){
    if (n <= 0) return;
    if (static_cast<int>(mixed_.size()) < n){
        mixed_.resize(n);
        base_.resize(n);
        chan_.resize(n);
        ssb_.resize(n);
        fbuf_.resize(n);
    }
    nco_.mix(iq, n, mixed_.data());
    const int m = chain_.process(mixed_.data(), n, base_.data());
    switch (cfg_.mode){
        case Mode::WFM: runWfm(base_.data(), m, out); break;
        case Mode::NFM:
        case Mode::AM:  runNarrow(base_.data(), m, out); break;
        default:        runSsb(base_.data(), m, out); break;
    }
}

void Receiver::measure(const cf* x, int n, int bandwidth){
    if (n <= 0) return;
    float p = 0.0f;
    for (int i = 0; i < n; i++) p += mag2(x[i]);
    p /= n;
    powAvg_ = powAvg_ <= 0.0f ? p : powAvg_ + 0.3f * (p - powAvg_);
    st_.powerDb = 10.0f * log10f(powAvg_ > 1e-15f ? powAvg_ : 1e-15f);
    if (haveFloor_){
        const float noise = floorBinDb_ + kFloorBiasDb
                            + 10.0f * log10f(bandwidth / (binHz_ * Spectrum::enbw()));
        st_.snrDb = st_.powerDb - noise;
    } else {
        st_.snrDb = 0.0f;
    }
    if (cfg_.squelchDb <= 0){
        st_.squelchOpen = true;
        tail_ = 0;
    } else if (st_.snrDb >= cfg_.squelchDb){
        st_.squelchOpen = true;
        tail_ = 3;   // blocks of hang time
    } else if (st_.snrDb < cfg_.squelchDb - 2.0f){
        if (tail_ > 0) tail_--;
        else st_.squelchOpen = false;
    }
}

void Receiver::emit(float l, float r, std::vector<int16_t>& out){
    const float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
    if (a > peak_) peak_ = a;
    float g = cfg_.volume * cfg_.volume;
    if (cfg_.mute || !st_.squelchOpen) g = 0.0f;
    l *= g;
    r *= g;
    if (l > 1.0f) l = 1.0f;
    if (l < -1.0f) l = -1.0f;
    if (r > 1.0f) r = 1.0f;
    if (r < -1.0f) r = -1.0f;
    out.push_back(static_cast<int16_t>(l * 32000.0f));
    out.push_back(static_cast<int16_t>(r * 32000.0f));
}

void Receiver::runWfm(const cf* x, int n, std::vector<int16_t>& out){
    measure(x, n, 200000);
    const float fmGain = kIfRate / (kTwoPi * kWfmDev);
    // Pilot PLL: two one-pole low-passes at ~300 Hz on the mixed pilot,
    // PI loop with a natural frequency of ~15 Hz (cycles per sample)
    const float a = 0.0078f;
    const float wn = kTwoPi * 15.0f / kIfRate;
    const float kp = 2.0f * 0.707f * wn, ki = wn * wn;
    const float f0 = kPilotHz / kIfRate, fMax = 60.0f / kIfRate;
    peak_ = 0.0f;
    for (int i = 0; i < n; i++){
        const cf d = cmulConj(x[i], lastIq_);
        lastIq_ = x[i];
        const float mpx = fastAtan2(d.im, d.re) * fmGain;

        // This sample's pilot phase: the mixer, the 38 kHz and the RDS
        // references all use it (not the updated one, a sample ahead)
        const float phNow = ph_;
        const int cycNow = cycles_;
        float s, c;
        sinCosCycles(phNow, &s, &c);
        pi1_ += a * (mpx * c - pi1_);
        pq1_ += a * (-mpx * s - pq1_);
        pi2_ += a * (pi1_ - pi2_);
        pq2_ += a * (pq1_ - pq2_);
        const float err = fastAtan2(pq2_, pi2_) * (1.0f / kTwoPi);
        freq_ += ki * err;
        if (freq_ > f0 + fMax) freq_ = f0 + fMax;
        if (freq_ < f0 - fMax) freq_ = f0 - fMax;
        ph_ += freq_ + kp * err;
        if (ph_ >= 1.0f){
            ph_ -= 1.0f;
            cycles_ = (cycles_ + 1) & 15;
        } else if (ph_ < 0.0f){
            ph_ += 1.0f;
            cycles_ = (cycles_ + 15) & 15;
        }

        const int bit = rdsDemod_.step(mpx, cycNow + phNow);
        if (bit) rdsDec_.bit(bit - 1);

        // The 38 kHz subcarrier is sin(2 wt) with the pilot sin(wt); the
        // PLL locks to cos, a quarter cycle later: sin(2 wt) = -sin(2 ph)
        const float diff = -2.0f * mpx * sinCycles(2.0f * phNow);
        float mo, df;
        if (stereoLp_.push(mpx, diff, &mo, &df)){
            float l = mo, r = mo;
            if (stereoOn_){
                l = mo + df;
                r = mo - df;
            }
            emit(deL_.step(l), deR_.step(r), out);
        }
    }
    const float level = 2.0f * sqrtf(pi2_ * pi2_ + pq2_ * pq2_);
    pilotAvg_ += 0.2f * (level - pilotAvg_);
    const bool locked = pilotAvg_ > kLockLevel && pi2_ > 0.0f && fabsf(pq2_) < 0.5f * pi2_;
    stereoOn_ = cfg_.stereo && locked;
    st_.pilot = pilotAvg_;
    st_.stereo = stereoOn_;
    st_.rds = rdsDec_.info();
    st_.rdsQuality = rdsDemod_.quality();
    st_.audioPeak = peak_;
}

void Receiver::runNarrow(const cf* x, int n, std::vector<int16_t>& out){
    chanFilter_.process(x, n, chan_.data());
    measure(chan_.data(), n, bw_);
    peak_ = 0.0f;
    if (cfg_.mode == Mode::NFM){
        const float g = kAudioRate / (kTwoPi * kNfmDev);
        for (int i = 0; i < n; i++){
            const cf d = cmulConj(chan_[i], lastIq_);
            lastIq_ = chan_[i];
            float y;
            audioLp_.push(fastAtan2(d.im, d.re) * g, &y);
            y = hp2_.step(hp1_.step(y)) * 0.7f;
            emit(y, y, out);
        }
    } else {
        for (int i = 0; i < n; i++){
            const float env = sqrtf(mag2(chan_[i]));
            if (carrier_ <= 0.0f) carrier_ = env;
            carrier_ += 0.0005f * (env - carrier_);
            float y;
            audioLp_.push((env - carrier_) / (carrier_ > 1e-5f ? carrier_ : 1e-5f), &y);
            y = hp1_.step(y) * 0.6f;
            emit(y, y, out);
        }
    }
    st_.stereo = false;
    st_.audioPeak = peak_;
}

void Receiver::runSsb(const cf* x, int n, std::vector<int16_t>& out){
    const int m = ssbDec_.process(x, n, ssb_.data());
    ssbFilter_.process(ssb_.data(), m, chan_.data());
    measure(chan_.data(), m, bw_);
    peak_ = 0.0f;
    const bool cw = cfg_.mode == Mode::CW;
    for (int i = 0; i < m; i++){
        cf c = chan_[i];
        if (cw) c = cmul(c, bfo_.next());
        const float a = agc_.step(c.re);
        for (int k = 0; k < 4; k++){
            float y;
            interp_.push(k == 0 ? 4.0f * a : 0.0f, &y);
            emit(y * 0.8f, y * 0.8f, out);
        }
    }
    st_.stereo = false;
    st_.audioPeak = peak_;
}

}  // namespace sp
