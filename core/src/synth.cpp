#include "synth.h"

#include <math.h>
#include <string.h>

#include "rds.h"

namespace sp {

namespace {
inline double wrap1(double x){
    return x - floor(x);
}
}  // namespace

void Synth::init(double rate, uint32_t seed){
    rate_ = rate;
    rng_ = seed ? seed : 1;
    st_.clear();
    noise_ = 0.0f;
}

void Synth::add(const SynthStation& s){
    Live l;
    l.s = s;
    if (s.mode == Mode::WFM && !s.ps.empty()) rdsBits(s, l.bits);
    st_.push_back(l);
}

float Synth::gauss(){
    float acc = 0.0f;
    for (int i = 0; i < 4; i++){
        rng_ = rng_ * 1664525u + 1013904223u;
        acc += static_cast<float>(rng_ >> 8) * (1.0f / 16777216.0f);
    }
    return (acc - 2.0f) * 1.7320508f;
}

void Synth::rdsBits(const SynthStation& s, std::vector<uint8_t>& out){
    std::vector<uint32_t> blocks;   // 26-bit blocks
    auto block = [&](uint16_t data, uint16_t offset){
        blocks.push_back((static_cast<uint32_t>(data) << 10) | RdsDecoder::checkword(data, offset));
    };
    auto grp = [&](uint16_t b, uint16_t c, uint16_t d){
        block(s.pi, RdsDecoder::kOffA);
        block(b, RdsDecoder::kOffB);
        block(c, RdsDecoder::kOffC);
        block(d, RdsDecoder::kOffD);
    };
    char ps[8];
    for (int i = 0; i < 8; i++) ps[i] = i < static_cast<int>(s.ps.size()) ? s.ps[i] : ' ';
    std::string rt = s.rt;
    if (rt.size() > 64) rt.resize(64);
    if (rt.size() < 64) rt += '\r';
    while (rt.size() % 4) rt += ' ';
    const int rtSegs = static_cast<int>(rt.size() / 4);
    const uint16_t pty = static_cast<uint16_t>((s.pty & 31) << 5);
    for (int rep = 0; rep < 2; rep++){
        for (int seg = 0; seg < 4; seg++){
            grp(static_cast<uint16_t>((0 << 12) | pty | 0x08 | seg), 0xE0CD,
                static_cast<uint16_t>((static_cast<uint8_t>(ps[2 * seg]) << 8) | static_cast<uint8_t>(ps[2 * seg + 1])));
        }
    }
    for (int seg = 0; seg < rtSegs; seg++){
        const auto ch = [&](int i){ return static_cast<uint8_t>(rt[4 * seg + i]); };
        grp(static_cast<uint16_t>((2 << 12) | pty | seg), static_cast<uint16_t>((ch(0) << 8) | ch(1)),
            static_cast<uint16_t>((ch(2) << 8) | ch(3)));
    }
    // Differential coding: e[n] = d[n] xor e[n-1]
    int e = 0;
    for (uint32_t b : blocks){
        for (int i = 25; i >= 0; i--){
            e ^= static_cast<int>((b >> i) & 1u);
            out.push_back(static_cast<uint8_t>(e));
        }
    }
}

void Synth::generate(cf* out, int n){
    const double inv = 1.0 / rate_;
    for (int i = 0; i < n; i++){
        cf sum = {noise_ * gauss(), noise_ * gauss()};
        for (Live& l : st_){
            const SynthStation& s = l.s;
            float amp = s.level;
            double phase = l.carrier;
            switch (s.mode){
                case Mode::WFM: {
                    const float left = s.toneHz > 0.0f ? sinCycles(static_cast<float>(l.audio)) : 0.0f;
                    const float right = s.stereo ? (s.tone2Hz > 0.0f ? sinCycles(static_cast<float>(l.audio2)) : 0.0f)
                                                 : left;
                    const bool pilotOn = s.stereo || !l.bits.empty();
                    const float p = static_cast<float>(l.pilot);
                    float mpx = s.depth * 0.5f * (left + right);
                    if (s.stereo) mpx += s.depth * 0.5f * (left - right) * sinCycles(2.0f * p);
                    if (pilotOn) mpx += 0.09f * sinCycles(p);
                    if (!l.bits.empty()){
                        const float inBit = p / 16.0f;
                        const float sym = l.bits[l.bit % l.bits.size()] ? 1.0f : -1.0f;
                        mpx += 0.035f * sym * sinCycles(inBit) * sinCycles(3.0f * p);
                    }
                    l.pilot += 19000.0 * inv;
                    if (l.pilot >= 16.0){
                        l.pilot -= 16.0;
                        l.bit++;
                    }
                    l.audio = wrap1(l.audio + s.toneHz * inv);
                    l.audio2 = wrap1(l.audio2 + s.tone2Hz * inv);
                    l.fmPhase = wrap1(l.fmPhase + 75000.0 * mpx * inv);
                    phase += l.fmPhase;
                    break;
                }
                case Mode::NFM: {
                    const float m = s.toneHz > 0.0f ? s.depth * sinCycles(static_cast<float>(l.audio)) : 0.0f;
                    l.audio = wrap1(l.audio + s.toneHz * inv);
                    l.fmPhase = wrap1(l.fmPhase + 5000.0 * m * inv);
                    phase += l.fmPhase;
                    break;
                }
                case Mode::AM:
                    amp *= 1.0f + (s.toneHz > 0.0f ? s.depth * sinCycles(static_cast<float>(l.audio)) : 0.0f);
                    l.audio = wrap1(l.audio + s.toneHz * inv);
                    break;
                case Mode::USB:
                case Mode::LSB:
                    phase += l.audio;
                    l.audio = wrap1(l.audio + (s.mode == Mode::USB ? 1.0 : -1.0) * s.toneHz * inv);
                    break;
                case Mode::CW:
                    if (s.keyHz > 0.0f){
                        amp *= l.audio < 0.6 ? 1.0f : 0.0f;
                        l.audio = wrap1(l.audio + s.keyHz * inv);
                    }
                    break;
            }
            const float ph = static_cast<float>(wrap1(phase));
            sum.re += amp * cosCycles(ph);
            sum.im += amp * sinCycles(ph);
            l.carrier = wrap1(l.carrier + s.offsetHz * inv);
        }
        out[i] = sum;
    }
}

void Synth::generateU8(uint8_t* iq, int pairs){
    if (static_cast<int>(buf_.size()) < pairs) buf_.resize(pairs);
    generate(buf_.data(), pairs);
    for (int i = 0; i < pairs; i++){
        float re = 127.4f + 128.0f * buf_[i].re + 0.5f;
        float im = 127.4f + 128.0f * buf_[i].im + 0.5f;
        re = re < 0.0f ? 0.0f : (re > 255.0f ? 255.0f : re);
        im = im < 0.0f ? 0.0f : (im > 255.0f ? 255.0f : im);
        iq[2 * i] = static_cast<uint8_t>(re);
        iq[2 * i + 1] = static_cast<uint8_t>(im);
    }
}

void demoScene(Synth& s, int64_t center, double rate, int64_t vfo){
    s.init(rate, 4242);
    s.setNoise(0.012f);
    const double span = 0.45 * rate;
    const double c = static_cast<double>(center);
    if (center >= 76000000 && center <= 108000000){
        static const char* const kPs[] = {"SP-01 FM", "MECH 99", "TESLA FM", "RADIO 1", "JAZZ FM", "NEWS 24"};
        static const char* const kRt[] = {"SP-01 SDR PLAYER - RTL-SDR BLOG V4 ON THE CARDPUTERZERO",
                                          "YELLOW AND GRAPHITE, ALL DAY LONG", "NOW PLAYING: THE TEST TONE",
                                          "TRAFFIC: ALL CLEAR", "LATE NIGHT JAZZ", "HEADLINES AT THE TOP OF THE HOUR"};
        const double base = floor(c / 200000.0) * 200000.0 + 100000.0;
        const double tuned = vfo ? floor(vfo / 100000.0 + 0.5) * 100000.0 : -1.0;
        int k = 0;
        for (int i = -7; i <= 7; i++){
            const double f = base + i * 200000.0;
            if (fabs(f - c) > span - 100000.0) continue;
            const int h = (i * 7 + 11) & 7;
            if ((h == 3 || h == 6) && fabs(f - tuned) > 1.0) continue;   // gaps between stations
            SynthStation st;
            st.offsetHz = f - c;
            st.mode = Mode::WFM;
            st.level = 0.012f + 0.03f * ((h * 5) % 7) / 6.0f;
            st.toneHz = 400.0f + 150.0f * h;
            st.tone2Hz = 1300.0f + 100.0f * h;
            st.stereo = h % 2 == 0;
            st.depth = 0.45f;
            st.ps = kPs[k % 6];
            st.rt = kRt[k % 6];
            st.pi = static_cast<uint16_t>(0xE100 + k);
            st.pty = static_cast<uint8_t>(k % 2 ? 10 : 24);
            if (fabs(f - tuned) < 1.0){
                st.level = 0.06f;
                st.stereo = true;
                st.ps = "SP-01 FM";
                st.rt = kRt[0];
                st.pty = 10;
            }
            s.add(st);
            k++;
        }
    } else if (center >= 118000000 && center <= 137000000){
        for (int i = -16; i <= 16; i += 3){
            const double f = floor(c / 25000.0) * 25000.0 + i * 25000.0;
            if (fabs(f - c) > span) continue;
            SynthStation st;
            st.offsetHz = f - c;
            st.mode = Mode::AM;
            st.level = 0.004f + 0.002f * ((i + 16) % 4);
            st.toneHz = 600.0f + 40.0f * i;
            st.depth = 0.6f;
            s.add(st);
        }
    } else if (center < 30000000){
        for (int i = -20; i <= 20; i += 4){
            const double f = floor(c / 5000.0) * 5000.0 + i * 9000.0;
            if (fabs(f - c) > span) continue;
            SynthStation st;
            st.offsetHz = f - c;
            st.mode = i % 8 == 0 ? Mode::AM : (i < 0 ? Mode::LSB : Mode::USB);
            st.level = 0.003f + 0.003f * ((i + 20) % 3);
            st.toneHz = 800.0f + 30.0f * i;
            st.depth = 0.5f;
            s.add(st);
        }
    } else {
        for (int i = -12; i <= 12; i += 5){
            const double f = floor(c / 12500.0) * 12500.0 + i * 12500.0 * 3.0;
            if (fabs(f - c) > span) continue;
            SynthStation st;
            st.offsetHz = f - c;
            st.mode = Mode::NFM;
            st.level = 0.004f + 0.003f * ((i + 12) % 3);
            st.toneHz = 700.0f + 50.0f * i;
            st.depth = 0.5f;
            s.add(st);
        }
    }
}

}  // namespace sp
