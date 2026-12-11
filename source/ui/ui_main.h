#pragma once

#include <string>
#include <vector>

#include "app/settings.h"

namespace litch::platform {
class Pad;
}

namespace litch::ui {

class Renderer;

struct UiModel {
    const app::Settings* settings = nullptr;
    std::vector<std::string> logLines;
    long long freeBytes = -1;
    bool engineReady = false;
    bool engineFailed = false;
    size_t jobCount = 0;
};

// Layar utama tiga tab (Queue/Settings/Log) — Fase 2: tampilan statis +
// navigasi tab. Daftar job nyata datang di Fase 3.
class Ui {
public:
    explicit Ui(Renderer& renderer) : renderer_(renderer) {}

    // Tangani input satu frame. Return true bila user meminta keluar
    // (tombol Options ditekan).
    bool HandleInput(const platform::Pad& pad);
    void Draw(const UiModel& model);

private:
    Renderer& renderer_;
    int tab_ = 0;  // 0 Queue, 1 Settings, 2 Log
};

}  // namespace litch::ui
