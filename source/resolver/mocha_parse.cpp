#include "resolver/mocha_parse.h"

#include <string.h>

#include <cJSON.h>

namespace litch::resolver {
namespace {

std::string JsonString(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsString(item) && item->valuestring) ? item->valuestring : "";
}

bool JsonBool(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return item && cJSON_IsBool(item) && cJSON_IsTrue(item);
}

long long JsonNumber(const cJSON* obj, const char* key, long long fallback) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsNumber(item)) ? (long long)item->valuedouble : fallback;
}

}  // namespace

bool MochaExtractToken(const std::string& url, std::string* tokenOut) {
    const char* markers[] = {"/share/", "/shares/"};
    for (const char* marker : markers) {
        size_t pos = url.find(marker);
        if (pos == std::string::npos) continue;
        std::string rest = url.substr(pos + strlen(marker));
        size_t cut = rest.find_first_of("/?#");
        std::string token = cut == std::string::npos ? rest : rest.substr(0, cut);
        while (!token.empty() && token.back() == '/') token.pop_back();
        if (token.empty()) continue;
        // Tokens are URL-safe ids (letters, digits, '-' and '_').
        bool valid = true;
        for (char c : token) {
            bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '_';
            if (!ok) valid = false;
        }
        if (!valid) continue;
        if (tokenOut) *tokenOut = token;
        return true;
    }
    return false;
}

bool MochaParseShareJson(const std::string& json, MochaShareInfo* infoOut,
                         std::string* errorOut) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        if (errorOut) *errorOut = "Unexpected Mocha response";
        return false;
    }
    const cJSON* share = cJSON_GetObjectItemCaseSensitive(root, "publicShare");
    if (!share || !cJSON_IsObject(share)) {
        share = cJSON_GetObjectItemCaseSensitive(root, "share");
    }
    if (!share || !cJSON_IsObject(share)) {
        if (errorOut) {
            *errorOut = JsonString(root, "error");
            if (errorOut->empty()) *errorOut = "Mocha share not found";
        }
        cJSON_Delete(root);
        return false;
    }
    MochaShareInfo info;
    info.originalName = JsonString(share, "originalName");
    info.fileSize = JsonNumber(share, "fileSize", -1);
    info.mimeType = JsonString(share, "mimeType");
    info.status = JsonString(share, "status");
    info.passwordProtected = JsonBool(share, "passwordProtected");
    info.dmcaLocked = JsonBool(share, "dmcaLocked");
    const cJSON* active = cJSON_GetObjectItemCaseSensitive(share, "isActive");
    info.isActive = active && cJSON_IsBool(active) ? cJSON_IsTrue(active) : true;
    if (infoOut) *infoOut = info;
    cJSON_Delete(root);
    return true;
}

bool MochaParseDownloadJson(const std::string& json, std::string* urlOut,
                            std::string* errorOut) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        if (errorOut) *errorOut = "Unexpected Mocha download response";
        return false;
    }
    std::string url = JsonString(root, "url");
    if (url.empty()) {
        if (errorOut) {
            *errorOut = JsonString(root, "error");
            if (errorOut->empty()) *errorOut = "Mocha download link unavailable";
        }
        cJSON_Delete(root);
        return false;
    }
    if (urlOut) *urlOut = url;
    cJSON_Delete(root);
    return true;
}

}  // namespace litch::resolver
