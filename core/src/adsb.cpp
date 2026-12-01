#include "adsb.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace sp {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr uint32_t kPoly = 0xFFF409;

// 0..1 magnitude of an IQ pair, times 360 (fits 16 bits with headroom)
struct MagTable {
    uint16_t v[256 * 256];
    MagTable(){
        for (int i = 0; i < 256; i++){
            for (int q = 0; q < 256; q++){
                const double a = i - 127.5, b = q - 127.5;
                v[i * 256 + q] = static_cast<uint16_t>(sqrt(a * a + b * b) * 360.0 + 0.5);
            }
        }
    }
};

const MagTable& magTable(){
    static const MagTable t;
    return t;
}

// Syndromes of a single wrong bit in a 112-bit message
struct FixTable {
    uint32_t syn[112];
    FixTable(){
        for (int i = 0; i < 112; i++){
            uint8_t m[14] = {0};
            m[i >> 3] = static_cast<uint8_t>(0x80 >> (i & 7));
            syn[i] = modesCrc(m, 112) ^ modesParity(m, 112);
        }
    }
};

const FixTable& fixTable(){
    static const FixTable t;
    return t;
}

int fixOneBit(uint32_t syndrome){
    const FixTable& t = fixTable();
    for (int i = 5; i < 112; i++){   // never "fix" the downlink format
        if (t.syn[i] == syndrome) return i;
    }
    return -1;
}

const char kCharset[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######";

double cprMod(double a, double b){
    return a - b * floor(a / b);
}

}  // namespace

// ---------------------------------------------------------------- CRC

uint32_t modesCrc(const uint8_t* msg, int bits){
    uint32_t rem = 0;
    for (int i = 0; i < bits - 24; i++){
        const uint32_t b = (msg[i >> 3] >> (7 - (i & 7))) & 1u;
        const uint32_t top = (rem >> 23) & 1u;
        rem = (rem << 1) & 0xFFFFFFu;
        if (top ^ b) rem ^= kPoly;
    }
    return rem;
}

uint32_t modesParity(const uint8_t* msg, int bits){
    const int n = bits / 8;
    return (static_cast<uint32_t>(msg[n - 3]) << 16) | (static_cast<uint32_t>(msg[n - 2]) << 8) | msg[n - 1];
}

bool parseModesHex(const char* hex, AdsbMessage& m){
    memset(m.data, 0, sizeof(m.data));
    int nib = 0;
    for (const char* p = hex; *p; p++){
        int v;
        if (*p >= '0' && *p <= '9') v = *p - '0';
        else if (*p >= 'a' && *p <= 'f') v = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') v = *p - 'A' + 10;
        else if (*p == '*' || *p == ';' || *p == ' ') continue;
        else return false;
        if (nib >= 28) return false;
        m.data[nib / 2] |= static_cast<uint8_t>(nib % 2 == 0 ? v << 4 : v);
        nib++;
    }
    if (nib != 28 && nib != 14) return false;
    m.bits = nib * 4;
    m.parity = modesCrc(m.data, m.bits) ^ modesParity(m.data, m.bits);
    return true;
}

// ---------------------------------------------------------------- altitude

int altitudeAc12(int ac12, bool* ok){
    if (ac12 & 0x10){
        const int n = ((ac12 & 0xFE0) >> 1) | (ac12 & 0x00F);
        *ok = true;
        return n * 25 - 1000;
    }
    *ok = false;   // Gillham code (100 ft steps): rare today, not decoded
    return 0;
}

int altitudeAc13(int ac13, bool* ok){
    if (!(ac13 & 0x40) && (ac13 & 0x10)){
        const int n = ((ac13 & 0x1F80) >> 2) | ((ac13 & 0x0020) >> 1) | (ac13 & 0x000F);
        *ok = true;
        return n * 25 - 1000;
    }
    *ok = false;
    return 0;
}

// ---------------------------------------------------------------- CPR

int cprNL(double lat){
    lat = fabs(lat);
    if (lat < 1e-9) return 59;
    if (lat > 87.0) return 1;
    const double a = 1.0 - cos(kPi / 30.0);
    const double c = cos(kPi / 180.0 * lat);
    const double x = 1.0 - a / (c * c);
    if (x <= -1.0) return 2;
    return static_cast<int>(floor(2.0 * kPi / acos(x)));
}

