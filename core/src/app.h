#pragma once

// SP-01's behaviour, apart from any hardware: the screens and overlays,
// what each key does, the VFO inside the dongle's band (and when to retune
// the dongle), the band scope's window, the waterfall, the scanner, the
// memories and the settings. The platform feeds it keys and live data
// (spectrum frames, receiver status, aircraft, server and system status),
// asks it what the dongle should do (request()), and draws its state
// (ui.h). Portable C++14: tests drive it directly.

#include <stdint.h>
#include <string>
#include <vector>

#include "adsb.h"
#include "engine.h"
#include "fft.h"
#include "receiver.h"
#include "settings.h"

namespace sp {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;
constexpr int kWaterfallRows = 44;   // the waterfall's height on the radio screen (ui.cpp)
constexpr int kListRows = 6;         // rows a list overlay shows at once

enum class Screen : uint8_t { Splash, Radio, Scan, Adsb, Server, Setup };
enum class Overlay : uint8_t { None, Menu, Bands, Memories, Help };
enum class Tile : uint8_t { Volume, Squelch, Gain, Step, Bandwidth, Zoom };
constexpr int kTileCount = 6;

enum class Key : uint8_t { None, Up, Down, Left, Right, Enter, Esc, Tab, BackTab, Backspace, Space, Char };

struct KeyEvent {
    Key  key = Key::None;
    char ch = 0;   // Key::Char: an upper-case letter, a digit or punctuation
};

// ---------------------------------------------------------------- inputs

struct DeviceInfo {
    bool present = false;
    bool demo = false;
    char name[32] = "";     // "RTL-SDR BLOG V4"
    char tuner[12] = "";    // "R828D"
    char serial[20] = "";
    bool v4 = false;
    std::vector<int> gains; // tenths of a dB
};

struct ServerStatus {
    bool     listening = false;
    bool     client = false;
    char     clientIp[24] = "";
    uint16_t port = 1234;
    uint32_t freq = 0;
    uint32_t rate = 0;
    int      gain = -1;          // tenths, -1 auto
    bool     bias = false;
    float    mbps = 0.0f;        // megabytes per second sent
    uint32_t drops = 0;          // buffers dropped (client too slow)
    char     lastCmd[24] = "";
};

struct RecStatus {
    bool     active = false;
    uint32_t seconds = 0;
    char     file[64] = "";
};

struct SysStatus {
    int  battery = -1;
    bool charging = false;
    int  wifiBars = -1;
    char ip[24] = "";
    char clock[8] = "";     // "14:05"
};

// ---------------------------------------------------------------- outputs

enum class Run : uint8_t { Off, Radio, Adsb, Server };

struct Request {
    Run          run = Run::Off;
    uint32_t     rate = 1200000;
    int64_t      center = 100000000;
    int          gain = -1;       // tenths of a dB, -1 = the tuner's AGC
    int          ppm = 0;
    bool         bias = false;
    bool         rtlAgc = false;
    EngineConfig engine;
};

// ---------------------------------------------------------------- waterfall

class Waterfall {
public:
    void init(int w, int h);
    void clear();
    void push(const uint8_t* row);       // the newest row
    void shift(int dx);                  // content moves dx pixels right
    const uint8_t* row(int age) const;   // 0 = newest; nullptr past the history
    int  width() const { return w_; }
    int  height() const { return h_; }
    int  count() const { return count_; }

private:
    int w_ = 0, h_ = 0, head_ = 0, count_ = 0;
    std::vector<uint8_t> px_;
};

// Bins of a spectrum frame mapped to n columns over [lo, hi) Hz (absolute
// frequencies): the highest bin per column, interpolated when columns are
// narrower than bins; -200 where the frame has no data
void spectrumColumns(const SpectrumFrame& f, double lo, double hi, float* out, int n);

// ---------------------------------------------------------------- scanner

struct ScanHit {
    int64_t  freq = 0;
    float    snr = 0.0f;
    uint32_t at = 0;
};

struct ScanState {
    enum Phase : uint8_t { Seek, Hold };
    bool     active = false;
    bool     paused = false;
    bool     memories = false;    // scanning the memory list, not a band
    int      band = -1;
    int64_t  lo = 0, hi = 0;
    int      step = 25000;
    Mode     mode = Mode::NFM;
    int      bw = 0;
    Phase    phase = Seek;
    int      chunk = 0, chunks = 1;
    int64_t  resumeFrom = 0;      // channels below this are done in this pass
    int64_t  holdFreq = 0;
    uint32_t phaseAt = 0, quietAt = 0;
    uint32_t seekGen = 0;
    uint32_t seekSeq = 0;         // the first spectrum frame seq to judge
    int      memIdx = 0;
    std::vector<int64_t> lockout;
    ScanHit  hits[4];
    int      hitCount = 0;
    std::vector<float> scope;     // the whole band, kScreenW columns, dB over the floor
    uint32_t passes = 0;
};

// ---------------------------------------------------------------- state

struct AppState {
    Screen   screen = Screen::Splash;
    Overlay  overlay = Overlay::None;
    Tile     focus = Tile::Volume;
    Settings s;
    int64_t  center = 100000000;   // the dongle's centre frequency
    uint32_t gen = 1;              // bumped on every retune
    bool     bias = false;
    bool     mute = false;
    // Typing a frequency
    bool     entry = false;
    char     entryText[16] = "";
    // Overlays and lists
    int      menuSel = 0;
    int      listSel = 0, listTop = 0;
    // Setup
    int      setupSel = 0;
    bool     setupEdit = false;
    char     setupText[16] = "";
    // ADS-B
    int      adsbPage = 0;
    // Messages
    char     toast[48] = "";
    uint32_t toastUntil = 0;
    bool     toastWarn = false;
    // Live data
    DeviceInfo   dev;
    RxStatus     rx;
    SpectrumFrame spec;
    bool         haveSpec = false;
    float        cols[kScreenW];       // the band scope, dBFS per column
    double       winLo = 0.0, winHi = 0.0;   // the scope's window (Hz)
    std::vector<Aircraft> aircraft;
    uint32_t     adsbMsgs = 0;
    float        adsbRate = 0.0f;
    ServerStatus server;
    RecStatus    rec;
    SysStatus    sys;
    ScanState    scan;
    uint32_t     now = 0;
    uint32_t     splashUntil = 0;
    const char*  version = "0.0.0";
};

// Radar ranges for the ADS-B screen (nautical miles)
constexpr int kAdsbRangeCount = 5;
extern const int kAdsbRanges[kAdsbRangeCount];

class App {
public:
    App(const Settings& s, const char* version, uint32_t nowMs);

