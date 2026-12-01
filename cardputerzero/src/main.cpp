// SP-01 SDR Player on the M5Stack CardputerZero (Raspberry Pi CM0, Debian,
// 320 x 170) with an RTL-SDR Blog V4 in its USB-A port.
//
// An app for the CardputerZero's launcher (APPLaunch): it owns the
// framebuffer while it runs and returns to the menu on ESC (holding ESC
// makes the launcher end it). Three threads:
//   librtlsdr's reader   USB buffers -> IQ ring            (sdr.cpp)
//   DSP                  IQ ring -> engine -> audio / rtl_tcp / snapshot
//   main                 keys -> app -> dongle settings; snapshot -> app -> screen
//
//   sp01                 the radio
//   sp01 --demo          a synthetic band, no dongle needed
//   sp01 --info          what it finds: screen, keyboard, sound, dongles
//   sp01 --probe 10 [--freq 100.1] [--mode WFM]   no screen: the receiver's numbers each second
//   sp01 --selftest      the DSP chain on synthetic signals (RDS, stereo, ADS-B)

#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "adsb.h"
#include "app.h"
#include "audio.hpp"
#include "bands.h"
#include "engine.h"
#include "platform.hpp"
#include "sdr.hpp"
#include "server.hpp"
#include "synth.h"
#include "ui.h"

#ifndef SP01_VERSION
#define SP01_VERSION "0.0.0"
#endif

