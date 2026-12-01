#include "engine.h"

namespace sp {

Engine::Engine() : dc_(0.9995f) {}

void Engine::configure(const EngineConfig& c){
    const bool rateChanged = !configured_ || c.rate != cfg_.rate;
    const bool modeChanged = !configured_ || c.mode != cfg_.mode;
    cfg_ = c;
    configured_ = true;
    if (rateChanged || specRate_ != c.rate){
        spec_.init(kFftSize, c.rate, kFramesPerSecond, 2);
        specRate_ = c.rate;
        dc_.reset();
    }
    if (modeChanged){
        adsb_.reset();
        if (c.mode == EngineMode::Adsb) tracker_.clear();
    }
    if (c.mode == EngineMode::Radio){
        RxConfig rc = c.rx;
        rc.rate = c.rate;
        rx_.configure(rc);
        const int64_t vfo = c.center + static_cast<int64_t>(rc.offsetHz);
        if (vfo != lastVfo_){
            // A new station: its RDS starts from scratch
            if (rc.mode == Mode::WFM) rx_.resetRds();
            lastVfo_ = vfo;
        }
    }
}

bool Engine::takeSpectrumFlag(){
    const bool f = newFrame_;
    newFrame_ = false;
    return f;
}

void Engine::process(const uint8_t* iq, int pairs, std::vector<int16_t>& audio, uint32_t nowMs){
    samples_ += static_cast<uint64_t>(pairs);
    if (cfg_.mode == EngineMode::Adsb){
        msgs_.clear();
        adsb_.process(iq, pairs, msgs_);
        for (const AdsbMessage& m : msgs_) tracker_.handle(m, nowMs);
        return;
    }
    if (static_cast<int>(buf_.size()) < pairs) buf_.resize(pairs);
    u8ToFloat(iq, pairs, buf_.data());
    runFloat(buf_.data(), pairs, audio);
}

void Engine::processFloat(const cf* x, int n, std::vector<int16_t>& audio, uint32_t nowMs){
    (void)nowMs;
    samples_ += static_cast<uint64_t>(n);
    if (static_cast<int>(buf_.size()) < n) buf_.resize(n);
    for (int i = 0; i < n; i++) buf_[i] = x[i];
    runFloat(buf_.data(), n, audio);
}

void Engine::runFloat(cf* x, int n, std::vector<int16_t>& audio){
    dc_.process(x, n);
    if (spec_.feed(x, n, cfg_.center, cfg_.gen)){
        newFrame_ = true;
        rx_.setNoiseFloor(spec_.frame().floorDb, spec_.frame().binHz);
    }
    if (cfg_.mode == EngineMode::Radio) rx_.process(x, n, audio);
}

}  // namespace sp
