#include "download/download_manager.h"

#include <stdio.h>
#include <time.h>
#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <unordered_set>

#include <aria2/aria2.h>

#include "app/i18n.h"
#include "app/job_db.h"
#include "app/logger.h"
#include "download/multipart.h"
#include "installer/pkg_installer.h"
#include "installer/pkg_verify.h"
#include "platform/util_fs.h"
#include "resolver/resolver.h"
#include "storage/paths.h"

#ifndef LITCH_TITLE_ID
#define LITCH_TITLE_ID "LTCH00001"
#endif

namespace litch::download {
namespace {

constexpr int kMaxAttempts = 3;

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

// Human-readable text for aria2 download error codes.
std::string ErrorTextForCode(int code) {
    switch (code) {
        case 2: return "timed out";
        case 3: return "not found on the server";
        case 5: return "too slow";
        case 6: return "network problem";
        case 7: return "unfinished when the app stopped";
        case 8: return "the server cannot resume";
        case 9: return "not enough space";
        case 13: return "the file exists already";
        case 16: case 17: case 18: return "could not write the file";
        case 19: return "DNS lookup failed";
        case 22: return "the server refused the download";
        case 23: return "too many redirections";
        case 24: return "the server asked for a password";
        case 29: return "the server is busy";
        case 32: return "checksum mismatch";
        default: return "download error";
    }
}

std::string Hex32(int32_t rc) {
    char buf[16];
    snprintf(buf, sizeof(buf), "0x%08x", (unsigned int)rc);
    return buf;
}

// Best-effort title id from a pkg filename ("IV0000-APOL00004_00-...",
// "...-CUSA45390-..."): 4 uppercase letters + 5 digits. Used only as a
// fallback for records saved before title ids were persisted, so an
// installed job whose download file was deleted still resolves its
// appmeta icon.
std::string TitleIdFromFilename(const std::string& filename) {
    auto isUpper = [](char c) { return c >= 'A' && c <= 'Z'; };
    auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
    for (size_t i = 0; i + 9 <= filename.size(); ++i) {
        bool ok = true;
        for (int k = 0; k < 4; ++k) ok = ok && isUpper(filename[i + k]);
        for (int k = 4; k < 9; ++k) ok = ok && isDigit(filename[i + k]);
        if (ok) {
            // Require a non-letter/digit boundary before the match so a
            // longer alphanumeric run does not yield a false segment.
            if (i > 0 && (isUpper(filename[i - 1]) || isDigit(filename[i - 1]))) continue;
            return filename.substr(i, 9);
        }
    }
    return "";
}

// Icon source resolution that does NOT depend on the download file
// still existing (it is deleted after install by default): prefer the
// installed app's appmeta icon, then the installed app.pkg, then the
// /data/pkg copy, then the download itself.
std::string ResolveIconSource(const std::string& titleId, const std::string& downloadPath,
                              const std::string& filename) {
    if (!titleId.empty()) {
        std::string appmeta = "/user/appmeta/" + titleId + "/icon0.png";
        if (util::FileExists(appmeta)) return appmeta;
        std::string installedPkg = "/user/app/" + titleId + "/app.pkg";
        if (util::FileExists(installedPkg)) return installedPkg;
    }
    if (!filename.empty()) {
        std::string pkgCopy = "/data/pkg/" + filename;
        if (util::FileExists(pkgCopy)) return pkgCopy;
    }
    if (!downloadPath.empty() && util::FileExists(downloadPath)) return downloadPath;
    return "";
}

// Effective downloads dir for the settings' storage target: the
// chosen disk when connected, internal otherwise (e.g. the selected
// USB drive was unplugged). The choice itself stays in settings, so
// reconnecting the drive + restart picks it up again.
std::string EffectiveDownloadDir(const app::Settings& settings) {
    const std::string target = paths::IsValidStorageTarget(settings.storage_target)
                                   ? settings.storage_target
                                   : "internal";
    if (target != "internal") {
        bool mounted = false;
        for (const auto& avail : paths::AvailableStorageTargets()) {
            if (avail == target) mounted = true;
        }
        if (!mounted) {
            app::GetLogger().Warn("storage: %s not connected, using internal storage",
                                  paths::StorageLabel(target).c_str());
            return paths::DownloadsDir();
        }
    }
    return paths::DownloadsDirForTarget(target);
}

bool IsReResolvableCode(int code) {
    // Transient / expiry-shaped failures worth a fresh resolve attempt.
    return code == 3 || code == 22 || code == 6 || code == 2 || code == 29;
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
    downloadDir_ = EffectiveDownloadDir(settings);
    util::EnsureDir(downloadDir_);
    // Engine session dir stays the internal downloads folder; every
    // job gets its own absolute dir (its disk's downloads folder).
    if (!engine_.Start(paths::DownloadsDir(), caCertPath, aria2LogPath,
                       settings.max_concurrent, settings.split,
                       settings.download_limit_bps)) {
        return false;
    }

    worker_ = std::thread([this]() { WorkerLoop(); });
    installWorker_ = std::thread([this]() { InstallLoop(); });

    // Restore views from job_db; re-add unfinished jobs via re-resolve.
    // Several records can share one origin URL (retries, older builds):
    // select ONE per origin -- the newest unfinished record when any
    // exists, otherwise the newest terminal one. (Keeping the first
    // record unconditionally let an old "cancelled" record shadow a
    // newer paused job forever: shown as cancelled on every start, and
    // the paused job was never restored.)
    std::vector<ResolveTask> restoreTasks;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto& records = db.Jobs();
        auto isUnfinished = [](const app::JobRecord& r) {
            // "installing" counts as unfinished: if the app died
            // mid-install, restore re-checks the file on disk and the
            // user can re-trigger the install from the verified file.
            return r.status == "waiting" || r.status == "active" || r.status == "paused" ||
                   r.status == "installing" || r.status == "waiting_install" ||
                   (r.status == "error" && r.attempts < kMaxAttempts);
        };
        std::vector<size_t> selected;
        std::unordered_map<std::string, size_t> slotByOrigin;
        for (size_t i = 0; i < records.size(); ++i) {
            const std::string& origin = records[i].origin_url;
            if (origin.empty()) {
                selected.push_back(i);
                continue;
            }
            auto it = slotByOrigin.find(origin);
            if (it == slotByOrigin.end()) {
                slotByOrigin[origin] = selected.size();
                selected.push_back(i);
                continue;
            }
            const size_t cur = selected[it->second];
            const bool curUnfinished = isUnfinished(records[cur]);
            const bool newUnfinished = isUnfinished(records[i]);
            // Newest unfinished wins (latest user intent, e.g. a paused
            // job shadows older error duplicates); among terminal
            // records the newest wins.
            if (newUnfinished || !curUnfinished) {
                selected[it->second] = i;
            }
        }
        if (selected.size() < records.size()) {
            app::GetLogger().Info("restore: %zu duplicate record(s) skipped (%zu of %zu kept)",
                                  records.size() - selected.size(), selected.size(),
                                  records.size());
        }
        for (size_t idx : selected) {
            const auto& rec = records[idx];
            const std::string root =
                rec.storage_root.empty() ? downloadDir_ : rec.storage_root;
            JobView v;
            v.id = rec.id;
            v.originUrl = rec.origin_url;
            v.filename = rec.filename;
            v.statusText = rec.status;
            v.createdEpoch = rec.created_at;
            v.subdir = rec.subdir;
            v.storageRoot = root;
            if (rec.storage_root.empty() && db_) {
                // Backfill once so later target switches cannot
                // misdirect this legacy job's restore.
                if (db_->SetStorageRoot(rec.id, root)) db_->Save();
            }
            const std::string recDir = rec.subdir.empty() ? root : root + "/" + rec.subdir;
            const std::string filePath =
                !rec.moved_path.empty() ? rec.moved_path : recDir + "/" + rec.filename;
            if (rec.status == "complete" || rec.status == "installed" ||
                rec.status == "install_failed" || rec.status == "failed_verify") {
                // Terminal views are not re-added to the engine, so fill
                // size from disk or the Queue row reads "complete 0B".
                long long onDisk = util::FileSize(filePath);
                if (onDisk > 0) {
                    v.total = onDisk;
                    v.done = onDisk;
                }
                // Identity/icon must survive the download file being
                // deleted after install: persisted ids first, then the
                // header (when the file is still here), then a filename
                // heuristic for pre-persistence records.
                v.contentId = rec.content_id;
                v.titleId = rec.title_id;
                installer::PkgInfo pkgInfo;
                if (installer::ParsePkgHeader(filePath, &pkgInfo, nullptr)) {
                    v.contentId = pkgInfo.contentId;
                    v.titleId = pkgInfo.titleId;
                    if (db_) {
                        db_->SetPkgIdentity(rec.id, pkgInfo.contentId, pkgInfo.titleId);
                        db_->Save();
                    }
                }
                if (v.titleId.empty()) v.titleId = TitleIdFromFilename(rec.filename);
                v.iconSourcePath = ResolveIconSource(v.titleId, filePath, rec.filename);
                if (!rec.moved_path.empty()) v.path = rec.moved_path;
            }
            views_.push_back(v);
            AddJobEventLocked(rec.id, "restored from previous session (" + rec.status + ")");

            if (rec.task_id > 0 && (rec.status == "bgft" || rec.status == "installing")) {
                // Background-install job: re-attach to the system task
                // instead of re-queuing it in aria2.
                views_.back().taskId = rec.task_id;
                views_.back().statusText = "bgft";
                views_.back().titleId = rec.title_id;
                views_.back().contentId = rec.content_id;
                continue;
            }

            if (rec.status == "install_failed") {
                // The user may have finished the install manually from
                // Package Installer since last run: detect it once.
                // Title id may come from persistence/filename when the
                // download file is already gone.
                std::string titleId = views_.back().titleId;
                installer::PkgInfo info;
                std::string perr;
                std::string fpath = filePath;
                long long parsedSize = 0;
                if (installer::ParsePkgHeader(fpath, &info, &perr)) {
                    titleId = info.titleId;
                    parsedSize = info.fileSize;
                }
                // Never infer "installed" for Litch itself: AppExists is
                // always true for the running title, so a failed
                // self-update would be marked installed wrongly.
                const bool ownTitle = titleId == LITCH_TITLE_ID;
                if (!titleId.empty() && !ownTitle && installer::AppExistsByTitleId(titleId)) {
                    views_.back().statusText = "installed";
                    if (parsedSize > 0) {
                        views_.back().total = parsedSize;
                        views_.back().done = parsedSize;
                    } else if (views_.back().total == 0) {
                        long long sz = util::FileSize("/user/app/" + titleId + "/app.pkg");
                        if (sz > 0) {
                            views_.back().total = sz;
                            views_.back().done = sz;
                        }
                    }
                    if (db_->UpdateStatus(rec.id, "installed")) db_->Save();
                    app::GetLogger().Info("restore: %s detected installed (title %s)",
                                          rec.filename.c_str(), titleId.c_str());
                }
                continue;
            }
            if (!isUnfinished(rec)) continue;

            // Already complete on disk (finished last session but the db
            // status was never synced): magic-verified, skip re-adding.
            const std::string path = recDir + "/" + rec.filename;
            std::string verr;
            if (!util::FileExists(path + ".aria2") && util::FileSize(path) > 0 &&
                installer::VerifyPkgFile(path, &verr)) {
                views_.back().statusText = "complete";
                views_.back().status = aria2::DOWNLOAD_COMPLETE;
                views_.back().total = util::FileSize(path);
                views_.back().done = views_.back().total;
                if (db_->UpdateStatus(rec.id, "complete")) db_->Save();
                app::GetLogger().Info("restore: %s already complete on disk, skipping",
                                      rec.filename.c_str());
                continue;
            }
            restoreTasks.push_back({rec.id, rec.origin_url, rec.filename, rec.subdir, root});
        }
    }
    for (auto& t : restoreTasks) Enqueue(t);
    if (!restoreTasks.empty()) {
        app::GetLogger().Info("restore: %zu unfinished job(s) re-queued from job_db",
                              restoreTasks.size());
    }
    return true;
}

void DownloadManager::Stop() {
    engine_.Stop();
    installStop_.store(true);
    installCv_.notify_all();
    if (installWorker_.joinable()) {
        if (installBusy_.load()) {
            // Inside AppInstallPkg (can take minutes): do not hang the
            // shutdown — the process is about to exit.
            app::GetLogger().Warn("shutdown: install still running, thread detached");
            installWorker_.detach();
        } else {
            installWorker_.join();
        }
    }
    {
        std::lock_guard<std::mutex> lock(qMutex_);
        workerStop_ = true;
    }
    qCv_.notify_all();
    if (worker_.joinable()) {
        bool busy = false;
        {
            std::lock_guard<std::mutex> lock(qMutex_);
            busy = workerBusy_ || !queue_.empty();
        }
        if (busy) {
            // Worker stuck in a curl transfer (e.g. waiting on the network):
            // do not hang on shutdown — the process is about to exit.
            app::GetLogger().Warn("shutdown: resolve still running, thread detached");
            worker_.detach();
        } else {
            worker_.join();
        }
    }
}

void DownloadManager::AddJobEventLocked(const std::string& jobId, const std::string& text) {
    char stamp[32];
    time_t now = time(nullptr);
    struct tm tmv;
    stamp[0] = '\0';
    if (localtime_r(&now, &tmv)) {
        strftime(stamp, sizeof(stamp), "%H:%M:%S", &tmv);
    }
    std::string line = std::string(stamp) + "  " +
                       (text.size() > 110 ? text.substr(0, 110) : text);
    for (auto& v : views_) {
        if (v.id != jobId) continue;
        v.logLines.push_back(line);
        while (v.logLines.size() > 16) v.logLines.erase(v.logLines.begin());
        return;
    }
}

void DownloadManager::AddJobEvent(const std::string& jobId, const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    AddJobEventLocked(jobId, text);
}

std::string DownloadManager::NewJobId() {
    ++jobSeq_;
    char buf[64];
    snprintf(buf, sizeof(buf), "job-%lld-%d", (long long)time(nullptr), jobSeq_);
    return buf;
}

void DownloadManager::Enqueue(ResolveTask task) {
    {
        std::lock_guard<std::mutex> lock(qMutex_);
        queue_.push_back(task);
    }
    qCv_.notify_one();
}

bool DownloadManager::AddUrl(const std::string& url) { return AddUrlInternal(url, ""); }

bool DownloadManager::AddUrlTo(const std::string& url, const std::string& dir) {
    return AddUrlInternal(url, dir);
}

bool DownloadManager::AddUrlInternal(const std::string& url, const std::string& dir) {
    {
        std::lock_guard<std::mutex> lock(qMutex_);
        if (workerStop_) return false;
        if (workerBusy_ && currentTaskUrl_ == url) return false;
        for (const auto& t : queue_) {
            if (t.url == url && t.jobId.empty()) return false;
        }
    }
    {
        // Same origin already present as a job: never create a duplicate
        // record. An errored job is re-resolved in place (manual retry);
        // a cancelled (legacy terminal) job is dropped and recreated
        // fresh below; waiting/active/paused/complete make this a no-op.
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = views_.begin(); it != views_.end(); ++it) {
            if (it->originUrl != url) continue;
            // "update_ready" is a legacy status from an earlier updater
            // build; drop such a record and recreate the job fresh.
            if (it->statusText == "cancelled" || it->statusText == "update_ready") {
                const std::string staleId = it->id;
                views_.erase(it);
                if (db_ && db_->Remove(staleId)) db_->Save();
                break;
            }
            auto& v = *it;
            if (v.statusText == "error" || v.statusText == "failed_verify") {
                if (db_) {
                    int att = db_->AttemptsOf(v.id);
                    if (att >= kMaxAttempts && db_->SetAttempts(v.id, 1)) db_->Save();
                }
                v.pendingReResolve = true;
                v.statusText = "waiting";
                v.errorText.clear();
                v.gid = 0;
                v.gidKnown = false;
                v.status = -1;
                if (db_ && db_->UpdateStatus(v.id, "waiting")) db_->Save();
                Enqueue({v.id, v.originUrl, v.filename, v.subdir, v.storageRoot});
                return true;
            }
            return false;
        }
    }
    Enqueue({"", url, "", "", dir});
    return true;
}

