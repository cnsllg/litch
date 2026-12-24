#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// libaria2 wrapper (OrbisWeb dm.cpp thread pattern, Spike S1):
// runs aria2::run(RUN_ONCE) on its own thread; other threads only
// sending commands and reading snapshots. Without save-session/input-file:
// resume ditangani download_manager lewat job_db + file kontrol .aria2
// (the aria2 session path proved unreliable on PS4 — see net_compat).
namespace litch::download {

struct EngineSnapshot {
    bool ready = false;
    bool failed = false;
    int active = 0;
    int waiting = 0;
    int stopped = 0;
};

struct JobSnapshot {
    std::string jobId;
    uint64_t gid = 0;
    int status = -1;  // aria2::DownloadStatus
    int64_t done = 0;
    int64_t total = 0;
    int speed = 0;
    int connections = 0;
    int error = 0;
    std::string path;
};

class Aria2Engine {
public:
    Aria2Engine();
    ~Aria2Engine();

    bool Start(const std::string& downloadDir, const std::string& caCertPath,
               const std::string& logFilePath, int maxConcurrent, int split,
               long long downloadLimitBps = 0);
    void Stop();  // shutdown(force) + flush control file, then join the thread

    // dir (optional): absolute download directory for this job,
    // overriding the session dir (jobs may live on different disks:
    // internal vs USB). The directory must already exist (caller
    // creates it).
    bool AddJob(const std::string& jobId, const std::string& uri,
                const std::string& filename, const std::vector<std::string>& headers,
                int splitOverride, const std::string& dir = "");
    // Aggregate aria2 download cap in bytes/sec (0 = unlimited).
    // Queued and applied on the engine thread; safe from any thread.
    void SetDownloadLimit(long long bps);
    void PauseJob(uint64_t gid);
    void ResumeJob(uint64_t gid);
    void RemoveJob(uint64_t gid, bool deleteFiles);

    EngineSnapshot Snapshot() const;
    std::vector<JobSnapshot> JobsSnapshot() const;

private:
    struct Impl;
    static void* ThreadMain(void* arg);
    std::unique_ptr<Impl> impl_;
};

}  // namespace litch::download
