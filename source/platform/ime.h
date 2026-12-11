#pragma once

#include <stddef.h>

// Input teks via sceImeDialog. Fase 3: dipakai untuk URL debug;
// field form lain menyusul di Fase 8. Mengembalikan false bila batal/gagal.
namespace litch::platform {

bool ShowTextInput(const char* title, char* buffer, size_t bufferSize);

}  // namespace litch::platform