bool DownloadManager::IsResolving() const {
    std::lock_guard<std::mutex> lock(qMutex_);
    return workerBusy_ || !queue_.empty();
}

std::string DownloadManager::LastError() {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastError_;
}

void DownloadManager::WorkerLoop() {
    for (;;) {
        ResolveTask task;
        {
            std::unique_lock<std::mutex> lock(qMutex_);
            qCv_.wait(lock, [this]() { return workerStop_ || !queue_.empty(); });
            if (queue_.empty()) return;  // stopping and drained
            task = queue_.front();
            queue_.pop_front();
            workerBusy_ = true;
            currentTaskUrl_ = task.url;
        }
        ProcessTask(task);
        {
            std::lock_guard<std::mutex> lock(qMutex_);
            workerBusy_ = false;
            currentTaskUrl_.clear();
        }
    }
}

void DownloadManager::ProcessTask(const ResolveTask& task) {
    auto& log = app::GetLogger();
    download::HttpFetcher fetcher(caCertPath_);
    resolver::Result r = resolver::Resolve(task.url, fetcher);
    log.Info("resolve worker: fetcher returned kind=%d file=%s size=%lld items=%zu msg=%s",
             (int)r.kind, r.filename.c_str(), (long long)r.size, r.items.size(), r.message.c_str());

    // This task's disk: restore tasks carry their job's own root;
    // new jobs use the current storage target.
    std::string jobRoot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        jobRoot = task.storageRoot.empty() ? downloadDir_ : task.storageRoot;
    }

    if (r.kind == resolver::Kind::Folder) {
        // One job per item into a shared target folder (Phase 9). Each
        // item keeps its own origin page URL in job_db, so expiry
        // re-resolve restores that single file into the same subdir.
        // Multipart parts are ordered together (stable sort by the
        // multipart group key); duplicate names get " (2)", " (3)", ...
        std::vector<resolver::Result> items = r.items;
        std::stable_sort(items.begin(), items.end(),
                         [](const resolver::Result& a, const resolver::Result& b) {
                             return MultipartSortKey(a.filename) < MultipartSortKey(b.filename);
                         });
        std::string rootName = util::SanitizeFilename(r.message);
        if (rootName.empty() || rootName == "download") rootName = "mediafire-folder";
        auto sanitizeRel = [](const std::string& rel) {
            std::string out;
            size_t start = 0;
            while (start <= rel.size()) {
                size_t slash = rel.find('/', start);
                std::string seg = rel.substr(start, slash == std::string::npos
                                                        ? std::string::npos
                                                        : slash - start);
                if (!seg.empty()) {
                    if (!out.empty()) out += '/';
                    out += util::SanitizeFilename(seg);
                }
                if (slash == std::string::npos) break;
                start = slash + 1;
            }
            return out;
        };
        std::unordered_set<std::string> usedNames;
        int added = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            const resolver::Result& item = items[i];
            if (item.kind != resolver::Kind::Direct) continue;
            const std::string subdir = sanitizeRel(item.relativePath.empty()
                                                       ? rootName
                                                       : rootName + "/" + item.relativePath);
            std::string filename = item.filename;
            {
                std::string key = subdir + "|" + filename;
                int counter = 2;
                while (usedNames.count(key) != 0) {
                    std::string stem = filename;
                    std::string ext;
                    size_t dot = filename.rfind('.');
                    if (dot != std::string::npos && dot > 0) {
                        stem = filename.substr(0, dot);
                        ext = filename.substr(dot);
                    }
                    filename = stem + " (" + std::to_string(counter++) + ")" + ext;
                    key = subdir + "|" + filename;
                }
                usedNames.insert(key);
            }
            const std::string origin = !item.sourceUrl.empty() ? item.sourceUrl : item.url;
            {
                // Same file already queued/downloading from an earlier
                // submission of this folder: skip the duplicate item.
                bool alreadyQueued = false;
                std::lock_guard<std::mutex> lock(mutex_);
                for (const auto& existing : views_) {
                    if (existing.subdir == subdir && existing.filename == filename) {
                        alreadyQueued = true;
                        break;
                    }
                }
                if (alreadyQueued) {
                    log.Info("resolve folder: skipping duplicate item %s/%s", subdir.c_str(),
                             filename.c_str());
                    continue;
                }
            }
            std::string jobId;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!task.jobId.empty() && i == 0) {
                    // Restore/re-resolve of an existing record: reuse it
                    // for the first item (folder restores effectively
                    // only happen for brand-new tasks).
                    jobId = task.jobId;
                    bool exists = false;
                    for (auto& v : views_) {
                        if (v.id == jobId) {
                            exists = true;
                            v.pendingReResolve = false;
                            v.statusText = "waiting";
                            v.errorText.clear();
                            v.filename = filename;
                            v.subdir = subdir;
                            v.storageRoot = jobRoot;
                        }
                    }
                    if (!exists) continue;
                    if (db_) {
                        int att = db_->AttemptsOf(jobId);
                        if (att >= 0 && db_->SetAttempts(jobId, att + 1)) db_->Save();
                    }
                } else {
                    app::JobRecord rec;
                    rec.id = NewJobId();
                    rec.origin_url = origin;
                    rec.filename = filename;
                    rec.subdir = subdir;
                    rec.storage_root = jobRoot;
                    rec.status = "waiting";
                    rec.attempts = 1;
                    jobId = rec.id;
                    JobView v;
                    v.id = rec.id;
                    v.originUrl = origin;
                    v.filename = filename;
                    v.subdir = subdir;
                    v.statusText = "waiting";
                    v.storageRoot = jobRoot;
                    v.total = item.size;
                    v.createdEpoch = (long long)time(nullptr);
                    views_.push_back(v);
                    AddJobEventLocked(jobId, "queued");
                    if (db_) {
                        db_->Add(rec);
                        db_->Save();
                    }
                }
            }
            if (item.size > 0) {
                long long freeBytes = util::FreeSpaceBytes(jobRoot);
                if (freeBytes >= 0 && freeBytes < item.size) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    lastError_ = "not enough free space for " + filename;
                    AddJobEventLocked(jobId, "not enough free space");
                    for (auto& v : views_) {
                        if (v.id == jobId) {
                            v.statusText = "error";
                            v.errorText = "not enough free space";
                        }
                    }
                    if (db_ && db_->UpdateStatus(jobId, "error")) db_->Save();
                    log.Warn("not enough free space for %s (need %lld, free %lld)",
                             filename.c_str(), (long long)item.size, freeBytes);
                    continue;
                }
            }
            const std::vector<std::string>& itemHeaders =
                !item.headers.empty() ? item.headers : r.headers;
            const int itemConnections =
                item.maxConnections != 0 ? item.maxConnections : r.maxConnections;
            util::EnsureDir(jobRoot + "/" + subdir);
            engine_.AddJob(jobId, item.url, filename, itemHeaders, itemConnections,
                           jobRoot + "/" + subdir);
            AddJobEvent(jobId, "download queued");
            ++added;
        }
        log.Info("resolve folder: %s -> %d job(s) queued",
                 util::RedactUrlPassword(task.url).c_str(), added);
        return;
    }

    if (r.kind != resolver::Kind::Direct) {
        std::lock_guard<std::mutex> lock(mutex_);
        lastError_ = r.message;
        if (!task.jobId.empty()) {
            AddJobEventLocked(task.jobId, "resolve failed: " + r.message);
            for (auto& v : views_) {
                if (v.id == task.jobId) {
                    v.statusText = "error";
                    v.errorText = r.message;
                    v.pendingReResolve = false;
                }
            }
            if (db_ && db_->UpdateStatus(task.jobId, "error")) db_->Save();
        }
        log.Warn("resolve failed for %s: %s", util::RedactUrlPassword(task.url).c_str(),
                 r.message.c_str());
        return;
    }

    const std::string filename = task.filename.empty() ? r.filename : task.filename;
    std::string jobId = task.jobId;

    if (jobId.empty()) {
        app::JobRecord rec;
        rec.id = NewJobId();
        rec.origin_url = task.url;
        rec.filename = filename;
        rec.subdir = task.subdir;
        rec.storage_root = jobRoot;
        rec.status = "waiting";
        rec.attempts = 1;
        jobId = rec.id;
        std::lock_guard<std::mutex> lock(mutex_);
        JobView v;
        v.id = rec.id;
        v.originUrl = task.url;
        v.filename = filename;
        v.subdir = task.subdir;
        v.storageRoot = jobRoot;
        v.statusText = "waiting";
        v.total = r.size;
        v.createdEpoch = (long long)time(nullptr);
        views_.push_back(v);
        AddJobEventLocked(jobId, "queued");
        if (db_) {
            db_->Add(rec);
            db_->Save();
        }
    } else {
        // Restore / re-resolve of an existing job: count the attempt and
        // skip adding if the job was cancelled while resolving.
        std::lock_guard<std::mutex> lock(mutex_);
        bool exists = false;
        for (auto& v : views_) {
            if (v.id == jobId) {
                exists = true;
                v.pendingReResolve = false;
                v.statusText = "waiting";
                v.errorText.clear();
                v.storageRoot = jobRoot;
            }
        }
        if (!exists) {
            log.Info("resolve: job %s cancelled while resolving, skip add", jobId.c_str());
            return;
        }
        if (db_) {
            int att = db_->AttemptsOf(jobId);
            if (att >= 0 && db_->SetAttempts(jobId, att + 1)) db_->Save();
        }
    }

    // Free-space precheck when the size is known (plan §12): fail friendly
    // here instead of mid-download.
    if (r.size > 0) {
        long long freeBytes = util::FreeSpaceBytes(jobRoot);
        if (freeBytes >= 0 && freeBytes < r.size) {
            std::lock_guard<std::mutex> lock(mutex_);
            lastError_ = "not enough free space for " + filename;
            AddJobEventLocked(jobId, "not enough free space");
            for (auto& v : views_) {
                if (v.id == jobId) {
                    v.statusText = "error";
                    v.errorText = "not enough free space";
                }
            }
            if (db_ && db_->UpdateStatus(jobId, "error")) db_->Save();
            log.Warn("not enough free space for %s (need %lld, free %lld)", filename.c_str(),
                     (long long)r.size, freeBytes);
            return;
        }
    }

    log.Info("resolve ok: %s -> %s (%lld bytes)", util::RedactUrlPassword(task.url).c_str(),
             filename.c_str(),
             (long long)r.size);
    // Background install (BGFT HTTP task): the system service downloads
    // and installs the package, so it keeps running after Litch closes.
    // Only for direct http(s) links; any refusal falls back to aria2.
    bool bgftStarted = false;
    if (settings_.background_install && !task.forceAria2 &&
        (r.url.rfind("http://", 0) == 0 || r.url.rfind("https://", 0) == 0)) {
        // BGFT checks the extension of the URL string itself (0x80990033
        // otherwise), so a signed URL ending in a query string gets a
        // harmless dummy parameter appended: CDNs ignore unknown query
        // parameters, and the string then ends in ".pkg".
        std::string bgftUrl = r.url;
        const bool endsPkg = bgftUrl.size() > 4 &&
                             bgftUrl.compare(bgftUrl.size() - 4, 4, ".pkg") == 0;
        if (!endsPkg) {
            if (bgftUrl.find('?') == std::string::npos) {
                bgftUrl += "?litch=.pkg";
            } else {
                bgftUrl += "&litch=.pkg";
            }
        }
        std::string contentId;
        // Same per-host headers as the actual download (some hosts refuse
        // without a Referer) plus the range for the pkg header.
        std::vector<std::string> headerReq = r.headers;
        headerReq.push_back("Range: bytes=0-255");
        // Some hosts (akirabox) refuse a browser-UA range request without a
        // Referer from their own site, so guarantee one even when the
        // resolver did not need the retry.
        bool hasReferer = false;
        for (const auto& h : headerReq) {
            if (h.rfind("Referer:", 0) == 0) hasReferer = true;
        }
        if (!hasReferer && !r.host.empty()) {
            headerReq.push_back("Referer: https://" + r.host + "/");
        }
        log.Info("resolve: header request for %s (referer=%d)", filename.c_str(),
                 hasReferer ? 1 : 0);
        download::FetchResult head = fetcher.Get(bgftUrl, headerReq, 10, 512);
        if (head.ok && head.body.size() >= 0x40 + 36) {
            contentId = head.body.substr(0x40, 36);
            for (char ch : contentId) {
                if (ch < 0x20 || ch > 0x7E) {
                    contentId.clear();
                    break;
                }
            }
        }
        if (contentId.empty()) {
            AddJobEvent(jobId, "background install skipped (content id unreadable), using aria2");
            log.Warn("resolve: no remote content id for %s (http=%ld rc=%s), using aria2",
                     filename.c_str(), head.httpCode,
                     head.error.empty() ? "ok" : head.error.c_str());
        }
        const std::string bgftTitleId = contentId.size() >= 16 ? contentId.substr(7, 9) : "";
        // Updates/overwrites reuse the installed app's content id and are
        // refused by the service (0x80990015/0x80990079). Keeping BGFT for
        // new titles only also makes AppExists a reliable completion signal.
        if (!contentId.empty() && !bgftTitleId.empty() &&
            installer::AppExistsByTitleId(bgftTitleId)) {
            AddJobEvent(jobId, "background install skipped (title already installed), using aria2");
            log.Info("resolve: background install skipped for %s (title %s installed)",
                     filename.c_str(), bgftTitleId.c_str());
            contentId.clear();
        }
        if (!contentId.empty()) {
            installer::BgftRegisterOutcome reg =
                installer::BgftRegisterUrl(bgftUrl, filename, contentId);
            // Do NOT unregister matching BGFT task records to force the
            // register: game and update share one content id, so such a
            // record can belong to the base app's live install (doing it
            // once corrupted an installed title - app.pkg disappeared).
            // A reboot clears stale records safely.
            if (reg.started) {
                const std::string titleId =
                    contentId.size() >= 16 ? contentId.substr(7, 9) : "";
                bgftStarted = true;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    for (auto& v : views_) {
                        if (v.id != jobId) continue;
                        v.taskId = reg.taskId;
                        v.statusText = "bgft";
                        v.titleId = titleId;
                        if (!contentId.empty()) v.contentId = contentId;
                    }
                    if (db_) {
                        db_->SetTaskId(jobId, reg.taskId);
                        db_->SetPkgIdentity(jobId, contentId, titleId);
                        db_->UpdateStatus(jobId, "bgft");
                        db_->Save();
                    }
                    AddJobEventLocked(jobId, "background install registered (BGFT)");
                }
                log.Info("resolve: background install started for %s (task=%d)", filename.c_str(),
                         (int)reg.taskId);
            } else {
                std::string note = "background install refused (" + Hex32(reg.registerRc) +
                                   "), using aria2";
                AddJobEvent(jobId, note);
                log.Warn("resolve: %s for %s", note.c_str(), filename.c_str());
            }
        }
    }
    if (bgftStarted) return;

    const std::string jobDir = task.subdir.empty() ? jobRoot : jobRoot + "/" + task.subdir;
    if (!util::EnsureDir(jobDir)) {
        // Target disk gone/unwritable (e.g. USB unplugged): fail this
        // job cleanly instead of handing aria2 a dead directory.
        std::lock_guard<std::mutex> lock(mutex_);
        lastError_ = "download storage unavailable: " + jobRoot;
        AddJobEventLocked(jobId, "storage unavailable");
        for (auto& v : views_) {
            if (v.id == jobId) {
                v.statusText = "error";
                v.errorText = "download storage unavailable";
            }
        }
        if (db_ && db_->UpdateStatus(jobId, "error")) db_->Save();
        log.Warn("download storage unavailable: %s", jobDir.c_str());
        return;
    }
    engine_.AddJob(jobId, r.url, filename, r.headers, r.maxConnections, jobDir);
    AddJobEvent(jobId, "download queued");
}

