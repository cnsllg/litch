#include "resolver/mediafire_parse.h"

#include <string.h>

#include <cJSON.h>

#include "platform/util_fs.h"

namespace litch::resolver {
namespace {

std::string LowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return out;
}

// Extract a quoted attribute value from one tag segment (given in its
// original case; the attribute name search is case-insensitive).
bool TagAttr(const std::string& tag, const std::string& lowerTag, const char* name,
             std::string* valueOut) {
    std::string needle = std::string(name) + "=";
    size_t pos = lowerTag.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < tag.size() && (tag[pos] == ' ' || tag[pos] == '\t')) ++pos;
    if (pos >= tag.size() || (tag[pos] != '"' && tag[pos] != '\'')) return false;
    char quote = tag[pos++];
    size_t end = tag.find(quote, pos);
    if (end == std::string::npos) return false;
    *valueOut = tag.substr(pos, end - pos);
    return true;
}

std::string UnescapeAmp(const std::string& s) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (s.compare(i, 5, "&amp;") == 0) {
            out += '&';
            i += 5;
        } else {
            out += s[i++];
        }
    }
    return out;
}

bool StartsWith(const std::string& s, const char* prefix) {
    size_t n = strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

std::string JsonString(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsString(item) && item->valuestring) ? item->valuestring : "";
}

long long JsonNumberOrString(const cJSON* obj, const char* key, long long fallback) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (item && cJSON_IsNumber(item)) return (long long)item->valuedouble;
    if (item && cJSON_IsString(item) && item->valuestring) {
        return strtoll(item->valuestring, nullptr, 10);
    }
    return fallback;
}

// API envelope: {"response":{"result":"success"|"error","errortext":...}}
// Returns the response object (borrowed) or nullptr; fills errorOut on
// API-level errors.
const cJSON* ApiResponse(const cJSON* root, std::string* errorOut) {
    const cJSON* response = cJSON_GetObjectItemCaseSensitive(root, "response");
    if (!response || !cJSON_IsObject(response)) {
        if (errorOut) *errorOut = "Unexpected MediaFire API response";
        return nullptr;
    }
    std::string result = JsonString(response, "result");
    if (result != "success") {
        if (errorOut) {
            *errorOut = JsonString(response, "errortext");
            if (errorOut->empty()) *errorOut = "MediaFire API error";
        }
        return nullptr;
    }
    return response;
}

}  // namespace

bool MediaFireExtractDirectLink(const std::string& html, std::string* out) {
    // Candidate buckets in priority order (plan section 7.2C).
    std::string scrambled;
    std::string byId;
    std::string byLabel;
    std::string byCdn;

    size_t pos = 0;
    while (pos < html.size()) {
        size_t lt = html.find('<', pos);
        if (lt == std::string::npos) break;
        size_t gt = html.find('>', lt);
        if (gt == std::string::npos) break;
        std::string tag = html.substr(lt, gt - lt + 1);
        std::string lowerTag = LowerAscii(tag);
        pos = gt + 1;
        if (lowerTag.rfind("<a", 0) != 0) continue;

        std::string href;
        bool hasHref = TagAttr(tag, lowerTag, "href", &href);
        std::string scrambledRaw;
        if (scrambled.empty() && TagAttr(tag, lowerTag, "data-scrambled-url", &scrambledRaw)) {
            std::string decoded = util::Base64Decode(UnescapeAmp(scrambledRaw));
            if (StartsWith(decoded, "http://") || StartsWith(decoded, "https://") ||
                StartsWith(decoded, "//")) {
                scrambled = decoded;
            }
        }
        if (!hasHref) continue;
        href = UnescapeAmp(href);

        std::string id;
        if (byId.empty() && TagAttr(tag, lowerTag, "id", &id) && id == "downloadButton") {
            byId = href;
        }
        std::string label;
        if (byLabel.empty() && TagAttr(tag, lowerTag, "aria-label", &label) &&
            label == "Download file") {
            byLabel = href;
        }
        if (byCdn.empty() &&
            (href.find(".mediafire.com/") != std::string::npos ||
             StartsWith(href, "//download"))) {
            // Catches download<N>.mediafire.com hrefs anywhere on the page.
            if (StartsWith(href, "http://") || StartsWith(href, "https://") ||
                StartsWith(href, "//")) {
                byCdn = href;
            }
        }
    }

    std::string chosen = !scrambled.empty() ? scrambled
                           : !byId.empty()  ? byId
                           : !byLabel.empty() ? byLabel
                                              : byCdn;
    if (chosen.empty()) return false;
    if (StartsWith(chosen, "//")) chosen = "https:" + chosen;
    if (!StartsWith(chosen, "http://") && !StartsWith(chosen, "https://")) return false;
    if (out) *out = chosen;
    return true;
}

