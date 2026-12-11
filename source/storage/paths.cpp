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
