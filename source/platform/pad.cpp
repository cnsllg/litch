#include "platform/pad.h"

#include <chrono>

#include <orbis/UserService.h>

namespace litch::platform {

Pad::~Pad() { StopInputThread(); }

bool Pad::Init() {
    if (scePadInit() != 0) return false;
    OrbisUserServiceInitializeParams param;
    param.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    if (sceUserServiceInitialize(&param) != 0) return false;
    int32_t user_id = -1;
    if (sceUserServiceGetInitialUser(&user_id) != 0) return false;
    handle_ = scePadOpen(user_id, 0, 0, nullptr);
    return handle_ >= 0;
}

bool Pad::StartInputThread() {
    if (handle_ < 0 || running_.load()) return false;
    running_.store(true);
    thread_ = std::thread([this]() { SampleLoop(); });
    return true;
}

void Pad::StopInputThread() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

void Pad::SampleLoop() {
    uint32_t prev = 0;
    while (running_.load()) {
        OrbisPadData data;
        if (scePadReadState(handle_, &data) == 0) {
            uint32_t buttons = data.buttons;
            pendingEdges_.fetch_or(buttons & ~prev);
            prev = buttons;
            sampledDown_.store(buttons);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void Pad::Poll() {
    pressed_ = pendingEdges_.exchange(0);
    down_ = sampledDown_.load();
    if (handle_ < 0) {
        pressed_ = 0;
        down_ = 0;
    }
}

}  // namespace litch::platform
