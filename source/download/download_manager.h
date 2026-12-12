#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app/settings.h"
#include "download/aria2_engine.h"

namespace litch::app {
class JobDb;
}

// Queue policy on top of Aria2Engine (plan §5.3).
// Phase 3: resolve on a worker thread (the UI never blocks on HTTP),
// jobs are recorded in JobDb, engine snapshots sync to the view,
// PKG magic verification on complete. Re-resolving expired links
// and the full multi-job queue arrives in Phase 4.
namespace litch::download {

struct JobView {
    std::string id;
    std::string filename;
    std::string statusText;  // waiting|active|paused|complete|error|failed_verify|...
    uint64_t gid = 0;
    bool gidKnown = false;
    int status = -1;  // aria2::DownloadStatus when from the engine
    int64_t done = 0;
    int64_t total = 0;
    int speed = 0;
    int error = 0;
    std::string path;
};

class DownloadManager {
public:
    ~DownloadManager();

    bool Start(const app::Settings& settings, const std::string& caCertPath,
               const std::string& aria2LogPath, app::JobDb& db);
    void Stop();

    // Non-blocking: resolve runs on a worker thread. False while a resolve is
    // still running.
    bool AddUrl(const std::string& url);
    bool IsResolving() const { return resolving_.load(); }
    std::string LastError();

    // Sync engine snapshots into the view + job_db (status transitions).
    // Call from the UI thread every frame; cheap (copies the engine snapshot).
    std::vector<JobView> Jobs();

    bool PauseJob(const std::string& jobId);
    bool ResumeJob(const std::string& jobId);
    bool CancelJob(const std::string& jobId);  // remove + delete partial files

    EngineSnapshot Snapshot() const { return engine_.Snapshot(); }

private:
    bool FindGid(const std::string& jobId, uint64_t* gidOut);
    void ResolveWorker(std::string url);
    std::string NewJobId();

    app::Settings settings_;
    std::string caCertPath_;
    std::string aria2LogPath_;
    app::JobDb* db_ = nullptr;
    Aria2Engine engine_;

    std::thread resolveThread_;
    std::atomic<bool> resolving_{false};
    std::mutex mutex_;
    std::vector<JobView> views_;
    std::string lastError_;
    int jobSeq_ = 0;
};

}  // namespace litch::download