bool cprGlobal(uint32_t latE, uint32_t lonE, uint32_t latO, uint32_t lonO, bool oddLatest,
               double* lat, double* lon){
    const double kScale = 131072.0;
    const double le = latE / kScale, lo = latO / kScale;
    const double ge = lonE / kScale, go = lonO / kScale;
    const double j = floor(59.0 * le - 60.0 * lo + 0.5);
    double latEven = 360.0 / 60.0 * (cprMod(j, 60.0) + le);
    double latOdd = 360.0 / 59.0 * (cprMod(j, 59.0) + lo);
    if (latEven >= 270.0) latEven -= 360.0;
    if (latOdd >= 270.0) latOdd -= 360.0;
    if (cprNL(latEven) != cprNL(latOdd)) return false;
    const double la = oddLatest ? latOdd : latEven;
    const int nl = cprNL(la);
    const int ni = oddLatest ? (nl - 1 > 1 ? nl - 1 : 1) : (nl > 1 ? nl : 1);
    const double m = floor(ge * (nl - 1) - go * nl + 0.5);
    double lo2 = 360.0 / ni * (cprMod(m, ni) + (oddLatest ? go : ge));
    if (lo2 >= 180.0) lo2 -= 360.0;
    *lat = la;
    *lon = lo2;
    return true;
}

bool cprLocal(uint32_t latC, uint32_t lonC, bool odd, double refLat, double refLon,
              double* lat, double* lon){
    const double kScale = 131072.0;
    const double lc = latC / kScale, gc = lonC / kScale;
    const double dLat = 360.0 / (odd ? 59.0 : 60.0);
    const double j = floor(refLat / dLat) + floor(0.5 + cprMod(refLat, dLat) / dLat - lc);
    const double la = dLat * (j + lc);
    const int nl = cprNL(la) - (odd ? 1 : 0);
    const double dLon = 360.0 / (nl > 1 ? nl : 1);
    const double m = floor(refLon / dLon) + floor(0.5 + cprMod(refLon, dLon) / dLon - gc);
    double lo = dLon * (m + gc);
    if (lo >= 180.0) lo -= 360.0;
    if (fabs(la) > 90.0) return false;
    *lat = la;
    *lon = lo;
    return true;
}

void rangeBearing(double lat0, double lon0, double lat1, double lon1, float* nm, float* deg){
    const double r = kPi / 180.0;
    const double p0 = lat0 * r, p1 = lat1 * r, dl = (lon1 - lon0) * r;
    const double a = sin((p1 - p0) / 2) * sin((p1 - p0) / 2) + cos(p0) * cos(p1) * sin(dl / 2) * sin(dl / 2);
    *nm = static_cast<float>(2.0 * 3440.065 * atan2(sqrt(a), sqrt(1.0 - a)));
    double b = atan2(sin(dl) * cos(p1), cos(p0) * sin(p1) - sin(p0) * cos(p1) * cos(dl)) / r;
    if (b < 0.0) b += 360.0;
    *deg = static_cast<float>(b);
}

// ---------------------------------------------------------------- demodulator

AdsbDemod::AdsbDemod(){
    magTable();
    fixTable();
}

void AdsbDemod::process(const uint8_t* iq, int pairs, std::vector<AdsbMessage>& out){
    const MagTable& mt = magTable();
    const size_t old = mag_.size();
    mag_.resize(old + pairs);
    for (int i = 0; i < pairs; i++) mag_[old + i] = mt.v[iq[2 * i] * 256 + iq[2 * i + 1]];
    const int n = static_cast<int>(mag_.size());
    const int span = 16 + 2 * 112;
    int j = 0;
    for (; j + span <= n; j++){
        const uint16_t* m = &mag_[j];
        // Pulses at 0, 1, 3.5 and 4.5 us: samples 0, 2, 7, 9
        if (!(m[0] > m[1] && m[1] < m[2] && m[2] > m[3] && m[3] < m[0] && m[4] < m[0] && m[5] < m[0]
              && m[6] < m[0] && m[7] > m[8] && m[8] < m[9] && m[9] > m[6])){
            continue;
        }
        const int high = (m[0] + m[2] + m[7] + m[9]) / 6;
        if (m[4] >= high || m[5] >= high) continue;
        if (m[11] >= high || m[12] >= high || m[13] >= high || m[14] >= high) continue;
        preambles++;

        AdsbMessage msg;
        memset(msg.data, 0, sizeof(msg.data));
        int prev = 0;
        for (int i = 0; i < 112; i++){
            const int a = m[16 + 2 * i], b = m[17 + 2 * i];
            const int bit = a > b ? 1 : (a < b ? 0 : prev);
            prev = bit;
            if (bit) msg.data[i >> 3] |= static_cast<uint8_t>(0x80 >> (i & 7));
        }
        const int df = msg.data[0] >> 3;
        if (df != 4 && df != 5 && df != 11 && df != 17 && df != 18 && df != 20 && df != 21) continue;
        msg.bits = df >= 16 ? 112 : 56;
        uint32_t syn = modesCrc(msg.data, msg.bits) ^ modesParity(msg.data, msg.bits);
        bool ok = false;
        if (df == 17 || df == 18){
            if (syn == 0){
                ok = true;
            } else {
                const int b = fixOneBit(syn);
                if (b >= 0){
                    msg.data[b >> 3] ^= static_cast<uint8_t>(0x80 >> (b & 7));
                    syn = 0;
                    ok = true;
                    msg.corrected = true;
                    fixed++;
                }
            }
        } else if (df == 11){
            ok = (syn & ~0x7Fu) == 0;   // the interrogator code, 0 for squitters
        } else {
            ok = true;   // address parity: the tracker accepts known aircraft only
        }
        if (!ok) continue;
        msg.parity = syn;
        const double lvl = (m[0] + m[2] + m[7] + m[9]) / 4.0 / (360.0 * 128.0);
        msg.rssiDb = static_cast<float>(20.0 * log10(lvl > 1e-6 ? lvl : 1e-6));
        out.push_back(msg);
        good++;
        j += 16 + 2 * msg.bits - 1;
    }
    mag_.erase(mag_.begin(), mag_.begin() + j);
}

