#include "ui.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bands.h"
#include "mechfont.h"

namespace sp {

namespace {

// Text styles: cap height, stroke, spacing (pixels)
const TextStyle kBandT = {9.0f, 1.9f, 1.5f};
const TextStyle kFreq  = {20.0f, 3.1f, 2.0f};
const TextStyle kBig   = {14.0f, 2.5f, 2.0f};
const TextStyle kMid   = {10.0f, 1.9f, 1.5f};
const TextStyle kVal   = {9.0f, 1.5f, 1.3f};
const TextStyle kSmall = {8.0f, 1.3f, 1.2f};
// The small sizes: cap 7 with a 1 px stroke puts every grid line of the
// font on a whole pixel, so 8, 6 and B stay open (cap 6 closed them up)
const TextStyle kLab   = {7.0f, 1.15f, 1.1f};
const TextStyle kTiny  = {7.0f, 1.0f, 1.0f};

constexpr int W = kScreenW;
constexpr int H = kScreenH;

// The radio screen's rows
constexpr int kFreqBase = 49;
constexpr int kInfoBase = 64;
constexpr int kSpecTop = 67, kSpecBot = 101;            // band scope
constexpr int kWfTop = 102;                              // waterfall: kWaterfallRows rows
constexpr int kTileTop = 147, kTileBot = 169;

Vec V(float x, float y){ return {x, y}; }

void text(Canvas& cv, const char* s, float x, float y, const TextStyle& st, Color c, Align a = Align::Left){
    if (!s || !*s) return;
    cv.begin(c);
    drawText(cv, s, x, y, st, a);
    cv.end();
}

float tw(const char* s, const TextStyle& st){
    return textWidth(s, st);
}

// Upper case, glyphs the font lacks as spaces, cut to fit maxW
void fitText(const char* src, const TextStyle& st, float maxW, char* out, int n){
    int i = 0;
    for (; src && src[i] && i < n - 1; i++){
        char c = static_cast<char>(toupper(static_cast<unsigned char>(src[i])));
        out[i] = hasGlyph(c) ? c : ' ';
    }
    out[i] = 0;
    int len = i;
    while (len > 0 && tw(out, st) > maxW) out[--len] = 0;
    while (len > 0 && out[len - 1] == ' ') out[--len] = 0;
}

void fill(Canvas& cv, int x0, int y0, int x1, int y1, Color c){
    Color* px = cv.pixels();
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    for (int y = y0; y < y1; y++){
        for (int x = x0; x < x1; x++) px[y * W + x] = c;
    }
}

void tint(Canvas& cv, int x0, int y0, int x1, int y1, Color c, int alpha){
    Color* px = cv.pixels();
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    for (int y = y0; y < y1; y++){
        for (int x = x0; x < x1; x++) px[y * W + x] = blend(px[y * W + x], c, alpha);
    }
}

// Panel with its top-left and bottom-right corners cut at 45 degrees, an
// accent tick on the top edge and a block in the bottom-right chamfer
void panel(Canvas& cv, float x0, float y0, float x1, float y1, float cut, Color accent, Color outline = pal::dim){
    const Vec p[6] = {V(x0 + cut, y0), V(x1, y0), V(x1, y1 - cut), V(x1 - cut, y1), V(x0, y1), V(x0, y0 + cut)};
    cv.begin(pal::face);
    cv.poly(p, 6);
    cv.end();
    const float h = 0.5f;
    const Vec o[7] = {V(x0 + cut, y0 + h), V(x1 - h, y0 + h), V(x1 - h, y1 - cut), V(x1 - cut, y1 - h),
                      V(x0 + h, y1 - h), V(x0 + h, y0 + cut), V(x0 + cut, y0 + h)};
    cv.begin(outline);
    cv.stroke(o, 7, 1.0f);
    cv.end();
    cv.begin(accent);
    cv.rect(x0 + cut + 2.0f, y0, 12.0f, 2.0f);
    const Vec b[3] = {V(x1, y1 - cut + 2.5f), V(x1, y1), V(x1 - cut + 2.5f, y1)};
    cv.poly(b, 3);
    cv.end();
}

void bracket(Canvas& cv, float x, float y, float dx, float dy, float len, float w){
    const Vec p[3] = {V(x + dx * len, y), V(x, y), V(x, y + dy * len)};
    cv.stroke(p, 3, w);
}

// Three slanted speed dashes, 12 px long
void dashes(Canvas& cv, float x, float y){
    for (int i = 0; i < 3; i++){
        const float ox = x + 4.0f * i;
        const Vec p[4] = {V(ox, y + 1.0f), V(ox + 2.0f, y - 1.0f), V(ox + 3.5f, y - 1.0f), V(ox + 1.5f, y + 1.0f)};
        cv.poly(p, 4);
    }
}

void rule(Canvas& cv, float x0, float x1, float y, Color accent){
    cv.begin(pal::dim);
    cv.line(V(x0 + 15.0f, y), V(x1, y), 1.0f);
    cv.end();
    cv.begin(accent);
    dashes(cv, x0, y);
    cv.end();
}

// A bar of n slanted segments, frac of them lit
void segBar(Canvas& cv, float x0, float x1, float y, float h, int n, float frac, Color c, Color hot = pal::yellow,
            int hotFrom = 1000){
    const float gap = 1.5f, slant = 0.5f * h;
    const float pitch = (x1 - x0 - slant + gap) / n;
    int lit = frac <= 0.0f ? 0 : static_cast<int>(frac * n + 0.5f);
    if (lit > n) lit = n;
    if (frac > 0.0f && lit == 0) lit = 1;
    for (int i = 0; i < n; i++){
        const float sx = x0 + i * pitch;
        cv.begin(i < lit ? (i >= hotFrom ? hot : c) : pal::dim);
        const Vec p[4] = {V(sx + slant, y), V(sx + slant + pitch - gap, y), V(sx + pitch - gap, y + h), V(sx, y + h)};
        cv.poly(p, 4);
        cv.end();
    }
}

void batteryIcon(Canvas& cv, float x, float base, int level, bool charging){
    const float w = 18.0f, h = 9.0f, y0 = base - h;
    cv.begin(pal::mid);
    const Vec o[6] = {V(x + 3.0f, y0 + 0.5f), V(x + w - 0.5f, y0 + 0.5f), V(x + w - 0.5f, base - 0.5f),
                      V(x + 0.5f, base - 0.5f), V(x + 0.5f, y0 + 3.0f), V(x + 3.0f, y0 + 0.5f)};
    cv.stroke(o, 6, 1.0f);
    cv.rect(x + w, y0 + 2.5f, 2.0f, h - 5.0f);
    cv.end();
    segBar(cv, x + 2.5f, x + w - 2.5f, y0 + 2.5f, h - 5.0f, 4, level / 100.0f, level <= 15 ? pal::warn : pal::yellow);
    if (charging){
        const float bx = x - 5.0f;
        cv.begin(pal::yellow);
        const Vec b1[3] = {V(bx + 1.5f, y0), V(bx - 2.0f, y0 + 5.0f), V(bx + 0.5f, y0 + 5.0f)};
        const Vec b2[3] = {V(bx - 0.5f, y0 + 4.0f), V(bx + 2.0f, y0 + 4.0f), V(bx - 1.5f, base)};
        cv.poly(b1, 3);
        cv.poly(b2, 3);
        cv.end();
    }
}

// Hazard stripes (45 degrees) inside a box, clipped to it
void hazard(Canvas& cv, float x0, float y0, float x1, float y1, Color c){
    const float h = y1 - y0;
    const Vec lo = V(x0, y0), hi = V(x1, y1);
    cv.begin(c);
    for (float x = x0 - h; x < x1 + h; x += 7.0f){
        const Vec p[2] = {V(x, y1 + 2.0f), V(x + h + 4.0f, y0 - 2.0f)};
        cv.stroke(p, 2, 3.0f, &lo, &hi);
    }
    cv.end();
}

// A small tag: filled box with dark text (yellow) or a warning
float tag(Canvas& cv, const char* s, float xRight, float base, Color c){
    const float w = tw(s, kTiny) + 6.0f;
    const float x0 = xRight - w, y0 = base - 8.0f;
    const Vec p[5] = {V(x0 + 2.0f, y0), V(xRight, y0), V(xRight, base - 2.0f), V(xRight - 2.0f, base), V(x0, base)};
    cv.begin(c);
    cv.poly(p, 5);
    cv.end();
    text(cv, s, x0 + 3.0f, base - 1.5f, kTiny, pal::bezel);
    return w;
}

// ---------------------------------------------------------------- header

void header(Canvas& cv, const AppState& st, const char* title, bool blink){
    const float y0 = 2.0f, y1 = 19.0f, h = y1 - y0, x1 = 76.0f;
    cv.begin(pal::yellow);
    const Vec p[4] = {V(0.0f, y0), V(x1, y0), V(x1 + h, y1), V(0.0f, y1)};
    cv.poly(p, 4);
    cv.end();
    const float base = y0 + 0.5f * (h - kBandT.cap) + kBandT.cap;
    cv.begin(pal::bezel);
    drawText(cv, "SP-01", 7.0f, base, kBandT);
    const float textEnd = 7.0f + tw("SP-01", kBandT);
    for (int i = 0; i < 8; i++){
        const float in0 = 5.0f + 6.5f * i, in1 = in0 + 3.2f;
        const float xt0 = x1 - in0, xt1 = x1 - in1;
        if (xt1 < textEnd + 5.0f) break;
        const Vec s[4] = {V(xt1, y0), V(xt0, y0), V(xt0 + h, y1), V(xt1 + h, y1)};
        cv.poly(s, 4);
    }
    cv.end();
    text(cv, title, x1 + h + 7.0f, base, kBandT, pal::yellow);

    // From the right: clock, battery, recording, bias tee, mute
    float x = W - 4.0f;
    if (st.sys.clock[0]){
        text(cv, st.sys.clock, x, base, kMid, pal::text, Align::Right);
        x -= tw(st.sys.clock, kMid) + 7.0f;
    }
    if (st.sys.battery >= 0){
        char b[8];
        snprintf(b, sizeof(b), "%d%%", st.sys.battery);
        text(cv, b, x, base - 1.0f, kLab, st.sys.battery <= 15 ? pal::warn : pal::grey, Align::Right);
        x -= tw(b, kLab) + 4.0f + 20.0f;
        batteryIcon(cv, x, base - 1.0f, st.sys.battery, st.sys.charging);
        x -= (st.sys.charging ? 7.0f : 0.0f) + 7.0f;
    }
    if (st.rec.active){
        char r[16];
        snprintf(r, sizeof(r), "REC %u:%02u", st.rec.seconds / 60, st.rec.seconds % 60);
        text(cv, r, x, base - 1.0f, kLab, pal::warn, Align::Right);
        x -= tw(r, kLab) + 4.0f;
        if (blink){
            cv.begin(pal::warn);
            cv.disc(V(x - 3.0f, base - 4.0f), 3.0f);
            cv.end();
        }
        x -= 10.0f;
    }
    if (st.bias){
        x -= tag(cv, "BIAS", x, base, pal::warn) + 4.0f;
    }
    if (st.mute){
        x -= tag(cv, "MUTE", x, base, pal::grey) + 4.0f;
    }
    rule(cv, 4.0f, W - 4.0f, 23.5f, pal::yellow);
}

// ---------------------------------------------------------------- tiles

void tileRow(Canvas& cv, const char* const* labels, const char* const* values, int focus, unsigned warnMask){
    for (int i = 0; i < kTileCount; i++){
        const float x0 = 2.0f + i * 53.0f, x1 = x0 + 50.0f;
        const bool f = i == focus;
        panel(cv, x0, kTileTop, x1, kTileBot, 4.0f, f ? pal::yellow : pal::dim, f ? pal::yellow : pal::dim);
        text(cv, labels[i], x0 + 6.0f, kTileTop + 9.0f, kTiny, f ? pal::yellow : pal::mid);
        char v[16];
        fitText(values[i], kVal, 42.0f, v, sizeof(v));
        text(cv, v, x0 + 6.0f, kTileTop + 20.0f, kVal, (warnMask >> i) & 1 ? pal::warn : pal::text);
    }
}

void gainText(const AppState& st, char* out, int n){
    if (st.s.gain < 0) snprintf(out, n, "AUTO");
    else snprintf(out, n, "%d.%d", st.s.gain / 10, st.s.gain % 10);
}

void bwText(int bw, char* out, int n){
    formatStep(bw, out, n);
}

// ---------------------------------------------------------------- band scope

Color fillColor(){
    return rgb(56, 46, 6);
}

// Nice grid step for a span (Hz) with about 4-6 lines
double gridStep(double span){
    static const double kSteps[] = {1e3, 2e3, 5e3, 1e4, 2e4, 2.5e4, 5e4, 1e5, 2e5, 2.5e5, 5e5, 1e6};
    for (double s : kSteps){
        if (span / s <= 6.0) return s;
    }
    return 1e6;
}

void filterEdges(const AppState& st, double* a, double* b){
    const Mode m = st.scan.active ? st.scan.mode : st.s.mode;
    int bw = st.scan.active ? st.scan.bw : st.s.bw[static_cast<int>(m)];
    if (bw <= 0) bw = defaultBandwidth(m);
    const double f = static_cast<double>(st.s.freq);
    if (m == Mode::USB){
        *a = f + 300.0;
        *b = f + 300.0 + bw;
    } else if (m == Mode::LSB){
        *a = f - 300.0 - bw;
        *b = f - 300.0;
    } else {
        *a = f - 0.5 * bw;
        *b = f + 0.5 * bw;
    }
}

// The spectrum (y0..y1) and the waterfall below it (wy0, rows), over the
// app's window; the VFO's filter band and marker when vfo is set
void scope(Canvas& cv, const AppState& st, const Waterfall& wf, int y0, int y1, int wy0, int rows, bool vfo){
    fill(cv, 0, y0, W, y1 + 1, pal::bezel);
    const double lo = st.winLo, hi = st.winHi, span = hi - lo;
    const float floorDb = st.haveSpec ? st.spec.floorDb : -60.0f;
    const float bot = floorDb - 6.0f, top = floorDb + 50.0f;
    const float hpx = static_cast<float>(y1 - y0);
    // Level grid every 10 dB
    for (int d = 10; d <= 40; d += 10){
        const int y = static_cast<int>(y1 - (floorDb + d - bot) / (top - bot) * hpx);
        Color* px = cv.pixels() + y * W;
        for (int x = 0; x < W; x += 3) px[x] = pal::dim;
    }
    // Frequency grid and labels
    if (span > 0.0){
        const double g = gridStep(span);
        for (double f = ceil(lo / g) * g; f < hi; f += g){
            const int x = static_cast<int>((f - lo) / span * W);
            for (int y = y0; y <= y1; y += 2) cv.pixels()[y * W + x] = pal::dim;
            char l[16];
            if (g >= 1e5) snprintf(l, sizeof(l), "%.1f", f / 1e6);
            else if (g >= 1e4) snprintf(l, sizeof(l), "%.2f", f / 1e6);
            else snprintf(l, sizeof(l), "%.3f", f / 1e6);
            const float lw = tw(l, kTiny);
            if (x + 2 + lw < W - 2) text(cv, l, x + 2.0f, y0 + 6.0f, kTiny, pal::mid);
        }
    }
    if (st.haveSpec){
        // Fill under the trace, then the trace
        Vec pts[W];
        int np = 0;
        for (int x = 0; x < W; x++){
            const float v = st.cols[x];
            if (v <= -199.0f){
                if (np > 1){
                    cv.begin(pal::yellow);
                    cv.stroke(pts, np, 1.1f);
                    cv.end();
                }
                np = 0;
                continue;
            }
            float y = y1 - (v - bot) / (top - bot) * hpx;
            if (y < y0) y = static_cast<float>(y0);
            if (y > y1) y = static_cast<float>(y1);
            for (int yy = static_cast<int>(y) + 1; yy <= y1; yy++) cv.pixels()[yy * W + x] = fillColor();
            pts[np++] = V(x + 0.5f, y);
        }
        if (np > 1){
            cv.begin(pal::yellow);
            cv.stroke(pts, np, 1.1f);
            cv.end();
        }
    }
    // Waterfall
    Color* px = cv.pixels();
    for (int r = 0; r < rows; r++){
        const uint8_t* row = wf.row(r);
        Color* d = px + (wy0 + r) * W;
        if (!row){
            for (int x = 0; x < W; x++) d[x] = pal::bezel;
        } else {
            for (int x = 0; x < W; x++) d[x] = waterfallColor(row[x]);
        }
    }
    if (vfo && span > 0.0){
        double a, b;
        filterEdges(st, &a, &b);
        int xa = static_cast<int>(floor((a - lo) / span * W));
        int xb = static_cast<int>(ceil((b - lo) / span * W));
        if (xb <= xa) xb = xa + 1;
        tint(cv, xa, y0, xb, wy0 + rows, pal::text, 38);
        const float xf = static_cast<float>((st.s.freq - lo) / span * W);
        if (xf >= 0.0f && xf < W){
            cv.begin(pal::text, 200);
            cv.line(V(xf, static_cast<float>(y0)), V(xf, static_cast<float>(y1)), 1.0f);
            cv.end();
            cv.begin(pal::yellow);
            const Vec t[3] = {V(xf - 4.0f, static_cast<float>(y0)), V(xf + 4.0f, static_cast<float>(y0)),
                              V(xf, y0 + 5.0f)};
            cv.poly(t, 3);
            cv.end();
        }
        // The squelch level, when on
        if (st.s.squelch > 0 && st.haveSpec){
            const int y = static_cast<int>(y1 - (floorDb + st.s.squelch - bot) / (top - bot) * hpx);
            if (y > y0 && y < y1){
                for (int x = 0; x < W; x++){
                    if ((x / 4) % 2 == 0) px[y * W + x] = pal::warn;
                }
            }
        }
    }
}

// ---------------------------------------------------------------- radio

// The big frequency: MHz with one decimal point, then the Hz group after a
// narrow gap and in its own colour ("100.100 000" MHZ = 100.1 MHz, SI digit
// grouping). Right edge at `right`; stepPos (stepDigitFromRight, < 0 for
// none) underlines the digit the tuning step changes.
void bigFrequency(Canvas& cv, int64_t hz, float right, float base, Color main, Color sub, int stepPos){
    char f[24];
    formatFrequency(hz, f, sizeof(f));
    char* space = strchr(f, ' ');
    const char* tail = space ? space + 1 : "";
    if (space) *space = 0;
    const float gap = 0.35f * kFreq.cap;   // narrower than the font's space
    const float rightMain = right - tw(tail, kFreq) - gap;
    text(cv, tail, right, base, kFreq, sub, Align::Right);
    text(cv, f, rightMain, base, kFreq, main, Align::Right);
    if (stepPos < 0) return;
    // Positions from the right: 0-2 the Hz group, 3 the gap, 4-6 kHz, 7 the point, 8- MHz
    const char* s = stepPos < 3 ? tail : f;
    const float r = stepPos < 3 ? right : rightMain;
    const int len = static_cast<int>(strlen(s));
    const int idx = len - 1 - (stepPos < 3 ? stepPos : stepPos - 4);
    if (idx < 0 || idx >= len) return;
    const char d[2] = {s[idx], 0};
    cv.begin(pal::yellow);
    cv.rect(r - tw(s + idx, kFreq), base + 2.5f, tw(d, kFreq), 2.0f);
    cv.end();
}

void noDongle(Canvas& cv, const AppState& st, bool blink){
    fill(cv, 0, kSpecTop, W, kWfTop + kWaterfallRows, pal::bezel);
    panel(cv, 8.0f, kSpecTop + 2.0f, W - 8.0f, kWfTop + kWaterfallRows - 2.0f, 8.0f, pal::warn, pal::warn);
    hazard(cv, 16.0f, kSpecTop + 6.0f, 60.0f, kSpecTop + 12.0f, pal::warn);
    text(cv, "NO RTL-SDR", W / 2.0f, kSpecTop + 30.0f, kBig, pal::warn, Align::Center);
    text(cv, "PLUG THE RTL-SDR BLOG V4 INTO THE USB-A PORT", W / 2.0f, kSpecTop + 46.0f, kLab, pal::text,
         Align::Center);
    text(cv, "USB SWITCH ON HOST", W / 2.0f, kSpecTop + 58.0f, kLab, pal::grey, Align::Center);
    text(cv, blink ? "SEARCHING ." : "SEARCHING  ", W / 2.0f, kSpecTop + 72.0f, kTiny, pal::mid, Align::Center);
}

void radioBody(Canvas& cv, const AppState& st, const Waterfall& wf, bool blink){
    // Frequency (or what is being typed)
    char f[24];
    const float right = 196.0f;
    if (st.entry){
        snprintf(f, sizeof(f), "%s", st.entryText);
        text(cv, f, right - 10.0f, kFreqBase, kFreq, pal::yellow, Align::Right);
        if (blink){
            cv.begin(pal::yellow);
            cv.rect(right - 7.0f, kFreqBase - kFreq.cap, 6.0f, kFreq.cap);
            cv.end();
        }
        text(cv, "MHZ", right + 4.0f, kFreqBase, kSmall, pal::yellow);
    } else {
        bigFrequency(cv, st.s.freq, right, kFreqBase, pal::text, pal::grey,
                     stepDigitFromRight(st.s.step[static_cast<int>(st.s.mode)]));
        text(cv, "MHZ", right + 4.0f, kFreqBase, kSmall, pal::mid);
    }

    // Mode chip, stereo and RDS tags, signal meter
    const Mode m = st.s.mode;
    const float cx0 = 226.0f, cx1 = 262.0f, cy0 = 27.0f, cy1 = 41.0f;
    const Vec chip[5] = {V(cx0 + 3.0f, cy0), V(cx1, cy0), V(cx1, cy1 - 3.0f), V(cx1 - 3.0f, cy1), V(cx0, cy1)};
    cv.begin(pal::yellow);
    cv.poly(chip, 5);
    cv.end();
    text(cv, modeName(m), 0.5f * (cx0 + cx1), cy1 - 3.0f, kMid, pal::bezel, Align::Center);
    float tx = 266.0f;
    if (m == Mode::WFM){
        const bool stv = st.rx.stereo;
        text(cv, "ST", tx, cy1 - 3.5f, kSmall, stv ? pal::yellow : pal::dim);
        tx += tw("ST", kSmall) + 6.0f;
        const bool rds = st.rx.rds.synced;
        text(cv, "RDS", tx, cy1 - 3.5f, kSmall, rds ? pal::yellow : pal::dim);
    } else {
        const bool open = st.rx.squelchOpen;
        text(cv, st.s.squelch > 0 ? (open ? "OPEN" : "SQL") : "", tx, cy1 - 3.5f, kSmall,
             open ? pal::yellow : pal::mid);
    }
    // Signal meter: SNR in the channel, 0..45 dB, the number beside it
    float snr = st.rx.snrDb;
    if (snr < 0.0f) snr = 0.0f;
    segBar(cv, 226.0f, 296.0f, 45.0f, 6.0f, 12, snr / 45.0f, pal::grey, pal::yellow, 5);
    char s[16];
    snprintf(s, sizeof(s), "%.0f", snr);
    text(cv, s, 316.0f, 51.5f, kTiny, pal::grey, Align::Right);

    // The info line: RDS, or the band and the V4's input
    char info[96];
    if (st.entry){
        snprintf(info, sizeof(info), "ENTER: MHZ   K: KHZ   ESC: CANCEL");
        text(cv, info, 6.0f, kInfoBase, kSmall, pal::yellow);
    } else if (m == Mode::WFM && (st.rx.rds.psReady || st.rx.rds.rtReady)){
        char ps[12], rt[80];
        fitText(st.rx.rds.psReady ? st.rx.rds.ps : "", kVal, 80.0f, ps, sizeof(ps));
        text(cv, ps, 6.0f, kInfoBase, kVal, pal::yellow);
        const float x = 6.0f + (ps[0] ? tw(ps, kVal) + 8.0f : 0.0f);
        if (st.rx.rds.rtReady){
            // Scroll a long text
            const char* r = st.rx.rds.rt;
            const int len = static_cast<int>(strlen(r));
            int off = 0;
            char probe[80];
            fitText(r, kSmall, 1000.0f, probe, sizeof(probe));
            if (tw(probe, kSmall) > W - x - 8.0f && len > 8){
                off = static_cast<int>((st.now / 350) % static_cast<uint32_t>(len + 6));
                if (off > len) off = 0;
            }
            fitText(r + off, kSmall, W - x - 8.0f, rt, sizeof(rt));
            text(cv, rt, x, kInfoBase, kSmall, pal::grey);
        } else {
            text(cv, ptyName(st.rx.rds.pty), x, kInfoBase, kSmall, pal::mid);
        }
    } else {
        const int b = bandAt(st.s.freq);
        const Path p = pathOf(st.s.freq);
        snprintf(info, sizeof(info), "%s  %s%s%s", b >= 0 ? band(b).name : "", pathName(p),
                 p == Path::Hf ? " UPCONV" : "", notchOn(st.s.freq) ? "  NOTCH" : "");
        text(cv, info, 6.0f, kInfoBase, kSmall, pal::grey);
    }

    if (st.dev.present) scope(cv, st, wf, kSpecTop, kSpecBot, kWfTop, kWaterfallRows, true);
    else noDongle(cv, st, blink);

    // Tiles
    const char* labels[kTileCount] = {"VOL", "SQL", "GAIN", "STEP", "BW", "ZOOM"};
    char v0[8], v1[8], v2[8], v3[12], v4[12], v5[8];
    if (st.mute) snprintf(v0, sizeof(v0), "MUTE");
    else snprintf(v0, sizeof(v0), "%d", st.s.volume);
    if (st.s.squelch > 0) snprintf(v1, sizeof(v1), "%dDB", st.s.squelch);
    else snprintf(v1, sizeof(v1), "OFF");
    gainText(st, v2, sizeof(v2));
    formatStep(st.s.step[static_cast<int>(m)], v3, sizeof(v3));
    int bw = st.s.bw[static_cast<int>(m)];
    bwText(bw > 0 ? bw : defaultBandwidth(m), v4, sizeof(v4));
    snprintf(v5, sizeof(v5), "X%d", 1 << st.s.zoom);
    const char* values[kTileCount] = {v0, v1, v2, v3, v4, v5};
    tileRow(cv, labels, values, static_cast<int>(st.focus), st.mute ? 1u : 0u);
}

// ---------------------------------------------------------------- overlays

void listPanel(Canvas& cv, const char* title, const char* const* rows, const char* const* right, int n, int sel,
               int top, float x0, float y0, float x1, float y1){
    panel(cv, x0, y0, x1, y1, 6.0f, pal::yellow, pal::grey);
    // The title knocked out of a small band
    const float tw0 = tw(title, kLab);
    cv.begin(pal::yellow);
    const Vec b[4] = {V(x0 + 6.0f, y0), V(x0 + 16.0f + tw0, y0), V(x0 + 26.0f + tw0, y0 + 10.0f), V(x0 + 6.0f, y0 + 10.0f)};
    cv.poly(b, 4);
    cv.end();
    text(cv, title, x0 + 11.0f, y0 + 8.0f, kLab, pal::bezel);
    const float rh = 15.0f, ry = y0 + 14.0f;
    for (int i = 0; i < kListRows; i++){
        const int idx = top + i;
        if (idx >= n) break;
        const float y = ry + i * rh;
        const bool s = idx == sel;
        if (s){
            const Vec bar[5] = {V(x0 + 4.0f, y), V(x1 - 10.0f, y), V(x1 - 10.0f, y + rh - 5.0f), V(x1 - 13.0f, y + rh - 2.0f),
                                V(x0 + 4.0f, y + rh - 2.0f)};
            cv.begin(pal::yellow);
            cv.poly(bar, 5);
            cv.end();
        }
        char t[48];
        fitText(rows[idx], kVal, (x1 - x0) - 70.0f, t, sizeof(t));
        text(cv, t, x0 + 9.0f, y + 10.5f, kVal, s ? pal::bezel : pal::text);
        if (right && right[idx]){
            text(cv, right[idx], x1 - 14.0f, y + 10.0f, kSmall, s ? pal::bezel : pal::mid, Align::Right);
        }
    }
    if (n > kListRows){
        const float tx = x1 - 5.0f, ty0 = ry, ty1 = ry + kListRows * rh - 2.0f;
        cv.begin(pal::dim);
        cv.rect(tx, ty0, 2.0f, ty1 - ty0);
        cv.end();
        const float th = (ty1 - ty0) * kListRows / n;
        const float tyy = ty0 + (ty1 - ty0 - th) * top / (n - kListRows);
        cv.begin(pal::yellow);
        cv.rect(tx, tyy, 2.0f, th);
        cv.end();
    }
}

void menuOverlay(Canvas& cv, const AppState& st){
    const char* rows[kMenuItems];
    for (int i = 0; i < kMenuItems; i++) rows[i] = menuLabel(st, i);
    static const char* const keys[kMenuItems] = {"B", "L", "S", "N", "A", "T", "R", "P", "H", "ESC"};
    const int top = st.menuSel > kListRows - 1 ? st.menuSel - (kListRows - 1) : 0;
    listPanel(cv, "MENU", rows, keys, kMenuItems, st.menuSel, top, 60.0f, 27.0f, 260.0f, 137.0f);
}

void bandsOverlay(Canvas& cv, const AppState& st){
    const char* rows[64];
    static char right[64][24];
    const char* rp[64];
    const int n = bandCount();
    for (int i = 0; i < n && i < 64; i++){
        rows[i] = band(i).name;
        char a[12];
        formatMHz(band(i).start, a, sizeof(a));
        snprintf(right[i], sizeof(right[i]), "%s %s", a, band(i).adsb ? "ADS-B" : modeName(band(i).mode));
        rp[i] = right[i];
    }
    listPanel(cv, st.screen == Screen::Scan ? "SCAN BAND" : "BANDS", rows, rp, n, st.listSel, st.listTop, 20.0f, 27.0f,
              300.0f, 137.0f);
}

void memoriesOverlay(Canvas& cv, const AppState& st){
    const int n = static_cast<int>(st.s.memories.size());
    if (!n){
        panel(cv, 40.0f, 40.0f, 280.0f, 110.0f, 6.0f, pal::yellow, pal::grey);
        text(cv, "NO MEMORIES", 160.0f, 68.0f, kMid, pal::text, Align::Center);
        text(cv, "S SAVES THE CURRENT FREQUENCY", 160.0f, 86.0f, kLab, pal::grey, Align::Center);
        return;
    }
    static char rowsBuf[kMaxMemories][40];
    static char rightBuf[kMaxMemories][16];
    const char* rows[kMaxMemories];
    const char* right[kMaxMemories];
    for (int i = 0; i < n; i++){
        const Memory& m = st.s.memories[i];
        char f[16];
        formatMHz(m.freq, f, sizeof(f));
        snprintf(rowsBuf[i], sizeof(rowsBuf[i]), "M%02d %s %s", i + 1, f, m.name);
        snprintf(rightBuf[i], sizeof(rightBuf[i]), "%s", modeName(m.mode));
        rows[i] = rowsBuf[i];
        right[i] = rightBuf[i];
    }
    listPanel(cv, "MEMORIES  D DELETES", rows, right, n, st.listSel, st.listTop, 20.0f, 27.0f, 300.0f, 137.0f);
}

void helpOverlay(Canvas& cv){
    panel(cv, 4.0f, 27.0f, W - 4.0f, 146.0f, 6.0f, pal::yellow, pal::grey);
    struct Line {
        const char* k;
        const char* v;
    };
    static const Line kLeft[] = {{"Z C", "TUNE DOWN / UP"},   {"F X", "ADJUST THE TILE"},  {"TAB", "NEXT TILE"},
                                 {"0-9 .", "TYPE A FREQUENCY"}, {"ENTER", "MENU"},          {"M", "MODE"},
                                 {"B", "BANDS"},               {"SPACE", "MUTE"},           {"ESC", "EXIT"}};
    static const Line kRight[] = {{"S", "SAVE MEMORY"},  {"L", "MEMORIES"},     {"N", "SCANNER"},
                                  {"A", "ADS-B 1090"},   {"T", "RTL-TCP SERVER"}, {"R", "RECORD AUDIO"},
                                  {"P", "SETUP"},        {"- =", "VOLUME"},      {"V Q G W", "VOL SQL GAIN BW"}};
    text(cv, "KEYS", 14.0f, 40.0f, kLab, pal::yellow);
    for (int i = 0; i < 9; i++){
        const float y = 52.0f + i * 10.5f;
        text(cv, kLeft[i].k, 14.0f, y, kLab, pal::yellow);
        text(cv, kLeft[i].v, 52.0f, y, kLab, pal::text);
        text(cv, kRight[i].k, 166.0f, y, kLab, pal::yellow);
        text(cv, kRight[i].v, 220.0f, y, kLab, pal::text);
    }
}

void toastBox(Canvas& cv, const AppState& st){
    if (!st.toast[0]) return;
    char t[48];
    fitText(st.toast, kSmall, 290.0f, t, sizeof(t));
    const float w = tw(t, kSmall) + 16.0f;
    const float x0 = 0.5f * (W - w), x1 = x0 + w;
    const Color c = st.toastWarn ? pal::warn : pal::yellow;
    panel(cv, x0, 53.0f, x1, 67.0f, 4.0f, c, c);
    text(cv, t, 0.5f * W, 63.5f, kSmall, st.toastWarn ? pal::warn : pal::text, Align::Center);
}

// ---------------------------------------------------------------- scan

void scanBody(Canvas& cv, const AppState& st, bool blink){
    const ScanState& sc = st.scan;
    const bool hold = sc.phase == ScanState::Hold;
    const char* word = !sc.active ? "STOP" : (sc.paused ? "PAUSE" : (hold ? "HOLD" : "SEEK"));
    const Color wc = hold ? pal::yellow : pal::grey;
    const Vec chip[5] = {V(7.0f, 28.0f), V(62.0f, 28.0f), V(62.0f, 41.0f), V(59.0f, 44.0f), V(4.0f, 44.0f)};
    cv.begin(hold ? pal::yellow : pal::face);
    cv.poly(chip, 5);
    cv.end();
    if (!hold){
        cv.begin(wc);
        const Vec o[6] = {V(7.0f, 28.5f), V(61.5f, 28.5f), V(61.5f, 41.0f), V(59.0f, 43.5f), V(4.5f, 43.5f), V(4.5f, 31.0f)};
        cv.stroke(o, 6, 1.0f);
        cv.end();
    }
    text(cv, word, 33.0f, 41.0f, kMid, hold ? pal::bezel : (blink || sc.paused ? pal::grey : pal::mid), Align::Center);
    bigFrequency(cv, st.s.freq, 268.0f, kFreqBase, hold ? pal::text : pal::mid, hold ? pal::grey : pal::dim, -1);
    text(cv, modeName(sc.mode), 314.0f, kFreqBase, kMid, pal::yellow, Align::Right);
    if (hold){
        char s[24];
        snprintf(s, sizeof(s), "S/N %.0f DB", st.rx.snrDb < 0.0f ? 0.0f : st.rx.snrDb);
        text(cv, s, 68.0f, 41.0f, kTiny, pal::grey);
    }

    char info[96];
    const int sql = st.s.squelch > 0 ? st.s.squelch : 10;
    if (sc.memories){
        snprintf(info, sizeof(info), "MEMORIES %d/%d   SQL %d DB", sc.memIdx + 1, static_cast<int>(st.s.memories.size()), sql);
    } else {
        char a[16], b[16], s[12];
        formatMHz(sc.lo, a, sizeof(a));
        formatMHz(sc.hi, b, sizeof(b));
        formatStep(sc.step, s, sizeof(s));
        snprintf(info, sizeof(info), "%s %s-%s  %s  SQL %d  PASS %u", sc.band >= 0 ? band(sc.band).name : "", a, b,
                 s, sql, sc.passes + 1);
    }
    char fi[96];
    fitText(info, kSmall, W - 12.0f, fi, sizeof(fi));
    text(cv, fi, 6.0f, kInfoBase, kSmall, pal::grey);

    const int y0 = kSpecTop, y1 = 121;
    fill(cv, 0, y0, W, y1 + 1, pal::bezel);
    if (sc.memories){
        const int n = static_cast<int>(st.s.memories.size());
        const int top = sc.memIdx > 3 ? sc.memIdx - 3 : 0;
        for (int i = 0; i < 4 && top + i < n; i++){
            const Memory& m = st.s.memories[top + i];
            char r[48], ff[16];
            formatMHz(m.freq, ff, sizeof(ff));
            snprintf(r, sizeof(r), "M%02d %s %s %s", top + i + 1, ff, modeName(m.mode), m.name);
            const bool cur = top + i == sc.memIdx;
            text(cv, r, 10.0f, y0 + 14.0f + i * 13.0f, kVal, cur ? pal::yellow : pal::grey);
        }
    } else {
        // The whole band: dB over the floor, 0..40
        Color* px = cv.pixels();
        for (int d = 10; d <= 30; d += 10){
            const int y = static_cast<int>(y1 - d / 40.0f * (y1 - y0));
            for (int x = 0; x < W; x += 3) px[y * W + x] = pal::dim;
        }
        for (int x = 0; x < W && x < static_cast<int>(sc.scope.size()); x++){
            const float v = sc.scope[x];
            if (v <= -199.0f){
                px[(y1 - 1) * W + x] = pal::dim;
                continue;
            }
            float h = v / 40.0f * (y1 - y0);
            if (h < 1.0f) h = 1.0f;
            if (h > y1 - y0) h = static_cast<float>(y1 - y0);
            const Color c = v >= sql ? pal::yellow : pal::grey;
            for (int y = static_cast<int>(y1 - h); y < y1; y++) px[y * W + x] = v >= sql ? c : blend(pal::bezel, c, 120);
        }
        // Threshold line
        const int yt = static_cast<int>(y1 - sql / 40.0f * (y1 - y0));
        for (int x = 0; x < W; x++){
            if ((x / 4) % 2 == 0) px[yt * W + x] = pal::warn;
        }
        // The chunk being looked at, the VFO, hits and lockouts
        const double span = static_cast<double>(sc.hi - sc.lo);
        if (span > 0.0){
            const double usable = 0.8 * kRates[st.s.rateIdx];
            const double c = static_cast<double>(st.center);
            const float a = static_cast<float>((c - 0.5 * usable - sc.lo) / span * W);
            const float b = static_cast<float>((c + 0.5 * usable - sc.lo) / span * W);
            cv.begin(pal::yellow);
            bracket(cv, a < 0.0f ? 0.0f : a, y1 + 3.0f, 1, -1, 5.0f, 1.5f);
            bracket(cv, b > W - 1.0f ? W - 1.0f : b, y1 + 3.0f, -1, -1, 5.0f, 1.5f);
            cv.end();
            const float xf = static_cast<float>((st.s.freq - sc.lo) / span * W);
            if (hold && xf >= 0.0f && xf < W){
                cv.begin(pal::text);
                cv.line(V(xf, static_cast<float>(y0)), V(xf, static_cast<float>(y1)), 1.0f);
                cv.end();
            }
            for (int64_t l : sc.lockout){
                const float x = static_cast<float>((l - sc.lo) / span * W);
                cv.begin(pal::warn);
                cv.line(V(x - 2.5f, y0 + 2.0f), V(x + 2.5f, y0 + 7.0f), 1.3f);
                cv.line(V(x + 2.5f, y0 + 2.0f), V(x - 2.5f, y0 + 7.0f), 1.3f);
                cv.end();
            }
        }
        char a[16], b[16];
        formatMHz(sc.lo, a, sizeof(a));
        formatMHz(sc.hi, b, sizeof(b));
        text(cv, a, 2.0f, y0 + 6.0f, kTiny, pal::mid);
        text(cv, b, W - 2.0f, y0 + 6.0f, kTiny, pal::mid, Align::Right);
    }
    // Hits
    text(cv, "HITS", 6.0f, 134.0f, kTiny, pal::mid);
    for (int i = 0; i < sc.hitCount && i < 3; i++){
        char h[40], ff[16];
        formatMHz(sc.hits[i].freq, ff, sizeof(ff));
        const uint32_t ago = (st.now - sc.hits[i].at) / 1000;
        snprintf(h, sizeof(h), "%s +%.0f %uS", ff, sc.hits[i].snr, ago);
        text(cv, h, 30.0f + i * 98.0f, 134.0f, kSmall, i == 0 ? pal::text : pal::grey);
    }
    text(cv, "C SKIP  L LOCK OUT  SPACE PAUSE  ENTER LISTEN", 6.0f, 144.0f, kTiny, pal::mid);

    const char* labels[kTileCount] = {"VOL", "SQL", "MODE", "STEP", "BW", "HITS"};
    char v0[8], v1[8], v3[12], v4[12], v5[8];
    snprintf(v0, sizeof(v0), "%d", st.s.volume);
    snprintf(v1, sizeof(v1), "%dDB", sql);
    formatStep(sc.step, v3, sizeof(v3));
    formatStep(sc.bw > 0 ? sc.bw : defaultBandwidth(sc.mode), v4, sizeof(v4));
    snprintf(v5, sizeof(v5), "%d", sc.hitCount);
    const char* values[kTileCount] = {v0, v1, modeName(sc.mode), v3, v4, v5};
    tileRow(cv, labels, values, 1, 0u);
}

// ---------------------------------------------------------------- ADS-B

void aircraftLabel(const Aircraft& a, char* out, int n){
    if (a.flight[0]) snprintf(out, n, "%s", a.flight);
    else snprintf(out, n, "%06X", a.icao);
}

void adsbBody(Canvas& cv, const AppState& st){
    const int range = kAdsbRanges[st.s.adsbRange < 0 ? 0 : (st.s.adsbRange >= kAdsbRangeCount ? kAdsbRangeCount - 1 : st.s.adsbRange)];
    char foot[48];
    snprintf(foot, sizeof(foot), "AC %d   MSG %.0f/S", static_cast<int>(st.aircraft.size()), st.adsbRate);
    if (st.adsbPage == 0){
        const float cx = 80.0f, cy = 97.0f, R = 66.0f;
        cv.begin(pal::face);
        cv.disc(V(cx, cy), R);
        cv.end();
        // A sweep, for the look
        const float sweep = (st.now % 4000) / 4000.0f * 2.0f * kPi;
        cv.begin(pal::yellow, 34);
        cv.sector(V(cx, cy), 0.0f, R - 1.0f, sweep - 0.9f, sweep);
        cv.end();
        cv.begin(pal::dim);
        cv.ring(V(cx, cy), R - 1.2f, R);
        cv.ring(V(cx, cy), 0.5f * R - 0.5f, 0.5f * R + 0.5f);
        cv.line(V(cx - R, cy), V(cx + R, cy), 1.0f);
        cv.line(V(cx, cy - R), V(cx, cy + R), 1.0f);
        cv.end();
        cv.begin(pal::yellow);
        bracket(cv, cx - R - 3.0f, cy - R + 2.0f, 1, 1, 8.0f, 1.5f);
        bracket(cv, cx + R + 3.0f, cy - R + 2.0f, -1, 1, 8.0f, 1.5f);
        bracket(cv, cx - R - 3.0f, cy + R - 2.0f, 1, -1, 8.0f, 1.5f);
        bracket(cv, cx + R + 3.0f, cy + R - 2.0f, -1, -1, 8.0f, 1.5f);
        cv.end();
        text(cv, "N", cx, cy - R + 9.0f, kTiny, pal::yellow, Align::Center);
        char r[12];
        snprintf(r, sizeof(r), "%dNM", range);
        text(cv, r, cx + R - 14.0f, cy + R - 6.0f, kTiny, pal::mid, Align::Right);
        snprintf(r, sizeof(r), "%d", range / 2);
        text(cv, r, cx + 0.5f * R + 2.0f, cy - 2.0f, kTiny, pal::dim);
        cv.begin(pal::text);
        const Vec d[4] = {V(cx, cy - 3.0f), V(cx + 3.0f, cy), V(cx, cy + 3.0f), V(cx - 3.0f, cy)};
        cv.poly(d, 4);
        cv.end();
        if (!st.s.haveLoc){
            text(cv, "SET RX POSITION", cx, cy + 22.0f, kLab, pal::warn, Align::Center);
            text(cv, "P: SETUP", cx, cy + 32.0f, kTiny, pal::grey, Align::Center);
        }
        for (const Aircraft& a : st.aircraft){
            if (!a.haveDist || a.distNm > range) continue;
            const float rr = a.distNm / range * R;
            const float b = a.bearingDeg * kPi / 180.0f;
            const float x = cx + rr * sinf(b), y = cy - rr * cosf(b);
            const bool fresh = st.now - a.lastMs < 15000;
            const float t = (a.haveVel ? a.trackDeg : 0.0f) * kPi / 180.0f;
            const float sx = sinf(t), sy = -cosf(t);
            const Vec tri[3] = {V(x + 5.0f * sx, y + 5.0f * sy), V(x - 3.0f * sx + 2.8f * sy, y - 3.0f * sy - 2.8f * sx),
                                V(x - 3.0f * sx - 2.8f * sy, y - 3.0f * sy + 2.8f * sx)};
            cv.begin(fresh ? pal::yellow : pal::mid);
            cv.poly(tri, 3);
            cv.end();
            char l[12];
            aircraftLabel(a, l, sizeof(l));
            // Labels stay left of the list
            const float lw = tw(l, kTiny);
            const bool left = x + 5.0f + lw > 152.0f;
            text(cv, l, left ? x - 5.0f : x + 5.0f, y - 3.0f, kTiny, fresh ? pal::text : pal::mid,
                 left ? Align::Right : Align::Left);
        }
        // The list
        const float lx = 160.0f;
        text(cv, "FLIGHT", lx + 2.0f, 34.0f, kTiny, pal::mid);
        text(cv, "ALT", 252.0f, 34.0f, kTiny, pal::mid, Align::Right);
        text(cv, "KT", 282.0f, 34.0f, kTiny, pal::mid, Align::Right);
        text(cv, "NM", 314.0f, 34.0f, kTiny, pal::mid, Align::Right);
        cv.begin(pal::dim);
        cv.line(V(lx, 37.5f), V(316.0f, 37.5f), 1.0f);
        cv.end();
        int row = 0;
        for (const Aircraft& a : st.aircraft){
            if (row >= 7) break;
            const float y = 50.0f + row * 15.0f;
            char l[12], alt[12], spd[8], nm[8];
            aircraftLabel(a, l, sizeof(l));
            if (a.haveAlt) snprintf(alt, sizeof(alt), "%d", a.altFt);
            else snprintf(alt, sizeof(alt), "--");
            if (a.haveVel) snprintf(spd, sizeof(spd), "%.0f", a.speedKt);
            else snprintf(spd, sizeof(spd), "--");
            if (a.haveDist) snprintf(nm, sizeof(nm), "%.0f", a.distNm);
            else snprintf(nm, sizeof(nm), "--");
            const bool fresh = st.now - a.lastMs < 15000;
            text(cv, l, lx + 2.0f, y, kSmall, fresh ? pal::text : pal::mid);
            text(cv, alt, 252.0f, y, kSmall, pal::grey, Align::Right);
            text(cv, spd, 282.0f, y, kSmall, pal::grey, Align::Right);
            text(cv, nm, 314.0f, y, kSmall, a.haveDist ? pal::yellow : pal::mid, Align::Right);
            row++;
        }
        if (st.aircraft.empty()) text(cv, "LISTENING ON 1090 MHZ", 238.0f, 80.0f, kLab, pal::mid, Align::Center);
        text(cv, foot, lx + 2.0f, 164.0f, kLab, pal::grey);
        text(cv, "F X ZOOM", 314.0f, 164.0f, kTiny, pal::mid, Align::Right);
    } else {
        static const char* const kHead[] = {"ICAO", "FLIGHT", "ALT", "KT", "TRK", "V/S", "NM", "AGE"};
        static const float kX[] = {6.0f, 52.0f, 150.0f, 178.0f, 206.0f, 248.0f, 280.0f, 314.0f};
        for (int i = 0; i < 8; i++) text(cv, kHead[i], kX[i], 35.0f, kTiny, pal::mid, i < 2 ? Align::Left : Align::Right);
        cv.begin(pal::dim);
        cv.line(V(4.0f, 38.5f), V(316.0f, 38.5f), 1.0f);
        cv.end();
        int row = 0;
        for (const Aircraft& a : st.aircraft){
            if (row >= 8) break;
            const float y = 51.0f + row * 14.0f;
            char c[8][16];
            snprintf(c[0], 16, "%06X", a.icao);
            snprintf(c[1], 16, "%s", a.flight[0] ? a.flight : "--");
            if (a.haveAlt) snprintf(c[2], 16, "%d", a.altFt); else snprintf(c[2], 16, "--");
            if (a.haveVel) snprintf(c[3], 16, "%.0f", a.speedKt); else snprintf(c[3], 16, "--");
            if (a.haveVel) snprintf(c[4], 16, "%03.0f", a.trackDeg); else snprintf(c[4], 16, "--");
            if (a.haveVr) snprintf(c[5], 16, "%+d", a.vrFpm); else snprintf(c[5], 16, "--");
            if (a.haveDist) snprintf(c[6], 16, "%.1f", a.distNm); else snprintf(c[6], 16, "--");
            snprintf(c[7], 16, "%uS", (st.now - a.lastMs) / 1000);
            for (int i = 0; i < 8; i++){
                text(cv, c[i], kX[i], y, kLab, i == 1 ? pal::text : pal::grey, i < 2 ? Align::Left : Align::Right);
            }
            row++;
        }
        if (st.aircraft.empty()) text(cv, "NO AIRCRAFT YET", W / 2.0f, 90.0f, kMid, pal::mid, Align::Center);
        text(cv, foot, 6.0f, 164.0f, kLab, pal::grey);
        text(cv, "TAB RADAR", 314.0f, 164.0f, kTiny, pal::mid, Align::Right);
    }
}

// ---------------------------------------------------------------- server

void serverBody(Canvas& cv, const AppState& st, const Waterfall& wf){
    const ServerStatus& sv = st.server;
    text(cv, sv.client ? "CONNECTED" : (sv.listening ? "WAITING" : "STARTING"), 6.0f, 45.0f, kBig,
         sv.client ? pal::yellow : pal::grey);
    char addr[48];
    snprintf(addr, sizeof(addr), "%s:%u", st.sys.ip[0] ? st.sys.ip : "NO NETWORK", sv.port);
    text(cv, addr, 314.0f, 45.0f, kMid, st.sys.ip[0] ? pal::yellow : pal::warn, Align::Right);
    struct F {
        const char* l;
        char v[24];
    } f[8];
    f[0].l = "FREQUENCY";
    if (sv.freq) formatMHz(sv.freq, f[0].v, sizeof(f[0].v)); else snprintf(f[0].v, 24, "--");
    f[1].l = "RATE";
    if (sv.rate) snprintf(f[1].v, 24, "%.3f MS/S", sv.rate / 1e6); else snprintf(f[1].v, 24, "--");
    f[2].l = "GAIN";
    if (sv.gain < 0) snprintf(f[2].v, 24, "AUTO"); else snprintf(f[2].v, 24, "%d.%d DB", sv.gain / 10, sv.gain % 10);
    f[3].l = "BIAS TEE";
    snprintf(f[3].v, 24, "%s", sv.bias ? "ON" : "OFF");
    f[4].l = "CLIENT";
    snprintf(f[4].v, 24, "%s", sv.client ? sv.clientIp : "--");
    f[5].l = "DATA";
    snprintf(f[5].v, 24, "%.2f MB/S", sv.mbps);
    f[6].l = "DROPPED";
    snprintf(f[6].v, 24, "%u", sv.drops);
    f[7].l = "LAST";
    snprintf(f[7].v, 24, "%s", sv.lastCmd[0] ? sv.lastCmd : "--");
    for (int i = 0; i < 8; i++){
        const float x = 6.0f + (i % 4) * 78.0f, y = 58.0f + (i / 4) * 22.0f;
        text(cv, f[i].l, x, y, kTiny, pal::mid);
        char v[24];
        fitText(f[i].v, kVal, 74.0f, v, sizeof(v));
        text(cv, v, x, y + 11.0f, kVal, (i == 3 && sv.bias) ? pal::warn : pal::text);
    }
    if (st.haveSpec && st.dev.present) scope(cv, st, wf, 104, 124, 125, 22, false);
    else fill(cv, 0, 104, W, 147, pal::bezel);
    text(cv, "SDR++ / SDR# / GQRX: SOURCE RTL-TCP, THIS ADDRESS", 6.0f, 157.0f, kTiny, pal::grey);
    text(cv, "NO PASSWORD: A TRUSTED NETWORK ONLY.  ESC STOPS", 6.0f, 167.0f, kTiny, pal::mid);
}

// ---------------------------------------------------------------- setup

void setupBody(Canvas& cv, const AppState& st, bool blink){
    for (int i = 0; i < kSetupRows; i++){
        const float y = 37.0f + i * 12.5f;
        const bool sel = i == st.setupSel;
        if (sel){
            cv.begin(pal::yellow);
            const Vec m[3] = {V(4.0f, y - 7.0f), V(9.0f, y - 3.5f), V(4.0f, y)};
            cv.poly(m, 3);
            cv.end();
        }
        text(cv, setupLabel(i), 14.0f, y, kSmall, sel ? pal::text : pal::grey);
        char v[24];
        if (sel && st.setupEdit){
            snprintf(v, sizeof(v), "%s%s", st.setupText, blink ? "_" : " ");
            text(cv, v, 314.0f, y, kSmall, pal::yellow, Align::Right);
        } else {
            setupValue(st, i, v, sizeof(v));
            const bool warnRow = i == 2 && st.bias;
            text(cv, v, 314.0f, y, kSmall, warnRow ? pal::warn : (sel ? pal::yellow : pal::text), Align::Right);
        }
    }
    cv.begin(pal::dim);
    cv.line(V(4.0f, 147.5f), V(316.0f, 147.5f), 1.0f);
    cv.end();
    char dev[96];
    if (st.dev.present){
        snprintf(dev, sizeof(dev), "%s  %s  SN %s", st.dev.name, st.dev.tuner, st.dev.serial[0] ? st.dev.serial : "--");
    } else {
        snprintf(dev, sizeof(dev), "NO RTL-SDR CONNECTED");
    }
    char d2[96];
    fitText(dev, kLab, W - 12.0f, d2, sizeof(d2));
    text(cv, d2, 6.0f, 157.0f, kLab, st.dev.present ? pal::text : pal::warn);
    char ver[64];
    snprintf(ver, sizeof(ver), "SP-01 V%s   ENTER EDIT   Z C CHANGE", st.version);
    text(cv, ver, 6.0f, 167.0f, kTiny, pal::mid);
}

// ---------------------------------------------------------------- splash

void splash(Canvas& cv, const AppState& st){
    const float y0 = 30.0f, y1 = 74.0f;
    cv.begin(pal::yellow);
    const Vec b[4] = {V(0.0f, y0), V(210.0f, y0), V(254.0f, y1), V(0.0f, y1)};
    cv.poly(b, 4);
    cv.end();
    const TextStyle huge = {30.0f, 5.0f, 3.5f};
    text(cv, "SP-01", 16.0f, y0 + 37.0f, huge, pal::bezel);
    cv.begin(pal::bezel);
    for (int i = 0; i < 5; i++){
        const float x = 205.0f - 9.0f * i;
        if (x < 16.0f + tw("SP-01", huge) + 8.0f) break;
        const Vec s[4] = {V(x - 4.5f, y0), V(x, y0), V(x + 44.0f, y1), V(x + 39.5f, y1)};
        cv.poly(s, 4);
    }
    cv.end();
    text(cv, "SDR PLAYER", 16.0f, 102.0f, kBig, pal::text);
    text(cv, "RTL-SDR BLOG V4  /  M5STACK CARDPUTERZERO", 16.0f, 120.0f, kLab, pal::grey);
    rule(cv, 16.0f, 304.0f, 132.5f, pal::yellow);
    char v[32];
    snprintf(v, sizeof(v), "V%s", st.version);
    text(cv, v, 304.0f, 150.0f, kLab, pal::mid, Align::Right);
    text(cv, "WFM  NFM  AM  SSB  CW  RDS  ADS-B  RTL-TCP", 16.0f, 150.0f, kTiny, pal::mid);
    cv.begin(pal::yellow);
    bracket(cv, 4.0f, 4.0f, 1, 1, 10.0f, 2.0f);
    bracket(cv, W - 4.0f, 4.0f, -1, 1, 10.0f, 2.0f);
    bracket(cv, 4.0f, H - 4.0f, 1, -1, 10.0f, 2.0f);
    bracket(cv, W - 4.0f, H - 4.0f, -1, -1, 10.0f, 2.0f);
    cv.end();
}

}  // namespace

Color waterfallColor(uint8_t v){
    static Color lut[256];
    static bool ready = false;
    if (!ready){
        struct Stop {
            int at, r, g, b;
        };
        static const Stop kStops[] = {{0, 8, 9, 11},       {60, 18, 22, 34},    {110, 44, 52, 70},
                                      {160, 150, 118, 10}, {205, 255, 204, 0},  {255, 255, 248, 220}};
        for (int i = 0; i < 256; i++){
            int k = 0;
            while (k < 4 && i > kStops[k + 1].at) k++;
            const Stop& a = kStops[k];
            const Stop& b = kStops[k + 1];
            const float t = static_cast<float>(i - a.at) / (b.at - a.at);
            lut[i] = rgb(static_cast<int>(a.r + t * (b.r - a.r)), static_cast<int>(a.g + t * (b.g - a.g)),
                         static_cast<int>(a.b + t * (b.b - a.b)));
        }
        ready = true;
    }
    return lut[v];
}

void drawApp(Canvas& cv, const AppState& st, const Waterfall& wf, bool blink){
    cv.clear(pal::bezel);
    if (st.screen == Screen::Splash){
        splash(cv, st);
        return;
    }
    switch (st.screen){
        case Screen::Radio:
            header(cv, st, "RADIO", blink);
            radioBody(cv, st, wf, blink);
            break;
        case Screen::Scan:
            header(cv, st, "SCAN", blink);
            scanBody(cv, st, blink);
            break;
        case Screen::Adsb:
            header(cv, st, "ADS-B", blink);
            if (st.dev.present) adsbBody(cv, st);
            else noDongle(cv, st, blink);
            break;
        case Screen::Server:
            header(cv, st, "RTL-TCP", blink);
            serverBody(cv, st, wf);
            break;
        case Screen::Setup:
            header(cv, st, "SETUP", blink);
            setupBody(cv, st, blink);
            break;
        default:
            break;
    }
    switch (st.overlay){
        case Overlay::Menu:     menuOverlay(cv, st); break;
        case Overlay::Bands:    bandsOverlay(cv, st); break;
        case Overlay::Memories: memoriesOverlay(cv, st); break;
        case Overlay::Help:     helpOverlay(cv); break;
        default: break;
    }
    toastBox(cv, st);
}

void drawIcon(Canvas& cv, Color background){
    cv.clear(background);
    const float c = 14.0f;
    const Vec plate[6] = {V(4.0f + c, 4.0f), V(96.0f, 4.0f), V(96.0f, 96.0f - c), V(96.0f - c, 96.0f), V(4.0f, 96.0f),
                          V(4.0f, 4.0f + c)};
    cv.begin(pal::face);
    cv.poly(plate, 6);
    cv.end();
    // The tile's edge in the face's own shade, as on ET-01's and HM-01's icons: no light border around it
    cv.begin(pal::dim);
    const Vec o[7] = {V(4.0f + c, 5.0f), V(95.0f, 5.0f), V(95.0f, 96.0f - c), V(96.0f - c, 95.0f), V(5.0f, 95.0f),
                      V(5.0f, 4.0f + c), V(4.0f + c, 5.0f)};
    cv.stroke(o, 7, 2.0f);
    cv.end();
    // Title band with the unit code knocked out
    cv.begin(pal::yellow);
    const Vec band[4] = {V(5.0f + c * 0.6f, 14.0f), V(80.0f, 14.0f), V(92.0f, 32.0f), V(5.0f, 32.0f)};
    cv.poly(band, 4);
    cv.end();
    const TextStyle t = {12.0f, 2.6f, 1.8f};
    text(cv, "SP-01", 12.0f, 29.0f, t, pal::bezel);
    // A spectrum peak over a waterfall
    const Vec trace[9] = {V(12.0f, 70.0f), V(26.0f, 68.0f), V(34.0f, 64.0f), V(42.0f, 44.0f), V(50.0f, 40.0f),
                          V(58.0f, 46.0f), V(66.0f, 64.0f), V(76.0f, 67.0f), V(88.0f, 69.0f)};
    cv.begin(pal::yellow);
    cv.stroke(trace, 9, 3.0f);
    cv.end();
    for (int r = 0; r < 4; r++){
        const float y = 76.0f + r * 4.0f;
        cv.begin(r == 0 ? pal::yellow : (r == 1 ? rgb(150, 118, 10) : pal::dim));
        cv.rect(40.0f - r * 1.5f, y, 20.0f + r * 3.0f, 2.5f);
        cv.end();
        cv.begin(pal::dim);
        cv.rect(14.0f, y, 18.0f, 2.5f);
        cv.rect(68.0f, y, 18.0f, 2.5f);
        cv.end();
    }
}

}  // namespace sp
