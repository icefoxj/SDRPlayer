// DSP blocks and the receiver, closed loop: synthetic stations in, audio,
// stereo, RDS and the squelch out.

#include <string.h>

#include "check.h"
#include "fft.h"
#include "util.h"

using namespace sp;

namespace {

// Gain of real taps at frequency f (Hz)
double gainAt(const std::vector<float>& h, double f, double rate){
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < h.size(); i++){
        re += h[i] * cos(2.0 * kPiD * f * i / rate);
        im -= h[i] * sin(2.0 * kPiD * f * i / rate);
    }
    return sqrt(re * re + im * im);
}

}  // namespace

TEST(lowpass_design){
    const std::vector<float> h = designLowpass(15000.0, 18500.0, 240000.0, 511);
    CHECK(h.size() % 2 == 1);
    CHECK_NEAR(gainAt(h, 0.0, 240000.0), 1.0, 1e-4);
    CHECK_NEAR(gainAt(h, 10000.0, 240000.0), 1.0, 0.01);
    CHECK(20.0 * log10(gainAt(h, 19000.0, 240000.0)) < -55.0);   // the stereo pilot
    CHECK(20.0 * log10(gainAt(h, 38000.0, 240000.0)) < -55.0);
}

TEST(factorize_largest_first){
    const std::vector<int> f = factorize(50);
    CHECK(f.size() == 3 && f[0] == 5 && f[1] == 5 && f[2] == 2);
    CHECK(factorize(7).size() == 1);
}

TEST(decimation_chain){
    // 1.2 MS/s -> 48 kHz: a tone at 5 kHz passes, one at 300 kHz is gone
    DecimChain ch;
    ch.init(1200000.0, 25, 7000.0);
    CHECK(ch.total() == 25);
    const int n = 120000;
    std::vector<cf> x(n), y(n);
    for (int i = 0; i < n; i++){
        const double a = 2.0 * kPiD * 5000.0 * i / 1200000.0;
        const double b = 2.0 * kPiD * 300000.0 * i / 1200000.0;
        x[i] = {static_cast<float>(cos(a) + cos(b)), static_cast<float>(sin(a) + sin(b))};
    }
    const int m = ch.process(x.data(), n, y.data());
    CHECK(m == n / 25);
    // Amplitude of the 5 kHz tone and of anything else, after settling
    double re = 0.0, im = 0.0, total = 0.0;
    int cnt = 0;
    for (int i = 1000; i < m; i++){
        const double ph = 2.0 * kPiD * 5000.0 * i / 48000.0;
        re += y[i].re * cos(ph) + y[i].im * sin(ph);
        im += y[i].im * cos(ph) - y[i].re * sin(ph);
        total += mag2(y[i]);
        cnt++;
    }
    const double amp = sqrt(re * re + im * im) / cnt;
    CHECK_NEAR(amp, 1.0, 0.02);
    const double rest = total / cnt - amp * amp;
    CHECK(10.0 * log10(rest > 1e-12 ? rest : 1e-12) < -50.0);
}

TEST(fft_tone_bin){
    const int n = 1024;
    Fft f(n);
    std::vector<cf> x(n);
    for (int i = 0; i < n; i++){
        const double a = 2.0 * kPiD * 37.0 * i / n;
        x[i] = {static_cast<float>(cos(a)), static_cast<float>(sin(a))};
    }
    f.forward(x.data());
    int peak = 0;
    for (int k = 1; k < n; k++){
        if (mag2(x[k]) > mag2(x[peak])) peak = k;
    }
    CHECK(peak == 37);
    CHECK_NEAR(sqrt(mag2(x[37])), n, 0.01 * n);
}

