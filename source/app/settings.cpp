#include "app/settings.h"

#include <cJSON.h>

#include <stdio.h>

#include "app/logger.h"
#include "platform/util_fs.h"
#include "storage/paths.h"

namespace litch::app {
namespace {

// Hardcoded Phase 3 test URL (used whenever debug_url is empty, so the
// manual-download test needs no manual config). Replace/remove in Phase 5+.
const char* kDefaultDebugUrl =
    "https://github.com/bucanero/apollo-ps4/releases/download/v2.4.0/"
    "IV0000-APOL00004_00-APOLLO0000000PS4.pkg";

Settings Defaults() {
    Settings s;
    s.storage_target = "internal";
    s.download_dir = paths::DownloadsDir();
    s.debug_url = kDefaultDebugUrl;
    return s;
}

std::string GetStr(cJSON* obj, const char* key, const std::string& dflt) {
    cJSON* v = obj ? cJSON_GetObjectItemCaseSensitive(obj, key) : nullptr;
    return (v && cJSON_IsString(v) && v->valuestring) ? v->valuestring : dflt;
}

long long GetInt(cJSON* obj, const char* key, long long dflt) {
    cJSON* v = obj ? cJSON_GetObjectItemCaseSensitive(obj, key) : nullptr;
    return (v && cJSON_IsNumber(v)) ? (long long)v->valuedouble : dflt;
}

bool GetBool(cJSON* obj, const char* key, bool dflt) {
    cJSON* v = obj ? cJSON_GetObjectItemCaseSensitive(obj, key) : nullptr;
    if (!v) return dflt;
    if (cJSON_IsTrue(v)) return true;
    if (cJSON_IsFalse(v)) return false;
    return dflt;
}

}  // namespace

long long ClampDownloadLimitBps(long long bps) {
    const long long kMaxBps = 1000LL * 125000LL;  // 1000 Mbps
    if (bps < 0) return 0;
    return bps > kMaxBps ? kMaxBps : bps;
}

long long DownloadLimitBpsFromMbps(double mbps) {
    if (!(mbps > 0)) return 0;  // also rejects NaN
    return ClampDownloadLimitBps((long long)(mbps * 125000.0 + 0.5));
}

double DownloadLimitMbpsFromBps(long long bps) {
    return (double)ClampDownloadLimitBps(bps) / 125000.0;
}

std::string FormatDownloadLimit(long long bps) {
    bps = ClampDownloadLimitBps(bps);
    if (bps == 0) return "Unlimited";
    char buf[32];
    if (bps % 125000LL == 0) {
        snprintf(buf, sizeof(buf), "%lld Mbps", bps / 125000LL);
    } else {
        snprintf(buf, sizeof(buf), "%.1f Mbps", (double)bps / 125000.0);
    }
    return buf;
}

std::string FormatDownloadLimitMbps(long long bps) {
    bps = ClampDownloadLimitBps(bps);
    char buf[32];
    if (bps % 125000LL == 0) {
        snprintf(buf, sizeof(buf), "%lld", bps / 125000LL);
    } else {
        snprintf(buf, sizeof(buf), "%.1f", (double)bps / 125000.0);
    }
    return buf;
}

long long DownloadLimitNextPreset(long long bps, int delta) {
    static const long long kPresets[] = {0LL,           10LL * 125000LL, 25LL * 125000LL,
                                         50LL * 125000LL, 100LL * 125000LL, 200LL * 125000LL};
    const int count = (int)(sizeof(kPresets) / sizeof(kPresets[0]));
    bps = ClampDownloadLimitBps(bps);
    if (delta > 0) {
        for (int i = 0; i < count; ++i) {
            if (kPresets[i] > bps) return kPresets[i];
        }
        return kPresets[0];
    }
    if (delta < 0) {
        for (int i = count - 1; i >= 0; --i) {
            if (kPresets[i] < bps) return kPresets[i];
        }
        return kPresets[count - 1];
    }
    return bps;
}

bool IsValidBotTokenFormat(const std::string& token) {
    size_t colon = token.find(':');
    if (colon == std::string::npos || colon < 5 || colon > 16) return false;
    for (size_t i = 0; i < colon; ++i) {
        if (token[i] < '0' || token[i] > '9') return false;
    }
    if (token.size() - colon - 1 < 30) return false;
    for (size_t i = colon + 1; i < token.size(); ++i) {
        char c = token[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

std::string NormalizeBotToken(const std::string& input) {
    // Tokens are pure ASCII: any non-ASCII byte is paste noise
    // (NBSP, zero-width space, smart quotes) and is dropped so a token
    // split by them is rejoined. ASCII whitespace stays as a separator
    // (removing it would glue trailing words onto the token).
    std::string filtered;
    for (unsigned char c : input) {
        if (c >= 0x80) continue;
        filtered += (char)c;
    }
    // First "<digits>:<url-safe run>" candidate. Earlier colons in the
    // surrounding text (e.g. "HTTP API:") have no digit run before
    // them, and their secret run is too short, so they are skipped.
    for (size_t i = 0; i < filtered.size(); ++i) {
        if (filtered[i] != ':') continue;
        size_t start = i;
        while (start > 0 && filtered[start - 1] >= '0' && filtered[start - 1] <= '9') --start;
        if (start == i) continue;
        size_t end = i + 1;
        while (end < filtered.size()) {
            const char c = filtered[end];
            const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                            (c >= 'a' && c <= 'z') || c == '_' || c == '-';
            if (!ok) break;
            ++end;
        }
        if (end - (i + 1) < 30) continue;
        return filtered.substr(start, end - start);
    }
    return "";
}

bool ValidateConfigJson(const std::string& jsonText, std::string* errorOut) {
    cJSON* root = cJSON_Parse(jsonText.c_str());
    if (!root) {
        if (errorOut) *errorOut = "Config is not valid JSON";
        return false;
    }
    cJSON* telegram = cJSON_GetObjectItemCaseSensitive(root, "telegram");
    std::string token = GetStr(telegram, "bot_token", "");
    bool ok = token.empty() || IsValidBotTokenFormat(token);
    if (!ok && errorOut) {
        *errorOut = "Bot token format is invalid (expected <bot id>:<35 characters> from BotFather)";
    }
    cJSON_Delete(root);
    return ok;
}

std::string MaskSecret(const std::string& secret) {
    if (secret.empty()) return "(not set)";
    if (secret.size() <= 4) return "****";
    return "*****" + secret.substr(secret.size() - 4);
}

bool SaveSettings(const Settings& settings, const std::string& configPath) {
    cJSON* root = cJSON_CreateObject();
    if (!root) return false;
    cJSON_AddStringToObject(root, "_comment",
                            "Litch configuration owned by the user. This file contains "
                            "secrets (bot token, API key) — never share it.");
    cJSON* telegram = cJSON_AddObjectToObject(root, "telegram");
    cJSON_AddStringToObject(telegram, "bot_token", settings.bot_token.c_str());
    cJSON_AddNumberToObject(telegram, "allowed_chat_id", (double)settings.allowed_chat_id);
    cJSON* hosts = cJSON_AddObjectToObject(root, "hosts");
    cJSON* pixeldrain = cJSON_AddObjectToObject(hosts, "pixeldrain");
    cJSON_AddStringToObject(pixeldrain, "api_key", settings.pixeldrain_api_key.c_str());
    cJSON* download = cJSON_AddObjectToObject(root, "download");
    cJSON_AddNumberToObject(download, "max_concurrent", settings.max_concurrent);
    cJSON_AddNumberToObject(download, "split", settings.split);
    cJSON_AddNumberToObject(download, "max_download_limit_bps",
                            (double)ClampDownloadLimitBps(settings.download_limit_bps));
    const std::string target = paths::IsValidStorageTarget(settings.storage_target)
                                   ? settings.storage_target
                                   : paths::StorageTargetFromLegacyDir(settings.download_dir);
    cJSON_AddStringToObject(download, "storage_target", target.c_str());
    cJSON_AddStringToObject(download, "dir",
                            paths::DownloadsDirForTarget(target).c_str());
    cJSON_AddBoolToObject(download, "auto_install", settings.auto_install);
    cJSON_AddBoolToObject(download, "delete_pkg_after_install",
                          settings.delete_pkg_after_install);
    cJSON_AddBoolToObject(download, "background_install", settings.background_install);
    cJSON* update = cJSON_AddObjectToObject(root, "update");
    cJSON_AddBoolToObject(update, "check_on_start", settings.update_check_on_start);
    cJSON* ui = cJSON_AddObjectToObject(root, "ui");
    cJSON_AddStringToObject(ui, "language",
                            settings.language == "id" ? "id" : "en");
    cJSON* debug = cJSON_AddObjectToObject(root, "debug");
    cJSON_AddStringToObject(debug, "debug_url", settings.debug_url.c_str());

    char* text = cJSON_Print(root);
    bool ok = false;
    if (text) {
        ok = util::WriteFileAtomic(configPath, text);
        cJSON_free(text);
    }
    cJSON_Delete(root);
    return ok;
}

Settings LoadSettings(const std::string& configPath) {
    std::string data;
    if (!util::ReadFile(configPath, &data)) {
        Settings dflt = Defaults();
        if (SaveSettings(dflt, configPath)) {
            GetLogger().Info("config missing, created default: %s", configPath.c_str());
        } else {
            GetLogger().Warn("config missing and could not be created: %s", configPath.c_str());
        }
        return dflt;
    }
    cJSON* root = cJSON_Parse(data.c_str());
    if (!root) {
        GetLogger().Warn("config.json is corrupt, using defaults (file left untouched)");
        return Defaults();
    }
    Settings s = Defaults();
    cJSON* telegram = cJSON_GetObjectItemCaseSensitive(root, "telegram");
    s.bot_token = GetStr(telegram, "bot_token", s.bot_token);
    s.allowed_chat_id = GetInt(telegram, "allowed_chat_id", s.allowed_chat_id);
    cJSON* hosts = cJSON_GetObjectItemCaseSensitive(root, "hosts");
    cJSON* pixeldrain = hosts ? cJSON_GetObjectItemCaseSensitive(hosts, "pixeldrain") : nullptr;
    s.pixeldrain_api_key = GetStr(pixeldrain, "api_key", s.pixeldrain_api_key);
    cJSON* download = cJSON_GetObjectItemCaseSensitive(root, "download");
    s.max_concurrent = (int)GetInt(download, "max_concurrent", s.max_concurrent);
    s.split = (int)GetInt(download, "split", s.split);
    s.download_limit_bps =
        ClampDownloadLimitBps(GetInt(download, "max_download_limit_bps", 0));
    s.download_dir = GetStr(download, "dir", s.download_dir);
    // Storage target: explicit field wins; older configs without it
    // migrate from the legacy free-form "dir" (a /mnt/usbN path keeps
    // its disk, anything else becomes internal). download_dir is
    // always re-resolved from the chosen target.
    const std::string storedTarget = GetStr(download, "storage_target", "");
    if (!storedTarget.empty()) {
        s.storage_target = paths::IsValidStorageTarget(storedTarget) ? storedTarget : "internal";
    } else {
        s.storage_target = paths::StorageTargetFromLegacyDir(s.download_dir);
    }
    s.download_dir = paths::DownloadsDirForTarget(s.storage_target);
    s.auto_install = GetBool(download, "auto_install", s.auto_install);
    s.delete_pkg_after_install =
        GetBool(download, "delete_pkg_after_install", s.delete_pkg_after_install);
    s.background_install = GetBool(download, "background_install", s.background_install);
    cJSON* update = cJSON_GetObjectItemCaseSensitive(root, "update");
    s.update_check_on_start =
        GetBool(update, "check_on_start", s.update_check_on_start);
    cJSON* ui = cJSON_GetObjectItemCaseSensitive(root, "ui");
    const std::string lang = GetStr(ui, "language", s.language);
    s.language = (lang == "id") ? "id" : "en";
    cJSON* debug = cJSON_GetObjectItemCaseSensitive(root, "debug");
    s.debug_url = GetStr(debug, "debug_url", s.debug_url);
    if (s.max_concurrent < 1) s.max_concurrent = 1;
    if (s.split < 1) s.split = 1;
    // A non-http(s) debug_url (e.g. garbage saved from a mis-aimed IME
    // session) falls back to the hardcoded default.
    bool debugOk = s.debug_url.rfind("http://", 0) == 0 || s.debug_url.rfind("https://", 0) == 0;
    if (!debugOk) s.debug_url = kDefaultDebugUrl;
    cJSON_Delete(root);
    GetLogger().Info("config loaded: %s", configPath.c_str());
    return s;
}

}  // namespace litch::app
