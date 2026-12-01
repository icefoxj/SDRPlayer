#include "app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bands.h"

namespace sp {

const int kAdsbRanges[kAdsbRangeCount] = {10, 25, 50, 100, 200};

namespace {
constexpr uint32_t kSplashMs = 1500;
constexpr uint32_t kToastMs = 2500;
constexpr uint32_t kHoldQuietMs = 2500;    // scanner: silence before it moves on
constexpr uint32_t kHoldSettleMs = 400;
constexpr uint32_t kMemDwellMs = 350;
constexpr int      kDefaultScanSql = 10;   // dB, when the squelch is off
}  // namespace

// ---------------------------------------------------------------- waterfall

void Waterfall::init(int w, int h){
    w_ = w;
    h_ = h;
    px_.assign(static_cast<size_t>(w) * h, 0);
    head_ = 0;
    count_ = 0;
}

void Waterfall::clear(){
    for (uint8_t& p : px_) p = 0;
    count_ = 0;
}

void Waterfall::push(const uint8_t* row){
    if (!h_) return;
    head_ = (head_ + h_ - 1) % h_;
    memcpy(&px_[static_cast<size_t>(head_) * w_], row, w_);
    if (count_ < h_) count_++;
}

const uint8_t* Waterfall::row(int age) const {
    if (age < 0 || age >= count_) return nullptr;
    return &px_[static_cast<size_t>((head_ + age) % h_) * w_];
}

void Waterfall::shift(int dx){
    if (!dx) return;
    if (dx >= w_ || -dx >= w_){
        clear();
        return;
    }
    for (int r = 0; r < count_; r++){
        uint8_t* p = &px_[static_cast<size_t>((head_ + r) % h_) * w_];
        if (dx > 0){
            memmove(p + dx, p, w_ - dx);
            memset(p, 0, dx);
        } else {
            memmove(p, p - dx, w_ + dx);
            memset(p + w_ + dx, 0, -dx);
        }
    }
}

void spectrumColumns(const SpectrumFrame& f, double lo, double hi, float* out, int n){
    const int bins = static_cast<int>(f.db.size());
    if (!bins || f.binHz <= 0.0f || hi <= lo){
        for (int c = 0; c < n; c++) out[c] = -200.0f;
        return;
    }
    const double f0 = static_cast<double>(f.center) - 0.5 * f.rate;
    const double colHz = (hi - lo) / n;
    for (int c = 0; c < n; c++){
        const double a = lo + c * colHz;
        if (colHz >= f.binHz){
            int k0 = static_cast<int>(ceil((a - f0) / f.binHz));
            int k1 = static_cast<int>(floor((a + colHz - f0) / f.binHz - 1e-9));
            if (k0 < 0) k0 = 0;
            if (k1 > bins - 1) k1 = bins - 1;
            float m = -200.0f;
            for (int k = k0; k <= k1; k++){
                if (f.db[k] > m) m = f.db[k];
            }
            out[c] = m;
        } else {
            const double x = (a + 0.5 * colHz - f0) / f.binHz;
            const int k = static_cast<int>(floor(x));
            if (k < 0 || k + 1 >= bins){
                out[c] = -200.0f;
            } else {
                const float t = static_cast<float>(x - k);
                out[c] = f.db[k] * (1.0f - t) + f.db[k + 1] * t;
            }
        }
    }
}

// ---------------------------------------------------------------- app

App::App(const Settings& s, const char* version, uint32_t nowMs){
    st_.s = s;
    st_.version = version;
    st_.now = nowMs;
    st_.splashUntil = nowMs + kSplashMs;
    st_.screen = Screen::Splash;
    for (float& c : st_.cols) c = -200.0f;
    wf_.init(kScreenW, kWaterfallRows);
    recenter(1);
    updateWindow();
}

int App::rate() const {
    if (st_.screen == Screen::Adsb) return 2000000;
    return kRates[st_.s.rateIdx < 0 || st_.s.rateIdx >= kRateCount ? kDefaultRateIdx : st_.s.rateIdx];
}

int App::rxMode() const {
    return static_cast<int>(st_.scan.active ? st_.scan.mode : st_.s.mode);
}

int App::bandwidth() const {
    const Mode m = static_cast<Mode>(rxMode());
    if (st_.scan.active) return st_.scan.bw > 0 ? st_.scan.bw : defaultBandwidth(m);
    const int b = st_.s.bw[static_cast<int>(m)];
    return b > 0 ? b : defaultBandwidth(m);
}

int App::step() const {
    return st_.s.step[static_cast<int>(st_.s.mode)];
}

double App::usableSpan() const {
    return 0.9 * rate();
}

void App::toast(const char* text, bool warn){
    snprintf(st_.toast, sizeof(st_.toast), "%s", text);
    st_.toastUntil = st_.now + kToastMs;
    st_.toastWarn = warn;
}

void App::changed(){
    dirty_ = true;
    dirtyAt_ = st_.now;
}

bool App::takeQuit(){
    const bool q = quit_;
    quit_ = false;
    return q;
}

bool App::takeRecordToggle(){
    const bool r = rec_;
    rec_ = false;
    return r;
}

bool App::takeSave(uint32_t nowMs){
    if (dirty_ && nowMs - dirtyAt_ >= 3000){
        dirty_ = false;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- tuning

void App::recenter(int dir){
    const double r = rate();
    int64_t c = st_.s.freq - static_cast<int64_t>(dir * 0.25 * r);
    if (c < 100000) c = st_.s.freq + static_cast<int64_t>(0.25 * r);
    if (c > kMaxFreq) c = kMaxFreq;
    if (c != st_.center){
        st_.center = c;
        st_.gen++;
    }
}

void App::tune(int64_t hz, bool jump){
    st_.s.freq = clampFrequency(hz);
    const double r = rate();
    const double off = static_cast<double>(st_.s.freq - st_.center);
    const double bw = bandwidth();
    const double guard = static_cast<Mode>(rxMode()) == Mode::WFM ? 0.0 : (0.5 * bw + 4000.0 > 6000.0 ? 0.5 * bw + 4000.0 : 6000.0);
    const double edge = 0.45 * r - 0.5 * bw;
    if (jump || fabs(off) > edge || fabs(off) < guard) recenter(jump ? 1 : (off >= 0.0 ? 1 : -1));
    updateWindow();
    changed();
}

void App::updateWindow(){
    const double usable = usableSpan();
    const int z = st_.s.zoom < 0 ? 0 : (st_.s.zoom > 3 ? 3 : st_.s.zoom);
    const double span = usable / (1 << z);
    const double c = static_cast<double>(st_.center);
    double lo;
    if (z == 0){
        lo = c - 0.5 * usable;
    } else {
        lo = static_cast<double>(st_.s.freq) - 0.5 * span;
        if (lo < c - 0.5 * usable) lo = c - 0.5 * usable;
        if (lo > c + 0.5 * usable - span) lo = c + 0.5 * usable - span;
    }
    const double hzpp = span / kScreenW;
    const long long left = static_cast<long long>(floor(lo / hzpp));
    if (hzpp != wfHzPerPx_){
        wf_.clear();
        wfHzPerPx_ = hzpp;
    } else if (left != wfLeftPx_){
        const long long d = wfLeftPx_ - left;
        wf_.shift(d > kScreenW ? kScreenW : (d < -kScreenW ? -kScreenW : static_cast<int>(d)));
    }
    wfLeftPx_ = left;
    st_.winLo = left * hzpp;
    st_.winHi = st_.winLo + span;
}

void App::setMode(Mode m){
    st_.s.mode = m;
    tune(st_.s.freq, false);
    toast(modeName(m));
}

void App::applyBand(int i){
    const Band& b = band(i);
    if (b.adsb){
        st_.screen = Screen::Adsb;
        return;
    }
    st_.s.mode = b.mode;
    if (b.step) st_.s.step[static_cast<int>(b.mode)] = b.step;
    if (b.bw) st_.s.bw[static_cast<int>(b.mode)] = b.bw;
    tune(b.start, true);
    toast(b.name);
}

// ---------------------------------------------------------------- live data

void App::setDevice(const DeviceInfo& d){
    const bool was = st_.dev.present;
    st_.dev = d;
    if (d.present && !was && !d.demo) toast(d.name[0] ? d.name : "RTL-SDR FOUND");
}

void App::setSpectrum(const SpectrumFrame& f){
    if (st_.screen == Screen::Adsb) return;
    if (st_.screen == Screen::Server){
        // Whatever the client tuned: the frame's own band
        const double usable = 0.9 * f.rate;
        const double hzpp = usable / kScreenW;
        const long long left = static_cast<long long>(floor((f.center - 0.5 * usable) / hzpp));
        if (hzpp != wfHzPerPx_){
            wf_.clear();
            wfHzPerPx_ = hzpp;
        } else if (left != wfLeftPx_){
            const long long d = wfLeftPx_ - left;
            wf_.shift(d > kScreenW ? kScreenW : (d < -kScreenW ? -kScreenW : static_cast<int>(d)));
        }
        wfLeftPx_ = left;
        st_.winLo = left * hzpp;
        st_.winHi = st_.winLo + usable;
    } else if (f.gen != st_.gen){
        return;   // measured before the last retune
    }
    st_.spec = f;
    st_.haveSpec = true;
    spectrumColumns(f, st_.winLo, st_.winHi, st_.cols, kScreenW);
    uint8_t row[kScreenW];
    for (int c = 0; c < kScreenW; c++){
        if (st_.cols[c] <= -199.0f){
            row[c] = 0;
            continue;
        }
        const float v = (st_.cols[c] - f.floorDb + 3.0f) * (255.0f / 48.0f);
        row[c] = static_cast<uint8_t>(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v));
    }
    wf_.push(row);
    if (st_.screen == Screen::Scan && st_.scan.active && !st_.scan.memories) scanFrame(f);
}

void App::setRx(const RxStatus& r){
    st_.rx = r;
}

void App::setAdsb(const std::vector<Aircraft>& sorted, uint32_t msgs, float msgsPerSecond){
    st_.aircraft = sorted;
    st_.adsbMsgs = msgs;
    st_.adsbRate = msgsPerSecond;
}

Request App::request() const {
    Request q;
    switch (st_.screen){
        case Screen::Adsb:   q.run = Run::Adsb; break;
        case Screen::Server: q.run = Run::Server; break;
        default:             q.run = Run::Radio; break;
    }
    q.rate = static_cast<uint32_t>(rate());
    q.center = st_.screen == Screen::Adsb ? 1090000000 : st_.center;
    q.gain = st_.s.gain;
    q.ppm = st_.s.ppm;
    q.bias = st_.bias;
    q.rtlAgc = st_.s.rtlAgc;
    EngineConfig& e = q.engine;
    e.mode = q.run == Run::Adsb ? EngineMode::Adsb : (q.run == Run::Server ? EngineMode::Spectrum : EngineMode::Radio);
    e.rate = q.rate;
    e.center = q.center;
    e.gen = st_.gen;
    e.rx.rate = q.rate;
    e.rx.mode = static_cast<Mode>(rxMode());
    e.rx.bandwidth = bandwidth();
    e.rx.offsetHz = static_cast<double>(st_.s.freq - st_.center);
    e.rx.stereo = st_.s.stereo;
    e.rx.deemphUs = st_.s.deemphUs;
    int sql = st_.s.squelch;
    if (st_.scan.active && sql <= 0) sql = kDefaultScanSql;
    e.rx.squelchDb = sql;
    e.rx.volume = st_.s.volume / 100.0f;
    e.rx.mute = st_.mute || st_.screen == Screen::Splash
                || (st_.scan.active && st_.scan.phase == ScanState::Seek);
    return q;
}

// ---------------------------------------------------------------- keys

void App::key(const KeyEvent& k, uint32_t nowMs){
    st_.now = nowMs;
    if (k.key == Key::None) return;
    if (st_.screen == Screen::Splash){
        st_.screen = Screen::Radio;
        return;
    }
    if (st_.overlay != Overlay::None){
        keyOverlay(k);
        return;
    }
    if (st_.entry){
        keyEntry(k);
        return;
    }
    switch (st_.screen){
        case Screen::Radio: keyRadio(k); break;
        case Screen::Scan:  keyScan(k); break;
        case Screen::Adsb:  keyAdsb(k); break;
        case Screen::Setup: keySetup(k); break;
        case Screen::Server:
            if (k.key == Key::Esc || k.key == Key::Enter) st_.screen = Screen::Radio;
            break;
        default: break;
    }
}

void App::adjustTile(int dir){
    Settings& s = st_.s;
    switch (st_.focus){
        case Tile::Volume:
            s.volume += 5 * dir;
            if (s.volume < 0) s.volume = 0;
            if (s.volume > 100) s.volume = 100;
            break;
        case Tile::Squelch:
            if (s.squelch == 0 && dir > 0) s.squelch = 3;
            else if (s.squelch <= 3 && dir < 0) s.squelch = 0;
            else s.squelch += dir;
            if (s.squelch > 40) s.squelch = 40;
            break;
        case Tile::Gain: {
            const std::vector<int>& g = st_.dev.gains;
            const int n = g.empty() ? 29 : static_cast<int>(g.size());
            auto at = [&](int i){ return g.empty() ? kDefaultGains[i] : g[i]; };
            int idx = -1;   // -1: AGC
            if (s.gain >= 0){
                idx = 0;
                for (int i = 0; i < n; i++){
                    if (abs(at(i) - s.gain) < abs(at(idx) - s.gain)) idx = i;
                }
            }
            idx += dir;
            if (idx < -1) idx = -1;
            if (idx > n - 1) idx = n - 1;
            s.gain = idx < 0 ? -1 : at(idx);
            break;
        }
        case Tile::Step: {
            int i = stepIndex(s.step[static_cast<int>(s.mode)]) + dir;
            if (i < 0) i = 0;
            if (i >= stepCount()) i = stepCount() - 1;
            s.step[static_cast<int>(s.mode)] = stepAt(i);
            break;
        }
        case Tile::Bandwidth: {
            int n;
            const int* c = bandwidthChoices(s.mode, &n);
            const int cur = bandwidth();
            int i = 0;
            for (int j = 0; j < n; j++){
                if (abs(c[j] - cur) < abs(c[i] - cur)) i = j;
            }
            i += dir;
            if (i < 0) i = 0;
            if (i >= n) i = n - 1;
            s.bw[static_cast<int>(s.mode)] = c[i];
            tune(s.freq, false);
            break;
        }
        case Tile::Zoom:
            s.zoom += dir;
            if (s.zoom < 0) s.zoom = 0;
            if (s.zoom > 3) s.zoom = 3;
            updateWindow();
            break;
    }
    changed();
}

void App::keyRadio(const KeyEvent& k){
    switch (k.key){
        case Key::Left:
        case Key::Right:
            tune(stepFrequency(st_.s.freq, step(), k.key == Key::Right ? 1 : -1), false);
            return;
        case Key::Up:
        case Key::Down:
            adjustTile(k.key == Key::Up ? 1 : -1);
            return;
        case Key::Tab:
            st_.focus = static_cast<Tile>((static_cast<int>(st_.focus) + 1) % kTileCount);
            return;
        case Key::BackTab:
            st_.focus = static_cast<Tile>((static_cast<int>(st_.focus) + kTileCount - 1) % kTileCount);
            return;
        case Key::Enter:
            openOverlay(Overlay::Menu);
            return;
        case Key::Esc:
            quit_ = true;
            return;
        case Key::Space:
            st_.mute = !st_.mute;
            toast(st_.mute ? "MUTED" : "SOUND ON");
            return;
        default:
            break;
    }
    if (k.key != Key::Char) return;
    const char c = k.ch;
    if ((c >= '0' && c <= '9') || c == '.'){
        st_.entry = true;
        st_.entryText[0] = c;
        st_.entryText[1] = 0;
        return;
    }
    switch (c){
        case 'M': setMode(static_cast<Mode>((static_cast<int>(st_.s.mode) + 1) % kModeCount)); break;
        case 'B': openOverlay(Overlay::Bands); break;
        case 'L': openOverlay(Overlay::Memories); break;
        case 'S': saveMemory(); break;
        case 'R': rec_ = true; break;
        case 'N': startScan(false); break;
        case 'A': st_.screen = Screen::Adsb; break;
        case 'T': st_.screen = Screen::Server; break;
        case 'P': st_.screen = Screen::Setup; break;
        case 'H':
        case '?': openOverlay(Overlay::Help); break;
        case 'V': st_.focus = Tile::Volume; break;
        case 'Q': st_.focus = Tile::Squelch; break;
        case 'G': st_.focus = Tile::Gain; break;
        case 'W': st_.focus = Tile::Bandwidth; break;
        case '-':
        case '=':
        case '+': {
            const Tile f = st_.focus;
            st_.focus = Tile::Volume;
            adjustTile(c == '-' ? -1 : 1);
            st_.focus = f;
            break;
        }
        default: break;
    }
}

void App::keyEntry(const KeyEvent& k){
    char* t = st_.entryText;
    const int len = static_cast<int>(strlen(t));
    auto apply = [&](char unit){
        const int64_t f = parseFrequency(t, unit);
        st_.entry = false;
        if (!f){
            toast("OUT OF RANGE: 0.5 - 1766 MHZ", true);
            return;
        }
        tune(f, true);
    };
    switch (k.key){
        case Key::Enter: apply(0); return;
        case Key::Esc: st_.entry = false; return;
        case Key::Backspace:
            if (len <= 1) st_.entry = false;
            else t[len - 1] = 0;
            return;
        case Key::Char:
            if ((k.ch >= '0' && k.ch <= '9') || (k.ch == '.' && !strchr(t, '.'))){
                if (len < 12){
                    t[len] = k.ch;
                    t[len + 1] = 0;
                }
            } else if (k.ch == 'K' || k.ch == 'M'){
                apply(k.ch);
            }
            return;
        default:
            return;
    }
}

void App::openOverlay(Overlay o){
    st_.overlay = o;
    st_.menuSel = 0;
    st_.listSel = 0;
    st_.listTop = 0;
    if (o == Overlay::Bands){
        const int b = st_.screen == Screen::Scan && st_.scan.band >= 0 ? st_.scan.band : bandAt(st_.s.freq);
        st_.listSel = b < 0 ? 0 : b;
        st_.listTop = st_.listSel > kListRows - 1 ? st_.listSel - (kListRows - 1) : 0;
    }
}

const char* menuLabel(const AppState& st, int item){
    switch (item){
        case 0: return "BANDS";
        case 1: return "MEMORIES";
        case 2: return "SAVE MEMORY";
        case 3: return "SCANNER";
        case 4: return "ADS-B 1090 MHZ";
        case 5: return "RTL-TCP SERVER";
        case 6: return st.rec.active ? "STOP RECORDING" : "RECORD AUDIO";
        case 7: return "SETUP";
        case 8: return "HELP";
        case 9: return "EXIT TO MENU";
    }
    return "";
}

void App::menuActivate(int item){
    st_.overlay = Overlay::None;
    switch (item){
        case 0: openOverlay(Overlay::Bands); break;
        case 1: openOverlay(Overlay::Memories); break;
        case 2: saveMemory(); break;
        case 3: startScan(false); break;
        case 4: st_.screen = Screen::Adsb; break;
        case 5: st_.screen = Screen::Server; break;
        case 6: rec_ = true; break;
        case 7: st_.screen = Screen::Setup; break;
        case 8: openOverlay(Overlay::Help); break;
        case 9: quit_ = true; break;
        default: break;
    }
}

void App::keyOverlay(const KeyEvent& k){
    AppState& s = st_;
    if (s.overlay == Overlay::Help){
        s.overlay = Overlay::None;
        return;
    }
    if (s.overlay == Overlay::Menu){
        if (k.key == Key::Up) s.menuSel = (s.menuSel + kMenuItems - 1) % kMenuItems;
        else if (k.key == Key::Down) s.menuSel = (s.menuSel + 1) % kMenuItems;
        else if (k.key == Key::Enter || k.key == Key::Right) menuActivate(s.menuSel);
        else if (k.key == Key::Esc || k.key == Key::Left) s.overlay = Overlay::None;
        return;
    }
    const int n = s.overlay == Overlay::Bands ? bandCount() : static_cast<int>(s.s.memories.size());
    if (k.key == Key::Esc || k.key == Key::Left){
        s.overlay = Overlay::None;
        return;
    }
    if (n == 0){
        if (k.key == Key::Enter) s.overlay = Overlay::None;
        return;
    }
    if (k.key == Key::Up) s.listSel = (s.listSel + n - 1) % n;
    else if (k.key == Key::Down) s.listSel = (s.listSel + 1) % n;
    if (s.listSel < s.listTop) s.listTop = s.listSel;
    if (s.listSel > s.listTop + kListRows - 1) s.listTop = s.listSel - (kListRows - 1);
    if (k.key == Key::Enter || k.key == Key::Right){
        const int sel = s.listSel;
        const Overlay o = s.overlay;
        s.overlay = Overlay::None;
        if (o == Overlay::Bands){
            if (s.screen == Screen::Scan){
                if (!band(sel).adsb){
                    s.scan.band = sel;
                    startScan(false);
                }
            } else {
                applyBand(sel);
            }
        } else if (sel < static_cast<int>(s.s.memories.size())){
            const Memory m = s.s.memories[sel];
            if (s.screen == Screen::Scan){
                stopScan();
                s.screen = Screen::Radio;
            }
            s.s.mode = m.mode;
            if (m.bw > 0) s.s.bw[static_cast<int>(m.mode)] = m.bw;
            tune(m.freq, true);
            char t[40], f[16];
            formatMHz(m.freq, f, sizeof(f));
            snprintf(t, sizeof(t), "M%02d %s %s", sel + 1, f, m.name);
            toast(t);
        }
        return;
    }
    const bool del = k.key == Key::Backspace || (k.key == Key::Char && k.ch == 'D');
    if (del && s.overlay == Overlay::Memories && s.listSel < n){
        s.s.memories.erase(s.s.memories.begin() + s.listSel);
        if (s.listSel >= static_cast<int>(s.s.memories.size()) && s.listSel > 0) s.listSel--;
        if (s.listTop > s.listSel) s.listTop = s.listSel;
        toast("MEMORY DELETED");
        changed();
    }
}

void App::saveMemory(){
    std::vector<Memory>& mem = st_.s.memories;
    for (size_t i = 0; i < mem.size(); i++){
        if (mem[i].freq == st_.s.freq && mem[i].mode == st_.s.mode){
            char t[32];
            snprintf(t, sizeof(t), "ALREADY IN M%02d", static_cast<int>(i + 1));
            toast(t);
            return;
        }
    }
    if (static_cast<int>(mem.size()) >= kMaxMemories){
        toast("MEMORIES FULL", true);
        return;
    }
    Memory m;
    m.freq = st_.s.freq;
    m.mode = st_.s.mode;
    m.bw = st_.s.bw[static_cast<int>(st_.s.mode)];
    if (st_.s.mode == Mode::WFM && st_.rx.rds.psReady){
        snprintf(m.name, sizeof(m.name), "%s", st_.rx.rds.ps);
        int n = static_cast<int>(strlen(m.name));
        while (n > 0 && m.name[n - 1] == ' ') m.name[--n] = 0;
    } else {
        const int b = bandAt(m.freq);
        if (b >= 0) snprintf(m.name, sizeof(m.name), "%s", band(b).name);
    }
    mem.push_back(m);
    char t[32];
    snprintf(t, sizeof(t), "SAVED AS M%02d", static_cast<int>(mem.size()));
    toast(t);
    changed();
}

// ---------------------------------------------------------------- other screens

void App::keyAdsb(const KeyEvent& k){
    Settings& s = st_.s;
    if (k.key == Key::Esc){
        st_.screen = Screen::Radio;
    } else if (k.key == Key::Up || k.key == Key::Down){
        s.adsbRange += k.key == Key::Up ? -1 : 1;   // up: zoom in
        if (s.adsbRange < 0) s.adsbRange = 0;
        if (s.adsbRange >= kAdsbRangeCount) s.adsbRange = kAdsbRangeCount - 1;
        changed();
    } else if (k.key == Key::Tab || k.key == Key::Left || k.key == Key::Right){
        st_.adsbPage ^= 1;
    } else if (k.key == Key::Char && k.ch == 'P'){
        st_.screen = Screen::Setup;
    }
}

const char* setupLabel(int row){
    static const char* const kRows[kSetupRows] = {"SAMPLE RATE", "PPM CORRECTION", "BIAS TEE 4.5 V", "RTL AGC",
                                                   "FM STEREO",   "FM DE-EMPHASIS", "RX LATITUDE",    "RX LONGITUDE",
                                                   "RTL-TCP PORT"};
    return row >= 0 && row < kSetupRows ? kRows[row] : "";
}

void setupValue(const AppState& st, int row, char* out, int n){
    const Settings& s = st.s;
    switch (row){
        case 0: snprintf(out, n, "%d.%03d MS/S", kRates[s.rateIdx] / 1000000, (kRates[s.rateIdx] / 1000) % 1000); break;
        case 1: snprintf(out, n, "%+d PPM", s.ppm); break;
        case 2: snprintf(out, n, "%s", st.bias ? "ON" : "OFF"); break;
        case 3: snprintf(out, n, "%s", s.rtlAgc ? "ON" : "OFF"); break;
        case 4: snprintf(out, n, "%s", s.stereo ? "AUTO" : "MONO"); break;
        case 5: snprintf(out, n, "%d US", s.deemphUs); break;
        case 6:
            if (s.haveLoc) snprintf(out, n, "%.4f", s.lat);
            else snprintf(out, n, "NOT SET");
            break;
        case 7:
            if (s.haveLoc) snprintf(out, n, "%.4f", s.lon);
            else snprintf(out, n, "NOT SET");
            break;
        case 8: snprintf(out, n, "%d", s.tcpPort); break;
        default: out[0] = 0; break;
    }
}

void App::keySetup(const KeyEvent& k){
    Settings& s = st_.s;
    if (st_.setupEdit){
        char* t = st_.setupText;
        const int len = static_cast<int>(strlen(t));
        if (k.key == Key::Esc){
            st_.setupEdit = false;
        } else if (k.key == Key::Backspace){
            if (len) t[len - 1] = 0;
        } else if (k.key == Key::Char && ((k.ch >= '0' && k.ch <= '9') || k.ch == '.' || k.ch == '-')){
            if (len < 12){
                t[len] = k.ch;
                t[len + 1] = 0;
            }
        } else if (k.key == Key::Enter){
            st_.setupEdit = false;
            const double v = strtod(t, nullptr);
            switch (st_.setupSel){
                case 1:
                    s.ppm = static_cast<int>(v < -200 ? -200 : (v > 200 ? 200 : v));
                    break;
                case 6:
                case 7:
                    if (!len){
                        s.haveLoc = false;
                    } else if (st_.setupSel == 6 && v >= -90.0 && v <= 90.0){
                        s.lat = v;
                        s.haveLoc = true;
                    } else if (st_.setupSel == 7 && v >= -180.0 && v <= 180.0){
                        s.lon = v;
                        s.haveLoc = true;
                    } else {
                        toast("OUT OF RANGE", true);
                    }
                    break;
                case 8:
                    if (v >= 1024 && v <= 65535) s.tcpPort = static_cast<int>(v);
                    else toast("PORT: 1024 - 65535", true);
                    break;
                default: break;
            }
            changed();
        }
        return;
    }
    const int dir = k.key == Key::Right ? 1 : (k.key == Key::Left ? -1 : 0);
    switch (k.key){
        case Key::Esc:
            st_.screen = Screen::Radio;
            return;
        case Key::Up:
            st_.setupSel = (st_.setupSel + kSetupRows - 1) % kSetupRows;
            return;
        case Key::Down:
            st_.setupSel = (st_.setupSel + 1) % kSetupRows;
            return;
        default:
            break;
    }
    const bool enter = k.key == Key::Enter;
    if (!dir && !enter) return;
    switch (st_.setupSel){
        case 0:
            s.rateIdx = (s.rateIdx + (dir ? dir : 1) + kRateCount) % kRateCount;
            recenter(1);
            updateWindow();
            break;
        case 1:
            if (enter){
                st_.setupEdit = true;
                snprintf(st_.setupText, sizeof(st_.setupText), "%d", s.ppm);
            } else {
                s.ppm += dir;
                if (s.ppm < -200) s.ppm = -200;
                if (s.ppm > 200) s.ppm = 200;
            }
            break;
        case 2:
            st_.bias = !st_.bias;
            if (st_.bias) toast("BIAS TEE ON: 4.5 V ON THE ANTENNA", true);
            else toast("BIAS TEE OFF");
            break;
        case 3: s.rtlAgc = !s.rtlAgc; break;
        case 4: s.stereo = !s.stereo; break;
        case 5: s.deemphUs = s.deemphUs == 75 ? 50 : 75; break;
        case 6:
        case 7:
        case 8:
            if (enter){
                st_.setupEdit = true;
                if (st_.setupSel == 8) snprintf(st_.setupText, sizeof(st_.setupText), "%d", s.tcpPort);
                else if (s.haveLoc) snprintf(st_.setupText, sizeof(st_.setupText), "%.4f", st_.setupSel == 6 ? s.lat : s.lon);
                else st_.setupText[0] = 0;
            }
            break;
        default: break;
    }
    changed();
}

// ---------------------------------------------------------------- scanner

void App::startScan(bool memories){
    ScanState& sc = st_.scan;
    if (memories){
        if (st_.s.memories.empty()){
            toast("NO MEMORIES TO SCAN", true);
            return;
        }
        sc.memories = true;
        sc.band = -1;
        sc.memIdx = 0;
        sc.mode = st_.s.memories[0].mode;
        sc.bw = st_.s.memories[0].bw;
    } else {
        const int b = st_.scan.band >= 0 && st_.screen == Screen::Scan ? st_.scan.band : bandAt(st_.s.freq);
        if (b < 0 || band(b).adsb){
            toast("TUNE INTO A BAND FIRST (B)", true);
            return;
        }
        const Band& bd = band(b);
        sc.memories = false;
        sc.band = b;
        sc.lo = bd.lo;
        sc.hi = bd.hi;
        sc.step = bd.step > 0 ? bd.step : step();
        sc.mode = bd.mode;
        sc.bw = bd.bw;
    }
    sc.active = true;
    sc.paused = false;
    sc.phase = ScanState::Seek;
    sc.hitCount = 0;
    sc.passes = 0;
    sc.chunk = 0;
    sc.resumeFrom = sc.lo;
    sc.phaseAt = 0;
    sc.scope.assign(kScreenW, -200.0f);
    const double usable = 0.8 * rate();
    sc.chunks = memories ? 1 : static_cast<int>(ceil((sc.hi - sc.lo) / usable));
    if (sc.chunks < 1) sc.chunks = 1;
    st_.screen = Screen::Scan;
    if (!memories) scanSeekChunk();
}

void App::stopScan(){
    ScanState& sc = st_.scan;
    if (!sc.active) return;
    sc.active = false;
    st_.s.mode = sc.mode;
    if (sc.bw > 0) st_.s.bw[static_cast<int>(sc.mode)] = sc.bw;
    tune(st_.s.freq, false);
}

void App::scanSeekChunk(){
    ScanState& sc = st_.scan;
    const double usable = 0.8 * rate();
    double c = sc.lo + usable * (sc.chunk + 0.5);
    if (sc.hi - sc.lo <= usable) c = 0.5 * (sc.lo + sc.hi);
    const int64_t ci = static_cast<int64_t>(c);
    if (ci != st_.center){
        st_.center = ci;
        st_.gen++;
    }
    // The muted VFO waits a quarter band off the centre, clear of DC
    st_.s.freq = clampFrequency(ci + static_cast<int64_t>(0.2 * rate()));
    updateWindow();
    sc.phase = ScanState::Seek;
    sc.seekGen = st_.gen;
    sc.seekSeq = 0;
    sc.phaseAt = st_.now;
}

void App::scanFrame(const SpectrumFrame& f){
    ScanState& sc = st_.scan;
    if (sc.phase != ScanState::Seek || sc.paused || f.gen != sc.seekGen) return;
    if (sc.seekSeq == 0){
        sc.seekSeq = f.seq + 2;   // samples still in flight from before the retune
        return;
    }
    if (f.seq < sc.seekSeq) return;

    const double usable = 0.8 * rate();
    const double c = static_cast<double>(st_.center);
    const double clo = c - 0.5 * usable > sc.lo ? c - 0.5 * usable : sc.lo;
    const double chi = c + 0.5 * usable < sc.hi ? c + 0.5 * usable : sc.hi;
    // The band scope: this chunk's part of the whole band
    const double span = static_cast<double>(sc.hi - sc.lo);
    int p0 = static_cast<int>((clo - sc.lo) / span * kScreenW);
    int p1 = static_cast<int>(ceil((chi - sc.lo) / span * kScreenW));
    if (p0 < 0) p0 = 0;
    if (p1 > kScreenW) p1 = kScreenW;
    if (p1 > p0){
        std::vector<float> cols(p1 - p0);
        spectrumColumns(f, sc.lo + p0 * span / kScreenW, sc.lo + p1 * span / kScreenW, cols.data(), p1 - p0);
        for (int p = p0; p < p1; p++) sc.scope[p] = cols[p - p0] <= -199.0f ? -200.0f : cols[p - p0] - f.floorDb;
    }
    // The first channel above the threshold, upwards from resumeFrom
    const float thr = static_cast<float>(st_.s.squelch > 0 ? st_.s.squelch : kDefaultScanSql);
    const double g = sc.step == 8333 ? 25000.0 / 3.0 : static_cast<double>(sc.step);
    const double from = clo > sc.resumeFrom ? clo : static_cast<double>(sc.resumeFrom);
    const double bw = sc.bw > 0 ? sc.bw : defaultBandwidth(sc.mode);
    for (double k = ceil((from - sc.lo) / g - 1e-9); sc.lo + k * g <= chi; k += 1.0){
        const int64_t ch = sc.lo + static_cast<int64_t>(floor(k * g + 0.5));
        bool locked = false;
        for (int64_t l : sc.lockout) locked |= (l > ch ? l - ch : ch - l) < static_cast<int64_t>(g / 2);
        if (locked) continue;
        const float snr = channelSnr(f, static_cast<double>(ch), bw);
        if (snr < thr) continue;
        // Hold here
        sc.phase = ScanState::Hold;
        sc.holdFreq = ch;
        sc.phaseAt = st_.now;
        sc.quietAt = st_.now;
        st_.s.freq = ch;
        updateWindow();
        if (sc.hitCount > 0 && sc.hits[0].freq == ch){
            sc.hits[0].snr = snr;
            sc.hits[0].at = st_.now;
        } else {
            for (int i = 3; i > 0; i--) sc.hits[i] = sc.hits[i - 1];
            sc.hits[0].freq = ch;
            sc.hits[0].snr = snr;
            sc.hits[0].at = st_.now;
            if (sc.hitCount < 4) sc.hitCount++;
        }
        return;
    }
    // Nothing here: the next chunk
    if (++sc.chunk >= sc.chunks){
        sc.chunk = 0;
        sc.passes++;
        sc.resumeFrom = sc.lo;
    } else {
        sc.resumeFrom = sc.lo;
    }
    scanSeekChunk();
}

void App::scanResume(){
    ScanState& sc = st_.scan;
    if (sc.memories){
        sc.memIdx = (sc.memIdx + 1) % static_cast<int>(st_.s.memories.size());
        sc.phase = ScanState::Seek;
        sc.phaseAt = 0;
        return;
    }
    const double g = sc.step == 8333 ? 25000.0 / 3.0 : static_cast<double>(sc.step);
    sc.resumeFrom = sc.holdFreq + static_cast<int64_t>(g / 2);
    const double usable = 0.8 * rate();
    const double chi = static_cast<double>(st_.center) + 0.5 * usable;
    if (sc.resumeFrom > chi || sc.resumeFrom > sc.hi){
        if (++sc.chunk >= sc.chunks){
            sc.chunk = 0;
            sc.passes++;
            sc.resumeFrom = sc.lo;
        }
    }
    scanSeekChunk();
}

void App::scanTick(){
    ScanState& sc = st_.scan;
    if (!sc.active || st_.screen != Screen::Scan) return;
    const float thr = static_cast<float>(st_.s.squelch > 0 ? st_.s.squelch : kDefaultScanSql);
    if (sc.memories){
        if (sc.paused || st_.s.memories.empty()) return;
        if (sc.memIdx >= static_cast<int>(st_.s.memories.size())) sc.memIdx = 0;
        const Memory& m = st_.s.memories[sc.memIdx];
        if (sc.phase == ScanState::Seek){
            if (sc.phaseAt == 0){
                sc.mode = m.mode;
                sc.bw = m.bw;
                sc.seekGen = st_.gen;
                tune(m.freq, false);
                sc.phaseAt = st_.now ? st_.now : 1;
                return;
            }
            const uint32_t dwell = kMemDwellMs + (st_.gen != sc.seekGen ? 250 : 0);
            if (st_.now - sc.phaseAt < dwell) return;
            if (st_.rx.snrDb >= thr){
                sc.phase = ScanState::Hold;
                sc.holdFreq = m.freq;
                sc.phaseAt = sc.quietAt = st_.now;
                for (int i = 3; i > 0; i--) sc.hits[i] = sc.hits[i - 1];
                sc.hits[0].freq = m.freq;
                sc.hits[0].snr = st_.rx.snrDb;
                sc.hits[0].at = st_.now;
                if (sc.hitCount < 4) sc.hitCount++;
            } else {
                sc.memIdx = (sc.memIdx + 1) % static_cast<int>(st_.s.memories.size());
                sc.phaseAt = 0;
            }
            return;
        }
    }
    if (sc.phase != ScanState::Hold || sc.paused) return;
    if (st_.now - sc.phaseAt < kHoldSettleMs) return;
    if (st_.rx.snrDb >= thr - 2.0f) sc.quietAt = st_.now;
    else if (st_.now - sc.quietAt > kHoldQuietMs) scanResume();
}

void App::keyScan(const KeyEvent& k){
    ScanState& sc = st_.scan;
    switch (k.key){
        case Key::Esc:
            stopScan();
            st_.screen = Screen::Radio;
            return;
        case Key::Enter:
            stopScan();
            st_.screen = Screen::Radio;
            toast("LISTENING");
            return;
        case Key::Right:
            if (sc.active) scanResume();
            return;
        case Key::Left:
            if (sc.active && !sc.memories){
                sc.chunk = 0;
                sc.resumeFrom = sc.lo;
                scanSeekChunk();
            }
            return;
        case Key::Space:
            sc.paused = !sc.paused;
            toast(sc.paused ? "SCAN PAUSED" : "SCANNING");
            return;
        case Key::Up:
        case Key::Down: {
            int& q = st_.s.squelch;
            if (q <= 0) q = kDefaultScanSql;
            q += k.key == Key::Up ? 1 : -1;
            if (q < 3) q = 3;
            if (q > 40) q = 40;
            changed();
            return;
        }
        default:
            break;
    }
    if (k.key != Key::Char) return;
    switch (k.ch){
        case 'L':
            if (sc.active && sc.phase == ScanState::Hold){
                sc.lockout.push_back(sc.holdFreq);
                char t[40], f[16];
                formatMHz(sc.holdFreq, f, sizeof(f));
                snprintf(t, sizeof(t), "LOCKED OUT %s", f);
                toast(t);
                scanResume();
            }
            break;
        case 'B': openOverlay(Overlay::Bands); break;
        case 'M': startScan(!sc.memories); break;
        case 'U':   // (C is the right arrow on the CardputerZero)
            sc.lockout.clear();
            toast("LOCKOUTS CLEARED");
            break;
        case '-':
        case '=':
        case '+': {
            const Tile f = st_.focus;
            st_.focus = Tile::Volume;
            adjustTile(k.ch == '-' ? -1 : 1);
            st_.focus = f;
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------- time

void App::tick(uint32_t nowMs){
    st_.now = nowMs;
    if (st_.screen == Screen::Splash && nowMs - st_.splashUntil < 0x80000000u) st_.screen = Screen::Radio;
    if (st_.toast[0] && nowMs - st_.toastUntil < 0x80000000u) st_.toast[0] = 0;
    scanTick();
}

}  // namespace sp