TEST(spectrum_levels){
    // A full-scale tone reads ~0 dBFS; white noise sits at its floor
    const double rate = 1200000.0;
    Spectrum s;
    s.init(8192, rate, 15.0, 2);
    std::vector<cf> x(8192);
    uint32_t r = 7;
    bool ready = false;
    for (int blk = 0; blk < 40 && !ready; blk++){
        for (int i = 0; i < 8192; i++){
            const double a = 2.0 * kPiD * 150000.0 * (blk * 8192 + i) / rate;
            r = r * 1664525u + 1013904223u;
            const float nre = ((r >> 8) / 16777216.0f - 0.5f) * 0.02f;
            r = r * 1664525u + 1013904223u;
            const float nim = ((r >> 8) / 16777216.0f - 0.5f) * 0.02f;
            x[i] = {static_cast<float>(0.5 * cos(a)) + nre, static_cast<float>(0.5 * sin(a)) + nim};
        }
        ready = s.feed(x.data(), 8192, 100000000, 0);
    }
    CHECK(ready);
    const SpectrumFrame& f = s.frame();
    int peak = 0;
    for (int k = 0; k < 8192; k++){
        if (f.db[k] > f.db[peak]) peak = k;
    }
    const double peakHz = (peak - 4096) * f.binHz;
    CHECK_NEAR(peakHz, 150000.0, f.binHz);
    CHECK_NEAR(f.db[peak], 20.0 * log10(0.5), 1.0);
    CHECK(f.floorDb < -60.0);
}

TEST(wfm_mono_tone){
    const double rate = 1200000.0;
    Synth syn;
    syn.init(rate);
    syn.setNoise(0.004f);
    SynthStation st;
    st.offsetHz = 250000.0;
    st.mode = Mode::WFM;
    st.level = 0.3f;
    st.toneHz = 1000.0f;
    st.depth = 0.5f;
    syn.add(st);
    Engine eng;
    eng.configure(tu::radio(rate, 250000.0, Mode::WFM));
    std::vector<int16_t> audio;
    tu::run(syn, eng, 0.6, audio);
    CHECK(audio.size() / 2 > 48000 * 0.55);
    const size_t from = 4800;
    const double a = tu::tone(audio, 0, 1000.0, from);
    CHECK_NEAR(a, 0.5 * 32000.0, 0.08 * 16000.0);
    // Everything that is not the tone: noise and distortion
    const double total = tu::rms(audio, 0, from);
    const double resid = sqrt(total * total - 0.5 * a * a);
    CHECK(20.0 * log10(a / sqrt(2.0) / resid) > 30.0);
    CHECK(!eng.rx().stereo);
}

TEST(wfm_stereo_separation){
    const double rate = 1200000.0;
    Synth syn;
    syn.init(rate);
    syn.setNoise(0.003f);
    SynthStation st;
    st.offsetHz = -300000.0;
    st.mode = Mode::WFM;
    st.level = 0.3f;
    st.toneHz = 1000.0f;     // left
    st.tone2Hz = 3000.0f;    // right
    st.stereo = true;
    st.depth = 0.6f;
    syn.add(st);
    Engine eng;
    EngineConfig c = tu::radio(rate, -300000.0, Mode::WFM);
    c.rx.stereo = true;
    eng.configure(c);
    std::vector<int16_t> audio;
    tu::run(syn, eng, 1.0, audio);
    CHECK(eng.rx().stereo);
    CHECK_NEAR(eng.rx().pilot, 0.09, 0.02);
    const size_t from = 24000;   // after the pilot locks
    const double l1 = tu::tone(audio, 0, 1000.0, from), l3 = tu::tone(audio, 0, 3000.0, from);
    const double r1 = tu::tone(audio, 1, 1000.0, from), r3 = tu::tone(audio, 1, 3000.0, from);
    CHECK(20.0 * log10(l1 / (l3 + 1.0)) > 25.0);   // left has the left tone
    CHECK(20.0 * log10(r3 / (r1 + 1.0)) > 25.0);   // right has the right tone
    CHECK_NEAR(l1, 0.6 * 32000.0, 0.15 * 19200.0);   // L = M + S = depth x the tone
}

