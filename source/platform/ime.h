#pragma once

#include <stddef.h>

// Input teks via sceImeDialog. Fase 8 (form Settings penuh).
// Fase 2: stub — selalu mengembalikan false (belum diimplementasikan).
namespace litch::platform {

bool ShowTextInput(const char* title, char* buffer, size_t bufferSize);

}  // namespace litch::platform
