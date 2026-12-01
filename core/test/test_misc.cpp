// Frequencies, steps, the typed frequency, the settings file, rtl_tcp and
// the WAV header.

#include <string.h>

#include "bands.h"
#include "check.h"
#include "rtltcp.h"
#include "settings.h"

using namespace sp;

TEST(frequency_format){
    char s[32];
    formatFrequency(101900000, s, sizeof(s));
    CHECK(strcmp(s, "101.900 000") == 0);
    formatFrequency(7055000, s, sizeof(s));
    CHECK(strcmp(s, "7.055 000") == 0);
    formatFrequency(1090000000, s, sizeof(s));
    CHECK(strcmp(s, "1090.000 000") == 0);
    formatMHz(145500000, s, sizeof(s));
    CHECK(strcmp(s, "145.500") == 0);
    CHECK(stepDigitFromRight(100000) == 6);   // "101.900 000": the 9 is the 7th character from the right
    CHECK(stepDigitFromRight(1) == 0);
    CHECK(stepDigitFromRight(1000) == 4);
}

TEST(step_snapping){
    CHECK(stepFrequency(101900000, 100000, 1) == 102000000);
    CHECK(stepFrequency(101950000, 100000, 1) == 102000000);   // off the grid: to the next line
    CHECK(stepFrequency(101950000, 100000, -1) == 101900000);
    CHECK(stepFrequency(118000000, 8333, 1) == 118008333);
    CHECK(stepFrequency(118008333, 8333, 1) == 118016667);
    CHECK(stepFrequency(118016667, 8333, 1) == 118025000);
    CHECK(stepFrequency(kMaxFreq, 1000000, 1) == kMaxFreq);
    CHECK(stepFrequency(kMinFreq, 1000, -1) == kMinFreq);
    char s[16];
    formatStep(12500, s, sizeof(s));
    CHECK(strcmp(s, "12.5K") == 0);
    formatStep(8333, s, sizeof(s));
    CHECK(strcmp(s, "8.33K") == 0);
    formatStep(6250, s, sizeof(s));
    CHECK(strcmp(s, "6.25K") == 0);
    formatStep(100, s, sizeof(s));
    CHECK(strcmp(s, "100") == 0);
}

TEST(typed_frequency){
    CHECK(parseFrequency("101.9", 0) == 101900000);
    CHECK(parseFrequency("1090", 0) == 1090000000);
    CHECK(parseFrequency("7055", 0) == 7055000);      // above 1766: kHz
    CHECK(parseFrequency("7055", 'K') == 7055000);
    CHECK(parseFrequency("0.4", 0) == 0);            // below 500 kHz
    CHECK(parseFrequency("2000", 'M') == 0);          // above 1766 MHz
    CHECK(parseFrequency("1.2.3", 0) == 0);
    CHECK(parseFrequency("", 0) == 0);
}

TEST(v4_front_end){
    CHECK(pathOf(7000000) == Path::Hf);
    CHECK(pathOf(28800000) == Path::Hf);
    CHECK(pathOf(100000000) == Path::Vhf);
    CHECK(pathOf(433000000) == Path::Uhf);
    CHECK(!notchOn(100000000));   // inside broadcast FM: notch off
    CHECK(notchOn(145000000));
    CHECK(!notchOn(1000000));
    CHECK(!notchOn(200000000));   // DAB band III
}

TEST(band_lookup){
    const int fm = bandAt(100100000);
    CHECK(fm >= 0 && strcmp(band(fm).name, "FM BROADCAST") == 0);
    const int ism = bandAt(433920000);
    CHECK(ism >= 0 && strcmp(band(ism).name, "ISM 433") == 0);   // the narrowest wins
    CHECK(bandAt(50000000) == -1);
    for (int i = 0; i < bandCount(); i++){
        CHECK(band(i).start >= band(i).lo && band(i).start <= band(i).hi);
        CHECK(band(i).lo >= kMinFreq && band(i).hi <= kMaxFreq);
    }
}

TEST(settings_roundtrip){
    Settings s;
    s.freq = 145500000;
    s.mode = Mode::NFM;
    s.bw[1] = 25000;
    s.step[2] = 9000;
    s.volume = 33;
    s.squelch = 12;
    s.gain = 297;
    s.ppm = -2;
    s.rateIdx = 3;
    s.deemphUs = 50;
    s.haveLoc = true;
    s.lat = -23.55052;
    s.lon = -46.63331;
    Memory m;
    m.freq = 121500000;
    m.mode = Mode::AM;
    m.bw = 8000;
    snprintf(m.name, sizeof(m.name), "GUARD");
    s.memories.push_back(m);
    const std::string text = saveSettings(s);
    Settings r;
    loadSettings(text, r);
    CHECK(r.freq == 145500000 && r.mode == Mode::NFM);
    CHECK(r.bw[1] == 25000 && r.step[2] == 9000);
    CHECK(r.volume == 33 && r.squelch == 12 && r.gain == 297 && r.ppm == -2);
    CHECK(r.rateIdx == 3 && r.deemphUs == 50);
    CHECK(r.haveLoc);
    CHECK_NEAR(r.lat, -23.55052, 1e-5);
    CHECK_NEAR(r.lon, -46.63331, 1e-5);
    CHECK(r.memories.size() == 1);
    CHECK(r.memories[0].freq == 121500000 && r.memories[0].mode == Mode::AM);
    CHECK(strcmp(r.memories[0].name, "GUARD") == 0);
    // Junk and CRLF are ignored
    Settings j;
    loadSettings("freq=99900000\r\nnonsense\nvolume=500\nmode=XYZ\n", j);
    CHECK(j.freq == 99900000 && j.volume == 100 && j.mode == Mode::WFM);
}

TEST(rtltcp_protocol){
    uint8_t h[12];
    tcpHeader(h, kTunerR828D, 29);
    CHECK(memcmp(h, "RTL0", 4) == 0);
    CHECK(h[7] == 6 && h[11] == 29 && h[4] == 0);
    // A frequency command split over two reads, then a bias tee one
    uint8_t cmd[10];
    TcpCommand c;
    c.code = static_cast<uint8_t>(TcpCmd::Frequency);
    c.param = 145500000;
    tcpEncode(c, cmd);
    c.code = static_cast<uint8_t>(TcpCmd::BiasTee);
    c.param = 1;
    tcpEncode(c, cmd + 5);
    TcpCommandReader r;
    CHECK(r.feed(cmd, 3) == 0);
    CHECK(r.feed(cmd + 3, 7) == 2);
    TcpCommand got;
    CHECK(r.next(&got) && got.code == 0x01 && got.param == 145500000);
    CHECK(r.next(&got) && got.code == 0x0E && got.param == 1);
    CHECK(!r.next(&got));
    CHECK(strcmp(tcpCommandName(0x0E), "BIAS TEE") == 0);
}

TEST(wav_header){
    uint8_t h[44];
    wavHeader(h, 48000, 2, 192000);
    CHECK(memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVEfmt ", 8) == 0);
    CHECK(h[22] == 2 && h[24] == 0x80 && h[25] == 0xBB);   // 48000 = 0xBB80
    CHECK(h[40] == 0x00 && h[41] == 0xEE && h[42] == 0x02);   // 192000 = 0x2EE00
}
