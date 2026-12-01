// The app's behaviour: the VFO inside the dongle's band and when the
// dongle is retuned, typed frequencies, memories, settings, the waterfall,
// and the scanner closed loop on a synthetic airband.

#include <string.h>

#include "app.h"
#include "bands.h"
#include "check.h"
#include "engine.h"
#include "synth.h"

using namespace sp;

namespace {

void press(App& a, Key k, char c = 0){
    KeyEvent e;
    e.key = k;
    e.ch = c;
    a.key(e, a.state().now);
}

void type(App& a, const char* s){
    for (; *s; s++) press(a, Key::Char, *s);
}

App started(const Settings& s){
    App a(s, "test", 1);
    DeviceInfo d;
    d.present = true;
    a.setDevice(d);
    press(a, Key::Esc);   // past the splash
    return a;
}

// The device loop in miniature: synthetic band -> engine -> app
void run(App& a, double seconds, uint32_t* ms){
    Engine eng;
    Synth syn;
    int64_t synCenter = -1;
    std::vector<uint8_t> iq(2 * 8192);
    std::vector<int16_t> audio;
    double t = 0.0;
    while (t < seconds){
        const Request q = a.request();
        if (q.engine.center != synCenter){
            demoScene(syn, q.engine.center, q.engine.rate);
            synCenter = q.engine.center;
        }
        eng.configure(q.engine);
        syn.generateU8(iq.data(), 8192);
        audio.clear();
        eng.process(iq.data(), 8192, audio, *ms);
        t += 8192 / q.engine.rate;
        *ms += static_cast<uint32_t>(8192 * 1000.0 / q.engine.rate);
        if (eng.takeSpectrumFlag()) a.setSpectrum(eng.spectrum());
        a.setRx(eng.rx());
        a.tick(*ms);
    }
}

}  // namespace

TEST(app_vfo_and_retune){
    Settings s;
    s.freq = 100100000;
    s.mode = Mode::WFM;
    App a = started(s);
    // The VFO sits a quarter of the band above the dongle's centre
    CHECK(a.state().center == 100100000 - 300000);
    const uint32_t g0 = a.state().gen;
    press(a, Key::Right);   // 100.2: still inside the band
    CHECK(a.frequency() == 100200000);
    CHECK(a.state().gen == g0);
    press(a, Key::Right);   // 100.3: past the edge, the dongle follows
    CHECK(a.frequency() == 100300000);
    CHECK(a.state().gen == g0 + 1);
    CHECK(a.state().center == 100300000 - 300000);
    const Request q = a.request();
    CHECK(q.run == Run::Radio);
    CHECK_NEAR(q.engine.rx.offsetHz, 300000.0, 0.5);
}

TEST(app_typed_frequency){
    App a = started(Settings());
    type(a, "145.5");
    CHECK(a.state().entry);
    press(a, Key::Enter);
    CHECK(!a.state().entry);
    CHECK(a.frequency() == 145500000);
    type(a, "7055");
    press(a, Key::Enter);
    CHECK(a.frequency() == 7055000);
    type(a, "121.5");
    press(a, Key::Backspace);
    type(a, "7");
    press(a, Key::Enter);
    CHECK(a.frequency() == 121700000);
    type(a, "0.1");
    press(a, Key::Enter);   // below the V4's range: refused
    CHECK(a.frequency() == 121700000);
    CHECK(a.state().toastWarn);
    type(a, "446");
    press(a, Key::Char, 'K');   // kHz: 446 kHz is below the range too
    CHECK(a.frequency() == 121700000);
}

