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
    // Aggregate download speed cap for the aria2 queue in bytes/sec
    // (aria2 max-overall-download-limit); 0 = unlimited. Background
    // install (BGFT) and the speed test are not limited by design.
    long long download_limit_bps = 0;
    // Download storage choice: "internal" or "/mnt/usbN" (see
    // paths::IsValidStorageTarget). The user picks a disk, never a
    // free-form path; download_dir below is its resolved directory.
    std::string storage_target = "internal";
    std::string download_dir;  // resolved from storage_target (kept in
                               // sync on load/save; also written to
                               // config.json "dir" for older builds)
    bool auto_install = true;
    bool delete_pkg_after_install = false;
    // Let the system BGFT service download+install resolved .pkg links, so
    // the transfer keeps running after Litch closes (Notifications >
    // Downloads). Falls back to the aria2 queue when registration fails.
    bool background_install = false;
    bool update_check_on_start = true;  // ask GitHub for a newer release at startup
    std::string language = "en";       // UI language: "en" or "id" (app/i18n)
    std::string debug_url;  // Phase 3 test URL (config "debug.debug_url", not part of the main schema)
};

// Load config from path. Missing file -> create a default file (atomic) and
// return defaults. Corrupt JSON -> log warn, return defaults without
// overwriting the existing file.
Settings LoadSettings(const std::string& configPath);
bool SaveSettings(const Settings& settings, const std::string& configPath);

// "" -> "(not set)"; <=4 chars -> "****"; otherwise "*****" + last 4 chars.
std::string MaskSecret(const std::string& secret);

// Download speed limit helpers. Users think in Mbps (like the Speed
// tab); storage is bytes/sec. Range 0 (unlimited) .. 1000 Mbps.
long long ClampDownloadLimitBps(long long bps);
long long DownloadLimitBpsFromMbps(double mbps);
double DownloadLimitMbpsFromBps(long long bps);
// TV/web display: "Unlimited" (English source, caller translates) or
// "50 Mbps" / "12.5 Mbps". The Mbps form is a bare number ("0", "50").
std::string FormatDownloadLimit(long long bps);
std::string FormatDownloadLimitMbps(long long bps);
// Next preset (0, 10, 25, 50, 100, 200 Mbps) in delta direction,
// wrapping around; from a custom value moves to the nearest preset
// in that direction.
long long DownloadLimitNextPreset(long long bps, int delta);

// BotFather token shape: "<bot id digits>:<35 url-safe chars>"
// (id 5..16 digits, secret part at least 30 chars). Used to validate
// IME/web edits and USB/web imports before saving.
bool IsValidBotTokenFormat(const std::string& token);

// Recover a token from pasted text: drops ASCII whitespace/control and
// all non-ASCII bytes (NBSP, zero-width, smart quotes), then returns
// the first "<digits>:<secret run>" candidate. Handles pastes of the
// whole BotFather message, backticks, or tokens with invisible
// characters. Empty when nothing token-like is found.
std::string NormalizeBotToken(const std::string& input);

// Validate a config.json text without applying it: must parse as JSON
// and, when a bot token is present and non-empty, match the format
// above. errorOut receives a human-readable reason on failure.
bool ValidateConfigJson(const std::string& jsonText, std::string* errorOut);

}  // namespace litch::app
