#include "installer/pkg_installer.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <thread>

#include "app/logger.h"
#include "platform/util_fs.h"

#if defined(__PS4__)
#include <orbis/AppInstUtil.h>
#include <orbis/Bgft.h>
#include <orbis/Sysmodule.h>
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

bool CopyPkgToFallbackDir(const std::string& path, std::string* destOut) {
    size_t slash = path.find_last_of('/');
    std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
    if (base.empty()) return false;
    const std::string dest = "/data/pkg/" + base;
    if (!util::EnsureDir("/data/pkg")) return false;

    FILE* in = fopen(path.c_str(), "rb");
    if (!in) return false;
    FILE* outFile = fopen(dest.c_str(), "wb");
    if (!outFile) {
        fclose(in);
        return false;
    }
    // Heap, not stack: this runs on the install worker thread whose
    // stack is far smaller than 1 MiB (a stack buffer here crashed
    // with CE-34878-0 right after AppInstallPkg failed, Phase 7).
    const size_t kChunkSize = 1u << 20;
    unsigned char* buffer = (unsigned char*)malloc(kChunkSize);
    if (!buffer) {
        fclose(in);
        fclose(outFile);
        remove(dest.c_str());
        return false;
    }
    app::GetLogger().Info("pkg install: copying fallback %s -> %s", path.c_str(), dest.c_str());
    bool ok = true;
    while (true) {
        size_t n = fread(buffer, 1, kChunkSize, in);
        if (n > 0 && fwrite(buffer, 1, n, outFile) != n) {
            ok = false;
            break;
        }
        if (n < kChunkSize) {
            if (ferror(in)) ok = false;
            break;
        }
    }
    free(buffer);
    if (ok && fflush(outFile) != 0) ok = false;
    fclose(in);
    if (fclose(outFile) != 0) ok = false;
    if (!ok) {
        remove(dest.c_str());
        return false;
    }
    if (destOut) *destOut = dest;
    return true;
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

BgftOutcome BgftInstallStoragePkg(const std::string& storagePath,
                                  const std::string& contentName,
                                  const std::string& titleId) {
    BgftOutcome out;
#if defined(__PS4__)
    auto& log = app::GetLogger();

    uint32_t loadRc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_BGFT);
    log.Info("bgft: LoadModuleInternal(BGFT) rc=0x%08x", (unsigned int)loadRc);

    // The service keeps its state in a caller-provided heap for the
    // whole session; allocate it once and never free it.
    static std::atomic<bool> bgftReady{false};
    static int32_t bgftInitRc = 0;
    if (!bgftReady.load()) {
        static OrbisBgftInitParams params;
        params.heapSize = 0x100000;
        params.heap = calloc(1, params.heapSize);
        bgftInitRc = sceBgftServiceIntInit(&params);
        log.Info("bgft: sceBgftServiceIntInit rc=%s", Hex32(bgftInitRc).c_str());
        if (bgftInitRc == 0 || bgftInitRc == (int32_t)0x80990001 /* already initialized */) {
            bgftReady.store(true);
        }
    }
    out.initRc = bgftInitRc;
    if (!bgftReady.load()) return out;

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
    log.Info("bgft: RegisterTaskByStorageEx rc=%s task=%d path=%s", Hex32(out.registerRc).c_str(),
             (int)taskId, storagePath.c_str());
    if (out.registerRc == (int32_t)0x80990088 || out.registerRc == (int32_t)0x80990015) {
        out.completed = AppExistsByTitleId(titleId);
        log.Info("bgft: register says already installed/installing; exists=%d completed=%d",
                 out.completed ? 1 : 0, out.completed ? 1 : 0);
        return out;
    }
    if (out.registerRc == (int32_t)0x80990086) {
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

    // Native progress ABI is 64-bit lengths (the SDK header's 32-bit
    // fields are known-wrong; layout verified against the service ABI).
    struct NativeProgress {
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
    static_assert(sizeof(NativeProgress) == 64, "BGFT progress ABI");
    static_assert(offsetof(NativeProgress, localCopyPercent) == 60, "BGFT progress ABI");

    const long long deadline = (long long)time(nullptr) + 15 * 60;
    int lastLoggedPct = -1;
    int progressFailures = 0;
    bool timedOut = false;
    while ((long long)time(nullptr) < deadline) {
        NativeProgress progress{};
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
