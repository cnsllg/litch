#include "ui/ui_main.h"

#include "app/i18n.h"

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
// UI overhaul (mockup v2): panel/tile tones distinct from the base bg.
const Color kPanelBg{0x1A, 0x24, 0x34};
const Color kTileBg{0x21, 0x2E, 0x44};
const Color kTileSel{0x26, 0x38, 0x5C};
const Color kSetRowBg{0x1D, 0x2A, 0x3E};
const Color kSetRowSel{0x26, 0x38, 0x5C};
const Color kTileText{0x9F, 0xC6, 0xEE};
const Color kTileRarBg{0x3D, 0x2B, 0x1C};
const Color kTileRarText{0xE8, 0xC8, 0x3A};
const Color kWhite{0xFF, 0xFF, 0xFF};
const Color kBlack{0x00, 0x00, 0x00};
const Color kDivider{0x2A, 0x38, 0x4C};

std::string FormatBytes(long long bytes) {
    if (bytes < 0) return app::T("unknown");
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

std::string YesNo(bool v) { return app::T(v ? "Yes" : "No"); }

std::string TruncateToWidth(Renderer& r, const std::string& text, int pixelSize, int maxWidth) {
    if (r.TextWidth(text, pixelSize) <= maxWidth) return text;
    std::string out = text;
    while (out.size() > 4 && r.TextWidth(out + "...", pixelSize) > maxWidth) {
        out.pop_back();
    }
    return out + "...";
}

std::string HostLabel(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 3);
    size_t sep = rest.find("::");
    if (sep != std::string::npos) rest = rest.substr(0, sep);
    size_t end = rest.find_first_of("/?#");
    std::string host = end == std::string::npos ? rest : rest.substr(0, end);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    size_t colon = host.rfind(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    return host;
}

std::string FormatEta(int64_t done, int64_t total, int speed) {
    if (speed <= 0 || total <= done) return "";
    long long secs = (total - done) / speed;
    char buf[32];
    if (secs < 60) {
        snprintf(buf, sizeof(buf), "~%llds", secs);
    } else if (secs < 3600) {
        snprintf(buf, sizeof(buf), "~%lldm %02llds", secs / 60, secs % 60);
    } else {
        snprintf(buf, sizeof(buf), "~%lldh %02lldm", secs / 3600, (secs % 3600) / 60);
    }
    return buf;
}

// Greedy character wrap into at most maxLines lines fitting maxWidth;
// the last line is ellipsized when the text overflows.
std::vector<std::string> WrapLines(Renderer& r, const std::string& text, int pixelSize,
                                   int maxWidth, int maxLines) {
    std::vector<std::string> lines;
    size_t i = 0;
    while (i < text.size() && (int)lines.size() < maxLines - 1) {
        size_t take = 0;
        while (i + take < text.size() &&
               r.TextWidth(text.substr(i, take + 1), pixelSize) <= maxWidth) {
            ++take;
        }
        if (take == 0) take = 1;
        lines.push_back(text.substr(i, take));
        i += take;
    }
    if (i < text.size()) {
        lines.push_back(TruncateToWidth(r, text.substr(i), pixelSize, maxWidth));
    }
    return lines;
}

// Tile background for a successfully downloaded package, chosen
// deterministically from its title-id (mockup gradient approximations).
Color PkgIconColor(const std::string& titleId, const std::string& contentId) {
    static const Color kPalette[] = {
        {0x2E, 0x86, 0xDE}, {0x7B, 0x5E, 0xA7}, {0x1F, 0x9D, 0x8F},
        {0xD9, 0x7B, 0x2F}, {0x5B, 0x8C, 0x5A}, {0x8A, 0x4B, 0x7A},
    };
    const std::string& key = !titleId.empty() ? titleId : contentId;
    unsigned int hash = 0;
    for (unsigned char c : key) hash = hash * 31u + c;
    return kPalette[hash % (sizeof(kPalette) / sizeof(kPalette[0]))];
}

std::string FileExtensionUpper(const std::string& filename) {
    size_t dot = filename.rfind('.');
    if (dot == std::string::npos || dot + 1 >= filename.size()) return "FILE";
    std::string ext = filename.substr(dot + 1);
    for (char& c : ext) {
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    }
    return ext.size() > 4 ? ext.substr(0, 4) : ext;
}

std::string JobStatusWord(const UiJob& j) {
    // Internal statuses stay English (job_db); only the shown word is
    // translated.
    if (j.statusText == "active") return app::T("Downloading");
    if (j.statusText == "waiting") return app::T("Waiting");
    if (j.statusText == "paused") return app::T("Paused");
    if (j.statusText == "complete") return app::T("Complete");
    if (j.statusText == "installing") return app::T("Installing");
    if (j.statusText == "waiting_install") return app::T("Waiting for install");
    if (j.statusText == "installed") return app::T("Installed");
    if (j.statusText == "bgft") return app::T("Background install");
    if (j.statusText == "install_failed") return app::T("Install failed");
    if (j.statusText == "error" || j.statusText == "failed_verify") return app::T("Failed");
    return j.statusText;
}

Color StatusColor(const std::string& status) {
    if (status == "complete" || status == "installed") return kAccent;
    if (status == "error" || status == "failed_verify" || status == "install_failed") return kBad;
    if (status == "paused") return kWarn;
    if (status == "waiting" || status == "installing" || status == "waiting_install" ||
        status == "bgft") {
        return kInfo;
    }
    return kAccent;  // active
}

}  // namespace

std::vector<JobMenuItem> Ui::CurrentMenuItems() const {
    std::string status = "none";
    for (const auto& j : lastJobs_) {
        if (j.id == menuJobId_) {
            status = j.statusText;
            break;
        }
    }
    return BuildJobMenuItems(status, lastHasDebugUrl_);
}