bool MediaFirePageNeedsPassword(const std::string& html) {
    std::string lower = LowerAscii(html);
    return lower.find("downloadp") != std::string::npos;
}

bool MediaFireIsDirectCdnUrl(const std::string& url) {
    size_t scheme = url.find("://");
    if (scheme == std::string::npos) return false;
    std::string rest = LowerAscii(url.substr(scheme + 3));
    return StartsWith(rest, "download") && rest.find(".mediafire.com/") != std::string::npos;
}

bool MediaFireIsFolderUrl(const std::string& url) {
    return url.find("/folder/") != std::string::npos;
}

std::string MediaFireExtractFolderKey(const std::string& url) {
    size_t p = url.find("/folder/");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 8);
    size_t cut = rest.find_first_of("/?#");
    if (cut != std::string::npos) rest = rest.substr(0, cut);
    return rest;
}

bool MediaFireParseFolderInfo(const std::string& json, std::string* titleOut,
                              std::string* errorOut) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        if (errorOut) *errorOut = "Unexpected MediaFire API response";
        return false;
    }
    const cJSON* response = ApiResponse(root, errorOut);
    if (!response) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON* folder = cJSON_GetObjectItemCaseSensitive(response, "folder");
    if (titleOut) *titleOut = folder ? JsonString(folder, "name") : "";
    cJSON_Delete(root);
    return true;
}

bool MediaFireParseFolderContent(const std::string& json,
                                 std::vector<MediaFireFolderFile>* filesOut,
                                 std::vector<MediaFireFolderEntry>* foldersOut,
                                 int* chunkNumberOut, int* chunkCountOut,
                                 std::string* errorOut) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        if (errorOut) *errorOut = "Unexpected MediaFire API response";
        return false;
    }
    const cJSON* response = ApiResponse(root, errorOut);
    if (!response) {
        cJSON_Delete(root);
        return false;
    }
    if (chunkNumberOut) {
        const cJSON* n = cJSON_GetObjectItemCaseSensitive(response, "chunk_number");
        *chunkNumberOut = (n && cJSON_IsNumber(n)) ? (int)n->valuedouble : 1;
    }
    if (chunkCountOut) {
        const cJSON* n = cJSON_GetObjectItemCaseSensitive(response, "chunk_count");
        *chunkCountOut = (n && cJSON_IsNumber(n)) ? (int)n->valuedouble : 1;
    }
    const cJSON* contents = cJSON_GetObjectItemCaseSensitive(response, "folder_contents");
    if (filesOut) {
        filesOut->clear();
        const cJSON* files = contents ? cJSON_GetObjectItemCaseSensitive(contents, "files") : nullptr;
        if (files && cJSON_IsArray(files)) {
            const cJSON* item = nullptr;
            cJSON_ArrayForEach(item, files) {
                if (!cJSON_IsObject(item)) continue;
                MediaFireFolderFile file;
                file.quickkey = JsonString(item, "quickkey");
                file.filename = JsonString(item, "filename");
                file.size = JsonNumberOrString(item, "size", -1);
                if (!file.quickkey.empty()) filesOut->push_back(file);
            }
        }
    }
    if (foldersOut) {
        foldersOut->clear();
        const cJSON* folders =
            contents ? cJSON_GetObjectItemCaseSensitive(contents, "folders") : nullptr;
        if (folders && cJSON_IsArray(folders)) {
            const cJSON* item = nullptr;
            cJSON_ArrayForEach(item, folders) {
                if (!cJSON_IsObject(item)) continue;
                MediaFireFolderEntry entry;
                entry.key = JsonString(item, "folderkey");
                if (entry.key.empty()) entry.key = JsonString(item, "key");
                entry.name = JsonString(item, "name");
                if (!entry.key.empty()) foldersOut->push_back(entry);
            }
        }
    }
    cJSON_Delete(root);
    return true;
}

}  // namespace litch::resolver
