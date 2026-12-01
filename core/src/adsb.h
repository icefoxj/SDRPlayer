#pragma once

// ADS-B / Mode S on 1090 MHz: the aircraft around, from the dongle at
// 2 MS/s (two samples per 0.5 us chip).
//
// AdsbDemod finds the 8 us preamble in the magnitude, slices the 56 or 112
// pulse-position bits, checks the CRC-24 and fixes one wrong bit in an
// extended squitter (DF17/18). AdsbTracker decodes the messages into a
// table: identity (call sign), altitude, position (CPR, global from an
// even/odd pair, local from a reference), ground speed, track, vertical
// rate, and the distance and bearing from the receiver when its position
// is set.

#include <stdint.h>
#include <vector>

namespace sp {

struct AdsbMessage {
    uint8_t  data[14];
    int      bits = 112;        // 56 or 112
    float    rssiDb = -100.0f;  // preamble pulse level, dBFS
    bool     corrected = false; // one bit was fixed
    uint32_t parity = 0;        // CRC remainder XOR the parity field (DF4/5/20/21: the address)
};

class AdsbDemod {
public:
    AdsbDemod();
    // Unsigned 8-bit IQ at 2 MS/s
    void process(const uint8_t* iq, int pairs, std::vector<AdsbMessage>& out);
    void reset(){ mag_.clear(); }

    uint32_t preambles = 0, good = 0, fixed = 0;

private:
    std::vector<uint16_t> mag_;
};

struct Aircraft {
    uint32_t icao = 0;
    char     flight[9] = "";
    bool     haveAlt = false;
    int      altFt = 0;
    bool     haveVel = false;
    float    speedKt = 0.0f;
    float    trackDeg = 0.0f;
    bool     haveVr = false;
    int      vrFpm = 0;
    bool     havePos = false;
    double   lat = 0.0, lon = 0.0;
    uint32_t posMs = 0;
    bool     haveDist = false;
    float    distNm = 0.0f;
    float    bearingDeg = 0.0f;
    uint32_t firstMs = 0, lastMs = 0;
    uint32_t messages = 0;
    float    rssiDb = -100.0f;
    // CPR halves waiting for their pair
    uint32_t cprLat[2] = {0, 0}, cprLon[2] = {0, 0}, cprMs[2] = {0, 0};
    bool     cprHave[2] = {false, false};
};

class AdsbTracker {
public:
    void setReceiver(double lat, double lon, bool valid);
    // Returns true when the message was used
    bool handle(const AdsbMessage& m, uint32_t nowMs);
    void expire(uint32_t nowMs, uint32_t maxAgeMs = 60000);
    const std::vector<Aircraft>& aircraft() const { return ac_; }
    // Sorted for display: nearest first when distances are known, else
    // the most recently heard
    std::vector<Aircraft> sorted() const;
    void clear(){ ac_.clear(); }
    uint32_t messages = 0;

private:
    Aircraft* find(uint32_t icao, bool create, uint32_t nowMs);
    void position(Aircraft& a, const uint8_t* me, uint32_t nowMs, bool gnss);
    void distance(Aircraft& a) const;

    std::vector<Aircraft> ac_;
    bool   rxValid_ = false;
    double rxLat_ = 0.0, rxLon_ = 0.0;
};

// ---- helpers, public for the tests

// CRC-24 remainder of the first bits - 24 bits (generator 0xFFF409)
uint32_t modesCrc(const uint8_t* msg, int bits);
// The last 24 bits
uint32_t modesParity(const uint8_t* msg, int bits);
// Hex string (28 or 14 digits, optional '*' and ';') to bytes
bool parseModesHex(const char* hex, AdsbMessage& m);
int  altitudeAc12(int ac12, bool* ok);
int  altitudeAc13(int ac13, bool* ok);
int  cprNL(double lat);
bool cprGlobal(uint32_t latE, uint32_t lonE, uint32_t latO, uint32_t lonO, bool oddLatest,
               double* lat, double* lon);
bool cprLocal(uint32_t latC, uint32_t lonC, bool odd, double refLat, double refLon,
              double* lat, double* lon);
// Great-circle distance (nautical miles) and initial bearing (degrees)
void rangeBearing(double lat0, double lon0, double lat1, double lon1, float* nm, float* deg);

}  // namespace sp
