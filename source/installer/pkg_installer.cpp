#include "installer/pkg_installer.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <thread>

#include "app/logger.h"
#include "platform/util_fs.h"

#if defined(__PS4__)
#include <orbis/AppInstUtil.h>
#include <orbis/Bgft.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#endif

#include "installer/pkg_verify.h"

namespace litch::installer {
namespace {

std::string Hex32(int32_t rc) {
    char buf[16];
    snprintf(buf, sizeof(buf), "0x%08x", (unsigned int)rc);
    return buf;
}

#if defined(__PS4__)
int32_t EnsureInitialized() {
    static std::atomic<bool> done{false};
    static int32_t rc = 0;
    if (done.load()) return rc;
    // The AppInstUtil module is not auto-loaded for this app: calling
    // Initialize without loading it crashed (CE-34878-0, Spike S2
    // first run). Load the internal system module explicitly first,
    // mirroring NetInit's pattern.
    uint32_t loadRc =
        sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_APP_INST_UTIL);
    app::GetLogger().Info("pkg install: LoadModuleInternal(APP_INST_UTIL) rc=0x%08x",
                          (unsigned int)loadRc);
    rc = sceAppInstUtilInitialize();
    app::GetLogger().Info("pkg install: sceAppInstUtilInitialize rc=%s", Hex32(rc).c_str());
    if (rc == 0) done.store(true);
    return rc;
}
#endif

}  // namespace

InstallOutcome InstallPkgFile(const std::string& path) {
    InstallOutcome out;
    auto& log = app::GetLogger();

    PkgInfo info;
    std::string parseError;
    if (ParsePkgHeader(path, &info, &parseError)) {
        out.contentId = info.contentId;
        out.titleId = info.titleId;
        out.titleKnown = !info.titleId.empty();
        log.Info("pkg install: contentId=%s titleId=%s file=%s", info.contentId.c_str(),
                 info.titleId.c_str(), path.c_str());
    } else {
        log.Warn("pkg install: header parse failed: %s", parseError.c_str());
    }

#if defined(__PS4__)
    out.initializeRc = EnsureInitialized();
    if (out.initializeRc != 0) {
        out.installRc = out.initializeRc;
        return out;
    }

    char titleBuf[32] = {};
    int32_t isApp = 0;
    out.titleRc = sceAppInstUtilGetTitleIdFromPkg(path.c_str(), titleBuf, &isApp);
    log.Info("pkg install: GetTitleIdFromPkg rc=%s title=%s isApp=%d",
             Hex32(out.titleRc).c_str(), titleBuf[0] ? titleBuf : "(none)", (int)isApp);
    if (out.titleRc == 0 && titleBuf[0] != '\0') {
        out.titleId = titleBuf;
        out.titleKnown = true;
    }

    if (out.titleKnown) {
        int32_t exists = 0;
        int32_t existsRc = sceAppInstUtilAppExists(out.titleId.c_str(), &exists);
        out.appExists = existsRc == 0 && exists != 0;
        log.Info("pkg install: AppExists(%s) rc=%s exists=%d", out.titleId.c_str(),
                 Hex32(existsRc).c_str(), (int)exists);
        if (out.appExists) {
            out.prepareRc = sceAppInstUtilAppPrepareOverwritePkg(path.c_str());
            log.Info("pkg install: AppPrepareOverwritePkg rc=%s", Hex32(out.prepareRc).c_str());
        }
    }

    const long long started = (long long)time(nullptr);
    out.installRc = sceAppInstUtilAppInstallPkg(path.c_str(), nullptr);
    log.Info("pkg install: AppInstallPkg rc=%s after %lld s", Hex32(out.installRc).c_str(),
             (long long)time(nullptr) - started);
#else
    out.installRc = -1;
    log.Warn("pkg install: AppInstUtil unavailable on this platform");
#endif
    return out;
}

bool AppExistsByTitleId(const std::string& titleId) {
#if defined(__PS4__)
    if (titleId.empty()) return false;
    if (EnsureInitialized() != 0) return false;
    int32_t exists = 0;
    int32_t rc = sceAppInstUtilAppExists(titleId.c_str(), &exists);
    return rc == 0 && exists != 0;
#else
    (void)titleId;
    return false;
#endif
}

