#pragma once

// Helpers shared by the tests: run a synthetic band through the engine,
// measure tones in the audio.

#include <math.h>
#include <stdint.h>
#include <vector>

#include "engine.h"
#include "synth.h"

namespace tu {

// Amplitude (int16 units) of `hz` in one channel (0 left, 1 right) of
// interleaved stereo audio, over samples [from, end)
inline double tone(const std::vector<int16_t>& a, int channel, double hz, size_t from = 0, double rate = 48000.0){
    const size_t frames = a.size() / 2;
    if (from >= frames) return 0.0;
    double re = 0.0, im = 0.0;
    const size_t n = frames - from;
    for (size_t i = 0; i < n; i++){
        const double v = a[2 * (from + i) + channel];
        const double ph = 2.0 * 3.14159265358979 * hz * i / rate;
        re += v * cos(ph);
        im -= v * sin(ph);
    }
    return 2.0 * sqrt(re * re + im * im) / n;
}

// RMS of one channel over [from, end)
inline double rms(const std::vector<int16_t>& a, int channel, size_t from = 0){
    const size_t frames = a.size() / 2;
    if (from >= frames) return 0.0;
    double s = 0.0;
    for (size_t i = from; i < frames; i++) s += static_cast<double>(a[2 * i + channel]) * a[2 * i + channel];
    return sqrt(s / (frames - from));
}

// Runs `seconds` of the synth through the engine in 8192-sample blocks,
// as unsigned 8-bit IQ like the dongle sends
inline void run(sp::Synth& syn, sp::Engine& eng, double seconds, std::vector<int16_t>& audio){
    const int block = 8192;
    std::vector<uint8_t> iq(2 * block);
    const long total = static_cast<long>(seconds * syn.rate());
    uint32_t ms = 0;
    for (long done = 0; done < total; done += block){
        syn.generateU8(iq.data(), block);
        eng.process(iq.data(), block, audio, ms);
        ms = static_cast<uint32_t>(1000.0 * done / syn.rate());
    }
}

inline sp::EngineConfig radio(double rate, double offset, sp::Mode mode){
    sp::EngineConfig c;
    c.mode = sp::EngineMode::Radio;
    c.rate = rate;
    c.center = 100000000;
    c.rx.mode = mode;
    c.rx.offsetHz = offset;
    c.rx.volume = 1.0f;
    c.rx.deemphUs = 0;
    c.rx.stereo = false;
    return c;
}

}  // namespace tu