TEST(wfm_rds_station_name_and_text){
    const double rate = 1200000.0;
    Synth syn;
    syn.init(rate);
    syn.setNoise(0.005f);
    SynthStation st;
    st.offsetHz = 200000.0;
    st.mode = Mode::WFM;
    st.level = 0.25f;
    st.toneHz = 700.0f;
    st.tone2Hz = 1900.0f;
    st.stereo = true;
    st.depth = 0.6f;
    st.ps = "SP-01 FM";
    st.rt = "HELLO FROM THE CARDPUTERZERO";
    st.pi = 0xE2A1;
    st.pty = 10;
    syn.add(st);
    Engine eng;
    EngineConfig c = tu::radio(rate, 200000.0, Mode::WFM);
    c.rx.stereo = true;
    eng.configure(c);
    std::vector<int16_t> audio;
    tu::run(syn, eng, 6.0, audio);
    const RdsInfo& r = eng.rx().rds;
    CHECK(r.synced);
    CHECK(r.havePi && r.pi == 0xE2A1);
    CHECK(r.psReady && strcmp(r.ps, "SP-01 FM") == 0);
    CHECK(r.rtReady && strcmp(r.rt, "HELLO FROM THE CARDPUTERZERO") == 0);
    CHECK(r.pty == 10);
    CHECK(r.groups > 30);
    printf("  rds: ps '%s' rt '%s' groups %u block errors %u quality %.2f\n", r.ps, r.rt, r.groups,
           r.blockErrors, eng.rx().rdsQuality);
}

TEST(rds_checkword_roundtrip){
    // A block's remainder is its offset word
    const uint16_t data = 0x1234;
    const uint32_t blk = (static_cast<uint32_t>(data) << 10) | RdsDecoder::checkword(data, RdsDecoder::kOffB);
    CHECK(RdsDecoder::syndrome(blk) == RdsDecoder::kOffB);
    CHECK(RdsDecoder::syndrome(blk ^ 0x40) != RdsDecoder::kOffB);
}

TEST(nfm_tone){
    const double rate = 1200000.0;
    Synth syn;
    syn.init(rate);
    syn.setNoise(0.004f);
    SynthStation st;
    st.offsetHz = -100000.0;
    st.mode = Mode::NFM;
    st.level = 0.05f;
    st.toneHz = 1000.0f;
    st.depth = 0.5f;   // 2.5 kHz deviation
    syn.add(st);
    Engine eng;
    eng.configure(tu::radio(rate, -100000.0, Mode::NFM));
    std::vector<int16_t> audio;
    tu::run(syn, eng, 0.5, audio);
    const double a = tu::tone(audio, 0, 1000.0, 4800);
    // 0.5 of full deviation, x 0.94 (two 250 Hz high-passes at 1 kHz), x 0.7
    CHECK_NEAR(a, 0.5 * 0.94 * 0.7 * 32000.0, 0.1 * 10500.0);
}

TEST(am_tone){
    const double rate = 1200000.0;
    Synth syn;
    syn.init(rate);
    syn.setNoise(0.004f);
    SynthStation st;
    st.offsetHz = 50000.0;
    st.mode = Mode::AM;
    st.level = 0.1f;
    st.toneHz = 1000.0f;
    st.depth = 0.5f;
    syn.add(st);
    Engine eng;
    eng.configure(tu::radio(rate, 50000.0, Mode::AM));
    std::vector<int16_t> audio;
    tu::run(syn, eng, 0.6, audio);
    const double a = tu::tone(audio, 0, 1000.0, 9600);
    CHECK_NEAR(a, 0.5 * 0.6 * 32000.0, 0.1 * 9600.0);
}

TEST(ssb_sideband_rejection){
    const double rate = 1200000.0;
    SynthStation st;
    st.offsetHz = 80000.0;
    st.mode = Mode::USB;   // a tone 1 kHz above the carrier
    st.level = 0.02f;
    st.toneHz = 1000.0f;
    float pow[2];
    double tone1k[2];
    for (int side = 0; side < 2; side++){
        Synth syn;
        syn.init(rate);
        syn.setNoise(0.003f);
        syn.add(st);
        Engine eng;
        eng.configure(tu::radio(rate, 80000.0, side == 0 ? Mode::USB : Mode::LSB));
        std::vector<int16_t> audio;
        tu::run(syn, eng, 0.5, audio);
        pow[side] = eng.rx().powerDb;
        tone1k[side] = tu::tone(audio, 0, 1000.0, 9600);
    }
    CHECK(pow[0] - pow[1] > 30.0f);
    CHECK(tone1k[0] > 4000.0);
    printf("  ssb: USB %.1f dBFS, LSB %.1f dBFS, USB 1 kHz amplitude %.0f\n", pow[0], pow[1], tone1k[0]);
}

