#include "platform/pad.h"

#include <orbis/UserService.h>

namespace litch::platform {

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

void Pad::Poll() {
    pressed_ = 0;
    if (handle_ < 0) {
        down_ = 0;
        return;
    }
    OrbisPadData data;
    if (scePadReadState(handle_, &data) != 0) {
        down_ = 0;
        return;
    }
    pressed_ = data.buttons & ~down_;
    down_ = data.buttons;
}

}  // namespace litch::platform