namespace {
// Serializes BGFT register/start between the install worker and the
// updater thread (the service handles one package at a time).
std::mutex g_bgftMutex;

// Native progress ABI is 64-bit lengths (the SDK header's 32-bit
// fields are known-wrong; layout verified against the service ABI).
struct BgftNativeProgress {
    uint32_t bits;
    int32_t error;
    uint64_t length;
    uint64_t transferred;
    uint64_t lengthTotal;
    uint64_t transferredTotal;
    uint32_t index;
    uint32_t count;
    uint32_t restSec;
    uint32_t restSecTotal;
    int32_t preparingPercent;
    int32_t localCopyPercent;
};
static_assert(sizeof(BgftNativeProgress) == 64, "BGFT progress ABI");
static_assert(offsetof(BgftNativeProgress, localCopyPercent) == 60, "BGFT progress ABI");
}  // namespace

static int32_t EnsureBgftInitialized() {
#if defined(__PS4__)
    uint32_t loadRc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_BGFT);
    app::GetLogger().Info("bgft: LoadModuleInternal(BGFT) rc=0x%08x", (unsigned int)loadRc);

    // The service keeps its state in a caller-provided heap for the
    // whole session; allocate it once and never free it.
    static std::atomic<bool> bgftReady{false};
    static int32_t bgftInitRc = 0;
    if (!bgftReady.load()) {
        static OrbisBgftInitParams params;
        params.heapSize = 0x100000;
        params.heap = calloc(1, params.heapSize);
        bgftInitRc = sceBgftServiceIntInit(&params);
        app::GetLogger().Info("bgft: sceBgftServiceIntInit rc=%s", Hex32(bgftInitRc).c_str());
        if (bgftInitRc == 0 || bgftInitRc == (int32_t)0x80990001 /* already initialized */) {
            bgftReady.store(true);
        }
    }
    return bgftReady.load() ? 0 : bgftInitRc;
#else
    return -1;
#endif
}

BgftRegisterOutcome BgftRegisterPkg(const std::string& storagePath,
                                    const std::string& contentName) {
    BgftRegisterOutcome out;
#if defined(__PS4__)
    auto& log = app::GetLogger();
    std::lock_guard<std::mutex> lock(g_bgftMutex);

    out.initRc = EnsureBgftInitialized();
    if (out.initRc != 0) return out;

    OrbisBgftDownloadParamEx ex{};
    ex.params.entitlementType = 5;
    ex.params.id = "";
    ex.params.contentUrl = storagePath.c_str();
    ex.params.contentExUrl = nullptr;
    ex.params.contentName = contentName.c_str();
    ex.params.iconPath = "/update/fakepic.png";
    ex.params.skuId = nullptr;
    ex.params.option = ORBIS_BGFT_TASK_OPT_DISABLE_CDN_QUERY_PARAM;
    ex.params.playgoScenarioId = "0";
    ex.params.releaseDate = nullptr;
    ex.params.packageType = nullptr;
    ex.params.packageSubType = nullptr;
    ex.params.packageSize = 0;
    ex.slot = 0;

    OrbisBgftTaskId taskId = -1;
    out.registerRc = sceBgftServiceIntDownloadRegisterTaskByStorageEx(&ex, &taskId);
    out.taskId = (int32_t)taskId;
    log.Info("bgft: RegisterTaskByStorageEx rc=%s task=%d path=%s", Hex32(out.registerRc).c_str(),
             (int)taskId, storagePath.c_str());
    if (out.registerRc == (int32_t)0x80990088 || out.registerRc == (int32_t)0x80990015) {
        out.alreadyInstalled = true;
        return out;
    }
    if (out.registerRc == (int32_t)0x80990086) {
        out.alreadyDownloading = true;
        log.Warn("bgft: a task for this package already exists (check Notifications > Downloads)");
        return out;
    }
    if (out.registerRc < 0) {
        OrbisBgftDownloadParam dbg{};
        dbg.entitlementType = ex.params.entitlementType;
        dbg.id = ex.params.id;
        dbg.contentUrl = ex.params.contentUrl;
        dbg.contentExUrl = ex.params.contentExUrl;
        dbg.contentName = ex.params.contentName;
        dbg.iconPath = ex.params.iconPath;
        dbg.skuId = ex.params.skuId;
        dbg.option = ex.params.option;
        dbg.playgoScenarioId = ex.params.playgoScenarioId;
        dbg.releaseDate = ex.params.releaseDate;
        dbg.packageType = ex.params.packageType;
        dbg.packageSubType = ex.params.packageSubType;
        dbg.packageSize = ex.params.packageSize;
        int32_t dbgRc = sceBgftServiceIntDebugDownloadRegisterPkg(&dbg, &taskId);
        out.taskId = (int32_t)taskId;
        log.Info("bgft: DebugRegisterPkg rc=%s task=%d", Hex32(dbgRc).c_str(), (int)taskId);
        if (dbgRc < 0) {
            out.registerRc = dbgRc;
            return out;
        }
        out.registerRc = dbgRc;
    }

    out.startRc = sceBgftServiceDownloadStartTask(taskId);
    log.Info("bgft: StartTask rc=%s task=%d", Hex32(out.startRc).c_str(), (int)taskId);
    if (out.startRc < 0) {
        sceBgftServiceIntDownloadUnregisterTask(taskId);
        return out;
    }
    out.started = true;
#else
    (void)storagePath;
    (void)contentName;
    app::GetLogger().Warn("bgft: unavailable on this platform");
#endif
    return out;
}

