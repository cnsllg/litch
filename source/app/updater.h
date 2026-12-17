#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

// Auto updater orchestration (network only; the pure manifest and
// version helpers live in app/updater_parse.*). The worker thread does
// the blocking GitHub check; the UI thread reads Snapshot() and
// triggers requests. Update model (Apollo Save Tool's proven pattern):
// check -> download the release .pkg into /data/pkg -> tell the user to
// install it from GoldHEN Package Installer. Litch never installs its
// own update while running (AppInstUtil on the running title
// terminates the app; BGFT refuses it with 0x80990088).
namespace litch::app {

struct UpdateStatus {
    bool checking = false;
    std::string latestVersion;  // normalized ("1.0.2"); empty until known
    bool available = false;     // latest > running version
    bool downloading = false;   // update pkg queued/downloading
    bool done = false;          // update pkg present in /data/pkg
    std::string message;        // one-line status for UI/Telegram
    std::string pkgName;        // release asset file name
    std::string pkgUrl;         // release asset URL
};

class Updater {
public:
    explicit Updater(std::string caCertPath);
    ~Updater();
    Updater(const Updater&) = delete;
    Updater& operator=(const Updater&) = delete;

    void Start();  // spawn the worker thread (idempotent)
    void Stop();   // join the worker (drops pending tasks)

    void RequestCheck();
    void MarkDownloading();
    // The update package finished downloading (verified by the queue):
    // validates that it is a Litch package and flips to done.
    void MarkDownloaded(const std::string& pkgPath);
    void MarkDownloadFailed(const std::string& reason);
    UpdateStatus Snapshot() const;

    // Messages for the Telegram poller to deliver; empty when none.
    std::string TakeTelegramMessage();

private:
    struct Task {
        enum class Kind { Check, Downloaded } kind;
        std::string path;
    };

    void Loop();
    void DoCheck();
    void DoDownloaded(const std::string& path);
    void SetStatus(const UpdateStatus& next);

    std::string caCertPath_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> tasks_;
    UpdateStatus status_;
    std::string latestVersionNotified_;  // avoid repeating "available" notices
    std::deque<std::string> telegramOut_;
};

}  // namespace litch::app