std::vector<JobView> DownloadManager::Jobs() {
    std::vector<JobSnapshot> snaps = engine_.JobsSnapshot();
    std::unordered_map<std::string, const JobSnapshot*> byId;
    for (const auto& s : snaps) byId[s.jobId] = &s;

    std::lock_guard<std::mutex> lock(mutex_);
    ++bgftPollTick_;
    for (auto& v : views_) {
        if (v.taskId > 0 && (v.statusText == "bgft" || v.statusText == "installing")) {
            // Background-install job owned by the BGFT service. Poll its
            // progress (throttled; a fast read-only service query).
            // AppExists must NOT decide completion here: update packages
            // reuse the installed base app's content id, so it is always
            // true and would hide the task's own error.
            if (bgftPollTick_ % 30 == 0) {
                installer::BgftTaskProgressInfo p;
                if (installer::BgftGetTaskProgress((int32_t)v.taskId, &p)) {
                    v.bgftQueryFailures = 0;
                    const int oldPct = v.total > 0 ? (int)(v.done * 100 / v.total) : 0;
                    v.done = (int64_t)p.transferred;
                    v.total = (int64_t)p.length;
                    const int newPct = v.total > 0 ? (int)(v.done * 100 / v.total) : 0;
                    if (p.error != 0) {
                        char code[32];
                        snprintf(code, sizeof(code), "0x%08x", (unsigned)p.error);
                        app::GetLogger().Warn("bgft job %s task=%lld failed error=%s", v.id.c_str(),
                                              (long long)v.taskId, code);
                        if ((uint32_t)p.error == 0x80990079u && !v.originUrl.empty()) {
                            // UNSUPPORTED_PACKAGE: the system installer refuses
                            // updates of installed apps. Fall back to the normal
                            // aria2 download + storage install instead of a dead
                            // error.
                            AddJobEventLocked(v.id,
                                              "background install unsupported (" +
                                                  std::string(code) + "), falling back to download");
                            v.taskId = 0;
                            v.statusText = "waiting";
                            v.errorText.clear();
                            if (db_) {
                                db_->SetTaskId(v.id, 0);
                                db_->UpdateStatus(v.id, "waiting");
                                db_->Save();
                            }
                            Enqueue({v.id, v.originUrl, v.filename, v.subdir, v.storageRoot,
                                     true});
                        } else {
                            v.statusText = "error";
                            v.errorText = std::string("BGFT task error ") + code;
                            AddJobEventLocked(v.id, "background install failed: " + v.errorText);
                            if (db_ && db_->UpdateStatus(v.id, "error")) db_->Save();
                        }
                    } else if (p.length > 0 && p.transferred >= p.length) {
                        // Download done; the system installs afterwards.
                        // BGFT jobs are only created for not-installed
                        // titles, so the title appearing is success.
                        v.statusText = "installing";
                        if (!v.titleId.empty() && installer::AppExistsByTitleId(v.titleId)) {
                            v.statusText = "installed";
                            AddJobEventLocked(v.id, "background install completed");
                            app::GetLogger().Info("bgft job %s task=%lld installed (%s)",
                                                  v.id.c_str(), (long long)v.taskId,
                                                  v.titleId.c_str());
                            if (db_ && db_->UpdateStatus(v.id, "installed")) db_->Save();
                        }
                    } else if (newPct / 10 != oldPct / 10) {
                        app::GetLogger().Info("bgft job %s task=%lld progress %d%% (%lld/%lld)",
                                              v.id.c_str(), (long long)v.taskId, newPct,
                                              (long long)p.transferred, (long long)p.length);
                    }
                } else if (++v.bgftQueryFailures >= 5) {
                    // The task is gone. After a finished download that
                    // means the system installed it; otherwise it was
                    // lost.
                    const bool downloaded = v.total > 0 && v.done >= v.total;
                    v.statusText = downloaded ? "installed" : "error";
                    v.errorText = downloaded ? "" : "BGFT task not found";
                    AddJobEventLocked(v.id, downloaded ? "background install completed"
                                                       : "background install lost");
                    app::GetLogger().Info("bgft job %s task=%lld ended (%s)", v.id.c_str(),
                                          (long long)v.taskId,
                                          downloaded ? "installed" : "lost");
                    if (db_ && db_->UpdateStatus(v.id, v.statusText)) db_->Save();
                }
            }
            continue;  // BGFT jobs are not in the aria2 snapshot
        }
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
                std::string path =
                    !s.path.empty()
                        ? s.path
                        : (v.storageRoot.empty() ? downloadDir_ : v.storageRoot) +
                              (v.subdir.empty() ? "" : "/" + v.subdir) + "/" + v.filename;
                std::string verr;
                if (installer::VerifyPkgFile(path, &verr)) {
                    dbStatus = "complete";
                    v.statusText = "complete";
                    v.errorText.clear();
                    AddJobEventLocked(v.id, "download complete, verified");
                    installer::PkgInfo pkgInfo;
                    if (installer::ParsePkgHeader(path, &pkgInfo, nullptr)) {
                        v.contentId = pkgInfo.contentId;
                        v.titleId = pkgInfo.titleId;
                        v.iconSourcePath = path;
                        // Persisted with the status save below, so the
                        // identity survives delete-after-install.
                        if (db_) db_->SetPkgIdentity(v.id, pkgInfo.contentId, pkgInfo.titleId);
                    }
                } else {
                    dbStatus = "failed_verify";
                    v.statusText = "failed_verify";
                    v.errorText = verr;
                    AddJobEventLocked(v.id, "verification failed: " + verr);
                    lastError_ = verr + " (" + v.filename + ")";
                    app::GetLogger().Warn("verification of %s failed: %s", v.filename.c_str(),
                                          verr.c_str());
                }
            } else if (s.status == aria2::DOWNLOAD_ERROR) {
                v.errorText = ErrorTextForCode(s.error);
                int attempts = db_ ? db_->AttemptsOf(v.id) : -1;
                bool hadProgress = s.done > 0;
                bool eligible = attempts >= 0 && attempts < kMaxAttempts &&
                                IsReResolvableCode(s.error) &&
                                (hadProgress || s.error == 3 || s.error == 22);
                if (eligible && !v.pendingReResolve) {
                    // Link may have expired: drop the engine job (keep files
                    // + .aria2 control), then re-resolve from the origin URL.
                    v.pendingReResolve = true;
                    v.statusText = "waiting";
                    v.gid = 0;
                    v.gidKnown = false;
                    v.status = -1;
                    engine_.RemoveJob(s.gid, false);
                    dbStatus = "waiting";
                    app::GetLogger().Info(
                        "re-resolve scheduled for %s (error %d attempt %d/%d)", v.filename.c_str(),
                        s.error, attempts, kMaxAttempts);
                    Enqueue({v.id, v.originUrl, v.filename, v.subdir, v.storageRoot});
                    AddJobEventLocked(v.id, "download failed, re-resolving: " + v.errorText);
                } else {
                    v.statusText = "error";
                    lastError_ = v.errorText + " (" + v.filename + ")";
                    AddJobEventLocked(v.id, "download failed: " + v.errorText);
                }
            } else {
                v.statusText = dbStatus;
            }
            if (db_ && db_->UpdateStatus(v.id, dbStatus)) db_->Save();
            // Never auto-install Litch itself: the AppInstUtil path on the
            // running title terminates the app (Dec 2026). The updater
            // leaves the package in /data/pkg for Package Installer.
            if (dbStatus == "complete" && settings_.auto_install &&
                v.titleId != LITCH_TITLE_ID) {
                std::string instPath =
                    !s.path.empty()
                        ? s.path
                        : (v.storageRoot.empty() ? downloadDir_ : v.storageRoot) +
                              (v.subdir.empty() ? "" : "/" + v.subdir) + "/" + v.filename;
                if (EnqueueInstallLocked(v.id, instPath)) {
                    // Queued, not yet running: "installing" is set by
                    // the install worker when it picks the task up.
                    v.statusText = "waiting_install";
                    v.errorText.clear();
                    if (db_ && db_->UpdateStatus(v.id, "waiting_install")) db_->Save();
                    AddJobEventLocked(v.id, "install queued");
                    app::GetLogger().Info("install queued for %s", v.filename.c_str());
                }
            }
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
    AddJobEvent(jobId, "paused");
    return true;
}