BgftRegisterOutcome BgftRegisterUrl(const std::string& url, const std::string& contentName,
                                    const std::string& contentIdIn) {
    BgftRegisterOutcome out;
#if defined(__PS4__)
    auto& log = app::GetLogger();
    std::lock_guard<std::mutex> lock(g_bgftMutex);

    out.initRc = EnsureBgftInitialized();
    if (out.initRc != 0) return out;

    // The HTTP register validates its arguments (0x80990004 =
    // INVALID_ARGUMENT with user 0): the download param needs the
    // foreground user id, like flatz's remote installer.
    int32_t userId = 0;
    int32_t userRc = sceUserServiceGetForegroundUser(&userId);
    log.Info("bgft: GetForegroundUser rc=0x%08x user=%d", (unsigned)userRc, (int)userId);

    // Content id is required by the register (flatz passes the 36-char
    // id parsed from the pkg header). Callers that can read the remote
    // header (range request) pass it in; otherwise it is derived from
    // the file name when that already is one ("IV0000-APOL00004_00-
    // ...pkg"), else a placeholder lets transport tests run.
    std::string contentId = contentIdIn;
    if (contentId.empty()) {
        contentId = contentName;
        if (contentId.size() > 4 && contentId.compare(contentId.size() - 4, 4, ".pkg") == 0) {
            contentId.resize(contentId.size() - 4);
        }
    }
    if (contentId.find('-') == std::string::npos ||
        contentId.find('_') == std::string::npos) {
        // Transport-test fallback: a well-formed placeholder id so any
        // URL can be probed (the task will fail at the install stage
        // for non-pkg content, which is fine - we only need transfer
        // progress).
        contentId = "IV0000-TEST00001_00-TESTTESTTESTTEST00";
    }
    log.Info("bgft: contentId='%s'", contentId.c_str());

    OrbisBgftDownloadParam params{};
    params.userId = userId;
    params.entitlementType = 5;
    params.id = contentId.c_str();
    params.contentUrl = url.c_str();
    params.contentExUrl = nullptr;
    params.contentName = contentName.c_str();
    params.iconPath = "/update/fakepic.png";
    params.skuId = nullptr;
    params.option = ORBIS_BGFT_TASK_OPT_DISABLE_CDN_QUERY_PARAM;
    params.playgoScenarioId = "0";
    params.releaseDate = nullptr;
    params.packageType = "PS4GD";
    params.packageSubType = "";
    params.packageSize = 0;

    OrbisBgftTaskId taskId = -1;
    out.registerRc = sceBgftServiceIntDownloadRegisterTask(&params, &taskId);
    out.taskId = (int32_t)taskId;
    log.Info("bgft: RegisterTask(http) rc=%s task=%d url=%s", Hex32(out.registerRc).c_str(),
             (int)taskId, url.c_str());
    if (out.registerRc == (int32_t)0x80990088 || out.registerRc == (int32_t)0x80990015) {
        out.alreadyInstalled = true;
        return out;
    }
    if (out.registerRc == (int32_t)0x80990086) {
        out.alreadyDownloading = true;
        return out;
    }
    if (out.registerRc < 0) return out;

    out.startRc = sceBgftServiceDownloadStartTask(taskId);
    log.Info("bgft: StartTask rc=%s task=%d", Hex32(out.startRc).c_str(), (int)taskId);
    if (out.startRc < 0) {
        sceBgftServiceIntDownloadUnregisterTask(taskId);
        return out;
    }
    out.started = true;
#else
    (void)url;
    (void)contentName;
    app::GetLogger().Warn("bgft: unavailable on this platform");
#endif
    return out;
}

