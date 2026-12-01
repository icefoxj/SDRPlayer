#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bands.h"

namespace sp {

const int kRates[kRateCount] = {960000, 1200000, 1440000, 1920000, 2400000};
const int kDefaultGains[29] = {0,   9,   14,  27,  37,  77,  87,  125, 144, 157, 166, 197, 207, 229, 254,
                               280, 297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496};

namespace {

bool modeFrom(const char* s, Mode* m){
    for (int i = 0; i < kModeCount; i++){
        if (!strcmp(s, modeName(static_cast<Mode>(i)))){
            *m = static_cast<Mode>(i);
            return true;
        }
    }
    return false;
}

int clampInt(double v, int lo, int hi){
    const int i = static_cast<int>(v);
    return i < lo ? lo : (i > hi ? hi : i);
}

}  // namespace

std::string saveSettings(const Settings& s){
    std::string out = "# SP-01 SDR Player\n";
    char line[160];
    snprintf(line, sizeof(line), "freq=%ld\nmode=%s\n", static_cast<long>(s.freq), modeName(s.mode));
    out += line;
    for (int i = 0; i < kModeCount; i++){
        const char* m = modeName(static_cast<Mode>(i));
        snprintf(line, sizeof(line), "bw.%s=%d\nstep.%s=%d\n", m, s.bw[i], m, s.step[i]);
        out += line;
    }
    snprintf(line, sizeof(line), "volume=%d\nsquelch=%d\ngain=%d\nppm=%d\nrtlagc=%d\nrate=%d\n", s.volume,
             s.squelch, s.gain, s.ppm, s.rtlAgc ? 1 : 0, kRates[s.rateIdx]);
    out += line;
    snprintf(line, sizeof(line), "deemph=%d\nstereo=%d\nzoom=%d\ntcpport=%d\nadsbrange=%d\n", s.deemphUs,
             s.stereo ? 1 : 0, s.zoom, s.tcpPort, s.adsbRange);
    out += line;
    if (s.haveLoc){
        snprintf(line, sizeof(line), "lat=%.5f\nlon=%.5f\n", s.lat, s.lon);
        out += line;
    }
    for (const Memory& m : s.memories){
        snprintf(line, sizeof(line), "mem=%ld,%s,%d,%s\n", static_cast<long>(m.freq), modeName(m.mode), m.bw,
                 m.name);
        out += line;
    }
    return out;
}

void loadSettings(const std::string& text, Settings& s){
    size_t pos = 0;
    bool haveLat = false, haveLon = false;
    s.memories.clear();
    while (pos < text.size()){
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 1);
        const char* v = val.c_str();
        const double num = strtod(v, nullptr);
        if (key == "freq"){
            s.freq = clampFrequency(static_cast<int64_t>(num));
        } else if (key == "mode"){
            modeFrom(v, &s.mode);
        } else if (key.compare(0, 3, "bw.") == 0 || key.compare(0, 5, "step.") == 0){
            const bool bw = key[0] == 'b';
            Mode m;
            if (modeFrom(key.c_str() + (bw ? 3 : 5), &m)){
                if (bw) s.bw[static_cast<int>(m)] = clampInt(num, 0, 250000);
                else s.step[static_cast<int>(m)] = stepAt(stepIndex(clampInt(num, 1, 1000000)));
            }
        } else if (key == "volume"){
            s.volume = clampInt(num, 0, 100);
        } else if (key == "squelch"){
            s.squelch = clampInt(num, 0, 60);
        } else if (key == "gain"){
            s.gain = clampInt(num, -1, 600);
        } else if (key == "ppm"){
            s.ppm = clampInt(num, -200, 200);
        } else if (key == "rtlagc"){
            s.rtlAgc = num != 0.0;
        } else if (key == "rate"){
            for (int i = 0; i < kRateCount; i++){
                if (kRates[i] == static_cast<int>(num)) s.rateIdx = i;
            }
        } else if (key == "deemph"){
            s.deemphUs = static_cast<int>(num) == 50 ? 50 : 75;
        } else if (key == "stereo"){
            s.stereo = num != 0.0;
        } else if (key == "zoom"){
            s.zoom = clampInt(num, 0, 3);
        } else if (key == "tcpport"){
            s.tcpPort = clampInt(num, 1, 65535);
        } else if (key == "adsbrange"){
            s.adsbRange = clampInt(num, 0, 4);
        } else if (key == "lat"){
            s.lat = num;
            haveLat = num >= -90.0 && num <= 90.0;
        } else if (key == "lon"){
            s.lon = num;
            haveLon = num >= -180.0 && num <= 180.0;
        } else if (key == "mem" && static_cast<int>(s.memories.size()) < kMaxMemories){
            // freq,MODE,bw,name
            Memory m;
            char mode[8] = "", name[16] = "";
            double f = 0.0;
            int bw = 0;
            const int got = sscanf(v, "%lf,%7[^,],%d,%15[^\n]", &f, mode, &bw, name);
            if (got >= 2 && modeFrom(mode, &m.mode)){
                m.freq = clampFrequency(static_cast<int64_t>(f));
                m.bw = bw;
                snprintf(m.name, sizeof(m.name), "%s", name);
                s.memories.push_back(m);
            }
        }
    }
    s.haveLoc = haveLat && haveLon;
}

void wavHeader(uint8_t out[44], int rate, int channels, uint32_t dataBytes){
    auto put32 = [](uint8_t* p, uint32_t v){
        p[0] = static_cast<uint8_t>(v);
        p[1] = static_cast<uint8_t>(v >> 8);
        p[2] = static_cast<uint8_t>(v >> 16);
        p[3] = static_cast<uint8_t>(v >> 24);
    };
    auto put16 = [](uint8_t* p, uint16_t v){
        p[0] = static_cast<uint8_t>(v);
        p[1] = static_cast<uint8_t>(v >> 8);
    };
    memcpy(out, "RIFF", 4);
    put32(out + 4, 36 + dataBytes);
    memcpy(out + 8, "WAVEfmt ", 8);
    put32(out + 16, 16);
    put16(out + 20, 1);   // PCM
    put16(out + 22, static_cast<uint16_t>(channels));
    put32(out + 24, static_cast<uint32_t>(rate));
    put32(out + 28, static_cast<uint32_t>(rate * channels * 2));
    put16(out + 32, static_cast<uint16_t>(channels * 2));
    put16(out + 34, 16);
    memcpy(out + 36, "data", 4);
    put32(out + 40, dataBytes);
}

}  // namespace sp
