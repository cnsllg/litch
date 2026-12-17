#include "storage/paths.h"

#include <cstdlib>

#include "platform/util_fs.h"

namespace litch::paths {

std::string DataRoot() {
    const char* env = getenv("LITCH_DATA_ROOT");
    if (env && env[0]) return env;
    return "/data/Litch";
}

std::string ConfigPath() { return DataRoot() + "/config.json"; }
std::string JobsPath() { return DataRoot() + "/jobs.json"; }
std::string TelegramOffsetPath() { return DataRoot() + "/telegram_offset.txt"; }
std::string DownloadsDir() { return DataRoot() + "/downloads"; }
std::string Aria2Dir() { return DataRoot() + "/aria2"; }
std::string LogsDir() { return DataRoot() + "/logs"; }
std::string AppLogPath() { return LogsDir() + "/app.log"; }
std::string Aria2LogPath() { return LogsDir() + "/aria2.log"; }

bool IsValidStorageTarget(const std::string& target) {
    if (target == "internal") return true;
    // "/mnt/usbN" with N in 0..7
    return target.size() == 9 && target.compare(0, 8, "/mnt/usb") == 0 &&
           target[8] >= '0' && target[8] <= '7';
}

std::string DownloadsDirForTarget(const std::string& target) {
    if (IsValidStorageTarget(target) && target != "internal") {
        return target + "/Litch/downloads";
    }
    return DownloadsDir();
}

std::string StorageLabel(const std::string& target) {
    if (IsValidStorageTarget(target) && target != "internal") {
        return std::string("USB ") + target.back();
    }
    return "Internal";
}

std::string StorageTargetFromLegacyDir(const std::string& dir) {
    // "/mnt/usbN/..." (or the bare mountpoint) -> that disk; anything
    // else (the old /data default or a custom /data path) -> internal.
    if (dir.rfind("/mnt/usb", 0) == 0 && dir.size() >= 9) {
        const std::string mount = dir.substr(0, 9);
        if (IsValidStorageTarget(mount)) return mount;
    }
    return "internal";
}

std::vector<std::string> AvailableStorageTargets() {
    std::vector<std::string> out{"internal"};
    const std::vector<std::string> mounted = util::MountedPaths();
    for (int i = 0; i < 8; ++i) {
        const std::string target = "/mnt/usb" + std::to_string(i);
        for (const auto& mnt : mounted) {
            if (mnt == target) {
                out.push_back(target);
                break;
            }
        }
    }
    return out;
}

bool EnsureDirs(std::string* error) {
    const std::string dirs[] = {DataRoot(), DownloadsDir(), Aria2Dir(), LogsDir()};
    for (const auto& d : dirs) {
        if (!util::EnsureDir(d)) {
            if (error) *error = "mkdir failed: " + d;
            return false;
        }
    }
    return true;
}

}  // namespace litch::paths
