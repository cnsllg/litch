#include "ui/ui_main.h"

#include <stdio.h>

#include <orbis/Pad.h>

#include "platform/pad.h"
#include "storage/paths.h"
#include "ui/renderer.h"

namespace litch::ui {
namespace {

const Color kBg{0x14, 0x1B, 0x2A};
const Color kPanel{0x0E, 0x13, 0x20};
const Color kText{0xEC, 0xF2, 0xF5};
const Color kDim{0x9A, 0xA6, 0xB3};
const Color kAccent{0x2E, 0xCC, 0x71};
const Color kWarn{0xE8, 0xC8, 0x3A};
const Color kBad{0xE0, 0x3B, 0x3B};
const Color kTabSel{0x1E, 0x3A, 0x2A};

std::string FormatBytes(long long bytes) {
    if (bytes < 0) return "unknown";
    char buf[64];
    if (bytes >= (1LL << 30)) {
        snprintf(buf, sizeof(buf), "%.2f GiB", bytes / 1073741824.0);
    } else if (bytes >= (1LL << 20)) {
        snprintf(buf, sizeof(buf), "%.1f MiB", bytes / 1048576.0);
    } else {
        snprintf(buf, sizeof(buf), "%lld B", bytes);
    }
    return buf;
}

std::string YesNo(bool v) { return v ? "Yes" : "No"; }

}  // namespace

bool Ui::HandleInput(const platform::Pad& pad) {
    if (pad.IsPressed(ORBIS_PAD_BUTTON_L1)) tab_ = (tab_ + 2) % 3;
    if (pad.IsPressed(ORBIS_PAD_BUTTON_R1)) tab_ = (tab_ + 1) % 3;
    return pad.IsPressed(ORBIS_PAD_BUTTON_OPTIONS);
}

void Ui::Draw(const UiModel& model) {
    renderer_.Clear(kBg);

    // Header
    renderer_.FillRect(0, 0, 1920, 92, kPanel);
    renderer_.DrawText(40, 20, 48, kText, "Litch");
    const char* tabs[3] = {"Queue", "Settings", "Log"};
    int tx = 420;
    for (int i = 0; i < 3; ++i) {
        int w = renderer_.TextWidth(tabs[i], 32);
        if (i == tab_) renderer_.FillRect(tx - 14, 18, w + 28, 56, kTabSel);
        renderer_.DrawText(tx, 28, 32, i == tab_ ? kText : kDim, tabs[i]);
        tx += w + 64;
    }
    if (model.engineFailed) {
        renderer_.DrawText(1520, 30, 28, kBad, "Engine: FAILED");
    } else if (model.engineReady) {
        renderer_.DrawText(1520, 30, 28, kAccent, "Engine: ready");
    } else {
        renderer_.DrawText(1520, 30, 28, kWarn, "Engine: starting");
    }

    const app::Settings* s = model.settings;
    if (tab_ == 0) {
        renderer_.DrawText(40, 130, 36, kText, "Downloads");
        char line[256];
        snprintf(line, sizeof(line), "Jobs: %zu", model.jobCount);
        renderer_.DrawText(40, 210, 30, kText, line);
        if (model.jobCount == 0) {
            renderer_.DrawText(40, 280, 30, kText, "No downloads yet.");
            renderer_.DrawText(40, 330, 26, kDim,
                               "(Fase 3: kirim link dari Telegram untuk mulai)");
        }
        std::string dir = s && !s->download_dir.empty() ? s->download_dir
                                                       : paths::DownloadsDir();
        renderer_.DrawText(40, 420, 28, kText, "Download dir: " + dir);
        renderer_.DrawText(40, 470, 28, kText, "Free space: " + FormatBytes(model.freeBytes));
    } else if (tab_ == 1) {
        renderer_.DrawText(40, 130, 36, kText, "Settings");
        if (s) {
            char line[512];
            int y = 210;
            auto row = [&](const std::string& text) {
                renderer_.DrawText(40, y, 30, kText, text);
                y += 48;
            };
            row("Config file: " + paths::ConfigPath());
            row("Bot token: " + app::MaskSecret(s->bot_token));
            snprintf(line, sizeof(line), "Chat ID: %lld%s", s->allowed_chat_id,
                     s->allowed_chat_id == 0 ? " (not paired)" : "");
            row(line);
            row("Pixeldrain API key: " + app::MaskSecret(s->pixeldrain_api_key));
            snprintf(line, sizeof(line), "Max concurrent: %d", s->max_concurrent);
            row(line);
            snprintf(line, sizeof(line), "Split (connections/file): %d", s->split);
            row(line);
            row("Auto-install: " + YesNo(s->auto_install));
            row("Delete pkg after install: " + YesNo(s->delete_pkg_after_install));
            row("Download dir: " + (s->download_dir.empty() ? paths::DownloadsDir()
                                                            : s->download_dir));
            renderer_.DrawText(40, y + 16, 26, kDim,
                               "(Edit via config.json di FTP/USB untuk sekarang; form layar di Fase 8)");
        }
    } else {
        renderer_.DrawText(40, 130, 36, kText, "Log");
        int y = 190;
        for (const auto& l : model.logLines) {
            if (y > 990) break;
            renderer_.DrawText(40, y, 24, kText, l);
            y += 32;
        }
        if (model.logLines.empty()) {
            renderer_.DrawText(40, 200, 28, kDim, "(kosong)");
        }
    }

    // Footer
    renderer_.FillRect(0, 1010, 1920, 3, kDim);
    renderer_.DrawText(40, 1026, 26, kDim, "L1/R1: tab    Options: exit");
}

}  // namespace litch::ui