bool DownloadManager::ResumeJob(const std::string& jobId) {
    uint64_t gid = 0;
    if (!FindGid(jobId, &gid)) return false;
    engine_.ResumeJob(gid);
    AddJobEvent(jobId, "resumed");
    return true;
}

bool DownloadManager::CancelJob(const std::string& jobId) {
    // A background-install job owns a BGFT task instead of an aria2 gid:
    // stop and unregister it (short service calls, outside our mutex).
    long long bgftTask = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& v : views_) {
            if (v.id == jobId && v.taskId > 0) bgftTask = v.taskId;
        }
    }
    if (bgftTask > 0) installer::BgftStopAndUnregister((int32_t)bgftTask);

    uint64_t gid = 0;
    bool haveGid = FindGid(jobId, &gid);
    if (haveGid) engine_.RemoveJob(gid, true);
    {
        std::lock_guard<std::mutex> lock(qMutex_);
        for (auto it = queue_.begin(); it != queue_.end();) {
            if (it->jobId == jobId) it = queue_.erase(it);
            else ++it;
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = views_.begin(); it != views_.end(); ++it) {
        if (it->id == jobId) {
            views_.erase(it);
            break;
        }
    }
    {
        // Also drop a queued (not yet running) install for this job,
        // or the install worker would chase a deleted file later. An
        // install already running is not interrupted.
        std::lock_guard<std::mutex> ilock(installMutex_);
        installQueued_.erase(jobId);
        for (auto it = installQueue_.begin(); it != installQueue_.end();) {
            if (it->jobId == jobId) {
                it = installQueue_.erase(it);
            } else {
                ++it;
            }
        }
    }
    // Remove the record entirely instead of marking it cancelled: a
    // lingering terminal record shadows newer jobs for the same origin
    // URL at restore time (restore dedups by origin).
    bool removedRecord = false;
    if (db_) {
        removedRecord = db_->Remove(jobId);
        if (removedRecord) db_->Save();
    }
    return haveGid || removedRecord;
}

