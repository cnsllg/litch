#pragma once

#include <string>
#include <vector>

// Database job persisten (plan §5.3/§9.3): URL asal <-> gid aria2, status,
// percobaan. File: /data/Litch/jobs.json (skema v1), tulis atomik.
namespace litch::app {

struct JobRecord {
    std::string id;          // kunci stabil kita (mis. "job-1")
    std::string gid;         // gid aria2 hex (kosong sebelum addUri)
    std::string origin_url;  // URL asal dari Telegram (sumber re-resolve)
    std::string filename;    // nama file target di downloads/
    std::string status;      // waiting|active|paused|complete|error|installed|failed_verify
    int attempts = 0;
    long long created_at = 0;  // unix seconds
};

class JobDb {
public:
    // Muat dari path. File tidak ada -> buat kosong (dan simpan).
    // JSON rusak -> file dicadangkan ke "<path>.corrupt", mulai kosong.
    bool Load(const std::string& path);
    bool Save() const;

    const std::vector<JobRecord>& Jobs() const { return jobs_; }
    void Add(JobRecord job);
    bool UpdateStatus(const std::string& id, const std::string& status);
    bool UpdateGid(const std::string& id, const std::string& gid);

private:
    std::string path_;
    std::vector<JobRecord> jobs_;
};

}  // namespace litch::app
