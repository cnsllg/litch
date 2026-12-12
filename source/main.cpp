// Litch — main application (Phase 3: first manual download).
//
// Startup order: paths/dirs -> logger -> settings -> job_db -> network
// (SceNetInit) -> aria2 engine (thread) -> renderer/pad/UI loop ->
// sequential shutdown: engine shutdown(force) (control file flushed),
// then the final log line.
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "app/job_db.h"
#include "app/logger.h"
#include "app/settings.h"
#include "download/download_manager.h"
#include "platform/ime.h"
#include "platform/net_compat.h"
#include "platform/pad.h"
#include "platform/sandbox.h"
#include "platform/util_fs.h"
#include "storage/paths.h"
#include "telegram/telegram_poller.h"
#include "ui/renderer.h"
#include "ui/ui_main.h"

namespace {

const char* kCaCertPath = "/app0/assets/cacert.pem";
const char* kFontPath = "/app0/assets/fonts/Gontserrat-Regular.ttf";

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);

    std::string dirError;
    if (!litch::paths::EnsureDirs(&dirError)) {
        printf("Litch: failed to create data folders: %s\n", dirError.c_str());
        return -1;
    }

    auto& log = litch::app::GetLogger();
    if (!log.Init(litch::paths::AppLogPath())) {
        printf("Litch: failed to open log: %s\n", litch::paths::AppLogPath().c_str());
        return -1;
    }
    log.Info("=== Litch starting (Phase 3) ===");

    litch::app::Settings settings = litch::app::LoadSettings(litch::paths::ConfigPath());
    log.SetSecret(settings.bot_token);
    log.SetSecret(settings.pixeldrain_api_key);
    log.Info("config: chatId=%lld maxConcurrent=%d split=%d autoInstall=%d",
             settings.allowed_chat_id, settings.max_concurrent, settings.split,
             settings.auto_install ? 1 : 0);

    litch::app::JobDb jobDb;
    if (!jobDb.Load(litch::paths::JobsPath())) {
        log.Warn("job_db failed to load, starting empty");
    }
    log.Info("registered jobs: %zu", jobDb.Jobs().size());

    // Copy the CA bundle into the data dir and init renderer/pad while
    // still sandboxed: after LeaveSandbox() the /app0 bind path may no
    // longer resolve in the system jail (the font load failed silently
    // there in Phase 4 testing, leaving the UI without text).
    std::string caCertPath = litch::paths::DataRoot() + "/cacert.pem";
    {
        std::string bundle;
        if (litch::util::ReadFile(kCaCertPath, &bundle) &&
            litch::util::WriteFileAtomic(caCertPath, bundle)) {
            log.Info("ca bundle copied to %s (%zu bytes)", caCertPath.c_str(), bundle.size());
        } else {
            log.Warn("ca bundle copy failed, falling back to %s", kCaCertPath);
            caCertPath = kCaCertPath;
        }
    }

    litch::ui::Renderer renderer;
    if (!renderer.Init(kFontPath)) {
        log.Error("renderer init failed");
        return -1;
    }

    litch::platform::Pad pad;
    if (!pad.Init()) {
        log.Warn("pad unavailable - navigation will not work");
    } else {
        pad.StartInputThread();
    }

    // Leave the app sandbox via GoldHEN before the engine/resolver
    // threads start: sandboxed processes get EPERM for raw syscalls such
    // as statfs, so free-space reporting needs the lifted credentials.
    // On failure the app simply stays sandboxed (downloads still work).
    litch::platform::LeaveSandbox();
    log.Info("sandbox: leave returned lifted=%d", litch::platform::SandboxLifted() ? 1 : 0);

    // statvfs layout is untrusted on PS4 (see FreeSpaceBytes); dump the raw
    // fields once per run so the offset mismatch can be decoded from logs.
    for (const auto& line : litch::util::DebugFsDump(litch::paths::DataRoot())) {
        log.Info("fsdump: %s", line.c_str());
    }
    log.Info("fsdump: done");
    for (const auto& line : litch::util::DebugMountListDump(litch::paths::DataRoot())) {
        log.Info("fsdump: %s", line.c_str());
    }
    log.Info("fsdump: mountlist done");

    if (!litch::platform::NetInit()) {
        log.Error("network init failed - downloads will not work");
    }

    litch::download::DownloadManager downloads;
    bool engineOk = downloads.Start(settings, caCertPath, litch::paths::Aria2LogPath(), jobDb);
    if (!engineOk) {
        log.Error("aria2 engine failed to start");
    }

    // Telegram poller (Phase 5): long-polls on its own thread and drives
    // the download manager. Disabled until the user sets bot_token.
    litch::telegram::TelegramPoller telegram;
    if (telegram.Start(settings, caCertPath, litch::paths::ConfigPath(),
                       litch::paths::TelegramOffsetPath(), downloads)) {
        log.Info("telegram: poller started");
    } else {
        log.Warn("telegram: poller not started (bot_token not configured)");
    }

    litch::download::EngineSnapshot snap;
    long long cachedFreeBytes = -1;  // refreshed ~1x/sec in the UI loop
    for (int i = 0; i < 100; ++i) {  // wait for engine ready, max ~5s
        snap = downloads.Snapshot();
        if (snap.ready || snap.failed) break;
        for (volatile int spin = 0; spin < 100000; ++spin) {
        }
    }
    log.Info("engine ready=%d failed=%d", snap.ready ? 1 : 0, snap.failed ? 1 : 0);

    litch::ui::Ui ui(renderer);
    for (uint64_t frame = 0;; ++frame) {
        pad.Poll();
        litch::ui::UiActions actions = ui.HandleInput(pad);
        if (actions.exit) break;

        std::vector<litch::download::JobView> views = downloads.Jobs();

        if (actions.editDebugUrl) {
            char buf[1024];
            strncpy(buf, settings.debug_url.c_str(), sizeof(buf) - 1);
            buf[sizeof(buf) - 1] = '\0';
            if (litch::platform::ShowTextInput("Download URL (.pkg)", buf, sizeof(buf))) {
                std::string entered = Trim(buf);
                if (entered.rfind("http://", 0) != 0 && entered.rfind("https://", 0) != 0) {
                    log.Warn("ime: invalid URL ignored (must start with http:// or https://)");
                    entered = settings.debug_url;
                }
                settings.debug_url = entered;
                if (litch::app::SaveSettings(settings, litch::paths::ConfigPath())) {
                    log.Info("debug_url saved to config");
                }
                if (!settings.debug_url.empty()) {
                    if (downloads.AddUrl(settings.debug_url)) {
                        log.Info("resolve started: %s", litch::util::RedactUrlPassword(settings.debug_url).c_str());
                    }
                }
            }
        }
        if (actions.addDebugUrl) {
            if (settings.debug_url.empty()) {
                log.Warn("debug URL not set yet (Settings tab, press Cross)");
            } else if (downloads.AddUrl(settings.debug_url)) {
                log.Info("resolve started: %s", litch::util::RedactUrlPassword(settings.debug_url).c_str());
            }
        }
        if (actions.toggleSelected && actions.selectedIndex >= 0 &&
            actions.selectedIndex < (int)views.size()) {
            const auto& v = views[actions.selectedIndex];
            if (v.statusText == "complete" || v.statusText == "installed" ||
                v.statusText == "install_failed") {
                if (downloads.RequestInstall(v.id)) {
                    log.Info("install requested: %s", v.filename.c_str());
                }
            } else if (v.statusText == "paused") {
                downloads.ResumeJob(v.id);
            } else {
                downloads.PauseJob(v.id);
            }
        }
        if (actions.cancelSelected && actions.selectedIndex >= 0 &&
            actions.selectedIndex < (int)views.size()) {
            const std::string id = views[actions.selectedIndex].id;
            downloads.CancelJob(id);
            log.Info("job cancelled: %s", id.c_str());
        }

        litch::download::EngineSnapshot es = downloads.Snapshot();
        litch::ui::UiModel model;
        model.settings = &settings;
        for (const auto& v : views) {
            litch::ui::UiJob uj;
            uj.id = v.id;
            uj.filename = v.filename;
            uj.statusText = v.statusText;
            uj.errorText = v.errorText;
            uj.done = v.done;
            uj.total = v.total;
            uj.speed = v.speed;
            model.jobs.push_back(uj);
        }
        model.logLines = log.LastLines(22);
        if (frame % 60 == 0) {
            cachedFreeBytes = litch::util::FreeSpaceBytes(litch::paths::DataRoot());
        }
        model.freeBytes = cachedFreeBytes;
        model.engineReady = es.ready;
        model.engineFailed = es.failed;
        model.resolving = downloads.IsResolving();
        model.lastError = downloads.LastError();
        model.telegramStatus = telegram.StatusText();
        model.pairCodeText = telegram.PairCodeText();
        if (telegram.AllowedChatId() != 0 && telegram.AllowedChatId() != settings.allowed_chat_id) {
            // Pairing happened on the poller thread: keep the UI-side
            // settings copy (and any later IME save) in sync with it.
            settings.allowed_chat_id = telegram.AllowedChatId();
            log.Info("telegram: paired chat %lld synced to settings", settings.allowed_chat_id);
        }
        model.frame = frame;
        ui.Draw(model);
        renderer.Present(frame);
    }

    log.Info("exit requested: shutting down engine (flush control files)");
    pad.StopInputThread();
    telegram.Stop();
    downloads.Stop();
    litch::platform::RestoreSandbox();
    log.Info("shutdown complete");
    return 0;
}
