#pragma once

// Sound out through ALSA's `aplay` (no libasound linked in: the binary
// stays static): stereo 16-bit at 48 kHz into its stdin. The CardputerZero's
// ALSA default is HDMI; the speaker / headphone jack is the ES8389 card,
// so the first card whose id has no "hdmi" is used (as HM-01 does). The
// codec moves the sound to the jack when headphones are plugged in.
//
// A writer thread feeds aplay from a ring. aplay's blocking pipe paces it
// at the codec's clock; the dongle's clock differs by some ppm, so the
// writer drops or repeats one frame now and then to keep the ring near
// its target. Recording (WAV) taps the same audio.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cz {

class AudioOut {
public:
    ~AudioOut();
    bool start();
    void stop();
    void write(const int16_t* stereo, size_t frames);
    std::string device() const { return device_; }

    bool        startRecording(const std::string& path);
    void        stopRecording();
    bool        recording() const;
    uint32_t    recordedSeconds() const;
    std::string recordingFile() const;

    static std::string findDevice();   // "-D plughw:CARD=...,DEV=0" or ""

private:
    void writer();

    std::string             device_;
    std::thread             th_;
    std::atomic<bool>       run_{false};
    std::mutex              m_;
    std::vector<int16_t>    ring_;      // stereo frames
    size_t                  head_ = 0, frames_ = 0;
    // recording
    mutable std::mutex      rm_;
    FILE*                   rec_ = nullptr;
    uint32_t                recBytes_ = 0;
    std::string             recPath_;
};

}  // namespace cz