bool BgftGetTaskProgress(int32_t taskId, BgftTaskProgressInfo* out) {
    if (!out || taskId < 0) return false;
#if defined(__PS4__)
    // After an app restart the service is not initialized in this
    // process yet; querying it first is unsafe.
    if (EnsureBgftInitialized() != 0) return false;
    BgftNativeProgress progress{};
    int32_t rc = sceBgftServiceDownloadGetProgress(
        (OrbisBgftTaskId)taskId, reinterpret_cast<OrbisBgftTaskProgress*>(&progress));
    if (rc != 0) return false;
    out->error = progress.error;
    out->transferred = progress.transferredTotal;
    out->length = progress.lengthTotal;
    out->bits = progress.bits;
    out->preparingPercent = progress.preparingPercent;
    out->localCopyPercent = progress.localCopyPercent;
    return true;
#else
    (void)taskId;
    return false;
#endif
}

int UnregisterStaleTasksForContent(const std::string& contentId) {
#if defined(__PS4__)
    if (contentId.empty()) return 0;
    DIR* dir = opendir("/user/bgft/task");
    if (!dir) {
        app::GetLogger().Warn("bgft: cannot open the task folder");
        return -1;
    }
    std::vector<int32_t> matches;
    struct dirent* entry = nullptr;
    while ((entry = readdir(dir)) != nullptr) {
        const std::string name = entry->d_name;
        if (name.size() < 2 || name == "." || name == "..") continue;
        bool hex = true;
        for (char c : name) {
            if (!isxdigit((unsigned char)c)) hex = false;
        }
        if (!hex) continue;
        const std::string meta = "/user/bgft/task/" + name + "/d0.pdb";
        std::string data;
        if (!util::ReadFile(meta, &data)) continue;
        if (data.find(contentId) != std::string::npos) {
            matches.push_back((int32_t)strtol(name.c_str(), nullptr, 16));
        }
    }
    closedir(dir);
    int removed = 0;
    for (int32_t task : matches) {
        std::lock_guard<std::mutex> lock(g_bgftMutex);
        int32_t rc = sceBgftServiceIntDownloadUnregisterTask((OrbisBgftTaskId)task);
        app::GetLogger().Info("bgft: unregister stale task=%d rc=0x%x (content %s)", (int)task,
                              (unsigned)rc, contentId.c_str());
        if (rc == 0) ++removed;
    }
    return removed;
#else
    (void)contentId;
    return 0;
#endif
}

void BgftStopAndUnregister(int32_t taskId) {
#if defined(__PS4__)
    if (taskId < 0) return;
    std::lock_guard<std::mutex> lock(g_bgftMutex);
    int32_t stopRc = sceBgftServiceDownloadStopTask((OrbisBgftTaskId)taskId);
    int32_t unregRc = sceBgftServiceIntDownloadUnregisterTask((OrbisBgftTaskId)taskId);
    app::GetLogger().Info("bgft: stop task=%d stopRc=0x%x unregisterRc=0x%x", (int)taskId,
                          (unsigned)stopRc, (unsigned)unregRc);
#else
    (void)taskId;
#endif
}

