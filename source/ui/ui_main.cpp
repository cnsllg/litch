#include "ui/ui_main.h"

#include <stdio.h>

#include <orbis/Pad.h>

#include "app/logger.h"
#include "platform/pad.h"
#include "storage/paths.h"
#include "ui/renderer.h"

namespace litch::ui {
namespace {

const Color kBg{0x14, 0x1B, 0x2A};
const Color kPanel{0x0E, 0x13, 0x20};
const Color kRowSel{0x1E, 0x2A, 0x3D};
const Color kBarBg{0x3A, 0x4A, 0x5F};
const Color kText{0xEC, 0xF2, 0xF5};
const Color kDim{0x9A, 0xA6, 0xB3};
const Color kAccent{0x2E, 0xCC, 0x71};
const Color kWarn{0xE8, 0xC8, 0x3A};
const Color kBad{0xE0, 0x3B, 0x3B};
const Color kInfo{0x2E, 0x86, 0xDE};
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

std::string FormatSpeed(int bytesPerSec) { return FormatBytes(bytesPerSec) + "/s"; }

std::string FormatPercent(int64_t done, int64_t total) {
    if (total <= 0) return "--%";
    char buf[32];
    snprintf(buf, sizeof(buf), "%.1f%%", 100.0 * (double)done / (double)total);
    return buf;
}

std::string YesNo(bool v) { return v ? "Yes" : "No"; }

std::string TruncateToWidth(Renderer& r, const std::string& text, int pixelSize, int maxWidth) {
    if (r.TextWidth(text, pixelSize) <= maxWidth) return text;
    std::string out = text;
    while (out.size() > 4 && r.TextWidth(out + "...", pixelSize) > maxWidth) {
        out.pop_back();
    }
    return out + "...";
}

Color StatusColor(const std::string& status) {
    if (status == "complete") return kAccent;
    if (status == "error" || status == "failed_verify") return kBad;
    if (status == "paused") return kWarn;
    if (status == "waiting") return kInfo;
    return kAccent;  // active
}

}  // namespace

UiActions Ui::HandleInput(const platform::Pad& pad) {
    UiActions a;
    if (pad.IsPressed(ORBIS_PAD_BUTTON_L1)) {
        tab_ = (tab_ + 2) % 3;
        app::GetLogger().Info("ui: tab -> %d", tab_);
    }
    if (pad.IsPressed(ORBIS_PAD_BUTTON_R1)) {
        tab_ = (tab_ + 1) % 3;
        app::GetLogger().Info("ui: tab -> %d", tab_);
    }
    if (pad.IsPressed(ORBIS_PAD_BUTTON_OPTIONS)) a.exit = true;
    if (tab_ == 0) {
        if (pad.IsPressed(ORBIS_PAD_BUTTON_UP)) --selected_;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_DOWN)) ++selected_;
        if (selected_ < 0) selected_ = 0;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CROSS)) {
            a.toggleSelected = true;
            a.selectedIndex = selected_;
        }
        if (pad.IsPressed(ORBIS_PAD_BUTTON_SQUARE)) {
            a.cancelSelected = true;
            a.selectedIndex = selected_;
        }
        if (pad.IsPressed(ORBIS_PAD_BUTTON_TRIANGLE)) a.addDebugUrl = true;
    } else if (tab_ == 1) {
        if (pad.IsPressed(ORBIS_PAD_BUTTON_UP) && settingsField_ > 0) --settingsField_;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_DOWN) && settingsField_ < kFieldCount - 1) {
            ++settingsField_;
        }
        if (pad.IsPressed(ORBIS_PAD_BUTTON_LEFT)) a.settingsAdjust = -1;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_RIGHT)) a.settingsAdjust = 1;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CROSS)) a.settingsActivate = true;
    }
    return a;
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
        int contentY = 190;
        if (model.resolving) {
            renderer_.DrawText(40, contentY, 28, kWarn, "Resolving URL...");
            int w = (int)((model.frame * 12) % 1200);
            renderer_.FillRect(40, contentY + 40, 1200, 14, kBarBg);
            renderer_.FillRect(40, contentY + 40, w, 14, kWarn);
            contentY += 90;
        }
        if (!model.lastError.empty()) {
            renderer_.DrawText(40, contentY, 26, kBad,
                               TruncateToWidth(renderer_, model.lastError, 26, 1800));
            contentY += 44;
        }
        if (model.jobs.empty()) {
            renderer_.DrawText(40, contentY, 30, kText, "No downloads yet.");
            renderer_.DrawText(40, contentY + 50, 26, kDim,
                               "Triangle: add from Debug URL (set in Settings)");
            contentY += 130;
        } else {
            if (selected_ >= (int)model.jobs.size()) selected_ = (int)model.jobs.size() - 1;
            if (selected_ < 0) selected_ = 0;
            const int kMaxRows = 7;
            int start = selected_ > 3 ? selected_ - 3 : 0;
            if (start + kMaxRows > (int)model.jobs.size())
                start = (int)model.jobs.size() > kMaxRows ? (int)model.jobs.size() - kMaxRows : 0;
            int y = contentY;
            for (int idx = start; idx < (int)model.jobs.size() && idx < start + kMaxRows; ++idx) {
                const UiJob& j = model.jobs[idx];
                if (idx == selected_) renderer_.FillRect(24, y - 10, 1872, 104, kRowSel);
                std::string name = TruncateToWidth(renderer_, j.filename, 30, 1250);
                renderer_.DrawText(40, y, 30, kText, name);
                std::string info;
                if (j.statusText == "error" || j.statusText == "failed_verify") {
                    info = "error: " + (j.errorText.empty() ? j.statusText : j.errorText);
                } else if (j.statusText == "install_failed") {
                    info = "install failed: " +
                           (j.errorText.empty() ? j.statusText : j.errorText);
                } else if (j.statusText == "installed") {
                    info = "installed " + FormatBytes(j.total);
                } else if (j.statusText == "installing") {
                    info = "installing...";
                } else if (j.statusText == "complete") {
                    info = "complete " + FormatBytes(j.total);
                } else {
                    info = j.statusText + "  " + FormatPercent(j.done, j.total) + "  " +
                           FormatSpeed(j.speed);
                }
                renderer_.DrawText(1450, y + 2, 26, kDim,
                                   TruncateToWidth(renderer_, info, 26, 430));
                double frac = j.total > 0 ? (double)j.done / (double)j.total : 0;
                if (frac < 0) frac = 0;
                if (frac > 1) frac = 1;
                renderer_.FillRect(40, y + 52, 1840, 16, kBarBg);
                renderer_.FillRect(40, y + 52, (int)(1840 * frac), 16, StatusColor(j.statusText));
                y += 110;
            }
            contentY = y + 10;
        }
        std::string dir = s && !s->download_dir.empty() ? s->download_dir
                                                       : paths::DownloadsDir();
        renderer_.DrawText(40, contentY, 28, kText, "Download dir: " + dir);
        renderer_.DrawText(40, contentY + 50, 28, kText,
                           "Free space: " + FormatBytes(model.freeBytes));
    } else if (tab_ == 1) {
        renderer_.DrawText(40, 130, 36, kText, "Settings");
        if (s) {
            struct Row {
                std::string text;
                int field;  // SettingsField, or -1 for display-only rows
            };
            std::vector<Row> rows;
            char line[512];
            rows.push_back({"Config file: " + paths::ConfigPath(), -1});
            rows.push_back({"Bot token: " + app::MaskSecret(s->bot_token) + "  (X: edit)", kFieldToken});
            snprintf(line, sizeof(line), "Chat ID: %lld%s", s->allowed_chat_id,
                     s->allowed_chat_id == 0 ? " (not paired)" : "");
            rows.push_back({line, -1});
            rows.push_back({"Telegram: " +
                                (model.telegramStatus.empty() ? std::string("(off)")
                                                              : model.telegramStatus),
                            -1});
            rows.push_back({"Test bot connection: " +
                                (model.telegramTestStatus.empty() ? std::string("(X to test)")
                                                                  : model.telegramTestStatus),
                            kFieldTest});
            if (!model.pairCodeText.empty()) {
                rows.push_back({"Pairing code: " + model.pairCodeText, -1});
            }
            snprintf(line, sizeof(line), "Max concurrent: %d  (Left/Right)", s->max_concurrent);
            rows.push_back({line, kFieldConcurrent});
            snprintf(line, sizeof(line), "Split (connections/file): %d  (Left/Right)", s->split);
            rows.push_back({line, kFieldSplit});
            rows.push_back({"Auto-install: " + YesNo(s->auto_install) + "  (X: toggle)",
                            kFieldAutoInstall});
            rows.push_back({"Delete pkg after install: " + YesNo(s->delete_pkg_after_install) +
                                "  (X: toggle)",
                            kFieldDeletePkg});
            rows.push_back({"Download dir: " + (s->download_dir.empty()
                                                     ? paths::DownloadsDir()
                                                     : s->download_dir),
                            -1});
            std::string dbg = s->debug_url.empty()
                                  ? std::string("(not set)")
                                  : TruncateToWidth(renderer_, s->debug_url, 30, 1000);
            rows.push_back({"Debug URL: " + dbg + "  (X: edit)", kFieldDebugUrl});

            int y = 205;
            for (const auto& row : rows) {
                if (row.field == settingsField_) {
                    renderer_.FillRect(24, y - 8, 1390, 44, kRowSel);
                }
                renderer_.DrawText(40, y, 30, kText, row.text);
                y += 48;
            }

            if (!model.noticeText.empty()) {
                renderer_.DrawText(40, y + 6, 26, kAccent,
                                   TruncateToWidth(renderer_, model.noticeText, 26, 1350));
                y += 44;
            }

            // Web configuration QR (right side): scan with the phone to
            // open the config page; URL split so the token stays visible.
            if (!model.qrRows.empty() && !model.webUrlText.empty()) {
                const int scale = 8;
                const int quiet = 2;
                const int n = (int)model.qrRows.size();
                const int qrX = 1470;
                const int qrY = 205;
                const int qrPx = (n + quiet * 2) * scale;
                renderer_.FillRect(qrX, qrY, qrPx, qrPx, Color{255, 255, 255});
                for (int r = 0; r < n; ++r) {
                    const std::string& rowStr = model.qrRows[(size_t)r];
                    for (int c = 0; c < (int)rowStr.size() && c < n; ++c) {
                        if (rowStr[(size_t)c] == '#') {
                            renderer_.FillRect(qrX + (c + quiet) * scale,
                                               qrY + (r + quiet) * scale, scale, scale,
                                               Color{0, 0, 0});
                        }
                    }
                }
                std::string url = model.webUrlText;
                std::string line1 = url;
                std::string line2;
                size_t cut = url.find("/c/");
                if (cut != std::string::npos) {
                    line1 = url.substr(0, cut + 3);
                    line2 = url.substr(cut + 3);
                }
                renderer_.DrawText(qrX, qrY + qrPx + 18, 24, kDim, line1);
                if (!line2.empty()) {
                    renderer_.DrawText(qrX, qrY + qrPx + 52, 24, kText, line2);
                }
            }

            renderer_.DrawText(
                40, 930, 24, kDim,
                "New bot: Telegram > @BotFather > /newbot > copy the token here (or scan the QR).");
            renderer_.DrawText(
                40, 962, 24, kDim,
                "Pairing: send any message to your bot, read the code above, reply /pair <code>.");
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
            renderer_.DrawText(40, 200, 28, kDim, "(empty)");
        }
    }

    // Footer per tab
    renderer_.FillRect(0, 1010, 1920, 3, kDim);
    const char* footer = "L1/R1 tab | Options exit";
    if (tab_ == 0) footer = "L1/R1 tab | X pause/resume/install | Square cancel | Triangle add | Options exit";
    if (tab_ == 1) footer = "L1/R1 tab | Up/Down select | X confirm | Left/Right adjust | Options exit";
    renderer_.DrawText(40, 1026, 24, kDim, footer);
}

}  // namespace litch::ui
