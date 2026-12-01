#include "platform.hpp"

#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cz {

// ---------------------------------------------------------------- framebuffer

bool Framebuffer::open(const std::string& path, int rotate){
    close();
    std::vector<std::string> candidates;
    if (!path.empty()){
        candidates.push_back(path);
    } else {
        for (int i = 0; i < 4; i++){
            char p[16];
            snprintf(p, sizeof(p), "/dev/fb%d", i);
            candidates.push_back(p);
        }
    }
    std::string chosen;
    fb_var_screeninfo var{};
    for (const std::string& c : candidates){
        const int fd = ::open(c.c_str(), O_RDWR);
        if (fd < 0) continue;
        fb_var_screeninfo v{};
        if (ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0){
            const bool panel = (v.xres == 320 && v.yres == 170) || (v.xres == 170 && v.yres == 320);
            if (panel || !path.empty() || chosen.empty()){
                if (!chosen.empty()) ::close(fd_);
                chosen = c;
                fd_ = fd;
                var = v;
                if (panel || !path.empty()) break;
                continue;
            }
        }
        ::close(fd);
    }
    if (fd_ < 0) return false;
    fb_fix_screeninfo fix{};
    if (ioctl(fd_, FBIOGET_FSCREENINFO, &fix) != 0){
        close();
        return false;
    }
    path_ = chosen;
    xres_ = static_cast<int>(var.xres);
    yres_ = static_cast<int>(var.yres);
    bpp_ = static_cast<int>(var.bits_per_pixel);
    stride_ = static_cast<int>(fix.line_length);
    rshift_ = static_cast<int>(var.red.offset);
    gshift_ = static_cast<int>(var.green.offset);
    bshift_ = static_cast<int>(var.blue.offset);
    bgr_ = bpp_ == 16 && var.red.offset == 0;
    rotate_ = rotate >= 0 ? rotate : (xres_ < yres_ ? 90 : 0);
    len_ = fix.smem_len ? fix.smem_len : static_cast<size_t>(stride_) * yres_;
    void* m = mmap(nullptr, len_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (m == MAP_FAILED){
        close();
        return false;
    }
    mem_ = static_cast<uint8_t*>(m);
    return true;
}

void Framebuffer::close(){
    if (mem_){
        munmap(mem_, len_);
        mem_ = nullptr;
    }
    if (fd_ >= 0){
        ::close(fd_);
        fd_ = -1;
    }
}

std::string Framebuffer::describe() const {
    char s[160];
    snprintf(s, sizeof(s), "%s %dx%d %d bpp stride %d, red/green/blue at bit %d/%d/%d%s, rotate %d", path_.c_str(),
             xres_, yres_, bpp_, stride_, rshift_, gshift_, bshift_, bgr_ ? " (bgr)" : "", rotate_);
    return s;
}

void Framebuffer::push(const uint16_t* px, int w, int h){
    if (!mem_) return;
    // The common case: the panel as it is, 16 bpp RGB565 -> one row copy each
    if (rotate_ == 0 && bpp_ == 16 && !bgr_ && rshift_ == 11 && w <= xres_){
        for (int y = 0; y < h && y < yres_; y++) memcpy(mem_ + static_cast<size_t>(y) * stride_, px + y * w, w * 2);
        return;
    }
    for (int y = 0; y < h; y++){
        for (int x = 0; x < w; x++){
            int dx = x, dy = y;
            if (rotate_ == 90){
                dx = xres_ - 1 - y;
                dy = x;
            } else if (rotate_ == 270){
                dx = y;
                dy = yres_ - 1 - x;
            }
            if (dx < 0 || dy < 0 || dx >= xres_ || dy >= yres_) continue;
            const uint16_t c = px[y * w + x];
            uint8_t* p = mem_ + static_cast<size_t>(dy) * stride_;
            if (bpp_ == 16){
                uint16_t v = c;
                if (bgr_) v = static_cast<uint16_t>(((c & 0x1F) << 11) | (c & 0x07E0) | (c >> 11));
                reinterpret_cast<uint16_t*>(p)[dx] = v;
            } else if (bpp_ == 32 || bpp_ == 24){
                const uint32_t r = ((c >> 11) & 31) * 255 / 31;
                const uint32_t g = ((c >> 5) & 63) * 255 / 63;
                const uint32_t b = (c & 31) * 255 / 31;
                if (bpp_ == 32){
                    reinterpret_cast<uint32_t*>(p)[dx] = (r << rshift_) | (g << gshift_) | (b << bshift_);
                } else {
                    uint8_t* q = p + dx * 3;
                    q[rshift_ / 8] = static_cast<uint8_t>(r);
                    q[gshift_ / 8] = static_cast<uint8_t>(g);
                    q[bshift_ / 8] = static_cast<uint8_t>(b);
                }
            }
        }
    }
}

// ---------------------------------------------------------------- keyboard

namespace {
bool testBit(const unsigned long* bits, int bit){
    return (bits[bit / (8 * sizeof(long))] >> (bit % (8 * sizeof(long)))) & 1;
}

char letterOf(int code){
    static const struct {
        int code;
        char ch;
    } kMap[] = {{KEY_A, 'A'}, {KEY_B, 'B'}, {KEY_D, 'D'}, {KEY_E, 'E'}, {KEY_G, 'G'}, {KEY_H, 'H'},
                {KEY_I, 'I'}, {KEY_J, 'J'}, {KEY_K, 'K'}, {KEY_L, 'L'}, {KEY_M, 'M'}, {KEY_N, 'N'},
                {KEY_O, 'O'}, {KEY_P, 'P'}, {KEY_Q, 'Q'}, {KEY_R, 'R'}, {KEY_S, 'S'}, {KEY_T, 'T'},
                {KEY_U, 'U'}, {KEY_V, 'V'}, {KEY_W, 'W'}, {KEY_Y, 'Y'},
                {KEY_1, '1'}, {KEY_2, '2'}, {KEY_3, '3'}, {KEY_4, '4'}, {KEY_5, '5'}, {KEY_6, '6'},
                {KEY_7, '7'}, {KEY_8, '8'}, {KEY_9, '9'}, {KEY_0, '0'}, {KEY_DOT, '.'}, {KEY_MINUS, '-'},
                {KEY_EQUAL, '='}, {KEY_KPMINUS, '-'}, {KEY_KPPLUS, '+'}, {KEY_KPDOT, '.'}, {KEY_KP0, '0'},
                {KEY_KP1, '1'}, {KEY_KP2, '2'}, {KEY_KP3, '3'}, {KEY_KP4, '4'}, {KEY_KP5, '5'},
                {KEY_KP6, '6'}, {KEY_KP7, '7'}, {KEY_KP8, '8'}, {KEY_KP9, '9'}};
    for (const auto& m : kMap){
        if (m.code == code) return m.ch;
    }
    return 0;
}
}  // namespace

bool Keyboard::open(){
    close();
    for (int i = 0; i < 32; i++){
        char p[32];
        snprintf(p, sizeof(p), "/dev/input/event%d", i);
        const int fd = ::open(p, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned long keys[(KEY_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) >= 0 && testBit(keys, KEY_ESC) && testBit(keys, KEY_A)){
            fds_.push_back(fd);
        } else {
            ::close(fd);
        }
    }
    return !fds_.empty();
}

void Keyboard::close(){
    for (int fd : fds_) ::close(fd);
    fds_.clear();
}

sp::KeyEvent Keyboard::poll(){
    sp::KeyEvent k;
    for (int fd : fds_){
        input_event e;
        while (read(fd, &e, sizeof(e)) == static_cast<ssize_t>(sizeof(e))){
            if (e.type != EV_KEY) continue;
            if (e.code == KEY_LEFTSHIFT || e.code == KEY_RIGHTSHIFT){
                shift_ = e.value != 0;
                continue;
            }
            if (e.value == 0) continue;   // releases
            const bool repeat = e.value == 2;
            sp::Key key = sp::Key::None;
            switch (e.code){
                case KEY_UP:
                case KEY_F: key = sp::Key::Up; break;
                case KEY_DOWN:
                case KEY_X: key = sp::Key::Down; break;
                case KEY_LEFT:
                case KEY_Z: key = sp::Key::Left; break;
                case KEY_RIGHT:
                case KEY_C: key = sp::Key::Right; break;
                default: break;
            }
            if (key != sp::Key::None){
                k.key = key;   // arrows repeat while held
                return k;
            }
            if (repeat) continue;
            switch (e.code){
                case KEY_ESC: k.key = sp::Key::Esc; return k;
                case KEY_ENTER:
                case KEY_KPENTER: k.key = sp::Key::Enter; return k;
                case KEY_TAB: k.key = shift_ ? sp::Key::BackTab : sp::Key::Tab; return k;
                case KEY_BACKSPACE:
                case KEY_DELETE: k.key = sp::Key::Backspace; return k;
                case KEY_SPACE: k.key = sp::Key::Space; return k;
                case KEY_SLASH:
                case KEY_HELP:
                case KEY_F1:
                    k.key = sp::Key::Char;
                    k.ch = (e.code == KEY_SLASH && !shift_) ? '/' : '?';
                    return k;
                default: break;
            }
            const char c = letterOf(e.code);
            if (c){
                k.key = sp::Key::Char;
                k.ch = (c == '=' && shift_) ? '+' : c;
                return k;
            }
        }
    }
    return k;
}

// ---------------------------------------------------------------- system

namespace {
std::string readFile(const std::string& path){
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return "";
    char buf[256];
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    std::string s(buf);
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
}  // namespace

sp::SysStatus readSystem(){
    sp::SysStatus s;
    if (DIR* d = opendir("/sys/class/power_supply")){
        while (dirent* e = readdir(d)){
            if (e->d_name[0] == '.') continue;
            const std::string base = std::string("/sys/class/power_supply/") + e->d_name;
            if (readFile(base + "/type") != "Battery") continue;
            const std::string cap = readFile(base + "/capacity");
            if (cap.empty()) continue;
            int p = atoi(cap.c_str());
            s.battery = p < 0 ? 0 : (p > 100 ? 100 : p);
            const std::string st = readFile(base + "/status");
            s.charging = st == "Charging" || st == "Full";
            break;
        }
        closedir(d);
    }
    if (FILE* f = fopen("/proc/net/wireless", "r")){
        char line[256];
        while (fgets(line, sizeof(line), f)){
            char name[32];
            float link, level;
            if (sscanf(line, " %31[^:]: %*x %f %f", name, &link, &level) == 3){
                const int dbm = static_cast<int>(level);
                s.wifiBars = dbm > -55 ? 4 : dbm > -65 ? 3 : dbm > -75 ? 2 : dbm > -85 ? 1 : 0;
                break;
            }
        }
        fclose(f);
    }
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) == 0){
        for (ifaddrs* i = list; i; i = i->ifa_next){
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
            if (!(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
            inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr, s.ip, sizeof(s.ip));
            if (strncmp(i->ifa_name, "wlan", 4) == 0) break;
        }
        freeifaddrs(list);
    }
    const time_t t = time(nullptr);
    struct tm tm;
    if (t > 1700000000 && localtime_r(&t, &tm)) snprintf(s.clock, sizeof(s.clock), "%02d:%02d", tm.tm_hour, tm.tm_min);
    return s;
}

// ---------------------------------------------------------------- files

std::string configDir(){
    const char* xdg = getenv("XDG_CONFIG_HOME");
    const char* home = getenv("HOME");
    if (xdg && *xdg) return std::string(xdg) + "/sp01";
    if (home && *home) return std::string(home) + "/.config/sp01";
    return "/var/tmp/sp01";
}

std::string configPath(){
    return configDir() + "/sp01.conf";
}

std::string recordingsDir(){
    const char* home = getenv("HOME");
    return std::string(home && *home ? home : "/var/tmp") + "/sp01/recordings";
}

bool mkdirs(const std::string& dir){
    for (size_t i = 1; i <= dir.size(); i++){
        if (i == dir.size() || dir[i] == '/') mkdir(dir.substr(0, i).c_str(), 0755);
    }
    struct stat st;
    return stat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

sp::Settings loadConfig(){
    sp::Settings s;
    FILE* f = fopen(configPath().c_str(), "r");
    if (!f) return s;
    std::string text;
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    sp::loadSettings(text, s);
    return s;
}

void saveConfig(const sp::Settings& s){
    mkdirs(configDir());
    const std::string path = configPath();
    const std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return;
    const std::string text = sp::saveSettings(s);
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
    rename(tmp.c_str(), path.c_str());
}

}  // namespace cz