bool DownloadManager::EnqueueInstallLocked(const std::string& jobId, const std::string& path) {
    std::lock_guard<std::mutex> lock(installMutex_);
    if (installStop_.load()) return false;
    if (installQueued_.count(jobId) != 0 || installRunningId_ == jobId) return false;
    installQueued_.insert(jobId);
    installQueue_.push_back({jobId, path});
    installCv_.notify_one();
    return true;
}

void DownloadManager::UpdateRuntimeSettings(const app::Settings& settings) {
    std::string newDir;
    bool limitChanged = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        settings_.auto_install = settings.auto_install;
        settings_.delete_pkg_after_install = settings.delete_pkg_after_install;
        settings_.background_install = settings.background_install;
        limitChanged = settings_.download_limit_bps != settings.download_limit_bps;
        settings_.download_limit_bps = settings.download_limit_bps;
        settings_.storage_target = settings.storage_target;
        settings_.download_dir = settings.download_dir;
        // Applies to jobs created after this change; existing jobs
        // keep their own storageRoot (see JobRecord).
        downloadDir_ = EffectiveDownloadDir(settings);
        newDir = downloadDir_;
    }
    util::EnsureDir(newDir);
    // The speed cap applies live to running jobs (engine thread
    // applies it via changeGlobalOption); BGFT jobs are unaffected.
    // Sent only on change: this runs on every settings save, and the
    // engine logs each application.
    if (limitChanged) engine_.SetDownloadLimit(settings.download_limit_bps);
}

