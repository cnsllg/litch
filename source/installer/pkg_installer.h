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

// Spike S7-B: register an HTTP(S) .pkg URL as a BGFT task. The system
// service downloads and installs it, so it keeps running after the app
// closes. Returns the same outcome shape (taskId/started/rc fields).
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

// Stop and unregister a task (job cancelled). Short service calls.
void BgftStopAndUnregister(int32_t taskId);

// Scan /user/bgft/task records and unregister every task whose d0.pdb
// names contentId (stale records block re-registration with
// 0x80990015, e.g. when installing an update whose content id equals
// the installed base app's). Returns how many tasks were unregistered;
// -1 when the task folder could not be read.
int UnregisterStaleTasksForContent(const std::string& contentId);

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