namespace {
// Index of the first enabled item, or 0 when none is enabled.
int FirstEnabledMenuIndex(const std::vector<JobMenuItem>& items) {
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].enabled) return (int)i;
    }
    return 0;
}
}  // namespace

UiActions Ui::HandleInput(const platform::Pad& pad) {
    UiActions a;
    // Background-install disclaimer is modal.
    if (bgWarningOpen_) {
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CROSS)) {
            a.bgWarningChoice = 1;
            bgWarningOpen_ = false;
            bgSnapshotTaken_ = false;
        } else if (pad.IsPressed(ORBIS_PAD_BUTTON_CIRCLE)) {
            a.bgWarningChoice = 2;
            bgWarningOpen_ = false;
            bgSnapshotTaken_ = false;
        }
        return a;
    }
    // Startup update dialog is modal and takes priority over everything.
    if (updateDialogKind_ != 0) {
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CROSS)) {
            a.updateDialogChoice = updateDialogKind_ == 1 ? 1 : 0;
            updateDialogKind_ = 0;
            updateSnapshotTaken_ = false;
        } else if (pad.IsPressed(ORBIS_PAD_BUTTON_CIRCLE) && updateDialogKind_ == 1) {
            a.updateDialogChoice = 2;
            updateDialogKind_ = 0;
            updateSnapshotTaken_ = false;
        }
        return a;
    }
    if (menuOpen_) {
        // Modal: only menu navigation works while the menu is open.
        const std::vector<JobMenuItem> items = CurrentMenuItems();
        auto moveSelection = [&items, this](int dir) {
            std::vector<int> enabled;
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].enabled) enabled.push_back((int)i);
            }
            if (enabled.empty()) return;
            int pos = 0;
            for (size_t i = 0; i < enabled.size(); ++i) {
                if (enabled[i] == menuIndex_) {
                    pos = (int)i;
                    break;
                }
                if (enabled[i] > menuIndex_) {
                    pos = (int)i;
                    break;
                }
                pos = (int)i;
            }
            int next = pos + dir;
            if (next < 0) next = (int)enabled.size() - 1;
            if (next >= (int)enabled.size()) next = 0;
            menuIndex_ = enabled[(size_t)next];
        };
        if (pad.IsPressed(ORBIS_PAD_BUTTON_UP)) moveSelection(-1);
        if (pad.IsPressed(ORBIS_PAD_BUTTON_DOWN)) moveSelection(1);
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CROSS)) {
            if (menuIndex_ >= 0 && menuIndex_ < (int)items.size() &&
                items[(size_t)menuIndex_].enabled) {
                a.menuChosen = true;
                a.menuAction = items[(size_t)menuIndex_].action;
                a.menuJobId = menuJobId_;
            }
            menuOpen_ = false;
            snapshotTaken_ = false;
        }
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CIRCLE)) {
            menuOpen_ = false;
            snapshotTaken_ = false;
        }
        return a;
    }
    if (pad.IsPressed(ORBIS_PAD_BUTTON_L1)) {
        tab_ = (tab_ + 3) % 4;
        app::GetLogger().Info("ui: tab -> %d", tab_);
    }
    if (pad.IsPressed(ORBIS_PAD_BUTTON_R1)) {
        tab_ = (tab_ + 1) % 4;
        app::GetLogger().Info("ui: tab -> %d", tab_);
    }
    if (pad.IsPressed(ORBIS_PAD_BUTTON_OPTIONS)) a.exit = true;
    if (tab_ == 0) {
        // Grid navigation (3 columns): Left/Right move within the row
        // flow, Up/Down jump a row. Draw() clamps to the job count.
        if (pad.IsPressed(ORBIS_PAD_BUTTON_UP)) selected_ -= 3;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_DOWN)) selected_ += 3;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_LEFT)) --selected_;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_RIGHT)) ++selected_;
        if (selected_ < 0) selected_ = 0;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_TRIANGLE)) {
            menuJobId_.clear();
            if (!lastJobs_.empty()) {
                int idx = selected_;
                if (idx >= (int)lastJobs_.size()) idx = (int)lastJobs_.size() - 1;
                if (idx >= 0) menuJobId_ = lastJobs_[(size_t)idx].id;
            }
            menuIndex_ = FirstEnabledMenuIndex(CurrentMenuItems());
            menuOpen_ = true;
            snapshotTaken_ = false;
        }
    } else if (tab_ == 1) {
        if (pad.IsPressed(ORBIS_PAD_BUTTON_UP) && settingsField_ > 0) --settingsField_;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_DOWN) && settingsField_ < kFieldCount - 1) {
            ++settingsField_;
        }
        if (pad.IsPressed(ORBIS_PAD_BUTTON_LEFT)) a.settingsAdjust = -1;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_RIGHT)) a.settingsAdjust = 1;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CROSS)) {
            if (settingsField_ == kFieldBackground && !lastBackgroundInstall_) {
                // Enabling it: show the risk disclaimer first.
                bgWarningOpen_ = true;
                bgSnapshotTaken_ = false;
            } else {
                a.settingsActivate = true;
            }
        }
    } else if (tab_ == 2) {
        const int count = (int)litch::download::SpeedProfiles().size();
        if (pad.IsPressed(ORBIS_PAD_BUTTON_UP) && speedIndex_ > 0) --speedIndex_;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_DOWN) && speedIndex_ < count - 1) ++speedIndex_;
        if (pad.IsPressed(ORBIS_PAD_BUTTON_CROSS)) {
            a.speedProfile = speedIndex_;
            if (lastSpeedRunning_) {
                a.speedStop = true;
            } else {
                a.speedRun = true;
            }
        }
    }
    return a;
}