bool DownloadManager::RequestInstall(const std::string& jobId) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : views_) {
        if (v.id != jobId) continue;
        if (v.titleId == LITCH_TITLE_ID) {
            AddJobEventLocked(jobId, "cannot install Litch while it is running - use Package Installer");
            return false;
        }
        if (v.statusText != "complete" && v.statusText != "installed" &&
            v.statusText != "install_failed") {
            return false;
        }
        const std::string root = v.storageRoot.empty() ? downloadDir_ : v.storageRoot;
        std::string path =
            !v.path.empty() ? v.path
                            : root + (v.subdir.empty() ? "" : "/" + v.subdir) + "/" +
                                  v.filename;
        if (!EnqueueInstallLocked(jobId, path)) return false;
        v.statusText = "waiting_install";
        v.errorText.clear();
        if (db_ && db_->UpdateStatus(jobId, "waiting_install")) db_->Save();
        AddJobEventLocked(jobId, "install queued");
        app::GetLogger().Info("install requested for %s", v.filename.c_str());
        return true;
    }
    return false;
}

void DownloadManager::LogJobEvent(const std::string& jobId, const std::string& text) {
    AddJobEvent(jobId, text);
}

bool DownloadManager::MoveJobFile(const std::string& jobId, const std::string& destDirIn,
                                  std::string* errorOut) {
    auto fail = [this, &jobId, errorOut](const std::string& msg) {
        if (errorOut) *errorOut = msg;
        AddJobEvent(jobId, "move failed: " + msg);
        return false;
    };

    std::string filename, subdir, viewPath, statusText, storageRoot;
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& v : views_) {
            if (v.id != jobId) continue;
            found = true;
            filename = v.filename;
            subdir = v.subdir;
            viewPath = v.path;
            statusText = v.statusText;
            storageRoot = v.storageRoot;
            break;
        }
    }
    if (!found) return fail("job not found");
    if (statusText == "active" || statusText == "waiting" || statusText == "paused" ||
        statusText == "installing" || statusText == "waiting_install") {
        return fail("job is busy");
    }

    const std::string root = storageRoot.empty() ? downloadDir_ : storageRoot;
    const std::string src =
        !viewPath.empty()
            ? viewPath
            : root + (subdir.empty() ? "" : "/" + subdir) + "/" + filename;
    if (!util::FileExists(src)) return fail("file not found");

    std::string destDir = destDirIn;
    while (destDir.size() > 1 && destDir.back() == '/') destDir.pop_back();
    if (destDir.empty() || destDir[0] != '/') return fail("invalid directory");
    {
        size_t segStart = 1;
        while (segStart <= destDir.size()) {
            size_t slash = destDir.find('/', segStart);
            std::string seg = destDir.substr(
                segStart, slash == std::string::npos ? std::string::npos : slash - segStart);
            if (seg == "..") return fail("invalid directory");
            if (slash == std::string::npos) break;
            segStart = slash + 1;
        }
    }
    const std::string dst = destDir + "/" + filename;
    if (dst == src) {
        AddJobEvent(jobId, "file already in " + destDir);
        return true;
    }
    if (util::FileExists(dst)) return fail("destination file already exists");
    if (!util::EnsureDir(destDir)) return fail("cannot create destination directory");

    bool moved = std::rename(src.c_str(), dst.c_str()) == 0;
    if (!moved) {
        // Cross-device fallback: stream copy in fixed chunks (never
        // whole-file in memory), verify size, then remove the source.
        FILE* in = fopen(src.c_str(), "rb");
        FILE* out = fopen(dst.c_str(), "wb");
        if (!in || !out) {
            if (in) fclose(in);
            if (out) fclose(out);
            remove(dst.c_str());
            return fail("cannot move file (copy failed)");
        }
        char buf[1 << 20];
        size_t n = 0;
        bool ok = true;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
            if (fwrite(buf, 1, n, out) != n) {
                ok = false;
                break;
            }
        }
        fclose(in);
        fclose(out);
        if (!ok || util::FileSize(dst) != util::FileSize(src)) {
            remove(dst.c_str());
            return fail("cannot move file (copy failed)");
        }
        if (remove(src.c_str()) != 0) {
            return fail("copied to destination but source could not be removed");
        }
    }
    if (util::FileExists(src + ".aria2")) {
        std::rename((src + ".aria2").c_str(), (dst + ".aria2").c_str());
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& v : views_) {
            if (v.id != jobId) continue;
            v.path = dst;
            if (v.iconSourcePath == src) v.iconSourcePath = dst;
            break;
        }
        AddJobEventLocked(jobId, "moved to " + destDir);
    }
    if (db_) {
        db_->SetMovedPath(jobId, dst);
        db_->Save();
    }
    app::GetLogger().Info("move: %s -> %s", src.c_str(), dst.c_str());
    return true;
}

