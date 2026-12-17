#include "app/updater_parse.h"

#include <cJSON.h>

#include <vector>

namespace litch::app {
namespace {

std::vector<long long> VersionParts(const std::string& v) {
    std::vector<long long> parts;
    long long cur = 0;
    bool any = false;
    for (char c : v) {
        if (c >= '0' && c <= '9') {
            cur = cur * 10 + (c - '0');
            any = true;
        } else if (c == '.') {
            parts.push_back(any ? cur : 0);
            cur = 0;
            any = false;
        } else {
            return {};  // non-numeric: treated as 0.0.0 by the caller
        }
    }
    parts.push_back(any ? cur : 0);
    return parts;
}

}  // namespace

std::string NormalizeVersion(const std::string& tag) {
    std::string v = tag;
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v = v.substr(1);
    if (v.empty()) return "";
    for (char c : v) {
        if (!((c >= '0' && c <= '9') || c == '.')) return "";
    }
    if (v.front() == '.' || v.back() == '.' || v.find("..") != std::string::npos) return "";
    return v;
}

int CompareVersions(const std::string& a, const std::string& b) {
    std::vector<long long> pa = VersionParts(NormalizeVersion(a));
    std::vector<long long> pb = VersionParts(NormalizeVersion(b));
    if (pa.empty()) pa = {0};
    if (pb.empty()) pb = {0};
    const size_t n = pa.size() > pb.size() ? pa.size() : pb.size();
    for (size_t i = 0; i < n; ++i) {
        const long long x = i < pa.size() ? pa[i] : 0;
        const long long y = i < pb.size() ? pb[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

bool ParseLatestReleaseJson(const std::string& json, ReleaseInfo* out, std::string* errorOut) {
    auto fail = [errorOut](const std::string& msg) {
        if (errorOut) *errorOut = msg;
        return false;
    };
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root) return fail("release manifest is not valid JSON");
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return fail("release manifest is not a JSON object");
    }

    ReleaseInfo info;
    cJSON* tag = cJSON_GetObjectItemCaseSensitive(root, "tag_name");
    if (!cJSON_IsString(tag) || !tag->valuestring) {
        cJSON_Delete(root);
        return fail("release manifest has no tag_name");
    }
    info.tag = tag->valuestring;
    info.version = NormalizeVersion(info.tag);
    if (info.version.empty()) {
        cJSON_Delete(root);
        return fail("release tag is not a numeric version: " + info.tag);
    }

    const std::string preferred = "Litch-" + info.tag + ".pkg";
    cJSON* assets = cJSON_GetObjectItemCaseSensitive(root, "assets");
    cJSON* item = nullptr;
    cJSON* pkg = nullptr;
    cJSON* pkgPreferred = nullptr;
    cJSON_ArrayForEach(item, assets) {
        cJSON* name = cJSON_GetObjectItemCaseSensitive(item, "name");
        if (!cJSON_IsString(name) || !name->valuestring) continue;
        const std::string n = name->valuestring;
        const bool isPkg = n.size() > 4 && n.compare(n.size() - 4, 4, ".pkg") == 0;
        if (isPkg && n == preferred) {
            pkgPreferred = item;
        } else if (isPkg && !pkg) {
            pkg = item;
        }
        const bool isSha = n.size() > 7 && n.compare(n.size() - 7, 7, ".sha256") == 0;
        if (isSha && info.sha256Name.empty()) {
            cJSON* url = cJSON_GetObjectItemCaseSensitive(item, "browser_download_url");
            cJSON* aname = cJSON_GetObjectItemCaseSensitive(item, "name");
            if (cJSON_IsString(url) && url->valuestring) {
                info.sha256Url = url->valuestring;
                info.sha256Name = aname->valuestring;
            }
        }
    }
    cJSON* chosen = pkgPreferred ? pkgPreferred : pkg;
    cJSON* url = chosen ? cJSON_GetObjectItemCaseSensitive(chosen, "browser_download_url") : nullptr;
    cJSON* name = chosen ? cJSON_GetObjectItemCaseSensitive(chosen, "name") : nullptr;
    cJSON* size = chosen ? cJSON_GetObjectItemCaseSensitive(chosen, "size") : nullptr;
    if (!chosen || !cJSON_IsString(url) || !url->valuestring || !cJSON_IsString(name) ||
        !name->valuestring) {
        cJSON_Delete(root);
        return fail("release manifest has no .pkg asset");
    }
    info.pkgUrl = url->valuestring;
    info.pkgName = name->valuestring;
    if (cJSON_IsNumber(size)) info.pkgSize = (long long)size->valuedouble;
    cJSON_Delete(root);
    if (out) *out = info;
    return true;
}

}  // namespace litch::app
