#include "app/updater.h"

#include "app/i18n.h"
#include "app/logger.h"
#include "app/updater_parse.h"
#include "download/http_fetcher.h"
#include "installer/pkg_verify.h"
#include "storage/paths.h"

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
        tasks_.push_back({Task::Kind::Check, ""});
    }
    cv_.notify_one();
}

void Updater::MarkDownloading() {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.downloading = true;
    status_.message = status_.latestVersion.empty()
                          ? "Downloading update..."
                          : "Downloading update v" + status_.latestVersion + "...";
}

void Updater::MarkDownloaded(const std::string& pkgPath) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.done) return;
        tasks_.push_back({Task::Kind::Downloaded, pkgPath});
    }
    cv_.notify_one();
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

void Updater::SetStatus(const UpdateStatus& next) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = next;
}

void Updater::Loop() {
    for (;;) {
        Task task{Task::Kind::Check, ""};
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stop_.load() || !tasks_.empty(); });
            if (stop_.load()) return;
            task = tasks_.front();
            tasks_.pop_front();
        }
        if (task.kind == Task::Kind::Check) {
            DoCheck();
        } else {
            DoDownloaded(task.path);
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
            telegramOut_.push_back(
                TF("Litch update v%s is available. Open Litch to download it.",
                   info.version.c_str()));
        }
    } else {
        next.available = false;
        next.message = std::string("Up to date (v") + AppVersion() + ")";
    }
    SetStatus(next);
}

void Updater::DoDownloaded(const std::string& path) {
    auto& log = GetLogger();
    installer::PkgInfo info;
    std::string parseError;
    UpdateStatus next;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        next = status_;
    }
    if (!installer::ParsePkgHeader(path, &info, &parseError)) {
        next.downloading = false;
        next.message = "Update package unreadable: " + parseError;
        SetStatus(next);
        return;
    }
    if (info.titleId != LITCH_TITLE_ID) {
        next.downloading = false;
        next.message = "Update package is for " + info.titleId + ", not Litch";
        log.Warn("update: rejecting package title %s (expected %s)", info.titleId.c_str(),
                 LITCH_TITLE_ID);
        SetStatus(next);
        return;
    }
    next.downloading = false;
    next.done = true;
    next.message = "Update downloaded - install it from GoldHEN Package Installer";
    log.Info("update: package ready at %s (title %s)", path.c_str(), info.titleId.c_str());
    {
        std::lock_guard<std::mutex> lock(mutex_);
        telegramOut_.push_back(T(
            "Litch update downloaded to /data/pkg. Close Litch, then install it from GoldHEN "
            "Package Installer."));
    }
    SetStatus(next);
}

}  // namespace litch::app