void DownloadManager::InstallLoop() {
    auto& log = app::GetLogger();
    for (;;) {
        InstallTask task;
        {
            std::unique_lock<std::mutex> lock(installMutex_);
            installCv_.wait(lock, [this]() {
                return installStop_.load() || !installQueue_.empty();
            });
            if (installQueue_.empty()) return;  // stopping and drained
            task = installQueue_.front();
            installQueue_.pop_front();
            installBusy_.store(true);
            installRunningId_ = task.jobId;
        }
        {
            // The install genuinely starts now (single worker thread):
            // flip waiting_install -> installing for this job only.
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& v : views_) {
                if (v.id == task.jobId) v.statusText = "installing";
            }
            if (db_ && db_->UpdateStatus(task.jobId, "installing")) db_->Save();
            AddJobEventLocked(task.jobId, "install started");
        }

        // Install from the original file only: no /data/pkg copy is made.
        // A legacy fallback copy is used read-only when the original file
        // is gone but a copy from an older build remains in /data/pkg.
        std::string installPath = task.path;
        if (!util::FileExists(installPath)) {
            size_t slash = task.path.find_last_of('/');
            std::string baseName =
                slash == std::string::npos ? task.path : task.path.substr(slash + 1);
            std::string legacy = "/data/pkg/" + baseName;
            if (!baseName.empty() && util::FileExists(legacy)) {
                installPath = legacy;
                log.Info("install: original file missing, using existing /data/pkg copy %s",
                         legacy.c_str());
            }
        }

        installer::InstallOutcome outcome = installer::InstallPkgFile(installPath);
        bool ok = outcome.installRc == 0;
        // Patch/update packages must not go through our install chain: the
        // system's AppInstUtil/BGFT path corrupts the installed title when
        // fed a patch (isApp=0). Package Installer handles updates.
        const bool isPatchPkg = outcome.isAppKnown && !outcome.isApp;

        std::string status = ok ? "installed" : "install_failed";
        std::string errorText;
        if (!ok && isPatchPkg) {
            // nexHEN's path: sceAppInstUtilInstallByPackage handles update
            // packages properly (the AppInstallPkg/BGFT chain corrupts
            // them), and GetInstallStatus reports progress + errors.
            log.Info("install: update package, trying sceAppInstUtilInstallByPackage");
            std::string instContentId;
            const int32_t byRc = installer::InstallPkgByPackage(installPath, &instContentId);
            if (byRc == 0 && !instContentId.empty()) {
                bool done = false;
                std::string failText;
                for (int waited = 0; waited < 10 * 60 && !done; waited += 2) {
                    installer::AppInstallStatusInfo st =
                        installer::GetAppInstallStatus(instContentId);
                    if (st.rc != 0) {
                        failText = "status query failed";
                        break;
                    }
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        for (auto& v : views_) {
                            if (v.id != task.jobId) continue;
                            v.statusText = "installing";
                            if (st.total > 0) {
                                v.done = (int64_t)st.downloaded;
                                v.total = (int64_t)st.total;
                            }
                        }
                    }
                    if (st.errorCode != 0) {
                        failText = st.errorDescription.empty()
                                       ? "install error"
                                       : st.errorDescription;
                        log.Warn("install: update status error 0x%x %s (%s)",
                                 (unsigned)st.errorCode, failText.c_str(),
                                 st.errorType.c_str());
                        break;
                    }
                    if (st.status == "installed") done = true;
                    if (!done) std::this_thread::sleep_for(std::chrono::seconds(2));
                }
                if (done) {
                    ok = true;
                    status = "installed";
                    errorText.clear();
                    log.Info("install: update package installed via InstallByPackage");
                } else {
                    status = "complete";
                    errorText = "Update install did not finish" +
                                (failText.empty() ? std::string() : ": " + failText);
                    log.Warn("install: update poll ended: %s", errorText.c_str());
                }
            } else {
                status = "complete";
                errorText = app::T(
                    "Update package: move it to /data/pkg and install it from GoldHEN Package "
                    "Installer");
                log.Warn("install: InstallByPackage rc=0x%x", (unsigned)byRc);
            }
        } else if (!ok) {
            // BGFT storage task directly on the original file. Paths
            // under /data map to their physical /user/data form; any
            // other absolute path (e.g. /mnt/usb0 on exFAT) is passed
            // through as-is for the service to accept or refuse. No
            // copy into /data/pkg is made either way.
            std::string storagePath;
            const bool mapped = util::ToStoragePath(installPath, &storagePath);
            if (!mapped) storagePath = installPath;
            {
                size_t slashPos = installPath.find_last_of('/');
                std::string baseName = slashPos == std::string::npos
                                           ? installPath
                                           : installPath.substr(slashPos + 1);
                log.Info("install: trying BGFT storage install from %s%s", storagePath.c_str(),
                         mapped ? "" : " (direct path)");
                installer::BgftOutcome bgft = installer::BgftInstallStoragePkg(
                    storagePath, baseName, outcome.titleId);
                if (bgft.completed) {
                    ok = true;
                    status = "installed";
                    errorText.clear();
                    log.Info("install: BGFT succeeded for %s", installPath.c_str());
                } else {
                    errorText = "Automatic install failed (" + Hex32(outcome.installRc) +
                                ", BGFT init " + Hex32(bgft.initRc) + " register " +
                                Hex32(bgft.registerRc) + " start " + Hex32(bgft.startRc) +
                                " progress " + Hex32(bgft.progressError) +
                                (bgft.registerRc == (int32_t)0x80990086
                                     ? ", a BGFT task already exists - check Notifications > "
                                       "Downloads"
                                     : "") +
                                "). File remains at " + installPath +
                                " - retry Install, or Move file... it to /data/pkg and install "
                                "from GoldHEN Package Installer.";
                }
            }
            if (!ok) {
                log.Warn("install failed for %s rc=%s (init %s prepare %s): %s",
                         installPath.c_str(), Hex32(outcome.installRc).c_str(),
                         Hex32(outcome.initializeRc).c_str(), Hex32(outcome.prepareRc).c_str(),
                         errorText.c_str());
            }
        }
        {
            // Fill sizes from the file itself (before any post-install
            // delete below): a job restored as install_failed may have
            // total==0, which would render as "installed 0B" + empty bar.
            long long installedSize = util::FileSize(installPath);
            std::string iconSource;
            if (ok && outcome.titleKnown) {
                std::string base = installPath;
                std::string fname = base.substr(base.find_last_of('/') + 1);
                iconSource = ResolveIconSource(outcome.titleId, installPath, fname);
                if (db_) {
                    db_->SetPkgIdentity(task.jobId, outcome.contentId, outcome.titleId);
                }
            }
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& v : views_) {
                if (v.id == task.jobId) {
                    v.statusText = status;
                    v.errorText = errorText;
                    if (installedSize > 0) {
                        v.total = installedSize;
                        v.done = installedSize;
                    }
                    if (!iconSource.empty()) v.iconSourcePath = iconSource;
                    if (ok && outcome.titleKnown) {
                        if (!outcome.contentId.empty()) v.contentId = outcome.contentId;
                        if (!outcome.titleId.empty()) v.titleId = outcome.titleId;
                    }
                }
            }
            AddJobEventLocked(task.jobId,
                              ok ? "installed"
                              : isPatchPkg
                                  ? "update package left for Package Installer"
                                  : "install failed rc=" + Hex32(outcome.installRc));
            if (db_ && db_->UpdateStatus(task.jobId, status)) db_->Save();
            if (!ok) lastError_ = errorText;
        }
        if (ok && settings_.delete_pkg_after_install) {
            if (remove(installPath.c_str()) == 0) {
                log.Info("install: deleted pkg after install: %s", installPath.c_str());
                AddJobEvent(task.jobId, "pkg deleted after install");
            } else {
                log.Warn("install: could not delete pkg after install: %s", installPath.c_str());
                AddJobEvent(task.jobId, "could not delete pkg after install");
            }
        }
        {
            std::lock_guard<std::mutex> lock(installMutex_);
            installBusy_.store(false);
            installRunningId_.clear();
            installQueued_.erase(task.jobId);
        }
    }
}

}  // namespace litch::download