void Ui::DrawActionMenu(const UiModel& model, bool dimBackground) {
    const UiJob* menuJob = nullptr;
    for (const auto& j : model.jobs) {
        if (j.id == menuJobId_) menuJob = &j;
    }
    if (!menuJobId_.empty() && !menuJob) {
        menuOpen_ = false;  // job vanished while the menu was open
        snapshotTaken_ = false;
        return;
    }
    const app::Settings* s = model.settings;
    const std::vector<JobMenuItem> items = BuildJobMenuItems(
        menuJob ? menuJob->statusText : "none", s && !s->debug_url.empty());
    // Keep the highlight on an enabled item (the job status may have
    // changed since the menu was opened).
    bool highlightOk = menuIndex_ >= 0 && menuIndex_ < (int)items.size() &&
                       items[(size_t)menuIndex_].enabled;
    if (!highlightOk) menuIndex_ = FirstEnabledMenuIndex(items);

    if (dimBackground) {
        renderer_.FillRectBlend(0, 0, 1920, 1080, Color{0x08, 0x0A, 0x12}, 165);
    }
    const int mw = 680;
    const int rowH = 56;
    const int mh = 104 + (int)items.size() * rowH + 28;
    const int mx = (1920 - mw) / 2;
    const int mtop = (1080 - mh) / 2;
    renderer_.FillRoundedRect(mx, mtop, mw, mh, 20, Color{0x22, 0x30, 0x48});
    std::string title = menuJob ? TruncateToWidth(renderer_, menuJob->filename, 26, mw - 56)
                                : std::string(app::T("Actions"));
    renderer_.DrawText(mx + 28, mtop + 24, 26, kText, title);
    if (menuJob) {
        renderer_.DrawText(mx + 28, mtop + 58, 20, kDim, JobStatusWord(*menuJob));
    }
    renderer_.FillRect(mx + 28, mtop + 92, mw - 56, 1, kDivider);
    int iy = mtop + 104;
    for (size_t i = 0; i < items.size(); ++i) {
        const bool sel = (int)i == menuIndex_;
        if (sel) {
            renderer_.FillRoundedRect(mx + 16, iy + 4, mw - 32, rowH - 8, 10, kSetRowSel);
            renderer_.FillRect(mx + 16, iy + 4, 5, rowH - 8, kAccent);
        }
        Color tc = items[i].enabled ? (sel ? kText : kTileText) : Color{0x5C, 0x68, 0x78};
        renderer_.DrawText(mx + 48, iy + 16, 24, tc, items[i].label);
        iy += rowH;
    }
}

void Ui::DrawUpdateDialog(const UiModel& model, bool dimBackground) {
    if (dimBackground) {
        renderer_.FillRectBlend(0, 0, 1920, 1080, Color{0x08, 0x0A, 0x12}, 165);
    }
    const int w = 1100;
    const int h = 300;
    const int x = (1920 - w) / 2;
    const int y = (1080 - h) / 2;
    renderer_.FillRoundedRect(x, y, w, h, 20, Color{0x22, 0x30, 0x48});
    renderer_.DrawText(x + 32, y + 28, 30, kText, app::T("Update"));
    if (updateDialogKind_ == 1) {
        renderer_.DrawText(
            x + 32, y + 92, 28, kTileText,
            app::TF("New version v%s is available.", model.update.latestVersion.c_str()));
        renderer_.DrawText(x + 32, y + 140, 28, kTileText, app::T("Download it now?"));
        renderer_.DrawText(x + 32, y + h - 64, 24, kDim, app::T("X: Download    O: Later"));
    } else {
        renderer_.DrawText(x + 32, y + 92, 28, kTileText, app::T("Update downloaded."));
        renderer_.DrawText(
            x + 32, y + 140, 28, kTileText,
            app::T("Close Litch, then install it from GoldHEN Package Installer."));
        renderer_.DrawText(x + 32, y + h - 64, 24, kDim, app::T("X: OK"));
    }
}

void Ui::DrawClosing(int step, int total) {
    renderer_.Clear(kBg);
    const int cx = 1920 / 2;
    const int titleW = renderer_.TextWidth("Litch", 64);
    renderer_.DrawText(cx - titleW / 2, 430, 64, kText, "Litch");
    const int barW = 640;
    const int barH = 10;
    const int barX = cx - barW / 2;
    const int barY = 540;
    renderer_.FillRoundedRect(barX, barY, barW, barH, 5, kBarBg);
    int fill = total > 0 ? barW * (step + 1) / total : barW;
    if (fill > barW) fill = barW;
    if (fill > 0) renderer_.FillRoundedRect(barX, barY, fill, barH, 5, kAccent);
    const std::string msg = app::T("Closing...");
    const int mw = renderer_.TextWidth(msg, 26);
    renderer_.DrawText(cx - mw / 2, 580, 26, kDim, msg);
}

void Ui::DrawBgWarning(bool dimBackground) {
    if (dimBackground) {
        renderer_.FillRectBlend(0, 0, 1920, 1080, Color{0x08, 0x0A, 0x12}, 165);
    }
    const int w = 1280;
    const int h = 440;
    const int x = (1920 - w) / 2;
    const int y = (1080 - h) / 2;
    renderer_.FillRoundedRect(x, y, w, h, 20, Color{0x22, 0x30, 0x48});
    renderer_.DrawText(x + 36, y + 28, 32, kText, app::T("Background install"));
    int ly = y + 92;
    auto line = [&](const char* text, Color c = kTileText, int size = 26) {
        renderer_.DrawText(x + 36, ly, size, c, text);
        ly += 38;
    };
    line(app::T("Uses the console's system install service. While a transfer is active:"));
    line(app::T("Closing Litch from the home screen can sometimes crash the PS4."));
    line(app::T("Exit with the Options button inside Litch instead."));
    line(app::T("Not every host supports it: unsupported links fall back to the normal "
                "download."));
    line(app::T("Download speed may drop while the console is in Rest Mode."));
    ly += 18;
    line(app::T("Enable background install?"), kText, 28);
    renderer_.DrawText(x + 36, y + h - 64, 24, kDim, app::T("X: Enable    O: Cancel"));
}

