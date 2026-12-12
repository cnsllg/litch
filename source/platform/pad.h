#pragma once

#include <stdint.h>

#include <atomic>
#include <thread>

#include <orbis/Pad.h>

// DualShock 4 wrapper: button state + edge detection (pressed) per frame.
// Sampling runs on a dedicated thread every 5 ms and latches edges, so a
// tap that starts and ends inside one (slow) render frame is not lost --
// with per-frame sampling only, such taps were silently dropped whenever
// the frame time exceeded the tap duration.
namespace litch::platform {

class Pad {
public:
    Pad() = default;
    Pad(const Pad&) = delete;
    Pad& operator=(const Pad&) = delete;
    ~Pad();

    bool Init();
    // Spawns the sampling thread; call after a successful Init().
    bool StartInputThread();
    void StopInputThread();

    // Drains latched edges + level state for this frame's input handling.
    void Poll();

    bool Available() const { return handle_ >= 0; }
    bool IsPressed(uint32_t button) const { return (pressed_ & button) != 0; }
    bool IsDown(uint32_t button) const { return (down_ & button) != 0; }

private:
    void SampleLoop();

    int handle_ = -1;
    uint32_t down_ = 0;
    uint32_t pressed_ = 0;

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<uint32_t> pendingEdges_{0};
    std::atomic<uint32_t> sampledDown_{0};
};

}  // namespace litch::platform
