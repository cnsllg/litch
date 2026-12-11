#include "download/aria2_engine.h"

#include <atomic>
#include <mutex>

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
};

}  // namespace

struct Aria2Engine::Impl {
    EngineParams params;
    pthread_t thread{};
    bool started = false;
    std::atomic<bool> stopRequested{false};
    mutable std::mutex snapMutex;
    EngineSnapshot snap;
    aria2::Session* session = nullptr;  // hanya thread engine
};

Aria2Engine::Aria2Engine() : impl_(new Impl()) {}
Aria2Engine::~Aria2Engine() { Stop(); }

bool Aria2Engine::Start(const std::string& downloadDir, const std::string& caCertPath,
                        const std::string& logFilePath, int maxConcurrent, int split) {
    if (impl_->started) return true;
    impl_->params = {downloadDir, caCertPath, logFilePath, maxConcurrent, split};
    impl_->stopRequested = false;
    if (pthread_create(&impl_->thread, nullptr, &Aria2Engine::ThreadMain, impl_.get()) != 0) {
        app::GetLogger().Error("aria2 engine: pthread_create gagal");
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

EngineSnapshot Aria2Engine::Snapshot() const {
    std::lock_guard<std::mutex> lock(impl_->snapMutex);
    return impl_->snap;
}

void* Aria2Engine::ThreadMain(void* arg) {
    Impl* impl = static_cast<Impl*>(arg);
    auto& log = app::GetLogger();
    const EngineParams& p = impl->params;

    if (aria2::libraryInit() != 0) {
        log.Error("aria2: libraryInit gagal");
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
    impl->session = aria2::sessionNew(options, config);
    if (!impl->session) {
        log.Error("aria2: sessionNew gagal (cek CA bundle di %s)", p.caCertPath.c_str());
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

    uint64_t lastSnap = 0;
    while (!impl->stopRequested.load()) {
        aria2::run(impl->session, aria2::RUN_ONCE);
        uint64_t now = sceKernelGetProcessTime();
        if (lastSnap != 0 && now - lastSnap < 500000) continue;  // ~0.5 dtk
        lastSnap = now;
        aria2::GlobalStat gs = aria2::getGlobalStat(impl->session);
        std::lock_guard<std::mutex> lock(impl->snapMutex);
        impl->snap.active = gs.numActive;
        impl->snap.waiting = gs.numWaiting;
        impl->snap.stopped = gs.numStopped;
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
