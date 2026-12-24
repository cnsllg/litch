#include "download/aria2_engine.h"

#include <atomic>
#include <map>
#include <mutex>
#include <vector>

#include <pthread.h>

#include <aria2/aria2.h>
#include <orbis/libkernel.h>

#include "app/logger.h"

namespace litch::download {
namespace {

struct EngineParams {
    std::string downloadDir;
    std::string caCertPath;
    std::string logFilePath;
    int maxConcurrent = 3;
    int split = 8;
    long long downloadLimitBps = 0;
};

struct Command {
    enum Kind { Add, Pause, Resume, Remove, SetLimit } kind;
    std::string jobId;
    std::string uri;
    std::string filename;
    std::string dir;
    std::vector<std::string> headers;
    int splitOverride = 0;
    long long limitBps = 0;
    uint64_t gid = 0;
    bool deleteFiles = false;
};

constexpr uint64_t kFlushIntervalUs = 60ull * 1000000ull;  // flush the control file every ~60s

int OnEvent(aria2::Session*, aria2::DownloadEvent event, aria2::A2Gid gid, void*) {
    const char* name = "?";
    switch (event) {
        case aria2::EVENT_ON_DOWNLOAD_START: name = "start"; break;
        case aria2::EVENT_ON_DOWNLOAD_PAUSE: name = "pause"; break;
        case aria2::EVENT_ON_DOWNLOAD_STOP: name = "stop"; break;
        case aria2::EVENT_ON_DOWNLOAD_COMPLETE: name = "complete"; break;
        case aria2::EVENT_ON_DOWNLOAD_ERROR: name = "error"; break;
        case aria2::EVENT_ON_BT_DOWNLOAD_COMPLETE: name = "bt-complete"; break;
    }
    app::GetLogger().Info("aria2 event %s gid=%s", name, aria2::gidToHex(gid).c_str());
    return 0;
}

}  // namespace

struct Aria2Engine::Impl {
    EngineParams params;
    pthread_t thread{};
    bool started = false;
    std::atomic<bool> stopRequested{false};
    mutable std::mutex snapMutex;
    EngineSnapshot snap;
    std::map<std::string, JobSnapshot> jobSnaps;  // jobId -> snapshot (snapMutex)
    std::mutex cmdMutex;
    std::vector<Command> cmds;
    aria2::Session* session = nullptr;  // engine thread only
};

Aria2Engine::Aria2Engine() : impl_(new Impl()) {}
Aria2Engine::~Aria2Engine() { Stop(); }

bool Aria2Engine::Start(const std::string& downloadDir, const std::string& caCertPath,
                        const std::string& logFilePath, int maxConcurrent, int split,
                        long long downloadLimitBps) {
    if (impl_->started) return true;
    impl_->params = {downloadDir, caCertPath, logFilePath, maxConcurrent, split,
                     downloadLimitBps < 0 ? 0 : downloadLimitBps};
    impl_->stopRequested = false;
    if (pthread_create(&impl_->thread, nullptr, &Aria2Engine::ThreadMain, impl_.get()) != 0) {
        app::GetLogger().Error("aria2 engine: pthread_create failed");
        return false;
    }
    impl_->started = true;
    return true;
}

void Aria2Engine::Stop() {
    if (!impl_->started) return;
    impl_->stopRequested = true;
    pthread_join(impl_->thread, nullptr);
    impl_->started = false;
}

bool Aria2Engine::AddJob(const std::string& jobId, const std::string& uri,
                         const std::string& filename,
                         const std::vector<std::string>& headers, int splitOverride,
                         const std::string& dir) {
    if (!impl_->started) return false;
    Command cmd;
    cmd.kind = Command::Add;
    cmd.jobId = jobId;
    cmd.uri = uri;
    cmd.filename = filename;
    cmd.dir = dir;
    cmd.headers = headers;
    cmd.splitOverride = splitOverride;
    std::lock_guard<std::mutex> lock(impl_->cmdMutex);
    impl_->cmds.push_back(cmd);
    return true;
}

void Aria2Engine::SetDownloadLimit(long long bps) {
    if (!impl_->started) return;
    Command cmd;
    cmd.kind = Command::SetLimit;
    cmd.limitBps = bps < 0 ? 0 : bps;
    std::lock_guard<std::mutex> lock(impl_->cmdMutex);
    impl_->cmds.push_back(cmd);
}

void Aria2Engine::PauseJob(uint64_t gid) {
    if (!impl_->started || gid == 0) return;
    Command cmd;
    cmd.kind = Command::Pause;
    cmd.gid = gid;
    std::lock_guard<std::mutex> lock(impl_->cmdMutex);
    impl_->cmds.push_back(cmd);
}

void Aria2Engine::ResumeJob(uint64_t gid) {
    if (!impl_->started || gid == 0) return;
    Command cmd;
    cmd.kind = Command::Resume;
    cmd.gid = gid;
    std::lock_guard<std::mutex> lock(impl_->cmdMutex);
    impl_->cmds.push_back(cmd);
}

void Aria2Engine::RemoveJob(uint64_t gid, bool deleteFiles) {
    if (!impl_->started || gid == 0) return;
    Command cmd;
    cmd.kind = Command::Remove;
    cmd.gid = gid;
    cmd.deleteFiles = deleteFiles;
    std::lock_guard<std::mutex> lock(impl_->cmdMutex);
    impl_->cmds.push_back(cmd);
}

EngineSnapshot Aria2Engine::Snapshot() const {
    std::lock_guard<std::mutex> lock(impl_->snapMutex);
    return impl_->snap;
}

std::vector<JobSnapshot> Aria2Engine::JobsSnapshot() const {
    std::lock_guard<std::mutex> lock(impl_->snapMutex);
    std::vector<JobSnapshot> out;
    out.reserve(impl_->jobSnaps.size());
    for (const auto& [id, snap] : impl_->jobSnaps) out.push_back(snap);
    return out;
}

void* Aria2Engine::ThreadMain(void* arg) {
    Impl* impl = static_cast<Impl*>(arg);
    auto& log = app::GetLogger();
    const EngineParams& p = impl->params;

    if (aria2::libraryInit() != 0) {
        log.Error("aria2: libraryInit failed");
        std::lock_guard<std::mutex> lock(impl->snapMutex);
        impl->snap.failed = true;
        return nullptr;
    }

    aria2::KeyVals options = {
        {"dir", p.downloadDir},
        {"no-conf", "true"},
        {"disable-ipv6", "true"},
        {"file-allocation", "none"},
        {"continue", "true"},
        {"max-concurrent-downloads", std::to_string(p.maxConcurrent)},
        {"max-overall-download-limit", std::to_string(p.downloadLimitBps)},
        {"split", std::to_string(p.split)},
        {"max-connection-per-server", std::to_string(p.split)},
        {"min-split-size", "1M"},
        {"ca-certificate", p.caCertPath},
        {"check-certificate", "true"},
        {"auto-file-renaming", "true"},
        {"allow-overwrite", "false"},
        {"max-tries", "5"},
        {"retry-wait", "3"},
        {"connect-timeout", "20"},
        {"timeout", "40"},
        {"disk-cache", "16M"},
        {"summary-interval", "0"},
        {"console-log-level", "error"},
        {"log", p.logFilePath},
        {"log-level", "notice"},
        {"enable-dht", "false"},
        {"seed-time", "0"},
    };

    aria2::SessionConfig config;
    config.keepRunning = true;
    config.useSignalHandler = false;
    config.downloadEventCallback = OnEvent;
    impl->session = aria2::sessionNew(options, config);
    if (!impl->session) {
        log.Error("aria2: sessionNew failed (check the CA bundle at %s)", p.caCertPath.c_str());
        std::lock_guard<std::mutex> lock(impl->snapMutex);
        impl->snap.failed = true;
        aria2::libraryDeinit();
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(impl->snapMutex);
        impl->snap.ready = true;
    }
    log.Info("aria2 engine ready (dir=%s split=%d concurrent=%d)", p.downloadDir.c_str(),
             p.split, p.maxConcurrent);

    std::map<std::string, uint64_t> jobGid;  // jobId -> gid (this thread only)
    uint64_t lastSnap = 0;
    uint64_t lastFlush = sceKernelGetProcessTime();
    bool flushing = false;
    std::vector<uint64_t> flushingGids;

    while (!impl->stopRequested.load()) {
        aria2::run(impl->session, aria2::RUN_ONCE);

        std::vector<Command> todo;
        {
            std::lock_guard<std::mutex> lock(impl->cmdMutex);
            todo.swap(impl->cmds);
        }
        for (auto& cmd : todo) {
            switch (cmd.kind) {
                case Command::Add: {
                    aria2::KeyVals per;
                    if (!cmd.filename.empty()) per.emplace_back("out", cmd.filename);
                    if (!cmd.dir.empty()) per.emplace_back("dir", cmd.dir);
                    for (const auto& h : cmd.headers) per.emplace_back("header", h);
                    if (cmd.splitOverride > 0) {
                        per.emplace_back("split", std::to_string(cmd.splitOverride));
                        per.emplace_back("max-connection-per-server",
                                         std::to_string(cmd.splitOverride));
                    }
                    aria2::A2Gid gid = 0;
                    int rv = aria2::addUri(impl->session, &gid, {cmd.uri}, per);
                    jobGid[cmd.jobId] = gid;
                    log.Info("aria2 addUri job=%s rv=%d gid=%s", cmd.jobId.c_str(), rv,
                             aria2::gidToHex(gid).c_str());
                    break;
                }
                case Command::SetLimit: {
                    const int rv = aria2::changeGlobalOption(
                        impl->session,
                        {{"max-overall-download-limit", std::to_string(cmd.limitBps)}});
                    log.Info("aria2 download limit set to %lld B/s rv=%d", cmd.limitBps, rv);
                    break;
                }
                case Command::Pause:
                    aria2::pauseDownload(impl->session, cmd.gid, false);
                    break;
                case Command::Resume:
                    aria2::unpauseDownload(impl->session, cmd.gid);
                    break;
                case Command::Remove: {
                    aria2::removeDownload(impl->session, cmd.gid, cmd.deleteFiles);
                    for (auto it = jobGid.begin(); it != jobGid.end();) {
                        if (it->second == cmd.gid) it = jobGid.erase(it);
                        else ++it;
                    }
                    break;
                }
            }
        }

        uint64_t now = sceKernelGetProcessTime();
        if (lastSnap != 0 && now - lastSnap < 500000) continue;  // ~0.5s
        lastSnap = now;

        std::map<std::string, JobSnapshot> snaps;
        for (const auto& [jobId, gid] : jobGid) {
            if (gid == 0) continue;
            aria2::DownloadHandle* dh = aria2::getDownloadHandle(impl->session, gid);
            if (!dh) continue;
            JobSnapshot js;
            js.jobId = jobId;
            js.gid = gid;
            js.status = dh->getStatus();
            js.done = dh->getCompletedLength();
            js.total = dh->getTotalLength();
            js.speed = dh->getDownloadSpeed();
            js.connections = dh->getConnections();
            js.error = dh->getErrorCode();
            auto files = dh->getFiles();
            if (!files.empty()) js.path = files[0].path;
            aria2::deleteDownloadHandle(dh);
            snaps[jobId] = js;
        }
        aria2::GlobalStat gs = aria2::getGlobalStat(impl->session);
        {
            std::lock_guard<std::mutex> lock(impl->snapMutex);
            impl->jobSnaps = snaps;
            impl->snap.active = gs.numActive;
            impl->snap.waiting = gs.numWaiting;
            impl->snap.stopped = gs.numStopped;
        }

        // Periodic flush cycle: a brief pause forces aria2 to write the
        // .aria2 control file (proven in Spike S1 to only flush on
        // pause/shutdown), so a force-kill loses at most ~one interval.
        if (!flushing && now - lastFlush >= kFlushIntervalUs) {
            flushingGids.clear();
            for (const auto& [jobId, js] : snaps) {
                if (js.status == aria2::DOWNLOAD_ACTIVE) {
                    aria2::pauseDownload(impl->session, js.gid, false);
                    flushingGids.push_back(js.gid);
                }
            }
            if (!flushingGids.empty()) {
                flushing = true;
                log.Info("aria2: periodic flush pause %zu job(s)", flushingGids.size());
            } else {
                lastFlush = now;
            }
        } else if (flushing) {
            bool allPaused = true;
            for (uint64_t gid : flushingGids) {
                bool foundPaused = false;
                for (const auto& [jobId, js] : snaps) {
                    (void)jobId;
                    if (js.gid == gid && js.status == aria2::DOWNLOAD_PAUSED) foundPaused = true;
                }
                if (!foundPaused) allPaused = false;
            }
            if (allPaused) {
                for (uint64_t gid : flushingGids) aria2::unpauseDownload(impl->session, gid);
                log.Info("aria2: periodic flush done, %zu job(s) resumed", flushingGids.size());
                flushing = false;
                flushingGids.clear();
                lastFlush = now;
            }
        }
    }

    log.Info("aria2 engine: shutdown(force) ...");
    aria2::shutdown(impl->session, true);
    for (int i = 0; i < 10; ++i) {
        if (aria2::run(impl->session, aria2::RUN_ONCE) != 1) break;
    }
    int fin = aria2::sessionFinal(impl->session);
    impl->session = nullptr;
    aria2::libraryDeinit();
    log.Info("aria2 engine stopped (sessionFinal=%d, control files flushed)", fin);
    return nullptr;
}

}  // namespace litch::download
