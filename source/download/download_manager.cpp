#include "download/download_manager.h"

#include <time.h>
#include <unordered_map>

#include <aria2/aria2.h>

#include "app/job_db.h"
#include "app/logger.h"
#include "installer/pkg_verify.h"
#include "platform/util_fs.h"
#include "resolver/resolver.h"
#include "storage/paths.h"

namespace litch::download {
namespace {

std::string StatusTextFor(int status) {
    switch (status) {
        case aria2::DOWNLOAD_ACTIVE: return "active";
        case aria2::DOWNLOAD_WAITING: return "waiting";
        case aria2::DOWNLOAD_PAUSED: return "paused";
        case aria2::DOWNLOAD_COMPLETE: return "complete";
        case aria2::DOWNLOAD_ERROR: return "error";
        case aria2::DOWNLOAD_REMOVED: return "removed";
    }
    return "waiting";
}

}  // namespace

DownloadManager::~DownloadManager() { Stop(); }

bool DownloadManager::Start(const app::Settings& settings, const std::string& caCertPath,
                            const std::string& aria2LogPath, app::JobDb& db) {
    settings_ = settings;
    caCertPath_ = caCertPath;
    aria2LogPath_ = aria2LogPath;
    db_ = &db;
    jobSeq_ = (int)db.Jobs().size();
    const std::string dir =
        settings.download_dir.empty() ? paths::DownloadsDir() : settings.download_dir;
    return engine_.Start(dir, caCertPath, aria2LogPath, settings.max_concurrent,
                         settings.split);
}

void DownloadManager::Stop() {
    engine_.Stop();
    if (resolveThread_.joinable()) {
        if (resolving_.load()) {
            // Worker stuck in a curl transfer (e.g. waiting on the network):
            // do not hang on shutdown — the process is about to exit.
            app::GetLogger().Warn("shutdown: resolve still running, thread detached");
            resolveThread_.detach();
        } else {
            resolveThread_.join();
        }
    }
}

std::string DownloadManager::NewJobId() {
    ++jobSeq_;
    char buf[64];
    snprintf(buf, sizeof(buf), "job-%lld-%d", (long long)time(nullptr), jobSeq_);
    return buf;
}

bool DownloadManager::AddUrl(const std::string& url) {
    if (resolving_.load()) return false;
    if (resolveThread_.joinable()) resolveThread_.join();
    resolving_ = true;
    resolveThread_ = std::thread([this, url]() { ResolveWorker(url); });
    return true;
}

std::string DownloadManager::LastError() {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastError_;
}

void DownloadManager::ResolveWorker(std::string url) {
    auto& log = app::GetLogger();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        lastError_.clear();
    }
    download::HttpFetcher fetcher(caCertPath_);
    resolver::Result r = resolver::Resolve(url, fetcher);
    log.Info("resolve worker: fetcher returned kind=%d file=%s size=%lld msg=%s",
             (int)r.kind, r.filename.c_str(), (long long)r.size, r.message.c_str());
    if (r.kind != resolver::Kind::Direct) {
        std::lock_guard<std::mutex> lock(mutex_);
        lastError_ = r.message;
        log.Warn("resolve failed for %s: %s", url.c_str(), r.message.c_str());
        resolving_ = false;
        return;
    }

    app::JobRecord rec;
    rec.id = NewJobId();
    rec.origin_url = url;
    rec.filename = r.filename;
    rec.status = "waiting";
    rec.attempts = 1;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        JobView v;
        v.id = rec.id;
        v.filename = r.filename;
        v.statusText = "waiting";
        v.total = r.size;
        views_.push_back(v);
        if (db_) {
            db_->Add(rec);
            db_->Save();
        }
    }
    log.Info("resolve ok: %s -> %s (%lld bytes)", url.c_str(), r.filename.c_str(),
             (long long)r.size);
    engine_.AddJob(rec.id, r.url, r.filename, r.headers, r.maxConnections);
    resolving_ = false;
}

std::vector<JobView> DownloadManager::Jobs() {
    std::vector<JobSnapshot> snaps = engine_.JobsSnapshot();
    std::unordered_map<std::string, const JobSnapshot*> byId;
    for (const auto& s : snaps) byId[s.jobId] = &s;

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : views_) {
        auto it = byId.find(v.id);
        if (it == byId.end()) continue;
        const JobSnapshot& s = *it->second;

        if (!v.gidKnown && s.gid != 0) {
            v.gid = s.gid;
            v.gidKnown = true;
            if (db_ && db_->UpdateGid(v.id, aria2::gidToHex(s.gid))) db_->Save();
        }
        int prevStatus = v.status;
        v.gid = s.gid;
        v.done = s.done;
        v.total = s.total;
        v.speed = s.speed;
        v.error = s.error;
        v.path = s.path;
        v.status = s.status;

        if (s.status != prevStatus) {
            std::string dbStatus = StatusTextFor(s.status);
            if (s.status == aria2::DOWNLOAD_COMPLETE) {
                std::string path = !s.path.empty()
                                       ? s.path
                                       : paths::DownloadsDir() + "/" + v.filename;
                std::string verr;
                if (installer::VerifyPkgFile(path, &verr)) {
                    dbStatus = "complete";
                    v.statusText = "complete";
                } else {
                    dbStatus = "failed_verify";
                    v.statusText = "failed_verify";
                    lastError_ = verr + " (" + v.filename + ")";
                    app::GetLogger().Warn("verification of %s failed: %s", v.filename.c_str(),
                                          verr.c_str());
                }
            } else {
                v.statusText = dbStatus;
            }
            if (db_ && db_->UpdateStatus(v.id, dbStatus)) db_->Save();
        }
    }
    return views_;
}

bool DownloadManager::FindGid(const std::string& jobId, uint64_t* gidOut) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& v : views_) {
        if (v.id == jobId && v.gidKnown) {
            *gidOut = v.gid;
            return true;
        }
    }
    return false;
}

bool DownloadManager::PauseJob(const std::string& jobId) {
    uint64_t gid = 0;
    if (!FindGid(jobId, &gid)) return false;
    engine_.PauseJob(gid);
    return true;
}

bool DownloadManager::ResumeJob(const std::string& jobId) {
    uint64_t gid = 0;
    if (!FindGid(jobId, &gid)) return false;
    engine_.ResumeJob(gid);
    return true;
}

bool DownloadManager::CancelJob(const std::string& jobId) {
    uint64_t gid = 0;
    bool haveGid = FindGid(jobId, &gid);
    if (haveGid) engine_.RemoveJob(gid, true);
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = views_.begin(); it != views_.end(); ++it) {
        if (it->id == jobId) {
            views_.erase(it);
            break;
        }
    }
    if (db_ && db_->UpdateStatus(jobId, "cancelled")) db_->Save();
    return haveGid;
}

}  // namespace litch::download
