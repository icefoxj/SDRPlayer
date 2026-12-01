#pragma once

// Draws SP-01's screens (320 x 170, the CardputerZero's panel) from the
// app's state, in the house mech livery: graphite and grey, yellow #FFCC00
// accents, red-orange #FF5533 warnings, the unit code knocked out of a
// title band with hazard stripes, 45-degree cuts and the chamfered stroke
// font. The same code renders the PNG previews on a PC (tools/previews.py).

#include "app.h"
#include "gfx.h"

namespace sp {

namespace pal {
constexpr Color bezel  = rgb(8, 9, 11);
constexpr Color face   = rgb(22, 24, 28);
constexpr Color dim    = rgb(46, 50, 58);
constexpr Color mid    = rgb(120, 126, 138);
constexpr Color grey   = rgb(167, 171, 177);   // #A7ABB1
constexpr Color text   = rgb(242, 242, 236);
constexpr Color yellow = rgb(255, 204, 0);     // #FFCC00 (never orange)
constexpr Color warn   = rgb(255, 85, 51);     // #FF5533
constexpr Color red    = rgb(255, 40, 40);
}  // namespace pal

// The whole frame. blink: a 2 Hz phase for cursors and indicators.
void drawApp(Canvas& cv, const AppState& st, const Waterfall& wf, bool blink);

// The launcher icon (100 x 100): the SP-01 mark on a transparent background
// (drawn on bezel; tools/previews.py keys that colour out)
void drawIcon(Canvas& cv);

// The waterfall's colour for a level 0..255
Color waterfallColor(uint8_t v);

}  // namespace sp