// ---------------------------------------------------------------- tracker

void AdsbTracker::setReceiver(double lat, double lon, bool valid){
    rxLat_ = lat;
    rxLon_ = lon;
    rxValid_ = valid;
    for (Aircraft& a : ac_) distance(a);
}

Aircraft* AdsbTracker::find(uint32_t icao, bool create, uint32_t nowMs){
    for (Aircraft& a : ac_){
        if (a.icao == icao) return &a;
    }
    if (!create || ac_.size() >= 128) return nullptr;
    Aircraft a;
    a.icao = icao;
    a.firstMs = nowMs;
    ac_.push_back(a);
    return &ac_.back();
}

void AdsbTracker::distance(Aircraft& a) const {
    a.haveDist = rxValid_ && a.havePos;
    if (a.haveDist) rangeBearing(rxLat_, rxLon_, a.lat, a.lon, &a.distNm, &a.bearingDeg);
}

void AdsbTracker::position(Aircraft& a, const uint8_t* me, uint32_t nowMs, bool gnss){
    const int ac12 = (me[1] << 4) | (me[2] >> 4);
    if (ac12){
        if (gnss){
            a.altFt = static_cast<int>(ac12 * 3.28084);   // GNSS height, metres
            a.haveAlt = true;
        } else {
            bool ok;
            const int alt = altitudeAc12(ac12, &ok);
            if (ok){
                a.altFt = alt;
                a.haveAlt = true;
            }
        }
    }
    const int odd = (me[2] >> 2) & 1;
    const uint32_t latC = (static_cast<uint32_t>(me[2] & 0x03) << 15) | (static_cast<uint32_t>(me[3]) << 7) | (me[4] >> 1);
    const uint32_t lonC = (static_cast<uint32_t>(me[4] & 0x01) << 16) | (static_cast<uint32_t>(me[5]) << 8) | me[6];
    a.cprLat[odd] = latC;
    a.cprLon[odd] = lonC;
    a.cprMs[odd] = nowMs;
    a.cprHave[odd] = true;

    double lat = 0.0, lon = 0.0;
    bool got = false;
    if (a.cprHave[0] && a.cprHave[1]){
        const uint32_t dt = a.cprMs[odd] - a.cprMs[1 - odd];
        if (dt <= 10000){
            got = cprGlobal(a.cprLat[0], a.cprLon[0], a.cprLat[1], a.cprLon[1], odd != 0, &lat, &lon);
        }
    }
    if (!got && a.havePos && nowMs - a.posMs < 60000){
        got = cprLocal(latC, lonC, odd != 0, a.lat, a.lon, &lat, &lon);
    }
    if (!got && !a.havePos && rxValid_){
        got = cprLocal(latC, lonC, odd != 0, rxLat_, rxLon_, &lat, &lon);
    }
    if (!got) return;
    if (a.havePos && nowMs - a.posMs < 30000){
        // A jump of more than ~100 NM in a few seconds is a bad decode
        float nm, deg;
        rangeBearing(a.lat, a.lon, lat, lon, &nm, &deg);
        if (nm > 100.0f) return;
    }
    a.lat = lat;
    a.lon = lon;
    a.havePos = true;
    a.posMs = nowMs;
    distance(a);
}