TEST(app_modes_tiles_and_keys){
    App a = started(Settings());
    press(a, Key::Char, 'M');
    CHECK(a.settings().mode == Mode::NFM);
    press(a, Key::Tab);
    CHECK(a.state().focus == Tile::Squelch);
    press(a, Key::Up);
    CHECK(a.settings().squelch == 3);
    press(a, Key::Down);
    CHECK(a.settings().squelch == 0);
    press(a, Key::Char, 'G');
    press(a, Key::Up);          // AGC -> the first manual gain
    CHECK(a.settings().gain == 0);
    press(a, Key::Down);
    CHECK(a.settings().gain == -1);
    press(a, Key::Char, '-');
    CHECK(a.settings().volume == 55);
    press(a, Key::Space);
    CHECK(a.state().mute && a.request().engine.rx.mute);
    press(a, Key::Char, 'A');
    CHECK(a.state().screen == Screen::Adsb);
    CHECK(a.request().run == Run::Adsb && a.request().center == 1090000000 && a.request().rate == 2000000);
    press(a, Key::Esc);
    press(a, Key::Char, 'T');
    CHECK(a.request().run == Run::Server);
    press(a, Key::Esc);
    press(a, Key::Esc);   // from the radio: back to the launcher
    CHECK(a.takeQuit());
}

TEST(app_bands_and_memories){
    App a = started(Settings());
    press(a, Key::Char, 'B');
    CHECK(a.state().overlay == Overlay::Bands);
    // Down to the airband and pick it
    const int air = bandAt(121500000);
    while (a.state().listSel != air) press(a, Key::Down);
    press(a, Key::Enter);
    CHECK(a.state().overlay == Overlay::None);
    CHECK(a.frequency() == band(air).start && a.settings().mode == Mode::AM);
    press(a, Key::Char, 'S');
    CHECK(a.settings().memories.size() == 1);
    CHECK(strcmp(a.settings().memories[0].name, "AIRBAND") == 0);
    press(a, Key::Char, 'S');   // the same again: not added twice
    CHECK(a.settings().memories.size() == 1);
    type(a, "100.1");
    press(a, Key::Enter);
    press(a, Key::Char, 'L');
    press(a, Key::Enter);
    CHECK(a.frequency() == band(air).start && a.settings().mode == Mode::AM);
    press(a, Key::Char, 'L');
    press(a, Key::Char, 'D');
    CHECK(a.settings().memories.empty());
}

TEST(app_settings_save_settles){
    App a = started(Settings());
    press(a, Key::Right);
    CHECK(!a.takeSave(a.state().now + 1000));   // not while still turning the knob
    CHECK(a.takeSave(a.state().now + 3500));
    CHECK(!a.takeSave(a.state().now + 9000));   // once
}

TEST(app_waterfall_follows_the_window){
    Waterfall w;
    w.init(8, 3);
    const uint8_t r1[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    w.push(r1);
    w.shift(2);    // the window moved left: content goes right
    CHECK(w.row(0)[0] == 0 && w.row(0)[2] == 1 && w.row(0)[7] == 6);
    w.shift(-3);
    CHECK(w.row(0)[0] == 2 && w.row(0)[4] == 6 && w.row(0)[7] == 0);
    w.shift(20);   // a jump: history cleared
    CHECK(w.count() == 0);
}

TEST(app_scanner_holds_on_a_station){
    Settings s;
    s.freq = 121500000;
    s.mode = Mode::AM;
    App a = started(s);
    press(a, Key::Char, 'N');
    CHECK(a.state().screen == Screen::Scan && a.state().scan.active);
    CHECK(a.request().engine.rx.mute);   // silent while seeking
    uint32_t ms = a.state().now;
    run(a, 6.0, &ms);
    const ScanState& sc = a.state().scan;
    CHECK(sc.phase == ScanState::Hold);
    CHECK(sc.hitCount >= 1);
    CHECK(sc.holdFreq >= sc.lo && sc.holdFreq <= sc.hi);
    CHECK(sc.holdFreq % 25000 == 0);
    CHECK(!a.request().engine.rx.mute);
    printf("  scan: held %lld Hz, S/N %.1f dB after %u passes\n", static_cast<long long>(sc.holdFreq), sc.hits[0].snr,
           sc.passes);
    // Skip: it moves on to another channel
    const int64_t first = sc.holdFreq;
    press(a, Key::Right);
    run(a, 3.0, &ms);
    CHECK(a.state().scan.holdFreq != first);
    press(a, Key::Enter);   // listen: back to the radio on that channel
    CHECK(a.state().screen == Screen::Radio && !a.state().scan.active);
    CHECK(a.settings().mode == Mode::AM);
}
