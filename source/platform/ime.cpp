#include "platform/ime.h"

namespace litch::platform {

bool ShowTextInput(const char* title, char* buffer, size_t bufferSize) {
    (void)title;
    (void)buffer;
    (void)bufferSize;
    return false;  // TODO Fase 8: wrapper sceImeDialog
}

}  // namespace litch::platform
