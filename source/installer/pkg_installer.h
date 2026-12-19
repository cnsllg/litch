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
    // isApp from GetTitleIdFromPkg: false means a patch/update package,
    // which the AppInstUtil/BGFT chain must not install as a full app
    // (it corrupts the installed title; Package Installer owns updates).
    bool isApp = true;
    bool isAppKnown = false;
    std::string titleId;
    std::string contentId;
};

// Full attempt: parse header, initialize AppInstUtil once, resolve the
// title id, check existence, prepare overwrite when already present,
// then install. Every step's return code is logged. Update packages
// (isApp=0) never reach AppInstallPkg - the caller leaves them for
// Package Installer.
InstallOutcome InstallPkgFile(const std::string& path);

struct BgftRegisterOutcome {
    int32_t initRc = 0;
    int32_t registerRc = 0;
    int32_t startRc = 0;
    int32_t taskId = -1;
    bool started = false;           // register + start accepted
    bool alreadyInstalled = false;  // register says already installed/installing
    bool alreadyDownloading = false;  // register says a task exists
};

// BGFT register + start only, without progress polling: for the
// updater, where the task may stay queued until the app closes and
// AppExists is already true for our own title (so it cannot signal
// completion). Serialized with the install worker's BGFT use.
BgftRegisterOutcome BgftRegisterPkg(const std::string& storagePath,
                                    const std::string& contentName);

// Register an HTTP(S) .pkg URL as a BGFT task (background install, Spike
// S7-B). The system service downloads and installs it, so it keeps
// running after the app closes. Returns the same outcome shape
// (taskId/started/rc fields). New titles only - updates are refused by
// the service.
BgftRegisterOutcome BgftRegisterUrl(const std::string& url, const std::string& contentName,
                                    const std::string& contentId = "");

// One progress reading of a BGFT task (background-install jobs).
struct BgftTaskProgressInfo {
    int32_t error = 0;   // task error code (0 while healthy)
    uint64_t transferred = 0;
    uint64_t length = 0;
    uint32_t bits = 0;
    int32_t preparingPercent = 0;
    int32_t localCopyPercent = 0;
};

// Read a task's progress (fast service query; safe to call periodically
// from the UI thread). False when the query itself failed.
bool BgftGetTaskProgress(int32_t taskId, BgftTaskProgressInfo* out);

// sceAppInstUtilInstallByPackage (resolved at runtime - the toolchain
// stub does not export it). nexHEN uses this API instead of
// AppInstallPkg, and it is the only path that handles update packages
// properly. Returns the API rc (0 = install started) and the package's
// content id.
int32_t InstallPkgByPackage(const std::string& path, std::string* contentIdOut);

struct AppInstallStatusInfo {
    int32_t rc = 0;  // status query rc
    std::string status;  // phase text from the service ("installed", "error", ...)
    uint64_t downloaded = 0;
    uint64_t total = 0;
    uint32_t promotePercent = 0;
    int32_t errorCode = 0;
    std::string errorDescription;
    std::string errorType;
};

// sceAppInstUtilGetInstallStatus for a content id (progress + structured
// error info for the install started by InstallPkgByPackage).
AppInstallStatusInfo GetAppInstallStatus(const std::string& contentId);

// Stop and unregister a task (job cancelled). Short service calls.
void BgftStopAndUnregister(int32_t taskId);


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
