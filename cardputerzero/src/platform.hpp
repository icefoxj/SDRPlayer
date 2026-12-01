#pragma once

// The CardputerZero's hardware, through Linux: the framebuffer (ST7789V3,
// 320 x 170), the keyboard (evdev), the battery, the Wi-Fi link and the
// config file. The launcher (APPLaunch) stops drawing while an app runs:
// the app owns the framebuffer until it exits. The framebuffer code is
// HM-01's, which ran on the device (CrealityHiMonitor, 2026-11-23).

#include <cstdint>
#include <string>
#include <vector>

#include "app.h"

namespace cz {

// ---------------------------------------------------------------- framebuffer

class Framebuffer {
public:
    ~Framebuffer(){ close(); }
    // path: a device, or "" to take the first /dev/fbN that is 320 x 170
    // (or 170 x 320), else /dev/fb0. rotate: 0, 90 or 270; -1 = from its shape.
    bool open(const std::string& path, int rotate);
    void close();
    // Copies a w x h native RGB565 frame to the screen, converting the format
    void push(const uint16_t* px, int w, int h);
    std::string describe() const;

private:
    int      fd_ = -1;
    uint8_t* mem_ = nullptr;
    size_t   len_ = 0;
    int      xres_ = 0, yres_ = 0, bpp_ = 0, stride_ = 0;
    int      rshift_ = 11, gshift_ = 5, bshift_ = 0;
    bool     bgr_ = false;
    int      rotate_ = 0;
    std::string path_;
};

// ---------------------------------------------------------------- keyboard

// Every input device with ESC and letter keys. Not grabbed: the launcher
// keeps reading ESC (holding it ends the app).
class Keyboard {
public:
    ~Keyboard(){ close(); }
    bool open();
    void close();
    // The next key press as the app's event (Key::None when there is none).
    // Arrows: the arrow keys, and F / X / Z / C as on the launcher's own
    // screens. Holding an arrow repeats it.
    sp::KeyEvent poll();
    int  devices() const { return static_cast<int>(fds_.size()); }

private:
    std::vector<int> fds_;
    bool shift_ = false;
};

// ---------------------------------------------------------------- system

sp::SysStatus readSystem();     // battery, Wi-Fi bars, IP, clock

// ---------------------------------------------------------------- files

std::string configDir();        // ~/.config/sp01 (XDG_CONFIG_HOME honoured)
std::string configPath();
std::string recordingsDir();    // ~/sp01/recordings
bool        mkdirs(const std::string& dir);
sp::Settings loadConfig();
void         saveConfig(const sp::Settings& s);

}  // namespace cz
