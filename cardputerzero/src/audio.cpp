#include "audio.hpp"

#include <cctype>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

#include "settings.h"

namespace cz {

namespace {
constexpr int    kRate = 48000;
constexpr size_t kRingFrames = kRate;          // 1 s at most
constexpr size_t kChunk = 480;                 // 10 ms per write
constexpr size_t kTarget = kRate * 60 / 1000;  // aim for 60 ms queued
constexpr size_t kSlack = kRate * 40 / 1000;
}  // namespace

AudioOut::~AudioOut(){
    stop();
    stopRecording();
}

std::string AudioOut::findDevice(){
    std::string device;
    if (FILE* c = fopen("/proc/asound/cards", "r")){
        char line[256];
        while (fgets(line, sizeof(line), c)){
            char id[64];
            if (sscanf(line, " %*d [%63[^] ]", id) != 1) continue;
            std::string lower(id);
            for (char& ch : lower) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
            if (lower.find("hdmi") == std::string::npos){
                device = std::string("-D plughw:CARD=") + id + ",DEV=0";
                break;
            }
        }
        fclose(c);
    }
    return device;
}

bool AudioOut::start(){
    if (run_) return true;
    device_ = findDevice();
    ring_.assign(kRingFrames * 2, 0);
    head_ = frames_ = 0;
    run_ = true;
    th_ = std::thread(&AudioOut::writer, this);
    return true;
}

void AudioOut::stop(){
    if (!run_) return;
    run_ = false;
    if (th_.joinable()) th_.join();
}

void AudioOut::write(const int16_t* stereo, size_t frames){
    {
        std::lock_guard<std::mutex> l(rm_);
        if (rec_ && frames){
            recBytes_ += static_cast<uint32_t>(fwrite(stereo, 4, frames, rec_) * 4);
        }
    }
    if (!run_) return;
    std::lock_guard<std::mutex> l(m_);
    for (size_t i = 0; i < frames; i++){
        if (frames_ == kRingFrames){   // full: the oldest frame goes
            head_ = (head_ + 1) % kRingFrames;
            frames_--;
        }
        const size_t at = (head_ + frames_) % kRingFrames;
        ring_[2 * at] = stereo[2 * i];
        ring_[2 * at + 1] = stereo[2 * i + 1];
        frames_++;
    }
}

void AudioOut::writer(){
    FILE* pipe = nullptr;
    bool primed = false;
    std::vector<int16_t> chunk(kChunk * 2);
    while (run_){
        if (!pipe){
            const std::string cmd = "aplay -q " + device_ + " -t raw -f S16_LE -r 48000 -c 2 -B 100000 - 2>/dev/null";
            pipe = popen(cmd.c_str(), "w");
            if (!pipe){
                std::this_thread::sleep_for(std::chrono::seconds(1));
                continue;
            }
            setvbuf(pipe, nullptr, _IONBF, 0);
#ifdef F_SETPIPE_SZ
            fcntl(fileno(pipe), F_SETPIPE_SZ, 4096);   // ~21 ms in the pipe, not 340
#endif
        }
        {
            std::lock_guard<std::mutex> l(m_);
            // Start (and restart after running dry) only with the target
            // queued, so a slow start does not stutter
            if (!primed && frames_ >= kTarget) primed = true;
            if (primed && frames_ < kChunk) primed = false;
            if (!primed){
                for (size_t i = 0; i < 2 * kChunk; i++) chunk[i] = 0;
            } else {
                // The dongle's clock against the codec's: one frame more or
                // less per chunk keeps the queue near the target
                const bool skip = frames_ > kTarget + kSlack;
                const bool repeat = frames_ < kTarget - kSlack;
                if (skip){
                    head_ = (head_ + 1) % kRingFrames;
                    frames_--;
                }
                const size_t take = repeat ? kChunk - 1 : kChunk;
                for (size_t i = 0; i < take; i++){
                    chunk[2 * i] = ring_[2 * head_];
                    chunk[2 * i + 1] = ring_[2 * head_ + 1];
                    head_ = (head_ + 1) % kRingFrames;
                    frames_--;
                }
                if (repeat){
                    chunk[2 * (kChunk - 1)] = chunk[2 * (kChunk - 2)];
                    chunk[2 * (kChunk - 1) + 1] = chunk[2 * (kChunk - 2) + 1];
                }
            }
        }
        if (fwrite(chunk.data(), 4, kChunk, pipe) != kChunk){
            pclose(pipe);
            pipe = nullptr;
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }
    if (pipe) pclose(pipe);
}

bool AudioOut::startRecording(const std::string& path){
    std::lock_guard<std::mutex> l(rm_);
    if (rec_) return true;
    rec_ = fopen(path.c_str(), "wb");
    if (!rec_) return false;
    uint8_t h[44];
    sp::wavHeader(h, kRate, 2, 0);
    fwrite(h, 1, sizeof(h), rec_);
    recBytes_ = 0;
    recPath_ = path;
    return true;
}

void AudioOut::stopRecording(){
    std::lock_guard<std::mutex> l(rm_);
    if (!rec_) return;
    uint8_t h[44];
    sp::wavHeader(h, kRate, 2, recBytes_);
    fseek(rec_, 0, SEEK_SET);
    fwrite(h, 1, sizeof(h), rec_);
    fclose(rec_);
    rec_ = nullptr;
}

bool AudioOut::recording() const {
    std::lock_guard<std::mutex> l(rm_);
    return rec_ != nullptr;
}

uint32_t AudioOut::recordedSeconds() const {
    std::lock_guard<std::mutex> l(rm_);
    return recBytes_ / (kRate * 4);
}

std::string AudioOut::recordingFile() const {
    std::lock_guard<std::mutex> l(rm_);
    return recPath_;
}

}  // namespace cz