BgftOutcome BgftInstallStoragePkg(const std::string& storagePath,
                                  const std::string& contentName,
                                  const std::string& titleId) {
    BgftOutcome out;
#if defined(__PS4__)
    auto& log = app::GetLogger();
    BgftRegisterOutcome reg = BgftRegisterPkg(storagePath, contentName);
    out.initRc = reg.initRc;
    out.registerRc = reg.registerRc;
    out.startRc = reg.startRc;
    if (reg.alreadyInstalled) {
        out.completed = AppExistsByTitleId(titleId);
        log.Info("bgft: register says already installed/installing; exists=%d completed=%d",
                 out.completed ? 1 : 0, out.completed ? 1 : 0);
        return out;
    }
    if (!reg.started) return out;
    const OrbisBgftTaskId taskId = (OrbisBgftTaskId)reg.taskId;

    const long long deadline = (long long)time(nullptr) + 15 * 60;
    int lastLoggedPct = -1;
    int progressFailures = 0;
    bool timedOut = false;
    while ((long long)time(nullptr) < deadline) {
        BgftNativeProgress progress{};
        int32_t prc = sceBgftServiceDownloadGetProgress(
            taskId, reinterpret_cast<OrbisBgftTaskProgress*>(&progress));
        if (prc == 0) {
            progressFailures = 0;
            if (progress.error != 0) {
                out.progressError = progress.error;
                log.Warn("bgft: task %d error=%s bits=0x%x transferred=%llu/%llu "
                         "localCopy=%d%% preparing=%d%%",
                         (int)taskId, Hex32(progress.error).c_str(), (unsigned int)progress.bits,
                         (unsigned long long)progress.transferredTotal,
                         (unsigned long long)progress.lengthTotal,
                         (int)progress.localCopyPercent, (int)progress.preparingPercent);
                break;
            }
            int pct = progress.lengthTotal > 0
                          ? (int)(progress.transferredTotal * 100 / progress.lengthTotal)
                          : (int)progress.localCopyPercent;
            if (pct != lastLoggedPct && (pct >= 100 || pct - lastLoggedPct >= 10 ||
                                         lastLoggedPct < 0)) {
                log.Info("bgft: task %d progress %d%% transferred=%llu/%llu localCopy=%d%% "
                         "preparing=%d%%",
                         (int)taskId, pct, (unsigned long long)progress.transferredTotal,
                         (unsigned long long)progress.lengthTotal,
                         (int)progress.localCopyPercent, (int)progress.preparingPercent);
                lastLoggedPct = pct;
            }
            const bool downloadDone = progress.lengthTotal > 0 &&
                                      progress.transferredTotal >= progress.lengthTotal;
            if (downloadDone && AppExistsByTitleId(titleId)) {
                out.completed = true;
                break;
            }
        } else {
            log.Warn("bgft: GetProgress rc=%s task=%d", Hex32(prc).c_str(), (int)taskId);
            if (++progressFailures > 30) break;
        }
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    if (!out.completed && out.progressError == 0 &&
        (long long)time(nullptr) >= deadline) {
        timedOut = true;
        log.Warn("bgft: polling timed out for task %d (left registered; check "
                 "Notifications > Downloads)",
                 (int)taskId);
    }
    if (!timedOut) {
        int32_t urc = sceBgftServiceIntDownloadUnregisterTask(taskId);
        log.Info("bgft: UnregisterTask rc=%s task=%d completed=%d", Hex32(urc).c_str(),
                 (int)taskId, out.completed ? 1 : 0);
    }
#else
    (void)storagePath;
    (void)contentName;
    (void)titleId;
    app::GetLogger().Warn("bgft: unavailable on this platform");
#endif
    return out;
}

}  // namespace litch::installer
