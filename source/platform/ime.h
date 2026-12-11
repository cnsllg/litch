#pragma once

#include <stddef.h>

// Text input via sceImeDialog. Phase 3: used for the debug URL;
// other form fields follow in Phase 8. Returns false on cancel/failure.
namespace litch::platform {

bool ShowTextInput(const char* title, char* buffer, size_t bufferSize);

}  // namespace litch::platform
