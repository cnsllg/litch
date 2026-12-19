#pragma once

#include <string>
#include <vector>

// Persistent job database (plan sections 5.3/9.3): origin URL <-> aria2
// gid, status, attempts. File: /data/Litch/jobs.json (schema v1), atomic
// writes.
namespace litch::app {

struct JobRecord {
    std::string id;          // our stable key (e.g. "job-1")
    std::string gid;         // aria2 gid hex (empty before addUri)
    std::string origin_url;  // origin URL from Telegram (re-resolve source)
    std::string filename;    // target file name in downloads/ (base name only)
    std::string subdir;      // optional shared folder under downloads/ (Phase 9)
    std::string storage_root;  // downloads dir the job belongs to (its
                               // disk's resolved dir); empty = legacy
                               // record, resolved from the then-current
                               // target at restore and backfilled once
    std::string content_id;  // parsed PKG header content id (optional, v1)
    std::string title_id;    // parsed PKG header title id (optional, v1)
    std::string moved_path;  // full file path after a manual move (optional, v1)
    std::string status;      // waiting|active|paused|complete|error|installed|failed_verify
    long long task_id = 0;   // BGFT task id for background-install jobs
    int attempts = 0;
    long long created_at = 0;  // unix seconds
};

class JobDb {
public:
    // Load from path. Missing file -> create an empty one (and save).
    // Corrupt JSON -> file backed up to "<path>.corrupt", start empty.
    bool Load(const std::string& path);
    bool Save() const;

    const std::vector<JobRecord>& Jobs() const { return jobs_; }
    void Add(JobRecord job);
    bool UpdateStatus(const std::string& id, const std::string& status);
    // Persist parsed PKG identity so icons/metadata survive the
    // download file being deleted after install.
    bool SetPkgIdentity(const std::string& id, const std::string& contentId,
                        const std::string& titleId);
    // Persist a manually moved file location so restores find the file
    // outside the downloads directory.
    bool SetMovedPath(const std::string& id, const std::string& movedPath);
    bool SetStorageRoot(const std::string& id, const std::string& storageRoot);
    bool UpdateGid(const std::string& id, const std::string& gid);
    bool SetTaskId(const std::string& id, long long taskId);
    bool SetAttempts(const std::string& id, int attempts);
    int AttemptsOf(const std::string& id) const;  // -1 when not found
    bool Remove(const std::string& id);           // false when not found

private:
    std::string path_;
    std::vector<JobRecord> jobs_;
};

}  // namespace litch::app
