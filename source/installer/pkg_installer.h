#pragma once

#include <cstdint>
#include <string>

// Automatic PKG installation via libSceAppInstUtil (plan section 10,
// Phase 7 / Spike S2). InstallPkgFile is a blocking call that may run
// for minutes on large packages: call it only from the download
// manager's install worker thread, never from the UI thread.
namespace litch::installer {

struct InstallOutcome {
    int32_t initializeRc = 0;
    int32_t titleRc = 0;     // sceAppInstUtilGetTitleIdFromPkg
    int32_t prepareRc = 0;   // sceAppInstUtilAppPrepareOverwritePkg (0 when skipped)
    int32_t installRc = -1;  // sceAppInstUtilAppInstallPkg (0 = success)
    bool appExists = false;
    bool titleKnown = false;
    std::string titleId;
    std::string contentId;
};

// Full attempt: parse header, initialize AppInstUtil once, resolve the
// title id, check existence, prepare overwrite when already present,
// then install. Every step's return code is logged.
InstallOutcome InstallPkgFile(const std::string& path);

// Streaming copy of path into /data/pkg/<basename> (GoldHEN Package
// Installer fallback). Streams in fixed chunks; safe for multi-GB
// files. On success *destOut receives the destination path.
bool CopyPkgToFallbackDir(const std::string& path, std::string* destOut);

struct BgftOutcome {
    int32_t initRc = 0;
    int32_t registerRc = 0;
    int32_t startRc = 0;
    int32_t progressError = 0;  // last non-zero progress error encountered
    bool completed = false;     // task finished and the app exists
};

// BGFT storage install: registers a local package file with the
// console install service (physical /user/data/... path), starts the
// task and polls progress until it completes, errors, or times out.
// Blocking: install worker thread only.
BgftOutcome BgftInstallStoragePkg(const std::string& storagePath,
                                  const std::string& contentName,
                                  const std::string& titleId);

// True when the title is present on the console (used at startup to
// detect installs finished manually via Package Installer).
bool AppExistsByTitleId(const std::string& titleId);

}  // namespace litch::installer
