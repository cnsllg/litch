#include "resolver/pixeldrain_parse.h"

#include <cJSON.h>

namespace litch::resolver {
namespace {

std::string JsonString(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (item && cJSON_IsString(item) && item->valuestring) ? item->valuestring : "";
}

long long JsonNumber(const cJSON* obj, const char* key, long long fallback) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (item && cJSON_IsNumber(item)) return (long long)item->valuedouble;
    return fallback;
}

bool EnvelopeOk(const cJSON* root) {
    const cJSON* ok = cJSON_GetObjectItemCaseSensitive(root, "success");
    return ok && cJSON_IsBool(ok) && cJSON_IsTrue(ok);
}

void FillError(const cJSON* root, std::string* valueOut, std::string* messageOut) {
    if (valueOut) *valueOut = JsonString(root, "value");
    if (messageOut) *messageOut = JsonString(root, "message");
}

}  // namespace

bool PixeldrainParseError(const std::string& json, std::string* valueOut,
                          std::string* messageOut) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON* ok = cJSON_GetObjectItemCaseSensitive(root, "success");
    if (!ok || !cJSON_IsBool(ok) || cJSON_IsTrue(ok)) {
        cJSON_Delete(root);
        return false;
    }
    FillError(root, valueOut, messageOut);
    cJSON_Delete(root);
    return true;
}

bool PixeldrainParseFileInfo(const std::string& json, PixeldrainFileInfo* infoOut,
                             std::string* errorValueOut, std::string* errorMessageOut) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    if (!EnvelopeOk(root)) {
        FillError(root, errorValueOut, errorMessageOut);
        cJSON_Delete(root);
        return false;
    }
    PixeldrainFileInfo info;
    info.id = JsonString(root, "id");
    info.name = JsonString(root, "name");
    info.size = JsonNumber(root, "size", -1);
    info.availability = JsonString(root, "availability");
    info.availabilityMessage = JsonString(root, "availability_message");
    const cJSON* canDownload = cJSON_GetObjectItemCaseSensitive(root, "can_download");
    if (canDownload && cJSON_IsBool(canDownload)) {
        info.canDownload = cJSON_IsTrue(canDownload);
        info.hasCanDownload = true;
    }
    if (infoOut) *infoOut = info;
    cJSON_Delete(root);
    return true;
}

bool PixeldrainParseList(const std::string& json, std::string* titleOut,
                         std::vector<PixeldrainListEntry>* filesOut,
                         std::string* errorValueOut, std::string* errorMessageOut) {
    cJSON* root = cJSON_Parse(json.c_str());
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    if (!EnvelopeOk(root)) {
        FillError(root, errorValueOut, errorMessageOut);
        cJSON_Delete(root);
        return false;
    }
    if (titleOut) *titleOut = JsonString(root, "title");
    if (filesOut) {
        filesOut->clear();
        const cJSON* files = cJSON_GetObjectItemCaseSensitive(root, "files");
        if (files && cJSON_IsArray(files)) {
            const cJSON* item = nullptr;
            cJSON_ArrayForEach(item, files) {
                if (!cJSON_IsObject(item)) continue;
                PixeldrainListEntry entry;
                entry.id = JsonString(item, "id");
                entry.name = JsonString(item, "name");
                entry.size = JsonNumber(item, "size", -1);
                if (!entry.id.empty()) filesOut->push_back(entry);
            }
        }
    }
    cJSON_Delete(root);
    return true;
}

bool PixeldrainExtractId(const std::string& url, bool* isListOut, std::string* idOut) {
    size_t scheme = url.find("://");
    if (scheme == std::string::npos) return false;
    std::string rest = url.substr(scheme + 3);
    size_t slash = rest.find('/');
    if (slash == std::string::npos) return false;
    std::string path = rest.substr(slash);
    size_t cut = path.find_first_of("?#");
    if (cut != std::string::npos) path = path.substr(0, cut);
    while (!path.empty() && path.back() == '/') path.pop_back();

    struct Form {
        const char* prefix;
        bool isList;
    };
    const Form forms[] = {
        {"/u/", false},        {"/api/file/", false}, {"/file/", false},
        {"/l/", true},         {"/api/list/", true},  {"/list/", true},
    };
    for (const Form& form : forms) {
        std::string prefix = form.prefix;
        if (path.rfind(prefix, 0) == 0) {
            std::string id = path.substr(prefix.size());
            // File API sub-paths like /api/file/<id>/info still yield <id>.
            size_t inner = id.find('/');
            if (inner != std::string::npos) id = id.substr(0, inner);
            if (id.empty()) return false;
            if (isListOut) *isListOut = form.isList;
            if (idOut) *idOut = id;
            return true;
        }
    }
    return false;
}

}  // namespace litch::resolver