void Ui::Draw(const UiModel& model) {
    lastSpeedRunning_ = model.speed.running;
    if (!menuOpen_) {
        if (model.update.available && !model.update.downloading && !model.update.done &&
            !updatePromptShown_) {
            updatePromptShown_ = true;
            updateDialogKind_ = 1;
        } else if (model.update.done && !updateDoneShown_) {
            updateDoneShown_ = true;
            updateDialogKind_ = 2;
        }
    }
    if (menuOpen_ && tab_ == 0 && snapshotTaken_ && renderer_.HasSnapshot()) {
        // Fast path: the scene (with dim) is frozen in the snapshot;
        // only the menu panel redraws, like the Settings tab's light
        // navigation, instead of the whole scene every frame.
        renderer_.RestoreFrame();
        DrawActionMenu(model, false);
        renderer_.DrawText(40, 1026, 24, kDim,
                           app::T("Up/Down select | X confirm | Circle back"));
        return;
    }
    renderer_.Clear(kBg);

    // Header (mockup v2): wordmark, text tabs with accent underline,
    // one plain status line at right (no chips/badges).
    renderer_.FillRect(0, 0, 1920, 92, kPanel);
    renderer_.DrawText(48, 20, 48, kText, "Litch");
    const char* tabs[4] = {app::T("Queue"), app::T("Settings"), app::T("Speed"), app::T("Log")};
    int tx = 330;
    for (int i = 0; i < 4; ++i) {
        int w = renderer_.TextWidth(tabs[i], 32);
        renderer_.DrawText(tx, 28, 32, i == tab_ ? kText : kDim, tabs[i]);
        if (i == tab_) renderer_.FillRect(tx, 78, w, 4, kAccent);
        tx += w + 56;
    }
    {
        std::string engineText = model.engineFailed   ? app::T("Engine FAILED")
                                 : model.engineReady  ? app::T("Engine ready")
                                                      : app::T("Engine starting");
        std::string right = engineText + "  |  " +
                            (model.telegramStatus.empty() ? std::string(app::T("Telegram off"))
                                                          : model.telegramStatus) +
                            "  |  " + app::TF("%s free", FormatBytes(model.freeBytes).c_str());
        int rw = renderer_.TextWidth(right, 24);
        renderer_.DrawText(1920 - 48 - rw, 34, 24, model.engineFailed ? kBad : kDim, right);
    }

    const app::Settings* s = model.settings;

    if (tab_ == 0) {
        // Snapshot for the Triangle menu: HandleInput runs before
        // Jobs() each frame, so it reads menu state from here.
        lastJobs_ = model.jobs;
        lastHasDebugUrl_ = s && !s->debug_url.empty();
        // Split layout (mockup v2): queue icon grid (left) + selected
        // job overview with full metadata (right). No badges anywhere:
        // status is plain colored text.
        const std::string dir = s && !s->download_dir.empty() ? s->download_dir
                                                              : paths::DownloadsDir();
        renderer_.DrawText(48, 124, 38, kText, app::T("Downloads"));
        {
            int downloading = 0;
            int paused = 0;
            int installed = 0;
            for (const auto& j : model.jobs) {
                if (j.statusText == "active" || j.statusText == "waiting") ++downloading;
                else if (j.statusText == "paused") ++paused;
                else if (j.statusText == "installed") ++installed;
            }
            const std::string summary = app::TF(
                "%d downloading | %d paused | %d installed", downloading, paused, installed);
            int sw = renderer_.TextWidth(summary, 23);
            renderer_.DrawText(1920 - 48 - sw, 138, 23, kDim, summary);
        }

        const int panelY = model.lastError.empty() ? 190 : 226;
        const int panelH = 980 - panelY;
        const int leftX = 48, leftW = 1020, rightX = 1092, rightW = 780;
        if (!model.lastError.empty()) {
            renderer_.DrawText(48, 168, 22, kBad,
                               TruncateToWidth(renderer_, model.lastError, 22, 1800));
        }
        renderer_.FillRoundedRect(leftX, panelY, leftW, panelH, 20, kPanelBg);
        renderer_.FillRoundedRect(rightX, panelY, rightW, panelH, 20, kPanelBg);
        renderer_.DrawText(leftX + 24, panelY + 22, 20, kDim, app::T("QUEUE"));
        renderer_.DrawText(rightX + 24, panelY + 22, 20, kDim, app::T("OVERVIEW"));
        if (model.resolving) {
            const char* resolving = app::T("Resolving URL...");
            int rw = renderer_.TextWidth(resolving, 20);
            renderer_.DrawText(leftX + leftW - 24 - rw, panelY + 22, 20, kWarn, resolving);
        }

        auto statusWord = [](const UiJob& j) -> std::string { return JobStatusWord(j); };
        auto statusTextColor = [&](const UiJob& j) -> Color {
            if (j.statusText == "active") return kInfo;
            if (j.statusText == "paused") return kWarn;
            if (j.statusText == "installed") return kAccent;
            if (j.statusText == "installing") return kInfo;
            if (j.statusText == "install_failed" || j.statusText == "error" ||
                j.statusText == "failed_verify") return kBad;
            return kDim;  // waiting / complete / others
        };
        auto isPkgIcon = [](const UiJob& j) {
            return j.statusText == "complete" || j.statusText == "installed" ||
                   j.statusText == "install_failed" || j.statusText == "installing" ||
                   j.statusText == "waiting_install";
        };
        auto drawIconTile = [&](int ix, int iy, int sz, const UiJob& j) {
            const bool pkg = isPkgIcon(j);
            if (pkg && !j.iconSourcePath.empty() &&
                renderer_.DrawPkgIcon(j.id + "|" + j.iconSourcePath, j.iconSourcePath, ix, iy, sz,
                                      sz, sz / 5)) {
                return;
            }
            const std::string ext = FileExtensionUpper(j.filename);
            const bool isRar = ext == "RAR";
            Color bg = pkg ? PkgIconColor(j.titleId, j.contentId)
                           : (isRar ? kTileRarBg : Color{0x22, 0x33, 0x4D});
            Color fg = pkg ? kWhite : (isRar ? kTileRarText : kTileText);
            renderer_.FillRoundedRect(ix, iy, sz, sz, sz / 5, bg);
            std::string label = pkg && !j.titleId.empty() ? j.titleId : ext;
            int labelSize = pkg ? (sz >= 100 ? 20 : 15) : (sz >= 100 ? 30 : 22);
            int tw = renderer_.TextWidth(label, labelSize);
            renderer_.DrawText(ix + (sz - tw) / 2, iy + sz / 2 - labelSize / 2, labelSize, fg,
                               label);
        };

        if (model.jobs.empty()) {
            renderer_.DrawText(leftX + 24, panelY + 80, 28, kText, app::T("No downloads yet."));
            renderer_.DrawText(
                leftX + 24, panelY + 122, 24, kDim,
                app::T("Triangle: actions / add from Debug URL (set in Settings)"));
            renderer_.DrawText(rightX + 24, panelY + 80, 24, kDim,
                               app::T("Select a download to see its details."));
        } else {
            if (selected_ >= (int)model.jobs.size()) selected_ = (int)model.jobs.size() - 1;
            if (selected_ < 0) selected_ = 0;

            const int cols = 3;
            const int visibleRows = 2;
            const int gap = 16;
            const int gridX = leftX + 24;
            const int gridY = panelY + 64;
            const int tileW = (leftW - 48 - 2 * gap) / cols;
            const int tileH = 212;
            const int totalRows = ((int)model.jobs.size() + cols - 1) / cols;
            int startRow = selected_ / cols >= visibleRows ? selected_ / cols - (visibleRows - 1)
                                                           : 0;
            if (totalRows > visibleRows && startRow > totalRows - visibleRows) {
                startRow = totalRows - visibleRows;
            }
            if (startRow < 0) startRow = 0;
            int startIdx = startRow * cols;
            for (int idx = startIdx;
                 idx < (int)model.jobs.size() && idx < startIdx + cols * visibleRows; ++idx) {
                const UiJob& j = model.jobs[idx];
                const int pos = idx - startIdx;
                const int tx = gridX + (pos % cols) * (tileW + gap);
                const int ty = gridY + (pos / cols) * (tileH + gap);
                const bool selected = idx == selected_;
                renderer_.FillRoundedRect(tx, ty, tileW, tileH, 18, selected ? kTileSel : kTileBg);
                drawIconTile(tx + (tileW - 88) / 2, ty + 18, 88, j);
                std::vector<std::string> nameLines =
                    WrapLines(renderer_, j.filename, 22, tileW - 36, 2);
                int ny = ty + 118;
                for (const auto& line : nameLines) {
                    int lw = renderer_.TextWidth(line, 22);
                    renderer_.DrawText(tx + (tileW - lw) / 2, ny, 22, kText, line);
                    ny += 27;
                }
                std::string statusLine;
                if (j.statusText == "active") {
                    statusLine = FormatPercent(j.done, j.total);
                    if (j.speed > 0) statusLine += "  |  " + FormatSpeed(j.speed);
                } else if (j.statusText == "paused") {
                    statusLine = std::string(app::T("Paused")) + "  |  " +
                                 FormatPercent(j.done, j.total);
                } else {
                    statusLine = statusWord(j);
                }
                int sw2 = renderer_.TextWidth(statusLine, 20);
                renderer_.DrawText(tx + (tileW - sw2) / 2, ty + 174, 20, statusTextColor(j),
                                   statusLine);
                double frac = j.total > 0 ? (double)j.done / (double)j.total : 0;
                if (frac < 0) frac = 0;
                if (frac > 1) frac = 1;
                renderer_.FillRoundedRect(tx + 18, ty + tileH - 16, tileW - 36, 7, 3, kBarBg);
                if (frac > 0) {
                    renderer_.FillRoundedRect(tx + 18, ty + tileH - 16,
                                              (int)((tileW - 36) * frac), 7, 3,
                                              StatusColor(j.statusText));
                }
            }

            // Detail overview for the selected job.
            const UiJob& j = model.jobs[(size_t)selected_];
            const int dx = rightX + 24;
            const int dw = rightW - 48;
            drawIconTile(dx, panelY + 64, 112, j);
            {
                std::vector<std::string> nameLines =
                    WrapLines(renderer_, j.filename, 28, dw - 136, 3);
                int ny = panelY + 64;
                for (const auto& line : nameLines) {
                    renderer_.DrawText(dx + 136, ny, 28, kText, line);
                    ny += 36;
                }
                int statusY = ny > panelY + 64 + 82 ? ny : panelY + 64 + 82;
                renderer_.DrawText(dx + 136, statusY, 25, statusTextColor(j), statusWord(j));
            }
            double frac = j.total > 0 ? (double)j.done / (double)j.total : 0;
            if (frac < 0) frac = 0;
            if (frac > 1) frac = 1;
            const int trackY = panelY + 64 + 128;
            renderer_.FillRoundedRect(dx, trackY, dw, 10, 5, kBarBg);
            if (frac > 0) {
                renderer_.FillRoundedRect(dx, trackY, (int)(dw * frac), 10, 5,
                                          StatusColor(j.statusText));
            }
            struct MetaRow {
                std::string label;
                std::string value;
                bool dim;
            };
            std::vector<MetaRow> meta;
            meta.push_back({app::T("Downloaded"), FormatBytes(j.done), false});
            meta.push_back({app::T("Total size"),
                            j.total > 0 ? FormatBytes(j.total) : std::string(app::T("unknown")),
                            j.total <= 0});
            meta.push_back({app::T("Progress"), FormatPercent(j.done, j.total), false});
            meta.push_back({app::T("Speed"), j.speed > 0 ? FormatSpeed(j.speed) : std::string("-"),
                            j.speed <= 0});
            std::string eta = FormatEta(j.done, j.total, j.speed);
            meta.push_back({app::T("Time remaining"), eta.empty() ? std::string("-") : eta,
                            eta.empty()});
            std::string host = HostLabel(j.originUrl);
            meta.push_back({app::T("Source"), host.empty() ? std::string("-") : host,
                            host.empty()});
            if (!j.contentId.empty()) meta.push_back({"Content ID", j.contentId, true});
            if (!j.titleId.empty()) meta.push_back({"Title ID", j.titleId, true});
            {
                std::string filePath = !j.path.empty()
                                           ? j.path
                                           : dir + "/" + (j.subdir.empty() ? "" : j.subdir + "/") +
                                                 j.filename;
                meta.push_back({app::T("File"), filePath, true});
            }
            int my = trackY + 38;
            for (size_t mi = 0; mi < meta.size(); ++mi) {
                if (mi > 0) renderer_.FillRect(dx, my - 12, dw, 1, kDivider);
                renderer_.DrawText(dx, my, 24, kDim, meta[mi].label);
                std::string value =
                    TruncateToWidth(renderer_, meta[mi].value, 24, (int)dw - 220);
                int vw = renderer_.TextWidth(value, 24);
                renderer_.DrawText(dx + dw - vw, my, 24, meta[mi].dim ? kDim : kText, value);
                my += 40;
            }
            int afterMetaY = my;
            if (!j.errorText.empty()) {
                std::vector<std::string> errLines =
                    WrapLines(renderer_, j.errorText, 23, dw, 3);
                int ey = my + 14;
                for (const auto& line : errLines) {
                    renderer_.DrawText(dx, ey, 23, kBad, line);
                    ey += 32;
                }
                afterMetaY = ey;
            }
            {
                // Per-job event log: newest lines at the panel bottom,
                // count adapted to the space left below the metadata.
                const int logY = afterMetaY + 18;
                const int bottomLimit = panelY + panelH - 14;
                int maxLines = (bottomLimit - (logY + 30)) / 26;
                if (maxLines > 6) maxLines = 6;
                if (maxLines > 0) {
                    renderer_.FillRect(dx, logY - 10, dw, 1, kDivider);
                    renderer_.DrawText(dx, logY, 20, kDim, "LOG");
                    if (j.logLines.empty()) {
                        renderer_.DrawText(dx, logY + 30, 20, kDim, app::T("No log yet."));
                    } else {
                        int shown = maxLines < (int)j.logLines.size()
                                        ? maxLines
                                        : (int)j.logLines.size();
                        int ly = logY + 30;
                        for (int li = (int)j.logLines.size() - shown;
                             li < (int)j.logLines.size(); ++li) {
                            std::string text = TruncateToWidth(
                                renderer_, j.logLines[(size_t)li], 20, dw);
                            renderer_.DrawText(dx, ly, 20, kDim, text);
                            ly += 26;
                        }
                    }
                }
            }
        }

        {
            std::string dirText =
                TruncateToWidth(renderer_, app::TF("Download dir: %s", dir.c_str()), 22, 620);
            renderer_.DrawText(leftX + 24, panelY + panelH - 46, 22, kDim, dirText);
            std::string freeText =
                app::TF("Free space: %s", FormatBytes(model.freeBytes).c_str());
            int fw = renderer_.TextWidth(freeText, 22);
            renderer_.DrawText(leftX + leftW - 24 - fw, panelY + panelH - 46, 22, kDim, freeText);
        }

        if (menuOpen_) {
            DrawActionMenu(model, true);
            if (menuOpen_ && !snapshotTaken_ && renderer_.CaptureFrame()) {
                snapshotTaken_ = true;
            }
        }
    } else if (tab_ == 1) {
        renderer_.DrawText(40, 130, 36, kText, app::T("Settings"));
        if (s) {
            lastBackgroundInstall_ = s->background_install;
            // Two-column rows with fixed tab stops (like a word processor's
            // tab stops): label on the left, value starting at kValueX for
            // every row, so the eye reads one clean column per side. No
            // inline "key: value (X: ...)" walls of text - the action hint
            // for the selected row is shown once, below the list.
            struct Row {
                std::string label;
                std::string value;
                int field = -1;    // SettingsField, -1 = display only
                bool header = false;
                bool accentValue = false;
            };
            std::vector<Row> rows;
            rows.push_back({"TELEGRAM", "", -1, true});
            rows.push_back({app::T("Bot token"), app::MaskSecret(s->bot_token), kFieldToken});
            rows.push_back({app::T("Chat ID"),
                            s->allowed_chat_id == 0
                                ? std::string(app::T("Not paired"))
                                : std::to_string(s->allowed_chat_id)});
            rows.push_back({app::T("Status"), model.telegramStatus.empty()
                                                  ? std::string(app::T("Off"))
                                                  : model.telegramStatus});
            rows.push_back({app::T("Test connection"),
                            model.telegramTestStatus.empty()
                                ? std::string(app::T("Press X to test"))
                                : model.telegramTestStatus,
                            kFieldTest});
            if (!model.pairCodeText.empty()) {
                rows.push_back({app::T("Pairing code"), model.pairCodeText, -1, false, true});
            }
            rows.push_back({app::T("DOWNLOADS"), "", -1, true});
            rows.push_back({app::T("Max concurrent"), std::to_string(s->max_concurrent),
                            kFieldConcurrent});
            rows.push_back(
                {app::T("Connections per file"), std::to_string(s->split), kFieldSplit});
            rows.push_back({app::T("Speed limit"),
                            app::T(app::FormatDownloadLimit(s->download_limit_bps).c_str()),
                            kFieldSpeedLimit});
            {
                const std::string label = paths::StorageLabel(s->storage_target);
                std::string storageText = label == "Internal" ? app::T("Internal") : label;
                bool connected = s->storage_target == "internal";
                for (const auto& t : model.storageTargets) {
                    if (t == s->storage_target) connected = true;
                }
                if (!connected) storageText = app::TF("%s (not connected)", storageText.c_str());
                rows.push_back({app::T("Download storage"), storageText, kFieldStorage});
            }
            rows.push_back({app::T("Auto-install"), YesNo(s->auto_install), kFieldAutoInstall});
            rows.push_back({app::T("Delete pkg after install"),
                            YesNo(s->delete_pkg_after_install), kFieldDeletePkg});
            rows.push_back({app::T("Background install"), YesNo(s->background_install),
                            kFieldBackground});
            rows.push_back({"INTERFACE", "", -1, true});
            rows.push_back({app::T("Language"),
                            s->language == "id" ? std::string("Bahasa Indonesia")
                                                : std::string("English"),
                            kFieldLanguage});
            rows.push_back({app::T("TOOLS"), "", -1, true});
            rows.push_back({app::T("Debug URL"),
                            s->debug_url.empty()
                                ? std::string(app::T("Not set"))
                                : TruncateToWidth(renderer_, s->debug_url, 30, 760),
                            kFieldDebugUrl});

            const int kRowX = 24;
            const int kRowW = 1390;
            const int kLabelX = 52;
            const int kValueX = 560;  // shared tab stop for every value
            const int kValueMaxW = kRowX + kRowW - 32 - kValueX;
            // Tighter row step than before: the extra Speed limit row
            // must keep the hint/notice lines above the footer.
            int y = 188;
            for (const auto& row : rows) {
                if (row.header) {
                    y += 10;
                    renderer_.DrawText(kLabelX, y, 22, kDim, row.label);
                    y += 34;
                    continue;
                }
                const bool selected = row.field >= 0 && row.field == settingsField_;
                renderer_.FillRoundedRect(kRowX, y - 6, kRowW, 38, 12,
                                          selected ? kSetRowSel : kSetRowBg);
                if (selected) renderer_.FillRect(kRowX, y - 2, 5, 28, kAccent);
                renderer_.DrawText(kLabelX, y, 30, selected ? kText : kTileText, row.label);
                const std::string value =
                    TruncateToWidth(renderer_, row.value, 30, kValueMaxW);
                renderer_.DrawText(kValueX, y, 30, row.accentValue ? kAccent : kText, value);
                y += 44;
            }

            // One contextual hint for the selected row instead of a hint
            // on every row.
            const char* hint = "";
            switch (settingsField_) {
                case kFieldToken: hint = app::T("X: edit bot token"); break;
                case kFieldTest: hint = app::T("X: test the bot connection"); break;
                case kFieldConcurrent:
                    hint = app::T("Left/Right: adjust (applies on restart)"); break;
                case kFieldSplit:
                    hint = app::T("Left/Right: adjust (applies on restart)"); break;
                case kFieldSpeedLimit:
                    hint = app::T("Left/Right: choose speed limit (applies immediately)"); break;
                case kFieldStorage:
                    hint = app::T("Left/Right: choose download disk (new jobs only)"); break;
                case kFieldAutoInstall: hint = app::T("X: toggle"); break;
                case kFieldDeletePkg: hint = app::T("X: toggle"); break;
                case kFieldBackground: hint = app::T("X: toggle"); break;
                case kFieldLanguage: hint = app::T("Left/Right: choose language"); break;
                case kFieldDebugUrl: hint = app::T("X: edit URL"); break;
                default: break;
            }
            renderer_.DrawText(kLabelX, y + 4, 24, kAccent, hint);

            if (!model.noticeText.empty()) {
                renderer_.DrawText(kLabelX, y + 38, 24, kAccent,
                                   TruncateToWidth(renderer_, model.noticeText, 24, 1350));
            }
            renderer_.DrawText(kLabelX, 988, 20, kDim,
                               app::TF("Config: %s", paths::ConfigPath().c_str()));

            // Web control QR (right side): scan with the phone to open
            // the login page, then enter the web code shown below it.
            // The URL carries no secret; the rotating code is the login.
            if (!model.qrRows.empty() && !model.webUrlText.empty()) {
                const int scale = 8;
                const int quiet = 2;
                const int n = (int)model.qrRows.size();
                const int qrX = 1470;
                const int qrY = 205;
                const int qrPx = (n + quiet * 2) * scale;
                renderer_.FillRoundedRect(qrX, qrY, qrPx, qrPx, 18, kWhite);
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
                renderer_.DrawText(qrX, qrY + qrPx + 18, 24, kDim, model.webUrlText);
                if (!model.webCodeText.empty()) {
                    renderer_.DrawText(qrX, qrY + qrPx + 52, 24, kAccent,
                                       std::string(app::T("Web code")) + ": " + model.webCodeText);
                }
                // Setup help lives under the QR block, not across the list.
                int hy = qrY + qrPx + 110;
                renderer_.DrawText(qrX, hy, 22, kDim,
                                   app::T("New bot: @BotFather > /newbot,"));
                renderer_.DrawText(qrX, hy + 32, 22, kDim,
                                   app::T("then paste the token here or on the TV."));
                renderer_.DrawText(qrX, hy + 76, 22, kDim,
                                   app::T("Pairing: message your bot, then"));
                renderer_.DrawText(qrX, hy + 108, 22, kDim,
                                   app::T("reply /pair <code shown above>."));
            }
        }
    } else if (tab_ == 2) {
        // Speed test: discard-mode throughput probe (nothing written
        // to disk). Same row system as Settings: label left, result at
        // a fixed tab stop, one hint line for the selected row.
        renderer_.DrawText(40, 130, 36, kText, app::T("Speed test"));
        renderer_.DrawText(
            40, 178, 24, kDim,
            app::T("Downloads from Debian's mirrors as fast as it can and then"));
        renderer_.DrawText(40, 210, 24, kDim,
                           app::T("throws the data away. Nothing is saved to disk."));

        const auto& snap = model.speed;
        char buf[256];
        if (snap.running) {
            snprintf(buf, sizeof(buf), "%.1f Mbps", snap.mbps);
            renderer_.DrawText(40, 252, 64, kText, buf);
            renderer_.DrawText(
                40, 332, 24, kDim,
                app::TF("%s  |  %d connections  |  %.0f / %.0f s  |  peak %.1f Mbps",
                        FormatBytes((long long)snap.bytes).c_str(), snap.connections,
                        snap.elapsedSec, snap.durationSec, snap.peakMbps)
                    .c_str());
            const int barW = 900;
            const double frac = snap.durationSec > 0 ? snap.elapsedSec / snap.durationSec : 0.0;
            renderer_.FillRoundedRect(40, 372, barW, 14, 7, kSetRowBg);
            renderer_.FillRoundedRect(40, 372, (int)(barW * (frac > 1 ? 1 : frac)), 14, 7,
                                      kAccent);
        } else {
            renderer_.DrawText(40, 262, 30, kDim,
                               app::T("Select a test with Up/Down and press X to run it."));
        }

        const int kRowX = 24;
        const int kRowW = 1390;
        const int kLabelX = 52;
        const int kValueX = 560;
        const int kValueMaxW = kRowX + kRowW - 32 - kValueX;
        int y = 440;
        const auto& profiles = litch::download::SpeedProfiles();
        for (size_t i = 0; i < profiles.size(); ++i) {
            const bool selected = (int)i == speedIndex_;
            renderer_.FillRoundedRect(kRowX, y - 8, kRowW, 44, 12,
                                      selected ? kSetRowSel : kSetRowBg);
            if (selected) renderer_.FillRect(kRowX, y - 2, 5, 32, kAccent);
            std::string label = app::T(profiles[i].label);
            if (profiles[i].useSplitConnections && s) {
                label += " x" + std::to_string(s->split);
            }
            renderer_.DrawText(kLabelX, y, 30, selected ? kText : kTileText, label);

            std::string value = app::T("Not run");
            Color valueColor = kDim;
            const bool runningThis = snap.running && snap.profileIndex == (int)i;
            const bool failed = i < snap.results.size() && !snap.results[i].ok &&
                                !snap.results[i].error.empty();
            if (runningThis) {
                value = app::T("Running...");
                valueColor = kAccent;
            } else if (failed) {
                value = app::TF("Failed: %s", snap.results[i].error.c_str());
                valueColor = kBad;
            } else if (i < snap.results.size() && snap.results[i].ok) {
                value = app::TF("%.1f Mbps  |  %s  |  %d conn", snap.results[i].mbps,
                                FormatBytes((long long)snap.results[i].bytes).c_str(),
                                snap.results[i].connections);
                valueColor = kText;
            }
            renderer_.DrawText(kValueX, y, 30, valueColor,
                               TruncateToWidth(renderer_, value, 30, kValueMaxW));
            y += 50;
        }
        renderer_.DrawText(kLabelX, y + 4, 24, kAccent,
                           snap.running ? app::T("X: stop test")
                                        : app::T("X: run selected test (10-15 seconds)"));
    } else {
        // Log: one line per entry, truncated to the screen width, with
        // warnings and errors called out by color.
        renderer_.DrawText(40, 130, 36, kText, app::T("Log"));
        renderer_.DrawText(40, 178, 24, kDim,
                           app::T("Latest application log lines (secrets are redacted)."));
        int y = 224;
        for (const auto& l : model.logLines) {
            if (y > 986) break;
            Color c = kText;
            if (l.find("[WARN]") != std::string::npos) c = kWarn;
            if (l.find("[ERROR]") != std::string::npos) c = kBad;
            renderer_.DrawText(40, y, 22, c, TruncateToWidth(renderer_, l, 22, 1840));
            y += 30;
        }
        if (model.logLines.empty()) {
            renderer_.DrawText(40, 224, 26, kDim, app::T("(empty)"));
        }
    }

    // Footer per tab
    renderer_.FillRect(0, 1010, 1920, 3, kDim);
    const char* footer = app::T("L1/R1 tab | Options exit");
    if (tab_ == 0) footer = app::T("L1/R1 tab | Triangle actions | Options exit");
    if (menuOpen_) footer = app::T("Up/Down select | X confirm | Circle back");
    if (tab_ == 1) {
        footer = app::T("L1/R1 tab | Up/Down select | X confirm | Left/Right adjust | Options exit");
    }
    if (tab_ == 2) {
        footer = app::T("L1/R1 tab | Up/Down select | X run/stop test | Options exit");
    }
    renderer_.DrawText(40, 1026, 24, kDim, footer);

    // Startup update dialog on top of everything (Apollo pattern):
    // first frame draws + captures the scene, later frames only
    // redraw the panel from the snapshot.
    if (updateDialogKind_ != 0) {
        if (updateSnapshotTaken_ && renderer_.HasSnapshot()) {
            renderer_.RestoreFrame();
            DrawUpdateDialog(model, false);
        } else {
            DrawUpdateDialog(model, true);
            if (renderer_.CaptureFrame()) updateSnapshotTaken_ = true;
        }
    } else if (bgWarningOpen_) {
        if (bgSnapshotTaken_ && renderer_.HasSnapshot()) {
            renderer_.RestoreFrame();
            DrawBgWarning(false);
        } else {
            DrawBgWarning(true);
            if (renderer_.CaptureFrame()) bgSnapshotTaken_ = true;
        }
    }
}

}  // namespace litch::ui