namespace {

volatile std::sig_atomic_t g_quit = 0;

void onSignal(int){
    g_quit = 1;
}

uint32_t millis(){
    static const auto t0 = std::chrono::steady_clock::now();
    return static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
}

void sleepMs(int ms){
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// What the DSP thread and the main loop share
struct Shared {
    std::mutex m;
    sp::EngineConfig cfg;
    bool     cfgNew = true;
    double   lat = 0.0, lon = 0.0;
    bool     haveLoc = false;
    bool     server = false;           // forward IQ to the rtl_tcp server
    // out
    sp::SpectrumFrame frame;
    bool     frameNew = false;
    sp::RxStatus rx;
    std::vector<sp::Aircraft> aircraft;
    uint32_t adsbMsgs = 0;
    float    adsbRate = 0.0f;
    uint64_t samples = 0;
};

struct Dsp {
    Shared*            sh = nullptr;
    cz::Sdr*           sdr = nullptr;
    cz::AudioOut*      audio = nullptr;
    cz::RtlTcpServer*  server = nullptr;
    bool               demo = false;

    void run(){
        sp::Engine eng;
        sp::Synth syn;
        int64_t synCenter = -1;
        double synRate = 0.0;
        std::vector<uint8_t> buf(65536);
        std::vector<int16_t> audioBuf;
        sp::EngineConfig cfg;
        bool server = false;
        uint32_t adsbAt = 0, msgsAt = 0, msgsMark = 0;
        auto demoClock = std::chrono::steady_clock::now();
        while (!g_quit){
            {
                std::lock_guard<std::mutex> l(sh->m);
                if (sh->cfgNew){
                    cfg = sh->cfg;
                    eng.configure(cfg);
                    eng.tracker().setReceiver(sh->lat, sh->lon, sh->haveLoc);
                    sh->cfgNew = false;
                }
                server = sh->server;
            }
            size_t got = 0;
            if (demo){
                if (cfg.center != synCenter || cfg.rate != synRate){
                    sp::demoScene(syn, cfg.center, cfg.rate, cfg.center + static_cast<int64_t>(cfg.rx.offsetHz));
                    synCenter = cfg.center;
                    synRate = cfg.rate;
                }
                const int pairs = 8192;
                if (cfg.mode == sp::EngineMode::Adsb){
                    // No synthetic aircraft: noise only
                    for (int i = 0; i < 2 * pairs; i++) buf[i] = static_cast<uint8_t>(127 + (rand() % 7) - 3);
                } else {
                    syn.generateU8(buf.data(), pairs);
                }
                got = 2 * pairs;
                demoClock += std::chrono::microseconds(static_cast<long long>(pairs * 1e6 / cfg.rate));
                std::this_thread::sleep_until(demoClock);
                if (std::chrono::steady_clock::now() - demoClock > std::chrono::milliseconds(200)){
                    demoClock = std::chrono::steady_clock::now();   // fell behind: do not try to catch up
                }
            } else {
                got = sdr->ring().pop(buf.data(), buf.size(), 50);
                if (!got) continue;
            }
            const int pairs = static_cast<int>(got / 2);
            if (server && this->server) this->server->push(buf.data(), got);
            audioBuf.clear();
            const uint32_t now = millis();
            eng.process(buf.data(), pairs, audioBuf, now);
            if (cfg.mode == sp::EngineMode::Radio && !audioBuf.empty()){
                audio->write(audioBuf.data(), audioBuf.size() / 2);
            }
            std::lock_guard<std::mutex> l(sh->m);
            if (eng.takeSpectrumFlag()){
                sh->frame = eng.spectrum();
                sh->frameNew = true;
            }
            sh->rx = eng.rx();
            sh->samples = eng.samples();
            if (cfg.mode == sp::EngineMode::Adsb && now - adsbAt >= 500){
                adsbAt = now;
                eng.tracker().expire(now);
                sh->aircraft = eng.tracker().sorted();
                sh->adsbMsgs = eng.tracker().messages;
                if (now - msgsAt >= 2000){
                    sh->adsbRate = msgsAt ? (eng.tracker().messages - msgsMark) * 1000.0f / (now - msgsAt) : 0.0f;
                    msgsAt = now;
                    msgsMark = eng.tracker().messages;
                }
            }
        }
    }
};

void usage(){
    printf("SP-01 SDR Player %s for the M5Stack CardputerZero and an RTL-SDR Blog V4.\n"
           "  (no option)       the radio\n"
           "  --demo            a synthetic band, no dongle needed\n"
           "  --fb <device>     framebuffer (default: the first 320x170 one)\n"
           "  --rotate <deg>    0, 90 or 270 (default: from the panel's shape)\n"
           "  --info            screen, keyboard, sound card and dongles found\n"
           "  --probe <s>       no screen: receiver numbers once a second for <s> seconds\n"
           "      --freq <MHz> --mode <WFM|NFM|AM|USB|LSB|CW>   (default: the saved ones)\n"
           "  --selftest        the DSP chain on synthetic signals\n"
           "  --version\n"
           "Keys: Z C tune, F X adjust, Tab next tile, digits type a frequency, Enter menu,\n"
           "      H help, ESC back to the launcher.\n"
           "Config: %s   Recordings: %s\n",
           SP01_VERSION, cz::configPath().c_str(), cz::recordingsDir().c_str());
}

int info(const std::string& fbPath, int rotate){
    cz::Framebuffer f;
    const bool ok = f.open(fbPath, rotate);
    printf("framebuffer: %s\n", ok ? f.describe().c_str() : "none");
    cz::Keyboard k;
    k.open();
    printf("keyboards: %d\n", k.devices());
    const std::string dev = cz::AudioOut::findDevice();
    printf("sound: aplay %s\n", dev.empty() ? "(ALSA default)" : dev.c_str());
    const sp::SysStatus s = cz::readSystem();
    printf("battery: %d%%%s  wifi bars: %d  ip: %s  clock: %s\n", s.battery, s.charging ? " charging" : "", s.wifiBars,
           s.ip, s.clock);
    printf("%s", cz::Sdr::describeAll().c_str());
    printf("config: %s\nrecordings: %s\n", cz::configPath().c_str(), cz::recordingsDir().c_str());
    return ok ? 0 : 1;
}

bool modeFrom(const char* s, sp::Mode* m){
    for (int i = 0; i < sp::kModeCount; i++){
        if (!strcasecmp(s, sp::modeName(static_cast<sp::Mode>(i)))){
            *m = static_cast<sp::Mode>(i);
            return true;
        }
    }
    return false;
}

// No screen: tune, then print what the receiver sees once a second
int probe(int seconds, int64_t freq, sp::Mode mode, const sp::Settings& s){
    cz::Sdr sdr;
    const uint32_t rate = static_cast<uint32_t>(sp::kRates[s.rateIdx]);
    const int64_t center = freq - static_cast<int64_t>(0.25 * rate);
    if (!sdr.open(rate, static_cast<uint32_t>(center))){
        printf("no rtl-sdr\n%s", cz::Sdr::describeAll().c_str());
        return 1;
    }
    sdr.setGain(s.gain);
    sdr.setPpm(s.ppm);
    sp::Engine eng;
    sp::EngineConfig c;
    c.rate = rate;
    c.center = center;
    c.rx.mode = mode;
    c.rx.offsetHz = static_cast<double>(freq - center);
    c.rx.stereo = s.stereo;
    c.rx.deemphUs = s.deemphUs;
    c.rx.volume = 0.0f;
    eng.configure(c);
    std::vector<uint8_t> buf(65536);
    std::vector<int16_t> audio;
    const uint32_t t0 = millis();
    int printed = 0;
    while (!g_quit && printed < seconds && sdr.present()){
        const size_t got = sdr.ring().pop(buf.data(), buf.size(), 100);
        audio.clear();
        if (got) eng.process(buf.data(), static_cast<int>(got / 2), audio, millis());
        if (millis() - t0 >= static_cast<uint32_t>(1000 * (printed + 1))){
            printed++;
            const sp::RxStatus& r = eng.rx();
            char f[24];
            sp::formatFrequency(freq, f, sizeof(f));
            printf("%3ds %s MHz %s power %.1f dBFS snr %.1f dB floor %.1f dB/bin stereo %d pilot %.3f rds %s '%s' '%s' "
                   "drops %llu\n",
                   printed, f, sp::modeName(mode), r.powerDb, r.snrDb, eng.spectrum().floorDb, r.stereo ? 1 : 0, r.pilot,
                   r.rds.synced ? "sync" : "-", r.rds.ps, r.rds.rt, static_cast<unsigned long long>(sdr.ring().dropped()));
            fflush(stdout);
        }
    }
    sdr.close();
    return 0;
}

// The DSP chain on synthetic signals: a stereo station with RDS, and the
// ADS-B decoder on reference messages
int selftest(){
    int fails = 0;
    {
        const double rate = 1200000.0;
        sp::Synth syn;
        syn.init(rate);
        syn.setNoise(0.005f);
        sp::SynthStation st;
        st.offsetHz = 250000.0;
        st.level = 0.2f;
        st.stereo = true;
        st.toneHz = 1000.0f;
        st.tone2Hz = 2500.0f;
        st.ps = "SELFTEST";
        st.rt = "SP-01 SELF TEST";
        syn.add(st);
        sp::Engine eng;
        sp::EngineConfig c;
        c.rate = rate;
        c.rx.offsetHz = 250000.0;
        eng.configure(c);
        // Synthesise first, then time the DSP alone: the CPU budget
        const int blocks = static_cast<int>(4.0 * rate / 8192);
        std::vector<uint8_t> iq(static_cast<size_t>(blocks) * 16384);
        for (int i = 0; i < blocks; i++) syn.generateU8(&iq[static_cast<size_t>(i) * 16384], 8192);
        std::vector<int16_t> audio;
        const double seconds = blocks * 8192 / rate;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < blocks; i++){
            audio.clear();
            eng.process(&iq[static_cast<size_t>(i) * 16384], 8192, audio, 0);
        }
        const double used = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const sp::RxStatus& r = eng.rx();
        const bool ok = r.stereo && r.rds.psReady && !strcmp(r.rds.ps, "SELFTEST");
        printf("wfm stereo + rds: stereo %d ps '%s' rt '%s' snr %.1f dB %s\n", r.stereo ? 1 : 0, r.rds.ps, r.rds.rt,
               r.snrDb, ok ? "OK" : "FAIL");
        printf("  dsp load at 1.2 MS/s, WFM stereo + RDS + spectrum: %.1f %% of one core\n", 100.0 * used / seconds);
        fails += ok ? 0 : 1;
        // The other modes, on the same samples
        for (int m = 1; m < sp::kModeCount; m++){
            sp::Engine e2;
            sp::EngineConfig c2 = c;
            c2.rx.mode = static_cast<sp::Mode>(m);
            e2.configure(c2);
            const auto t1 = std::chrono::steady_clock::now();
            for (int i = 0; i < blocks; i++){
                audio.clear();
                e2.process(&iq[static_cast<size_t>(i) * 16384], 8192, audio, 0);
            }
            const double u2 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
            printf("  dsp load at 1.2 MS/s, %s + spectrum: %.1f %%\n", sp::modeName(c2.rx.mode), 100.0 * u2 / seconds);
        }
    }
    {
        sp::AdsbTracker t;
        sp::AdsbMessage m;
        sp::parseModesHex("8D4840D6202CC371C32CE0576098", m);
        t.handle(m, 1);
        sp::parseModesHex("8D40621D58C386435CC412692AD6", m);
        t.handle(m, 2);
        sp::parseModesHex("8D40621D58C382D690C8AC2863A7", m);
        t.handle(m, 3);
        bool ok = t.aircraft().size() == 2 && !strcmp(t.aircraft()[0].flight, "KLM1023") && t.aircraft()[1].havePos
                  && std::fabs(t.aircraft()[1].lat - 52.2572) < 0.001;
        printf("ads-b reference messages: %s\n", ok ? "OK" : "FAIL");
        fails += ok ? 0 : 1;
    }
    return fails ? 1 : 0;
}

std::string recordingName(const sp::AppState& st){
    const time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    char f[24], name[96];
    sp::formatMHz(st.s.freq, f, sizeof(f));
    snprintf(name, sizeof(name), "/%04d%02d%02d-%02d%02d%02d_%sMHz_%s.wav", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec, f, sp::modeName(st.s.mode));
    return cz::recordingsDir() + name;
}

}  // namespace

