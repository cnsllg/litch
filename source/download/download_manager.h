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

// Kebijakan antrean di atas Aria2Engine (plan §5.3).
// Fase 3: resolve di worker thread (UI tidak pernah blocking HTTP),
// job tercatat di JobDb, snapshot engine disinkronkan ke tampilan,
// verifikasi magic PKG saat complete. Re-resolve link kedaluwarsa
// dan antrean multi-job penuh datang di Fase 4.
namespace litch::download {

struct JobView {
    std::string id;
    std::string filename;
    std::string statusText;  // waiting|active|paused|complete|error|failed_verify|...
    uint64_t gid = 0;
    bool gidKnown = false;
    int status = -1;  // aria2::DownloadStatus bila dari engine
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

    // Non-blocking: resolve berjalan di worker thread. False bila masih ada
    // resolve yang berjalan.
    bool AddUrl(const std::string& url);
    bool IsResolving() const { return resolving_.load(); }
    std::string LastError();

    // Sinkronkan snapshot engine ke tampilan + job_db (transisi status).
    // Panggil dari UI thread tiap frame; murah (copy snapshot engine).
    std::vector<JobView> Jobs();

    bool PauseJob(const std::string& jobId);
    bool ResumeJob(const std::string& jobId);
    bool CancelJob(const std::string& jobId);  // remove + hapus file parsial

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
