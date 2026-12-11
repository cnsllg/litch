#pragma once

#include <string>

// User configuration (plan §6.2). File: /data/Litch/config.json.
// No built-in credentials: token/key always belong to the user alone.
namespace litch::app {

struct Settings {
    std::string bot_token;
    long long allowed_chat_id = 0;
    std::string pixeldrain_api_key;
    int max_concurrent = 3;
    int split = 8;
    std::string download_dir;  // empty = paths::DownloadsDir() default
    bool auto_install = true;
    bool delete_pkg_after_install = false;
    std::string debug_url;  // Phase 3 test URL (config "debug.debug_url", not part of the main schema)
};

// Load config from path. Missing file -> create a default file (atomic) and
// return defaults. Corrupt JSON -> log warn, return defaults without
// overwriting the existing file.
Settings LoadSettings(const std::string& configPath);
bool SaveSettings(const Settings& settings, const std::string& configPath);

// "" -> "(not set)"; <=4 chars -> "****"; otherwise "*****" + last 4 chars.
std::string MaskSecret(const std::string& secret);

}  // namespace litch::app
