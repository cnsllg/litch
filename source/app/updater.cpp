#include "app/updater.h"

#include <cstdio>
#include <vector>

#include "app/logger.h"
#include "app/updater_parse.h"
#include "download/http_fetcher.h"
#include "installer/pkg_installer.h"
#include "installer/pkg_verify.h"
#include "platform/util_fs.h"

#ifndef LITCH_TITLE_ID
#define LITCH_TITLE_ID "LTCH00001"
#endif

namespace litch::app {

Updater::Updater(std::string caCertPath) : caCertPath_(std::move(caCertPath)) {
    status_.message = std::string("Up to date check idle (v") + AppVersion() + ")";
}

Updater::~Updater() { Stop(); }

void Updater::Start() {
    if (thread_.joinable()) return;
    stop_.store(false);
    thread_ = std::thread([this]() { Loop(); });
}

void Updater::Stop() {
    stop_.store(true);
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Updater::RequestCheck() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push_back({TaskKind::Check, ""});
    }
    cv_.notify_one();
}

void Updater::RequestRegister(const std::string& pkgPath) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.handedOff) return;  // one handoff per download
        pendingPkgPath_ = pkgPath;
        status_.ready = true;
        status_.message = "Update downloaded, registering...";
        tasks_.push_back({TaskKind::Register, pkgPath});
    }
    cv_.notify_one();
}

void Updater::RetryRegister() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.handedOff || pendingPkgPath_.empty()) return;
        status_.message = "Retrying update registration...";
        tasks_.push_back({TaskKind::Register, pendingPkgPath_});
    }
    cv_.notify_one();
}

void Updater::ResetIfPkg(const std::string& filename) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (filename.empty() || filename != status_.pkgName) return;
    status_.downloading = false;
    status_.ready = false;
    status_.registered = false;
    status_.handedOff = false;
    pendingPkgPath_.clear();
    status_.message = status_.available
                          ? "v" + status_.latestVersion + " available (X: download)"
                          : std::string("Up to date (v") + AppVersion() + ")";
}

void Updater::MarkDownloading() {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.downloading = true;
    status_.message = status_.latestVersion.empty()
                          ? "Downloading update..."
                          : "Downloading update v" + status_.latestVersion + "...";
}

void Updater::MarkDownloadFailed(const std::string& reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.downloading = false;
    status_.message = "Update download failed: " + reason;
}

UpdateStatus Updater::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

std::string Updater::TakeTelegramMessage() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (telegramOut_.empty()) return "";
    std::string msg = telegramOut_.front();
    telegramOut_.pop_front();
    return msg;
}

void Updater::PushTelegram(const std::string& text) {
    // Caller holds mutex_.
    telegramOut_.push_back(text);
}

void Updater::SetStatus(const UpdateStatus& next) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = next;
}

void Updater::Loop() {
    for (;;) {
        Task task{TaskKind::Check, ""};
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stop_.load() || !tasks_.empty(); });
            if (stop_.load()) return;
            task = tasks_.front();
            tasks_.pop_front();
        }
        if (task.kind == TaskKind::Check) {
            DoCheck();
        } else {
            DoRegister(task.path);
        }
    }
}

void Updater::DoCheck() {
    auto& log = GetLogger();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.checking = true;
        status_.message = "Checking for updates...";
    }
    const std::string url =
        std::string("https://api.github.com/repos/") + UpdateRepo() + "/releases/latest";
    download::HttpFetcher fetcher(caCertPath_);
    download::FetchResult res = fetcher.Get(url, {"Accept: application/vnd.github+json"}, 20);

    UpdateStatus next;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        next = status_;
    }
    next.checking = false;
    if (!res.ok) {
        next.message = "Update check failed: " + res.error;
        log.Warn("update: check failed: %s", res.error.c_str());
        SetStatus(next);
        return;
    }
    ReleaseInfo info;
    std::string parseError;
    if (!ParseLatestReleaseJson(res.body, &info, &parseError)) {
        next.message = "Update check failed: " + parseError;
        log.Warn("update: manifest parse failed: %s", parseError.c_str());
        SetStatus(next);
        return;
    }
    next.latestVersion = info.version;
    next.pkgName = info.pkgName;
    next.pkgUrl = info.pkgUrl;
    const int cmp = CompareVersions(info.version, AppVersion());
    log.Info("update: latest=%s running=%s cmp=%d asset=%s size=%lld", info.version.c_str(),
             AppVersion(), cmp, info.pkgName.c_str(), info.pkgSize);
    if (cmp > 0) {
        next.available = true;
        next.message = "v" + info.version + " available (X: download)";
        std::lock_guard<std::mutex> lock(mutex_);
        if (latestVersionNotified_ != info.version) {
            latestVersionNotified_ = info.version;
            PushTelegram("Litch update v" + info.version +
                         " is available. Open Litch > Settings > Update to download it.");
        }
    } else {
        next.available = false;
        next.message = std::string("Up to date (v") + AppVersion() + ")";
    }
    SetStatus(next);
}

void Updater::DoRegister(const std::string& path) {
    auto& log = GetLogger();
    installer::PkgInfo info;
    std::string parseError;
    UpdateStatus next;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        next = status_;
    }
    if (!installer::ParsePkgHeader(path, &info, &parseError)) {
        next.ready = false;
        next.message = "Update package unreadable: " + parseError;
        SetStatus(next);
        return;
    }
    if (info.titleId != LITCH_TITLE_ID) {
        next.ready = false;
        next.message = "Update package is for " + info.titleId + ", not Litch";
        log.Warn("update: rejecting package title %s (expected %s)", info.titleId.c_str(),
                 LITCH_TITLE_ID);
        SetStatus(next);
        return;
    }
    std::string storagePath;
    if (!util::ToStoragePath(path, &storagePath)) storagePath = path;
    const size_t slash = path.find_last_of('/');
    const std::string baseName = slash == std::string::npos ? path : path.substr(slash + 1);
    log.Info("update: registering BGFT update from %s", storagePath.c_str());
    installer::BgftRegisterOutcome reg = installer::BgftRegisterPkg(storagePath, baseName);
    if (reg.started) {
        next.registered = true;
        next.handedOff = true;
        next.message = "Update ready - close Litch to install";
        PushTelegram("Litch update downloaded. Close Litch and the system will finish installing "
                     "it.");
    } else if (reg.alreadyInstalled) {
        // 0x80990088/0x80990015: BGFT sees this content as already
        // installed and refuses to register while the title runs
        // (Itemzflow solves it by uninstalling first, which is not
        // acceptable for the running app).
        next.handedOff = true;
        next.message = "Update downloaded - close Litch, then install it from Package Installer";
        PushTelegram("Litch update downloaded, but it cannot be installed while Litch runs. "
                     "Close Litch, then install it from GoldHEN Package Installer.");
    } else if (reg.alreadyDownloading) {
        next.handedOff = true;
        next.message = "A BGFT task already exists - check Notifications > Downloads";
    } else {
        char buf[128];
        snprintf(buf, sizeof(buf), " (init 0x%x register 0x%x start 0x%x)", (unsigned)reg.initRc,
                 (unsigned)reg.registerRc, (unsigned)reg.startRc);
        next.message = "Update install could not be registered" + std::string(buf);
        next.ready = true;  // keep the file handoff so X can retry
    }
    log.Info("update: register done started=%d registered=%d registerRc=0x%x startRc=0x%x task=%d",
             reg.started ? 1 : 0, next.registered ? 1 : 0, (unsigned)reg.registerRc,
             (unsigned)reg.startRc, (int)reg.taskId);
    SetStatus(next);
}

}  // namespace litch::app
