// ADS-B: the decoder against the reference messages of "The 1090 MHz
// Riddle" (Junzi Sun), and the demodulator closed loop on synthetic
// pulse-position IQ at 2 MS/s.

#include <string.h>

#include "adsb.h"
#include "check.h"

using namespace sp;

namespace {

AdsbMessage msg(const char* hex){
    AdsbMessage m;
    parseModesHex(hex, m);
    return m;
}

// 2 MS/s IQ of one Mode S message after `lead` samples of noise
void synthesize(const AdsbMessage& m, float level, float noise, int lead, std::vector<uint8_t>& iq, uint32_t* rng){
    std::vector<float> mag(lead + 16 + 2 * m.bits + 64, 0.0f);
    const int pulses[4] = {0, 2, 7, 9};
    for (int p : pulses) mag[lead + p] = level;
    for (int i = 0; i < m.bits; i++){
        const int bit = (m.data[i >> 3] >> (7 - (i & 7))) & 1;
        mag[lead + 16 + 2 * i + (bit ? 0 : 1)] = level;
    }
    for (float v : mag){
        auto g = [&](){
            *rng = *rng * 1664525u + 1013904223u;
            return ((*rng >> 8) / 16777216.0f - 0.5f) * 2.0f * noise;
        };
        // A carrier at a random-ish phase plus noise
        const float re = v * 0.8f + g(), im = v * 0.6f + g();
        int a = static_cast<int>(127.5f + 127.0f * re), b = static_cast<int>(127.5f + 127.0f * im);
        a = a < 0 ? 0 : (a > 255 ? 255 : a);
        b = b < 0 ? 0 : (b > 255 ? 255 : b);
        iq.push_back(static_cast<uint8_t>(a));
        iq.push_back(static_cast<uint8_t>(b));
    }
}

}  // namespace

TEST(adsb_crc){
    const AdsbMessage m = msg("8D4840D6202CC371C32CE0576098");
    CHECK(m.bits == 112);
    CHECK(modesCrc(m.data, 112) == 0x576098);
    CHECK(m.parity == 0);
}

TEST(adsb_identification){
    AdsbTracker t;
    CHECK(t.handle(msg("8D4840D6202CC371C32CE0576098"), 1000));
    CHECK(t.aircraft().size() == 1);
    const Aircraft& a = t.aircraft()[0];
    CHECK(a.icao == 0x4840D6);
    CHECK(strcmp(a.flight, "KLM1023") == 0);
}

TEST(adsb_position_global_and_altitude){
    AdsbTracker t;
    t.handle(msg("8D40621D58C386435CC412692AD6"), 1000);   // odd
    t.handle(msg("8D40621D58C382D690C8AC2863A7"), 3000);   // even, the newest
    const Aircraft& a = t.aircraft()[0];
    CHECK(a.icao == 0x40621D);
    CHECK(a.haveAlt && a.altFt == 38000);
    CHECK(a.havePos);
    CHECK_NEAR(a.lat, 52.2572, 0.0005);
    CHECK_NEAR(a.lon, 3.91937, 0.0005);
}

TEST(adsb_position_local){
    const AdsbMessage m = msg("8D40621D58C382D690C8AC2863A7");
    const uint8_t* me = m.data + 4;
    const uint32_t lat = (static_cast<uint32_t>(me[2] & 3) << 15) | (static_cast<uint32_t>(me[3]) << 7) | (me[4] >> 1);
    const uint32_t lon = (static_cast<uint32_t>(me[4] & 1) << 16) | (static_cast<uint32_t>(me[5]) << 8) | me[6];
    CHECK(lat == 93000 && lon == 51372);
    double la, lo;
    CHECK(cprLocal(lat, lon, false, 52.258, 3.918, &la, &lo));
    CHECK_NEAR(la, 52.2572, 0.0005);
    CHECK_NEAR(lo, 3.91937, 0.0005);
}

TEST(adsb_velocity){
    AdsbTracker t;
    t.handle(msg("8D485020994409940838175B284F"), 1000);
    const Aircraft& a = t.aircraft()[0];
    CHECK(a.haveVel);
    CHECK_NEAR(a.speedKt, 159.2, 0.1);
    CHECK_NEAR(a.trackDeg, 182.88, 0.05);
    CHECK(a.haveVr && a.vrFpm == -832);

    AdsbTracker t2;
    t2.handle(msg("8DA05F219B06B6AF189400CBC33F"), 1000);   // airspeed and heading
    const Aircraft& b = t2.aircraft()[0];
    CHECK_NEAR(b.speedKt, 375.0, 0.5);
    CHECK_NEAR(b.trackDeg, 243.98, 0.05);
    CHECK(b.vrFpm == -2304);
}

TEST(adsb_nl_table){
    CHECK(cprNL(0.0) == 59);
    CHECK(cprNL(52.2572) == 36);
    CHECK(cprNL(87.0) == 2);
    CHECK(cprNL(88.0) == 1);
    CHECK(cprNL(-23.55) == cprNL(23.55));
}

TEST(adsb_range_bearing){
    float nm, deg;
    rangeBearing(0.0, 0.0, 1.0, 0.0, &nm, &deg);
    CHECK_NEAR(nm, 60.0, 0.2);   // one degree of latitude ~ 60 NM
    CHECK_NEAR(deg, 0.0, 0.01);
    rangeBearing(0.0, 0.0, 0.0, 1.0, &nm, &deg);
    CHECK_NEAR(deg, 90.0, 0.01);
}

TEST(adsb_demod_closed_loop){
    const char* hexes[] = {"8D4840D6202CC371C32CE0576098", "8D40621D58C386435CC412692AD6",
                           "8D40621D58C382D690C8AC2863A7", "8D485020994409940838175B284F"};
    std::vector<uint8_t> iq;
    uint32_t rng = 99;
    for (int r = 0; r < 3; r++){
        for (const char* h : hexes) synthesize(msg(h), 0.5f, 0.05f, 300, iq, &rng);
    }
    AdsbDemod d;
    std::vector<AdsbMessage> out;
    // In uneven chunks, as USB delivers them
    const int pairs = static_cast<int>(iq.size() / 2);
    for (int at = 0; at < pairs;){
        const int n = (pairs - at) < 777 ? pairs - at : 777;
        d.process(&iq[2 * at], n, out);
        at += n;
    }
    CHECK(out.size() == 12);
    AdsbTracker t;
    for (size_t i = 0; i < out.size(); i++) t.handle(out[i], static_cast<uint32_t>(i * 100));
    CHECK(t.aircraft().size() == 3);
    bool klm = false;
    for (const Aircraft& a : t.aircraft()) klm |= strcmp(a.flight, "KLM1023") == 0;
    CHECK(klm);
}

TEST(adsb_one_bit_fixed){
    AdsbMessage m = msg("8D4840D6202CC371C32CE0576098");
    m.data[6] ^= 0x10;   // one wrong bit in the ME field
    std::vector<uint8_t> iq;
    uint32_t rng = 5;
    synthesize(m, 0.5f, 0.02f, 200, iq, &rng);
    AdsbDemod d;
    std::vector<AdsbMessage> out;
    d.process(iq.data(), static_cast<int>(iq.size() / 2), out);
    CHECK(out.size() == 1);
    if (!out.empty()){
        CHECK(out[0].corrected);
        CHECK(out[0].data[6] == 0xC3);
    }
}
