// Renders SP-01's screens to PPM files with the device's own code: a
// synthetic band (core/src/synth.cpp) runs through the real engine and app,
// then ui.cpp draws the frame. tools/previews.py turns them into PNGs.
//
//   g++ -std=c++14 -O2 -Icore/src tools/preview.cpp core/src/*.cpp -o preview && ./preview <dir>

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "app.h"
#include "bands.h"
#include "engine.h"
#include "synth.h"
#include "ui.h"
#include "version.h"

using namespace sp;

namespace {

std::string g_dir = ".";

void savePpm(const Canvas& cv, const char* name){
    const std::string path = g_dir + "/" + name + ".ppm";
    FILE* f = fopen(path.c_str(), "wb");
    if (!f){
        fprintf(stderr, "cannot write %s\n", path.c_str());
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", cv.width(), cv.height());
    const Color* px = cv.pixels();
    for (int i = 0; i < cv.width() * cv.height(); i++){
        const Color c = px[i];
        const uint8_t rgb[3] = {static_cast<uint8_t>(((c >> 11) & 31) * 255 / 31),
                                static_cast<uint8_t>(((c >> 5) & 63) * 255 / 63),
                                static_cast<uint8_t>((c & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("%s\n", path.c_str());
}

struct Rig {
    App*    app;
    Engine  eng;
    Synth   syn;
    int64_t synCenter = -1;
    double  synRate = 0.0;
    uint32_t ms = 1;

    explicit Rig(App* a) : app(a) {}

    // Runs the band through the engine and the app for `seconds`
    void run(double seconds){
        std::vector<uint8_t> iq(2 * 8192);
        std::vector<int16_t> audio;
        double t = 0.0;
        while (t < seconds){
            const Request q = app->request();
            if (q.engine.center != synCenter || q.engine.rate != synRate){
                demoScene(syn, q.engine.center, q.engine.rate, app->frequency());
                synCenter = q.engine.center;
                synRate = q.engine.rate;
            }
            eng.configure(q.engine);
            const int n = 8192;
            syn.generateU8(iq.data(), n);
            audio.clear();
            eng.process(iq.data(), n, audio, ms);
            t += n / q.engine.rate;
            ms = 1 + static_cast<uint32_t>(t * 1000.0) + base;
            if (eng.takeSpectrumFlag()) app->setSpectrum(eng.spectrum());
            app->setRx(eng.rx());
            app->tick(ms);
        }
        base = ms;
    }
    uint32_t base = 1;
};

DeviceInfo device(){
    DeviceInfo d;
    d.present = true;
    snprintf(d.name, sizeof(d.name), "RTL-SDR BLOG V4");
    snprintf(d.tuner, sizeof(d.tuner), "R828D");
    snprintf(d.serial, sizeof(d.serial), "00000001");
    d.v4 = true;
    d.gains.assign(kDefaultGains, kDefaultGains + 29);
    return d;
}

SysStatus sys(){
    SysStatus s;
    s.battery = 82;
    s.wifiBars = 3;
    snprintf(s.clock, sizeof(s.clock), "14:05");
    snprintf(s.ip, sizeof(s.ip), "192.168.1.23");
    return s;
}

void key(App& a, Key k, char c = 0){
    KeyEvent e;
    e.key = k;
    e.ch = c;
    a.key(e, a.state().now);
}

void type(App& a, const char* s){
    for (; *s; s++) key(a, Key::Char, *s);
}

Settings baseSettings(){
    Settings s;
    s.freq = 100100000;
    s.mode = Mode::WFM;
    s.volume = 60;
    s.gain = 297;
    s.haveLoc = true;
    s.lat = -23.5505;
    s.lon = -46.6333;
    Memory m;
    m.freq = 100100000; m.mode = Mode::WFM; snprintf(m.name, sizeof(m.name), "SP-01 FM");
    s.memories.push_back(m);
    m.freq = 121500000; m.mode = Mode::AM; m.bw = 8000; snprintf(m.name, sizeof(m.name), "AIR GUARD");
    s.memories.push_back(m);
    m.freq = 145500000; m.mode = Mode::NFM; m.bw = 12500; snprintf(m.name, sizeof(m.name), "2M CALLING");
    s.memories.push_back(m);
    m.freq = 156800000; m.mode = Mode::NFM; m.bw = 12500; snprintf(m.name, sizeof(m.name), "MARINE 16");
    s.memories.push_back(m);
    m.freq = 7100000; m.mode = Mode::LSB; m.bw = 0; snprintf(m.name, sizeof(m.name), "40M");
    s.memories.push_back(m);
    return s;
}

std::vector<Aircraft> aircraft(uint32_t now){
    // Fictional flights around the receiver
    struct A {
        uint32_t icao;
        const char* flight;
        int alt;
        float kt, trk, nm, brg;
        int vr;
    };
    static const A kA[] = {{0xE48A21, "YLW101", 35000, 452, 30, 12.4f, 40, 0},
                           {0xE49B33, "GRF220", 12500, 290, 210, 6.8f, 160, -1280},
                           {0xE4A044, "MCH305", 38000, 471, 95, 31.0f, 300, 0},
                           {0xE4B155, "", 4300, 160, 300, 3.1f, 250, 640},
                           {0xE4C266, "TST009", 24000, 380, 180, 21.5f, 80, -960},
                           {0xE4D377, "SPX220", 30000, 430, 340, 42.0f, 20, 320}};
    std::vector<Aircraft> v;
    for (const A& a : kA){
        Aircraft x;
        x.icao = a.icao;
        snprintf(x.flight, sizeof(x.flight), "%s", a.flight);
        x.haveAlt = true;
        x.altFt = a.alt;
        x.haveVel = true;
        x.speedKt = a.kt;
        x.trackDeg = a.trk;
        x.haveVr = true;
        x.vrFpm = a.vr;
        x.havePos = x.haveDist = true;
        x.distNm = a.nm;
        x.bearingDeg = a.brg;
        x.lastMs = now - 1000;
        v.push_back(x);
    }
    for (size_t i = 0; i < v.size(); i++){
        for (size_t j = i + 1; j < v.size(); j++){
            if (v[j].distNm < v[i].distNm){
                const Aircraft t = v[i];
                v[i] = v[j];
                v[j] = t;
            }
        }
    }
    return v;
}

}  // namespace

int main(int argc, char** argv){
    if (argc > 1) g_dir = argv[1];
    std::vector<Color> px(kScreenW * kScreenH);
    std::vector<uint8_t> mask(kScreenW * kScreenH, 0);
    Canvas cv(px.data(), mask.data(), kScreenW, kScreenH);

    // Splash
    {
        App a(baseSettings(), SP01_VERSION, 1);
        drawApp(cv, a.state(), a.waterfall(), false);
        savePpm(cv, "splash");
    }
    // FM broadcast with stereo and RDS
    App fm(baseSettings(), SP01_VERSION, 1);
    fm.setDevice(device());
    fm.setSys(sys());
    key(fm, Key::Esc);   // past the splash
    Rig rf(&fm);
    rf.run(4.5);
    drawApp(cv, fm.state(), fm.waterfall(), false);
    savePpm(cv, "radio-fm");
    // The overlays on top of it
    key(fm, Key::Enter);
    key(fm, Key::Down);
    key(fm, Key::Down);
    key(fm, Key::Down);
    drawApp(cv, fm.state(), fm.waterfall(), false);
    savePpm(cv, "menu");
    key(fm, Key::Esc);
    key(fm, Key::Char, 'B');
    drawApp(cv, fm.state(), fm.waterfall(), false);
    savePpm(cv, "bands");
    key(fm, Key::Esc);
    key(fm, Key::Char, 'L');
    key(fm, Key::Down);
    drawApp(cv, fm.state(), fm.waterfall(), false);
    savePpm(cv, "memories");
    key(fm, Key::Esc);
    key(fm, Key::Char, 'H');
    drawApp(cv, fm.state(), fm.waterfall(), false);
    savePpm(cv, "help");
    key(fm, Key::Esc);
    type(fm, "145.5");
    drawApp(cv, fm.state(), fm.waterfall(), true);
    savePpm(cv, "entry");

    // Airband AM, zoomed, squelch on
    {
        Settings s = baseSettings();
        s.freq = 121500000;
        s.mode = Mode::AM;
        s.bw[2] = 8000;
        s.step[2] = 25000;
        s.squelch = 8;
        s.zoom = 1;
        App a(s, SP01_VERSION, 1);
        a.setDevice(device());
        a.setSys(sys());
        key(a, Key::Esc);
        Rig r(&a);
        r.run(2.5);
        key(a, Key::Tab);
        drawApp(cv, a.state(), a.waterfall(), false);
        savePpm(cv, "radio-air");
    }
    // 40 m SSB
    {
        Settings s = baseSettings();
        s.freq = 7101000;
        s.mode = Mode::LSB;
        s.zoom = 2;
        App a(s, SP01_VERSION, 1);
        a.setDevice(device());
        a.setSys(sys());
        key(a, Key::Esc);
        Rig r(&a);
        r.run(2.5);
        drawApp(cv, a.state(), a.waterfall(), false);
        savePpm(cv, "radio-hf");
    }
    // Scanner on the airband: seeking, then holding on a hit
    {
        Settings s = baseSettings();
        s.freq = 121500000;
        s.mode = Mode::AM;
        App a(s, SP01_VERSION, 1);
        a.setDevice(device());
        a.setSys(sys());
        key(a, Key::Esc);
        key(a, Key::Char, 'N');
        Rig r(&a);
        r.run(6.0);
        drawApp(cv, a.state(), a.waterfall(), true);
        savePpm(cv, "scan");
        printf("scan: phase %d hits %d passes %u\n", a.state().scan.phase, a.state().scan.hitCount, a.state().scan.passes);
    }
    // ADS-B
    {
        App a(baseSettings(), SP01_VERSION, 1);
        a.setDevice(device());
        a.setSys(sys());
        key(a, Key::Esc);
        key(a, Key::Char, 'A');
        a.tick(61234);
        a.setAdsb(aircraft(61234), 15234, 186.0f);
        drawApp(cv, a.state(), a.waterfall(), false);
        savePpm(cv, "adsb");
        key(a, Key::Tab);
        drawApp(cv, a.state(), a.waterfall(), false);
        savePpm(cv, "adsb-list");
    }
    // rtl_tcp server with a client
    {
        Settings s = baseSettings();
        s.freq = 145500000;
        s.mode = Mode::NFM;
        App a(s, SP01_VERSION, 1);
        a.setDevice(device());
        a.setSys(sys());
        key(a, Key::Esc);
        key(a, Key::Char, 'T');
        Rig r(&a);
        r.run(3.0);
        ServerStatus sv;
        sv.listening = true;
        sv.client = true;
        snprintf(sv.clientIp, sizeof(sv.clientIp), "192.168.1.50");
        sv.port = 1234;
        sv.freq = 145500000;
        sv.rate = 2400000;
        sv.gain = 297;
        sv.mbps = 4.8f;
        snprintf(sv.lastCmd, sizeof(sv.lastCmd), "GAIN 29.7");
        a.setServer(sv);
        drawApp(cv, a.state(), a.waterfall(), false);
        savePpm(cv, "server");
    }
    // Setup
    {
        App a(baseSettings(), SP01_VERSION, 1);
        a.setDevice(device());
        a.setSys(sys());
        key(a, Key::Esc);
        key(a, Key::Char, 'P');
        key(a, Key::Down);
        key(a, Key::Down);
        key(a, Key::Enter);   // bias tee on: the warning colours
        a.tick(a.state().now + 3000);
        drawApp(cv, a.state(), a.waterfall(), false);
        savePpm(cv, "setup");
    }
    // No dongle
    {
        App a(baseSettings(), SP01_VERSION, 1);
        a.setSys(sys());
        key(a, Key::Esc);
        drawApp(cv, a.state(), a.waterfall(), true);
        savePpm(cv, "nodongle");
    }
    // The launcher icon at 4x, on black and on white: previews.py takes the
    // alpha from the difference and reduces it to 100 x 100 (as ET-01 does)
    {
        const int S = 4, N = 100 * S;
        std::vector<Color> ip(static_cast<size_t>(N) * N);
        std::vector<uint8_t> im(static_cast<size_t>(N) * N, 0);
        for (int pass = 0; pass < 2; pass++){
            Canvas ic(ip.data(), im.data(), N, N);
            ic.setXform(Xform::rotate(0.0f, 0.0f, 0.0f, static_cast<float>(S)));
            drawIcon(ic, pass ? rgb(255, 255, 255) : rgb(0, 0, 0));
            savePpm(ic, pass ? "icon-white" : "icon-black");
        }
    }
    return 0;
}
