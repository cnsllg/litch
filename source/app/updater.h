#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

// Auto updater orchestration (network + BGFT; the pure manifest and
// version helpers live in app/updater_parse.*). The worker thread does
// the blocking HTTP check and the BGFT registration; the UI thread only
// reads Snapshot() and triggers requests. The update package downloads
// through the normal DownloadManager queue (it is a regular direct-link
// job), so progress shows on the Queue tab like any download.
namespace litch::app {

struct UpdateStatus {
    bool checking = false;
    std::string latestVersion;  // normalized ("1.0.2"); empty until known
    bool available = false;     // latest > running version
    bool downloading = false;   // update pkg queued/downloading
    bool ready = false;         // downloaded + handed to the worker
    bool registered = false;    // BGFT accepted the update task
    bool handedOff = false;     // terminal: registered, or manual-install
                                // instructions issued (job -> update_ready)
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
    void RequestRegister(const std::string& pkgPath);  // after a verified download
    void RetryRegister();  // re-attempt BGFT for the last package
    // Clear the handoff state when the update job is deleted, so a later
    // check can download it again.
    void ResetIfPkg(const std::string& filename);
    void MarkDownloading();
    void MarkDownloadFailed(const std::string& reason);
    UpdateStatus Snapshot() const;

    // Messages for the Telegram poller to deliver; empty when none.
    std::string TakeTelegramMessage();

private:
    enum class TaskKind { Check, Register };
    struct Task {
        TaskKind kind;
        std::string path;
    };

    void Loop();
    void DoCheck();
    void DoRegister(const std::string& path);
    void PushTelegram(const std::string& text);
    void SetStatus(const UpdateStatus& next);

    std::string caCertPath_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> tasks_;
    UpdateStatus status_;
    std::string pendingPkgPath_;  // last package handed to RequestRegister
    std::string latestVersionNotified_;  // avoid repeating "available" notices
    std::deque<std::string> telegramOut_;
};

}  // namespace litch::app