int main(int argc, char** argv){
    sp::Settings settings = cz::loadConfig();
    std::string fbPath;
    int rotate = -1;
    bool demo = false;
    int probeS = 0;
    int64_t probeFreq = 0;
    sp::Mode probeMode = settings.mode;
    for (int i = 1; i < argc; i++){
        const std::string a = argv[i];
        if (a == "--demo"){
            demo = true;
        } else if (a == "--fb" && i + 1 < argc){
            fbPath = argv[++i];
        } else if (a == "--rotate" && i + 1 < argc){
            rotate = atoi(argv[++i]);
        } else if (a == "--version"){
            printf("SP-01 SDR Player %s cardputerzero\n", SP01_VERSION);
            return 0;
        } else if (a == "--info"){
            return info(fbPath, rotate);
        } else if (a == "--selftest"){
            return selftest();
        } else if (a == "--probe" && i + 1 < argc){
            probeS = atoi(argv[++i]);
        } else if (a == "--freq" && i + 1 < argc){
            probeFreq = sp::parseFrequency(argv[++i], 0);
        } else if (a == "--mode" && i + 1 < argc){
            if (!modeFrom(argv[++i], &probeMode)){
                usage();
                return 2;
            }
        } else {
            usage();
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGPIPE, SIG_IGN);

    if (probeS > 0) return probe(probeS, probeFreq ? probeFreq : settings.freq, probeMode, settings);

    cz::Framebuffer fb;
    if (!fb.open(fbPath, rotate)){
        fprintf(stderr, "sp01: no framebuffer (%s): run it on the CardputerZero\n", fbPath.empty() ? "/dev/fb*" : fbPath.c_str());
        return 1;
    }
    fprintf(stderr, "sp01 %s: %s\n", SP01_VERSION, fb.describe().c_str());
    cz::Keyboard keys;
    if (!keys.open()) fprintf(stderr, "sp01: no keyboard found\n");

    sp::App app(settings, SP01_VERSION, millis());
    cz::Sdr sdr;
    cz::AudioOut audio;
    audio.start();
    cz::RtlTcpServer server;
    Shared shared;

    sp::DeviceInfo demoDev;
    if (demo){
        demoDev.present = true;
        demoDev.demo = true;
        snprintf(demoDev.name, sizeof(demoDev.name), "DEMO (NO DONGLE)");
        snprintf(demoDev.tuner, sizeof(demoDev.tuner), "SYNTH");
        demoDev.gains.assign(sp::kDefaultGains, sp::kDefaultGains + 29);
        app.setDevice(demoDev);
    }

    Dsp dsp;
    dsp.sh = &shared;
    dsp.sdr = &sdr;
    dsp.audio = &audio;
    dsp.server = &server;
    dsp.demo = demo;
    std::thread dspThread([&dsp]{ dsp.run(); });

    const int W = sp::kScreenW, H = sp::kScreenH;
    std::vector<sp::Color> px(static_cast<size_t>(W) * H);
    std::vector<uint8_t> mask(static_cast<size_t>(W) * H, 0);
    sp::Canvas cv(px.data(), mask.data(), W, H);

    uint32_t openAt = 0, sysAt = 0, drawnAt = 0, savedAt = millis();
    sp::Request applied;
    bool haveApplied = false;
    while (!g_quit){
        const uint32_t now = millis();
        bool dirty = false;

        for (sp::KeyEvent k = keys.poll(); k.key != sp::Key::None; k = keys.poll()){
            app.key(k, now);
            dirty = true;
        }

        // The dongle: open it when it appears, notice when it goes
        if (!demo){
            if (sdr.isOpen() && !sdr.present()){
                sdr.close();
                sp::DeviceInfo none;
                app.setDevice(none);
                haveApplied = false;
                dirty = true;
            }
            if (!sdr.isOpen() && now - openAt >= 2000){
                openAt = now;
                const sp::Request q = app.request();
                if (sdr.open(q.rate, static_cast<uint32_t>(q.center))){
                    app.setDevice(sdr.info());
                    haveApplied = false;
                    dirty = true;
                }
            }
        }

        // Live data from the DSP thread
        {
            std::lock_guard<std::mutex> l(shared.m);
            if (shared.frameNew){
                shared.frameNew = false;
                app.setSpectrum(shared.frame);
                dirty = true;
            }
            app.setRx(shared.rx);
            if (app.state().screen == sp::Screen::Adsb) app.setAdsb(shared.aircraft, shared.adsbMsgs, shared.adsbRate);
        }
        if (now - sysAt >= 2000 || !sysAt){
            sysAt = now;
            app.setSys(cz::readSystem());
        }
        sp::RecStatus rs;
        rs.active = audio.recording();
        rs.seconds = audio.recordedSeconds();
        app.setRec(rs);
        app.tick(now);

        // What the dongle and the DSP should do
        sp::Request q = app.request();
        if (q.run == sp::Run::Adsb && q.gain < 0) q.gain = 496;   // ADS-B: full gain unless set by hand
        if (q.run == sp::Run::Server){
            if (!server.running()) server.start(static_cast<uint16_t>(app.settings().tcpPort), &sdr);
            sp::ServerStatus ss = server.status();
            ss.listening = server.running();
            app.setServer(ss);
            // The client tunes: the spectrum follows the dongle
            const cz::SdrState d = sdr.state();
            if (d.rate) q.engine.rate = d.rate;
            if (d.freq) q.engine.center = d.freq;
        } else {
            if (server.running()) server.stop();
            if (sdr.isOpen()){
                sdr.setRate(q.rate);
                sdr.setFreq(static_cast<uint32_t>(q.center));
                sdr.setGain(q.gain);
                sdr.setPpm(q.ppm);
                sdr.setBias(q.bias);
                sdr.setRtlAgc(q.rtlAgc);
            }
        }
        {
            std::lock_guard<std::mutex> l(shared.m);
            const sp::EngineConfig& a = applied.engine;
            const sp::EngineConfig& b = q.engine;
            const bool changed = !haveApplied || a.mode != b.mode || a.rate != b.rate || a.center != b.center
                                 || a.gen != b.gen || a.rx.mode != b.rx.mode || a.rx.offsetHz != b.rx.offsetHz
                                 || a.rx.bandwidth != b.rx.bandwidth || a.rx.squelchDb != b.rx.squelchDb
                                 || a.rx.volume != b.rx.volume || a.rx.mute != b.rx.mute || a.rx.stereo != b.rx.stereo
                                 || a.rx.deemphUs != b.rx.deemphUs || shared.haveLoc != app.settings().haveLoc
                                 || shared.lat != app.settings().lat || shared.lon != app.settings().lon;
            if (changed){
                shared.cfg = q.engine;
                shared.cfgNew = true;
                shared.lat = app.settings().lat;
                shared.lon = app.settings().lon;
                shared.haveLoc = app.settings().haveLoc;
                applied = q;
                haveApplied = true;
            }
            shared.server = q.run == sp::Run::Server;
        }

        // One-shot events
        if (app.takeQuit()) break;
        if (app.takeRecordToggle()){
            if (audio.recording()){
                audio.stopRecording();
                app.toast("RECORDING SAVED");
            } else if (cz::mkdirs(cz::recordingsDir()) && audio.startRecording(recordingName(app.state()))){
                app.toast("RECORDING");
            } else {
                app.toast("CANNOT WRITE THE RECORDING", true);
            }
            dirty = true;
        }
        if (app.takeSave(now)){
            cz::saveConfig(app.settings());
            savedAt = now;
        }

        // Draw: on news, else 4 times a second (blinking, clock)
        if ((dirty && now - drawnAt >= 40) || now - drawnAt >= 250){
            sp::drawApp(cv, app.state(), app.waterfall(), (now / 500) & 1);
            fb.push(px.data(), W, H);
            drawnAt = now;
        }
        sleepMs(8);
    }
    (void)savedAt;

    g_quit = 1;
    if (dspThread.joinable()) dspThread.join();
    server.stop();
    audio.stopRecording();
    audio.stop();
    sdr.close();
    cz::saveConfig(app.settings());
    // Leave a dark screen: the launcher redraws its own
    std::fill(px.begin(), px.end(), 0);
    fb.push(px.data(), W, H);
    fprintf(stderr, "sp01: back to the menu\n");
    return 0;
}