bool AdsbTracker::handle(const AdsbMessage& m, uint32_t nowMs){
    const uint8_t* d = m.data;
    const int df = d[0] >> 3;
    Aircraft* a = nullptr;
    if (df == 17 || df == 18){
        if (df == 18 && (d[0] & 7) != 0) return false;   // CF 0 only: ICAO address
        const uint32_t icao = (static_cast<uint32_t>(d[1]) << 16) | (static_cast<uint32_t>(d[2]) << 8) | d[3];
        a = find(icao, true, nowMs);
        if (!a) return false;
        const uint8_t* me = d + 4;
        const int tc = me[0] >> 3;
        if (tc >= 1 && tc <= 4){
            const uint64_t v = (static_cast<uint64_t>(me[1]) << 40) | (static_cast<uint64_t>(me[2]) << 32)
                               | (static_cast<uint64_t>(me[3]) << 24) | (static_cast<uint64_t>(me[4]) << 16)
                               | (static_cast<uint64_t>(me[5]) << 8) | me[6];
            int n = 0;
            for (int i = 0; i < 8; i++){
                const char c = kCharset[(v >> (42 - 6 * i)) & 0x3F];
                a->flight[n++] = c == '#' ? ' ' : c;
            }
            while (n > 0 && a->flight[n - 1] == ' ') n--;
            a->flight[n] = 0;
        } else if (tc >= 9 && tc <= 18){
            position(*a, me, nowMs, false);
        } else if (tc >= 20 && tc <= 22){
            position(*a, me, nowMs, true);
        } else if (tc == 19){
            const int st = me[0] & 7;
            if (st == 1 || st == 2){
                const int k = st == 2 ? 4 : 1;
                const int vew = ((me[1] & 3) << 8) | me[2];
                const int vns = ((me[3] & 0x7F) << 3) | (me[4] >> 5);
                if (vew && vns){
                    const float vx = static_cast<float>(((me[1] >> 2) & 1) ? -(vew - 1) : (vew - 1)) * k;
                    const float vy = static_cast<float>(((me[3] >> 7) & 1) ? -(vns - 1) : (vns - 1)) * k;
                    a->speedKt = sqrtf(vx * vx + vy * vy);
                    float t = atan2f(vx, vy) * 57.2957795f;
                    if (t < 0.0f) t += 360.0f;
                    a->trackDeg = t;
                    a->haveVel = true;
                }
            } else if (st == 3 || st == 4){
                if ((me[1] >> 2) & 1){
                    a->trackDeg = (((me[1] & 3) << 8) | me[2]) * 360.0f / 1024.0f;
                }
                const int as = ((me[3] & 0x7F) << 3) | (me[4] >> 5);
                if (as){
                    a->speedKt = static_cast<float>((as - 1) * (st == 4 ? 4 : 1));
                    a->haveVel = true;
                }
            }
            if (st >= 1 && st <= 4){
                const int vr = ((me[4] & 7) << 6) | (me[5] >> 2);
                if (vr){
                    a->vrFpm = (((me[4] >> 3) & 1) ? -(vr - 1) : (vr - 1)) * 64;
                    a->haveVr = true;
                }
            }
        }
    } else if (df == 11){
        const uint32_t icao = (static_cast<uint32_t>(d[1]) << 16) | (static_cast<uint32_t>(d[2]) << 8) | d[3];
        a = find(icao, true, nowMs);
    } else if (df == 4 || df == 20){
        a = find(m.parity, false, nowMs);
        if (a){
            bool ok;
            const int alt = altitudeAc13(((d[2] & 0x1F) << 8) | d[3], &ok);
            if (ok){
                a->altFt = alt;
                a->haveAlt = true;
            }
        }
    } else if (df == 5 || df == 21){
        a = find(m.parity, false, nowMs);
    }
    if (!a) return false;
    a->lastMs = nowMs;
    a->messages++;
    a->rssiDb = a->rssiDb < -99.0f ? m.rssiDb : 0.8f * a->rssiDb + 0.2f * m.rssiDb;
    messages++;
    return true;
}

void AdsbTracker::expire(uint32_t nowMs, uint32_t maxAgeMs){
    for (size_t i = 0; i < ac_.size();){
        if (nowMs - ac_[i].lastMs > maxAgeMs) ac_.erase(ac_.begin() + i);
        else i++;
    }
}

std::vector<Aircraft> AdsbTracker::sorted() const {
    std::vector<Aircraft> v = ac_;
    for (size_t i = 0; i < v.size(); i++){
        for (size_t j = i + 1; j < v.size(); j++){
            const Aircraft& a = v[i];
            const Aircraft& b = v[j];
            bool swap;
            if (a.haveDist != b.haveDist) swap = b.haveDist;
            else if (a.haveDist) swap = b.distNm < a.distNm;
            else swap = b.lastMs > a.lastMs;
            if (swap){
                const Aircraft t = v[i];
                v[i] = v[j];
                v[j] = t;
            }
        }
    }
    return v;
}

}  // namespace sp
