#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "app/settings.h"
#include "download/aria2_engine.h"

namespace litch::app {
class JobDb;
}

// Queue policy on top of Aria2Engine (plan §5.3).
// Resolve runs on a worker thread (the UI never blocks on HTTP); jobs
// are recorded in JobDb, which is the authoritative resume state across
// restarts (re-addUri with continue=true + .aria2 control files — the
// aria2 session path is deliberately not used, see AGENTS.md §7.4).
// Link-expiry re-resolve: an errored job that had progressed is
// re-resolved from its origin URL and re-added, up to 3 attempts.
namespace litch::download {

struct JobView {
    std::string id;
    std::string originUrl;
    std::string filename;
    std::string statusText;  // waiting|active|paused|complete|waiting_install|installing|installed|install_failed|error|failed_verify|cancelled
    std::string errorText;   // human-readable reason when statusText is error-ish
    uint64_t gid = 0;
    bool gidKnown = false;
    long long taskId = 0;  // BGFT task id for background-install jobs
    int bgftQueryFailures = 0;  // consecutive failed progress queries
    int status = -1;  // aria2::DownloadStatus when from the engine
    int64_t done = 0;
    int64_t total = 0;
    int speed = 0;
    int error = 0;
    std::string path;
    bool pendingReResolve = false;
    long long createdEpoch = 0;  // job_db created_at (0 when unknown)
    std::string subdir;          // shared folder under downloads/ (folder jobs)
    std::string storageRoot;     // downloads dir on this job's own disk
                                 // (internal or /mnt/usbN/Litch/downloads)
    std::string contentId;       // parsed PKG header (complete/installed jobs)
    std::string titleId;         // parsed PKG header title segment
    std::string iconSourcePath;  // file to extract the pkg icon from (png or pkg)
    // Per-job event log for the Queue detail panel: newest last,
    // "HH:MM:SS  text", capped (oldest dropped). Session-only.
    std::vector<std::string> logLines;
};

class DownloadManager {
public:
    ~DownloadManager();

    bool Start(const app::Settings& settings, const std::string& caCertPath,
               const std::string& aria2LogPath, app::JobDb& db);
    void Stop();

    // Non-blocking: queues a resolve task for the worker thread.
    // Returns false when the same URL is already queued/running or present
    // as a waiting/active/paused/complete job; an errored job with the same
    // URL is re-resolved in place instead of creating a duplicate record.
    bool AddUrl(const std::string& url);
    bool IsResolving() const;
    std::string LastError();

    // Sync engine snapshots into the view + job_db (status transitions,
    // re-resolve scheduling). Call from the UI thread every frame.
    std::vector<JobView> Jobs();

    bool PauseJob(const std::string& jobId);
    bool ResumeJob(const std::string& jobId);
    bool CancelJob(const std::string& jobId);  // remove + delete partial files
    // Queue an install attempt for a verified complete job (manual
    // trigger from UI/Telegram; auto-install enqueues from Jobs()).
    // Runs on the install worker thread; never blocks the caller.
    bool RequestInstall(const std::string& jobId);
    // Move a settled job's file to destDir (created if needed). Busy
    // jobs (downloading/paused/installing/waiting_install) and missing
    // files are rejected. The new location is persisted in job_db.
    bool MoveJobFile(const std::string& jobId, const std::string& destDir,
                     std::string* errorOut);
    // Append a line to a job's event log from outside the manager
    // (e.g. the UI move flow's pre-checks).
    void LogJobEvent(const std::string& jobId, const std::string& text);
    // Queue a resolve/download task whose files land in dir instead of
    // the configured download storage (the updater downloads into
    // /data/pkg, Apollo-style). Empty dir = the normal target.
    bool AddUrlTo(const std::string& url, const std::string& dir);
    // Live-apply the runtime-affecting settings (auto-install toggles
    // and the download storage target). The new target applies to
    // jobs created after the change; split/concurrency stay
    // startup-only (engine session).
    void UpdateRuntimeSettings(const app::Settings& settings);

    EngineSnapshot Snapshot() const { return engine_.Snapshot(); }

private:
    struct ResolveTask {
        std::string jobId;     // empty = new job from URL; set = restore/re-resolve
        std::string url;       // origin URL to resolve
        std::string filename;  // known filename for restore tasks (keep target)
        std::string subdir;    // shared folder for folder jobs (Phase 9)
        std::string storageRoot;  // job's own downloads dir (restore
                                  // tasks); empty = current target
        bool forceAria2 = false;   // skip the BGFT background attempt
                                  // (fallback after a refused install)
    };

    bool AddUrlInternal(const std::string& url, const std::string& dir);
    void WorkerLoop();
    void ProcessTask(const ResolveTask& task);
    // Append a timestamped line to a job's event log. The Locked
    // variant requires mutex_ held; the other takes it.
    void AddJobEvent(const std::string& jobId, const std::string& text);
    void AddJobEventLocked(const std::string& jobId, const std::string& text);
    void Enqueue(ResolveTask task);
    bool FindGid(const std::string& jobId, uint64_t* gidOut);
    std::string NewJobId();

    struct InstallTask {
        std::string jobId;
        std::string path;
    };
    void InstallLoop();
    // mutex_ must be held; dedups against queued/running installs.
    bool EnqueueInstallLocked(const std::string& jobId, const std::string& path);

    app::Settings settings_;
    std::string caCertPath_;
    std::string aria2LogPath_;
    std::string downloadDir_;
    app::JobDb* db_ = nullptr;
    Aria2Engine engine_;

    std::thread worker_;
    mutable std::mutex qMutex_;
    std::condition_variable qCv_;
    std::deque<ResolveTask> queue_;
    bool workerStop_ = false;
    bool workerBusy_ = false;
    std::string currentTaskUrl_;

    // Install worker: AppInstallPkg may block for minutes, so it never
    // runs on the UI/engine/resolve threads.
    std::thread installWorker_;
    mutable std::mutex installMutex_;
    std::condition_variable installCv_;
    std::deque<InstallTask> installQueue_;
    std::atomic<bool> installStop_{false};
    std::atomic<bool> installBusy_{false};
    std::string installRunningId_;  // guarded by installMutex_
    std::unordered_set<std::string> installQueued_;  // guarded by installMutex_

    std::mutex mutex_;
    std::vector<JobView> views_;
    int bgftPollTick_ = 0;  // throttles BGFT progress queries in Jobs()
    std::string lastError_;
    int jobSeq_ = 0;
};

}  // namespace litch::download
