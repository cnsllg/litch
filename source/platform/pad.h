#pragma once

#include <stdint.h>

#include <orbis/Pad.h>

// DualShock 4 wrapper: button state + edge detection (pressed) per frame.
namespace litch::platform {

class Pad {
public:
    bool Init();
    void Poll();
    bool Available() const { return handle_ >= 0; }
    bool IsPressed(uint32_t button) const { return (pressed_ & button) != 0; }
    bool IsDown(uint32_t button) const { return (down_ & button) != 0; }

private:
    int handle_ = -1;
    uint32_t down_ = 0;
    uint32_t pressed_ = 0;
};

}  // namespace litch::platform