    void key(const KeyEvent& k, uint32_t nowMs);
    void tick(uint32_t nowMs);

    void setDevice(const DeviceInfo& d);
    void setSpectrum(const SpectrumFrame& f);
    void setRx(const RxStatus& r);
    void setAdsb(const std::vector<Aircraft>& sorted, uint32_t msgs, float msgsPerSecond);
    void setServer(const ServerStatus& s){ st_.server = s; }
    void setRec(const RecStatus& r){ st_.rec = r; }
    void setSys(const SysStatus& s){ st_.sys = s; }

    Request request() const;

    // One-shot events for the platform
    bool takeQuit();
    bool takeRecordToggle();
    bool takeSave(uint32_t nowMs);   // settings changed and settled

    const AppState&  state() const { return st_; }
    const Waterfall& waterfall() const { return wf_; }
    const Settings&  settings() const { return st_.s; }

    // Exposed for tests
    int64_t frequency() const { return st_.s.freq; }
    void    tune(int64_t hz, bool jump);
    double  usableSpan() const;
    void    toast(const char* text, bool warn = false);

private:
    void keyRadio(const KeyEvent& k);
    void keyEntry(const KeyEvent& k);
    void keyOverlay(const KeyEvent& k);
    void keyScan(const KeyEvent& k);
    void keyAdsb(const KeyEvent& k);
    void keySetup(const KeyEvent& k);
    void adjustTile(int dir);
    void setMode(Mode m);
    void applyBand(int i);
    void openOverlay(Overlay o);
    void menuActivate(int item);
    void saveMemory();
    void startScan(bool memories);
    void stopScan();
    void scanFrame(const SpectrumFrame& f);
    void scanResume();
    void scanSeekChunk();
    void scanTick();
    void recenter(int dir);
    void updateWindow();
    void changed();
    int  rate() const;
    int  bandwidth() const;
    int  step() const;
    int  rxMode() const;   // the mode the receiver runs

    AppState  st_;
    Waterfall wf_;
    long long wfLeftPx_ = 0;   // the window's left edge, in pixels of the current scale
    double    wfHzPerPx_ = 0.0;
    bool quit_ = false, rec_ = false, dirty_ = false;
    uint32_t dirtyAt_ = 0;
};

// Setup rows (for the drawing code)
constexpr int kSetupRows = 9;
const char* setupLabel(int row);
void        setupValue(const AppState& st, int row, char* out, int n);

// Menu items
constexpr int kMenuItems = 10;
const char* menuLabel(const AppState& st, int item);

}  // namespace sp