TEST(cw_pitch){
    const double rate = 1200000.0;
    Synth syn;
    syn.init(rate);
    syn.setNoise(0.003f);
    SynthStation st;
    st.offsetHz = 30000.0;
    st.mode = Mode::CW;
    st.level = 0.02f;
    syn.add(st);
    Engine eng;
    eng.configure(tu::radio(rate, 30000.0, Mode::CW));
    std::vector<int16_t> audio;
    tu::run(syn, eng, 0.5, audio);
    const double p700 = tu::tone(audio, 0, 700.0, 9600);
    const double p1000 = tu::tone(audio, 0, 1000.0, 9600);
    CHECK(p700 > 4000.0);
    CHECK(p700 > 10.0 * p1000);
}

TEST(squelch_noise_and_signal){
    const double rate = 1200000.0;
    // Noise only: the SNR sits near 0 dB and a 10 dB squelch stays shut
    {
        Synth syn;
        syn.init(rate);
        syn.setNoise(0.01f);
        Engine eng;
        EngineConfig c = tu::radio(rate, -150000.0, Mode::NFM);
        c.rx.squelchDb = 10;
        eng.configure(c);
        std::vector<int16_t> audio;
        tu::run(syn, eng, 1.0, audio);
        CHECK(!eng.rx().squelchOpen);
        CHECK_NEAR(eng.rx().snrDb, 0.0, 3.0);
        printf("  squelch: noise-only SNR %.2f dB\n", eng.rx().snrDb);
        CHECK(tu::rms(audio, 0, audio.size() / 4) < 1.0);
    }
    // A carrier 20 dB over the noise in the channel opens it
    {
        Synth syn;
        syn.init(rate);
        syn.setNoise(0.01f);
        SynthStation st;
        st.offsetHz = -150000.0;
        st.mode = Mode::NFM;
        st.level = 0.03f;
        st.toneHz = 1000.0f;
        syn.add(st);
        Engine eng;
        EngineConfig c = tu::radio(rate, -150000.0, Mode::NFM);
        c.rx.squelchDb = 10;
        eng.configure(c);
        std::vector<int16_t> audio;
        tu::run(syn, eng, 1.0, audio);
        CHECK(eng.rx().squelchOpen);
        CHECK(eng.rx().snrDb > 15.0f);
        printf("  squelch: carrier SNR %.2f dB\n", eng.rx().snrDb);
    }
}

TEST(receiver_cost_budget){
    // Multiply-adds per input sample at 1.2 MS/s, per mode: the CPU budget
    // in docs/design.md
    for (int m = 0; m < kModeCount; m++){
        Receiver rx;
        RxConfig c;
        c.mode = static_cast<Mode>(m);
        rx.configure(c);
        printf("  cost %s: %d MAC/sample\n", modeName(c.mode), rx.costPerSample());
        CHECK(rx.costPerSample() < 80);
    }
}

TEST(fast_atan2_accuracy){
    double worst = 0.0;
    for (int i = 0; i < 3600; i++){
        const double a = 2.0 * kPiD * i / 3600.0 - kPiD + 1e-4;
        for (double r : {1e-3, 0.5, 7.0}){
            const float y = static_cast<float>(r * sin(a)), x = static_cast<float>(r * cos(a));
            const double e = fabs(fastAtan2(y, x) - atan2(static_cast<double>(y), static_cast<double>(x)));
            if (e > worst) worst = e;
        }
    }
    CHECK(worst < 1e-6);
    CHECK(fastAtan2(0.0f, 0.0f) == 0.0f);
    printf("  fastAtan2: worst error %.2g rad\n", worst);
}
