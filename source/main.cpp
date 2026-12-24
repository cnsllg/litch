// Litch — main application (Phase 3: first manual download).
//
// Startup order: paths/dirs -> logger -> settings -> job_db -> network
// (SceNetInit) -> aria2 engine (thread) -> renderer/pad/UI loop ->
// sequential shutdown: engine shutdown(force) (control file flushed),
// then the final log line.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <chrono>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "app/job_db.h"
#include "app/i18n.h"
#include "app/logger.h"
#include "app/settings.h"
#include "app/updater.h"
#include "app/updater_parse.h"
#include "download/download_manager.h"
#include "download/speed_test.h"
#include "platform/ime.h"
#include "platform/net_compat.h"
#include "platform/pad.h"
#include "platform/sandbox.h"
#include "platform/system_info.h"
#include "platform/util_fs.h"
#include "storage/paths.h"
#include "app/web_config_server.h"
#include "app/web_parse.h"
#include "platform/qr_code.h"
#include "telegram/telegram_poller.h"
#include "ui/renderer.h"
#include "ui/ui_main.h"

#if defined(__PS4__)
#include <orbis/SystemService.h>
#include <orbis/Sysmodule.h>
#endif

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
    {
        litch::app::Language lang = litch::app::Language::English;
        litch::app::ParseLanguage(settings.language, &lang);
        litch::app::SetLanguage(lang);
    }
    log.SetSecret(settings.bot_token);
    log.SetSecret(settings.pixeldrain_api_key);
    log.Info("config: chatId=%lld maxConcurrent=%d split=%d autoInstall=%d storage=%s limitBps=%lld",
             settings.allowed_chat_id, settings.max_concurrent, settings.split,
             settings.auto_install ? 1 : 0, litch::paths::StorageLabel(settings.storage_target).c_str(),
             settings.download_limit_bps);
    const litch::platform::FirmwareInfo firmware = litch::platform::GetFirmwareInfo();
    log.Info("system: litch=%s firmware='%s' swver %s", litch::app::AppVersion(),
             firmware.version.c_str(), firmware.raw.c_str());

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
    // Restart helper for token changes (IME/web edit): Stop+Start the
    // poller with the current settings copy.
    auto restartTelegram = [&]() {
        telegram.Stop();
        if (telegram.Start(settings, caCertPath, litch::paths::ConfigPath(),
                           litch::paths::TelegramOffsetPath(), downloads)) {
            log.Info("telegram: poller restarted with new settings");
        } else {
            log.Warn("telegram: poller restart failed (bot_token empty?)");
        }
    };

    // Web configuration server (Phase 8): phone scans the QR code on the
    // Settings screen. Edits arrive as pending settings drained below on
    // this (UI) thread, which owns the live Settings struct.
    litch::app::WebConfigServer webConfig;
    std::vector<std::string> qrRows;
    if (webConfig.Start(8080, caCertPath)) {
        log.Info("web config: server listening (URL/QR on Settings screen)");
        litch::platform::QrCode qr;
        if (litch::platform::EncodeQr(webConfig.UrlText(), &qr)) {
            for (const auto& row : qr.modules) {
                std::string line;
                for (bool dark : row) line += dark ? '#' : ' ';
                qrRows.push_back(line);
            }
        } else {
            log.Warn("web config: QR encode failed for URL length %zu", webConfig.UrlText().size());
        }
    } else {
        log.Warn("web config: server failed to start");
    }
    std::string noticeText;
    uint64_t noticeUntilFrame = 0;
    // Automatic error reports to the paired Telegram chat: one per job,
    // rate-limited, only for failures that happen in this session (a
    // restored job is seeded on first sight and never reported).
    std::unordered_map<std::string, std::string> lastJobStatus;
    std::unordered_set<std::string> reportedJobs;
    uint64_t lastErrorReportFrame = 0;
    int errorReportsThisSession = 0;
    // Available download disks, refreshed ~1x/sec in the UI loop
    // (mount list syscall); the Settings picker cycles within it.
    std::vector<std::string> storageTargets = litch::paths::AvailableStorageTargets();

    // Speed test (Speed tab): discard-mode throughput probe on its
    // own worker threads; never touches the download queue or disk.
    litch::download::SpeedTester speedTest(caCertPath);

    // Auto updater: checks GitHub for a newer release (on by default),
    // downloads the update through the normal queue, then hands the
    // verified package to BGFT so the system installs it when Litch
    // closes. Blocking work stays on the updater's own worker thread.
    litch::app::Updater updater(caCertPath);
    updater.Start();
    if (settings.update_check_on_start) updater.RequestCheck();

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

        if (auto pending = webConfig.TakePendingSettings()) {
            litch::app::Settings next = *pending;
            if (settings.allowed_chat_id != 0 && next.allowed_chat_id == 0) {
                next.allowed_chat_id = settings.allowed_chat_id;  // keep pairing
            }
            const bool tokenChanged = next.bot_token != settings.bot_token;
            settings = next;
            {
                litch::app::Language lang = litch::app::Language::English;
                litch::app::ParseLanguage(settings.language, &lang);
                litch::app::SetLanguage(lang);
            }
            if (!settings.bot_token.empty()) log.SetSecret(settings.bot_token);
            if (litch::app::SaveSettings(settings, litch::paths::ConfigPath())) {
                log.Info("web config: settings applied from web UI");
            } else {
                log.Warn("web config: failed to save settings");
            }
            downloads.UpdateRuntimeSettings(settings);
            if (tokenChanged) restartTelegram();
            noticeText = litch::app::T("Settings saved from web browser");
            noticeUntilFrame = frame + 600;
        }

        // Web dashboard commands (the web thread only queues them;
        // execution stays on this UI thread, like the TV menu).
        for (const auto& cmd : webConfig.TakePendingCommands()) {
            using Kind = litch::app::WebCommand::Kind;
            switch (cmd.kind) {
                case Kind::AddUrl: {
                    const std::string url =
                        !cmd.url.empty() ? cmd.url : settings.debug_url;
                    if (!url.empty() && !downloads.AddUrl(url)) {
                        log.Info("web: add URL already queued or rejected");
                    }
                    break;
                }
                case Kind::Pause: downloads.PauseJob(cmd.jobId); break;
                case Kind::Resume: downloads.ResumeJob(cmd.jobId); break;
                case Kind::Cancel: downloads.CancelJob(cmd.jobId); break;
                case Kind::Install: downloads.RequestInstall(cmd.jobId); break;
                case Kind::Retry: {
                    std::string origin;
                    for (const auto& v : downloads.Jobs()) {
                        if (v.id == cmd.jobId) {
                            origin = v.originUrl;
                            break;
                        }
                    }
                    if (!origin.empty()) downloads.AddUrl(origin);
                    break;
                }
                case Kind::Move: {
                    std::string err;
                    if (!downloads.MoveJobFile(cmd.jobId, cmd.destDir, &err)) {
                        log.Warn("web: move failed: %s", err.c_str());
                    }
                    break;
                }
                case Kind::TestBot: telegram.RequestTest(settings.bot_token); break;
            }
        }

        std::vector<litch::download::JobView> views = downloads.Jobs();

        // Update lifecycle (Apollo pattern): the update package is a
        // normal queue job downloaded into /data/pkg; when it finishes,
        // the updater validates it and tells the user to install it from
        // Package Installer. Failed/cancelled downloads reset the state.
        {
            litch::app::UpdateStatus ust = updater.Snapshot();
            if (!ust.pkgName.empty() && ust.downloading) {
                for (const auto& v : views) {
                    if (v.filename != ust.pkgName) continue;
                    if (v.statusText == "complete") {
                        std::string path =
                            !v.path.empty()
                                ? v.path
                                : (v.storageRoot.empty() ? litch::paths::DownloadsDir()
                                                        : v.storageRoot) +
                                      (v.subdir.empty() ? "" : "/" + v.subdir) + "/" + v.filename;
                        updater.MarkDownloaded(path);
                    } else if (v.statusText == "error" || v.statusText == "failed_verify" ||
                               v.statusText == "cancelled") {
                        updater.MarkDownloadFailed(v.statusText);
                    }
                    break;
                }
            }
            while (true) {
                std::string msg = updater.TakeTelegramMessage();
                if (msg.empty()) break;
                if (telegram.Running()) telegram.Notify(msg);
            }
        }

        // Error reports: a job that newly turns into a terminal failure
        // sends the log tail to the paired chat with instructions to
        // forward it to the maintainer. At most 3 per session, one every
        // ~30 seconds, never for jobs that were already failed at start.
        for (const auto& v : views) {
            auto it = lastJobStatus.find(v.id);
            if (it == lastJobStatus.end()) {
                lastJobStatus[v.id] = v.statusText;
                continue;
            }
            const std::string prev = it->second;
            it->second = v.statusText;
            auto isFail = [](const std::string& st) {
                return st == "error" || st == "failed_verify" || st == "install_failed";
            };
            if (!isFail(v.statusText) || isFail(prev)) continue;
            if (reportedJobs.count(v.id) != 0) continue;
            reportedJobs.insert(v.id);
            if (errorReportsThisSession >= 3 || frame < lastErrorReportFrame + 1800) continue;
            ++errorReportsThisSession;
            lastErrorReportFrame = frame;
            // Sent as a document (the log as a file) with a short
            // caption: Telegram text messages would truncate the log.
            const std::string reportPath = litch::paths::LogsDir() + "/error-report-" +
                                           std::to_string(frame) + ".log";
            std::vector<std::string> context;
            context.push_back(std::string("Litch: ") + litch::app::AppVersion() +
                              " (content " + "IV0000-LTCH00001_00-LITCH00000000000" + ")");
            context.push_back("Firmware: " +
                              (firmware.version.empty() ? std::string("(unknown)")
                                                        : firmware.version) +
                              " swver " + firmware.raw);
            context.push_back("Storage: " +
                              litch::paths::StorageLabel(settings.storage_target) + " dir=" +
                              settings.download_dir + " free=" +
                              std::to_string(cachedFreeBytes) + " bytes");
            context.push_back("Job: id=" + v.id + " attempts=" +
                              std::to_string(jobDb.AttemptsOf(v.id)) + " gid=" +
                              std::to_string(v.gid) + " subdir=" + v.subdir);
            context.push_back("Origin: " + litch::util::RedactUrlPassword(v.originUrl));
            context.push_back("Path: " + (v.path.empty() ? std::string("(unknown)") : v.path));
            std::vector<std::string> lines;
            auto tailLines = [](const std::string& text, size_t maxLines) {
                std::vector<std::string> all;
                size_t start = 0;
                while (start <= text.size()) {
                    size_t nl = text.find('\n', start);
                    all.push_back(text.substr(start, nl == std::string::npos
                                                         ? std::string::npos
                                                         : nl - start));
                    if (nl == std::string::npos) break;
                    start = nl + 1;
                }
                if (all.size() > maxLines) all.erase(all.begin(), all.end() - maxLines);
                return all;
            };
            std::string aria2Log;
            if (litch::util::ReadFile(litch::paths::Aria2LogPath(), &aria2Log)) {
                const auto aria2Tail = tailLines(aria2Log, 40);
                if (!aria2Tail.empty()) {
                    lines.push_back("----- aria2.log (last 40) -----");
                    for (const auto& l : aria2Tail) lines.push_back(l);
                }
            }
            lines.push_back("----- app.log (last 200) -----");
            for (const auto& l : log.LastLines(200)) {
                // The Telegram long-poll cycle floods the tail every few
                // seconds; drop it so the report keeps the actual context.
                if (l.find("api.telegram.org") != std::string::npos) continue;
                if (l.find("curl: cleanup detached") != std::string::npos) continue;
                lines.push_back(l);
            }
            const std::string content = litch::telegram::BuildErrorReportMessage(
                v.filename, v.statusText, v.errorText, context, lines, 200000);
            const std::string caption = litch::telegram::BuildErrorReportCaption(
                v.filename, v.statusText, v.errorText);
            if (litch::util::WriteFileAtomic(reportPath, content)) {
                telegram.NotifyDocument(reportPath, caption);
            } else {
                telegram.Notify(caption);
            }
            log.Info("error report queued for Telegram (%s %s)", v.filename.c_str(),
                     v.statusText.c_str());
        }

        auto saveSettingsNotice = [&](const char* what) {
            if (litch::app::SaveSettings(settings, litch::paths::ConfigPath())) {
                log.Info("%s saved to config", what);  // log stays English
            }
            noticeText = litch::app::TF("%s saved", litch::app::T(what));
            noticeUntilFrame = frame + 600;
        };
        auto adjustNumeric = [&](int field, int delta, bool wrap) {
            if (field == litch::ui::kFieldConcurrent) {
                int v = settings.max_concurrent + delta;
                if (wrap && v > 10) v = 1;
                if (wrap && v < 1) v = 10;
                settings.max_concurrent = v < 1 ? 1 : (v > 10 ? 10 : v);
                saveSettingsNotice("Max concurrent");
                noticeText = litch::app::T("Max concurrent saved (applies on restart)");
            } else if (field == litch::ui::kFieldSplit) {
                int v = settings.split + delta;
                if (wrap && v > 16) v = 1;
                if (wrap && v < 1) v = 16;
                settings.split = v < 1 ? 1 : (v > 16 ? 16 : v);
                saveSettingsNotice("Split");
                noticeText = litch::app::T("Split saved (applies on restart)");
            } else if (field == litch::ui::kFieldSpeedLimit) {
                settings.download_limit_bps =
                    litch::app::DownloadLimitNextPreset(settings.download_limit_bps, delta);
                saveSettingsNotice("Speed limit");
                downloads.UpdateRuntimeSettings(settings);
                noticeText = litch::app::TF(
                    "Speed limit: %s (applies immediately)",
                    litch::app::T(litch::app::FormatDownloadLimit(
                                      settings.download_limit_bps)
                                      .c_str()));
            } else if (field == litch::ui::kFieldStorage) {
                if (!storageTargets.empty()) {
                    int idx = -1;
                    for (int i = 0; i < (int)storageTargets.size(); ++i) {
                        if (storageTargets[i] == settings.storage_target) idx = i;
                    }
                    const int n = (int)storageTargets.size();
                    const int next = ((idx + delta) % n + n) % n;
                    settings.storage_target = storageTargets[next];
                    settings.download_dir =
                        litch::paths::DownloadsDirForTarget(settings.storage_target);
                    saveSettingsNotice("Download storage");
                    downloads.UpdateRuntimeSettings(settings);
                    noticeText = litch::app::TF(
                        "Download storage: %s (new jobs only)",
                        litch::paths::StorageLabel(settings.storage_target).c_str());
                }
            } else if (field == litch::ui::kFieldLanguage) {
                settings.language = settings.language == "id" ? "en" : "id";
                litch::app::Language lang = litch::app::Language::English;
                litch::app::ParseLanguage(settings.language, &lang);
                litch::app::SetLanguage(lang);
                saveSettingsNotice("Language");
                noticeText = litch::app::TF(
                    "Language: %s",
                    settings.language == "id" ? "Bahasa Indonesia" : "English");
            }
            noticeUntilFrame = frame + 600;
        };
        if (actions.settingsAdjust != 0) {
            adjustNumeric(ui.SelectedSettingsField(), actions.settingsAdjust, false);
        }
        if (actions.settingsActivate) {
            switch (ui.SelectedSettingsField()) {
                case litch::ui::kFieldToken: {
                    char buf[1024] = {};
                    if (litch::platform::ShowTextInput(litch::app::T("Bot token"), buf, sizeof(buf))) {
                        std::string entered = Trim(buf);
                        // Recover the token from pasted BotFather text or
                        // invisible characters before validating.
                        if (!entered.empty() &&
                            !litch::app::IsValidBotTokenFormat(entered)) {
                            entered = litch::app::NormalizeBotToken(entered);
                        }
                        if (entered.empty()) {
                            noticeText = litch::app::T("Bot token unchanged");
                        } else if (!litch::app::IsValidBotTokenFormat(entered)) {
                            noticeText = litch::app::T("Invalid bot token format");
                            log.Warn("telegram: invalid bot token format rejected at IME");
                        } else {
                            bool changed = entered != settings.bot_token;
                            settings.bot_token = entered;
                            log.SetSecret(settings.bot_token);
                            saveSettingsNotice("Bot token");
                            if (changed) restartTelegram();
                        }
                        noticeUntilFrame = frame + 600;
                    }
                    break;
                }
                case litch::ui::kFieldTest:
                    telegram.RequestTest(settings.bot_token);
                    noticeText = litch::app::T("Testing bot connection...");
                    noticeUntilFrame = frame + 600;
                    break;
                case litch::ui::kFieldConcurrent:
                case litch::ui::kFieldSplit:
                case litch::ui::kFieldSpeedLimit:
                case litch::ui::kFieldStorage:
                case litch::ui::kFieldLanguage:
                    adjustNumeric(ui.SelectedSettingsField(), 1, true);
                    break;
                case litch::ui::kFieldAutoInstall:
                    settings.auto_install = !settings.auto_install;
                    saveSettingsNotice("Auto-install");
                    downloads.UpdateRuntimeSettings(settings);
                    break;
                case litch::ui::kFieldDeletePkg:
                    settings.delete_pkg_after_install = !settings.delete_pkg_after_install;
                    saveSettingsNotice("Delete pkg after install");
                    downloads.UpdateRuntimeSettings(settings);
                    break;
                case litch::ui::kFieldBackground:
                    settings.background_install = !settings.background_install;
                    saveSettingsNotice("Background install");
                    downloads.UpdateRuntimeSettings(settings);
                    break;
                case litch::ui::kFieldDebugUrl: {
                    char buf[1024];
                    strncpy(buf, settings.debug_url.c_str(), sizeof(buf) - 1);
                    buf[sizeof(buf) - 1] = '\0';
                    if (litch::platform::ShowTextInput(litch::app::T("Download URL (.pkg)"), buf, sizeof(buf))) {
                        std::string entered = Trim(buf);
                        if (entered.rfind("http://", 0) != 0 && entered.rfind("https://", 0) != 0) {
                            log.Warn("ime: invalid URL ignored (must start with http:// or https://)");
                            entered = settings.debug_url;
                        }
                        settings.debug_url = entered;
                        if (litch::app::SaveSettings(settings, litch::paths::ConfigPath())) {
                            log.Info("debug_url saved to config");
                        }
                        if (!settings.debug_url.empty() &&
                            downloads.AddUrl(settings.debug_url)) {
                            log.Info("resolve started: %s",
                                     litch::util::RedactUrlPassword(settings.debug_url).c_str());
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }
        if (actions.bgWarningChoice == 1) {
            // Disclaimer accepted: enable background install.
            settings.background_install = true;
            if (litch::app::SaveSettings(settings, litch::paths::ConfigPath())) {
                log.Info("Background install saved to config");
            }
            downloads.UpdateRuntimeSettings(settings);
            noticeText = litch::app::T("Background install");
            noticeUntilFrame = frame + 600;
        }
        if (actions.updateDialogChoice == 1) {
            // Startup dialog "Download it now?": queue the release pkg
            // into /data/pkg (Apollo pattern); Package Installer
            // installs it after Litch closes.
            litch::app::UpdateStatus u = updater.Snapshot();
            std::string existingUpdatePath;
            for (const auto& v : views) {
                if (v.filename != u.pkgName) continue;
                if (v.statusText == "complete") {
                    existingUpdatePath =
                        !v.path.empty()
                            ? v.path
                            : (v.storageRoot.empty() ? litch::paths::DownloadsDir()
                                                    : v.storageRoot) +
                                  (v.subdir.empty() ? "" : "/" + v.subdir) + "/" + v.filename;
                }
                break;
            }
            if (!existingUpdatePath.empty() && !u.done) {
                updater.MarkDownloaded(existingUpdatePath);
                noticeText = litch::app::T("Finalizing downloaded update...");
            } else if (!u.done) {
                litch::util::EnsureDir("/data/pkg");
                if (downloads.AddUrlTo(u.pkgUrl, "/data/pkg")) {
                    updater.MarkDownloading();
                    noticeText = litch::app::T("Update download queued");
                } else {
                    noticeText = litch::app::T("Could not queue the update download");
                }
            }
            noticeUntilFrame = frame + 600;
        }
        if (actions.speedStop) {
            speedTest.Stop();
            noticeText = litch::app::T("Speed test stopped");
            noticeUntilFrame = frame + 600;
        } else if (actions.speedRun) {
            noticeText = speedTest.Start(actions.speedProfile, settings.split)
                             ? litch::app::T("Speed test running...")
                             : litch::app::T("Speed test could not start");
            noticeUntilFrame = frame + 600;
        }
        if (actions.menuChosen) {
            using litch::ui::JobAction;
            const std::string jobId = actions.menuJobId;
            std::string originUrl;
            std::string filename;
            std::string jobPath;
            std::string jobSubdir;
            for (const auto& v : views) {
                if (v.id == jobId) {
                    originUrl = v.originUrl;
                    filename = v.filename;
                    jobPath = v.path;
                    jobSubdir = v.subdir;
                    break;
                }
            }
            switch (actions.menuAction) {
                case JobAction::Pause:
                    downloads.PauseJob(jobId);
                    break;
                case JobAction::Resume:
                    downloads.ResumeJob(jobId);
                    break;
                case JobAction::Install:
                    if (downloads.RequestInstall(jobId)) {
                        log.Info("install requested: %s", filename.c_str());
                    }
                    break;
                case JobAction::MoveFile: {
                    const std::string baseDir =
                        settings.download_dir.empty() ? litch::paths::DownloadsDir()
                                                      : settings.download_dir;
                    const std::string srcPath =
                        !jobPath.empty()
                            ? jobPath
                            : baseDir + (jobSubdir.empty() ? "" : "/" + jobSubdir) + "/" +
                                  filename;
                    if (!litch::util::FileExists(srcPath)) {
                        downloads.LogJobEvent(jobId, "move skipped: file not found");
                        log.Warn("move skipped, file not found: %s", srcPath.c_str());
                        break;
                    }
                    char buf[1024];
                    strncpy(buf, "/data/pkg", sizeof(buf) - 1);
                    buf[sizeof(buf) - 1] = '\0';
                    if (litch::platform::ShowTextInput(litch::app::T("Destination directory"), buf,
                                                       sizeof(buf))) {
                        std::string dest = Trim(buf);
                        if (!dest.empty()) {
                            std::string err;
                            if (downloads.MoveJobFile(jobId, dest, &err)) {
                                log.Info("moved %s to %s", filename.c_str(), dest.c_str());
                            } else {
                                log.Warn("move failed for %s: %s", filename.c_str(),
                                         err.c_str());
                            }
                        }
                    }
                    break;
                }
                case JobAction::Delete:
                    downloads.CancelJob(jobId);
                    log.Info("job cancelled: %s", jobId.c_str());
                    break;
                case JobAction::Retry:
                    // AddUrl re-resolves an errored job in place.
                    if (!originUrl.empty()) downloads.AddUrl(originUrl);
                    break;
                case JobAction::AddDebugUrl:
                    if (settings.debug_url.empty()) {
                        log.Warn("debug URL not set yet (Settings tab, press Cross)");
                    } else if (downloads.AddUrl(settings.debug_url)) {
                        log.Info("resolve started: %s",
                                 litch::util::RedactUrlPassword(settings.debug_url).c_str());
                    }
                    break;
            }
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
            uj.originUrl = v.originUrl;
            uj.path = v.path;
            uj.subdir = v.subdir;
            uj.contentId = v.contentId;
            uj.titleId = v.titleId;
            uj.iconSourcePath = v.iconSourcePath;
            uj.logLines = v.logLines;
            model.jobs.push_back(uj);
        }
        model.logLines = log.LastLines(22);
        if (frame % 60 == 0) {
            storageTargets = litch::paths::AvailableStorageTargets();
            bool targetMounted = settings.storage_target == "internal";
            for (const auto& t : storageTargets) {
                if (t == settings.storage_target) targetMounted = true;
            }
            const std::string freeDir =
                targetMounted ? settings.download_dir : litch::paths::DownloadsDir();
            cachedFreeBytes =
                litch::util::FreeSpaceBytes(freeDir.empty() ? litch::paths::DataRoot() : freeDir);
            {
                litch::app::WebConfigSnapshot webSnap;
                webSnap.settings = settings;
                webSnap.telegramStatus = telegram.StatusText();
                webSnap.pairCodeText = telegram.PairCodeText();
                webSnap.testStatus = telegram.TestStatusText();
                webSnap.storageTargets = storageTargets;
                webSnap.engineReady = es.ready;
                webSnap.engineFailed = es.failed;
                webSnap.resolving = downloads.IsResolving();
                webSnap.lastError = litch::util::StripUrlQuery(downloads.LastError());
                webSnap.freeBytes = cachedFreeBytes;
                webSnap.logLines = log.LastLines(120);
                for (const auto& v : views) {
                    litch::app::WebJobSnapshot wj;
                    wj.id = v.id;
                    wj.filename = v.filename;
                    wj.statusText = v.statusText;
                    wj.errorText =
                        litch::util::StripUrlQuery(litch::util::RedactUrlPassword(v.errorText));
                    wj.host = litch::app::WebHostLabel(v.originUrl);
                    wj.contentId = v.contentId;
                    wj.titleId = v.titleId;
                    wj.done = v.done;
                    wj.total = v.total;
                    wj.speed = v.speed;
                    wj.logLines = v.logLines;
                    webSnap.jobs.push_back(wj);
                }
                webConfig.SetSnapshot(webSnap);
            }
        }
        model.freeBytes = cachedFreeBytes;
        model.engineReady = es.ready;
        model.engineFailed = es.failed;
        model.resolving = downloads.IsResolving();
        model.lastError = downloads.LastError();
        model.telegramStatus = telegram.StatusText();
        model.pairCodeText = telegram.PairCodeText();
        model.telegramTestStatus = telegram.TestStatusText();
        model.noticeText = frame < noticeUntilFrame ? noticeText : "";
        model.webUrlText = webConfig.UrlText();
        model.webCodeText = webConfig.WebCodeText();
        model.storageTargets = storageTargets;
        model.speed = speedTest.Snapshot();
        model.update = updater.Snapshot();
        model.qrRows = qrRows;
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
    // Animated closing screen: one step per real shutdown stage so the
    // exit never looks frozen (each Stop can take a while).
    constexpr int kClosingSteps = 7;
    int closingStep = 0;
    auto closing = [&]() {
        ui.DrawClosing(closingStep, kClosingSteps);
        renderer.Present((uint64_t)closingStep);
        if (closingStep + 1 < kClosingSteps) ++closingStep;
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    };
    closing();
    // No new detached curl-cleanup threads from here on: they are the
    // only teardown work that can still be running when the process dies.
    litch::download::SetHttpShutdown(true);
    pad.StopInputThread();
    closing();
    webConfig.Stop();
    closing();
    telegram.Stop();
    closing();
    speedTest.Stop();
    updater.Stop();
    closing();
    downloads.Stop();
    closing();
    const int cleanupLeft = litch::download::WaitForHttpCleanup(3000);
    log.Info("exit: curl cleanup threads remaining=%d", cleanupLeft);
    litch::platform::RestoreSandbox();
    closing();
    log.Info("shutdown complete");
#if defined(__PS4__)
    // Proper application exit (Apollo's pattern): ask the system to close
    // the app instead of terminating the process ourselves - the raw exit
    // was followed by CE-34878-0 reports.
    {
        uint32_t loadRc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);
        log.Info("exit: system service load rc=0x%08x", (unsigned)loadRc);
        int32_t execRc = sceSystemServiceLoadExec("exit", nullptr);
        log.Info("exit: LoadExec rc=0x%08x", (unsigned)execRc);
    }
#endif
#if defined(__PS4__)
    // Everything is stopped and every log line is flushed. Skip the
    // runtime teardown: detached curl-cleanup threads can still be
    // running there and crash the exiting process (CE-34878-0 observed
    // right after a clean "shutdown complete").
    _exit(0);
#endif
    return 0;
}