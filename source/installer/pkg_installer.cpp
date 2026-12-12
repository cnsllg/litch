#include "installer/pkg_installer.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <atomic>

#include "app/logger.h"
#include "platform/util_fs.h"

#if defined(__PS4__)
#include <orbis/AppInstUtil.h>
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

}  // namespace litch::installer
