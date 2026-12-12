#pragma once

#include <stdint.h>
#include <string>
#include <vector>

#include "app/settings.h"

namespace litch::platform {
class Pad;
}

namespace litch::ui {

class Renderer;

struct UiJob {
    std::string id;
    std::string filename;
    std::string statusText;
    std::string errorText;
    int64_t done = 0;
    int64_t total = 0;
    int speed = 0;
};

struct UiModel {
    const app::Settings* settings = nullptr;
    std::vector<UiJob> jobs;
    std::vector<std::string> logLines;
    long long freeBytes = -1;
    bool engineReady = false;
    bool engineFailed = false;
    bool resolving = false;
    std::string lastError;
    std::string telegramStatus;  // "@bot" / "(not paired)" suffix / "invalid token" / ...
    std::string pairCodeText;    // "123456 (expires in 4:12)" while unpaired, else ""
    uint64_t frame = 0;
};

struct UiActions {
    bool exit = false;
    bool editDebugUrl = false;
    bool addDebugUrl = false;
    bool toggleSelected = false;
    bool cancelSelected = false;
    int selectedIndex = -1;
};

// Main screen with three tabs (Queue/Settings/Log).
// Queue: job list + progress (Phase 3). Settings: config summary +
// debug URL (full form in Phase 8). Log: app log lines.
class Ui {
public:
    explicit Ui(Renderer& renderer) : renderer_(renderer) {}

    UiActions HandleInput(const platform::Pad& pad);
    void Draw(const UiModel& model);

private:
    Renderer& renderer_;
    int tab_ = 0;      // 0 Queue, 1 Settings, 2 Log
    int selected_ = 0; // index of the selected job in Queue
};

}  // namespace litch::ui
