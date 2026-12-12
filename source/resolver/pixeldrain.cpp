#include "resolver/pixeldrain.h"

#include "platform/util_fs.h"
#include "resolver/pixeldrain_parse.h"

namespace litch::resolver {
namespace {

Result MakeError(const std::string& host, const std::string& message) {
    Result r;
    r.kind = Kind::Error;
    r.host = host;
    r.message = message;
    return r;
}

// Pixeldrain auth (official API docs): API key as the HTTP Basic
// password with an empty username: Authorization: Basic base64(":<key>").
std::vector<std::string> AuthHeaders(const std::string& apiKey) {
    if (apiKey.empty()) return {};
    return {"Authorization: Basic " + util::Base64Encode(":" + apiKey)};
}

std::string HostOfUrl(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 3);
    size_t slash = rest.find('/');
    return slash == std::string::npos ? rest : rest.substr(0, slash);
}

std::string ErrorMessage(const std::string& value, const std::string& message, long httpCode,
                         bool hasKey) {
    if (value == "ip_rate_limit_reached" || httpCode == 429) {
        std::string out = "Pixeldrain rate limit reached. Try again later";
        if (!hasKey) out += " or add your Pixeldrain API key in config.json";
        return out + ".";
    }
    if (value == "authentication_failed") {
        return "Pixeldrain API key is invalid or expired. Check pixeldrain_api_key in config.json.";
    }
    if (value == "not_found") {
        return "Pixeldrain file or list not found (the link may have been deleted).";
    }
    if (value.find("captcha") != std::string::npos) {
        return "Pixeldrain requires a captcha for this file. Open the link in a "
               "browser to download it once, or use an account with an API key.";
    }
    if (!message.empty()) return message;
    return "Pixeldrain error (HTTP " + std::to_string(httpCode) + ")";
}

Result ApiError(const std::string& host, download::FetchResult& fr, bool hasKey) {
    std::string value;
    std::string message;
    PixeldrainParseError(fr.body, &value, &message);
    if (fr.httpCode == 0 && fr.body.empty()) return MakeError(host, fr.error);
    return MakeError(host, ErrorMessage(value, message, fr.httpCode, hasKey));
}

}  // namespace

Result ResolvePixeldrain(const std::string& url, const std::string& apiKey,
                         download::HttpFetcher& fetcher, const std::string& host) {
    bool isList = false;
    std::string id;
    if (!PixeldrainExtractId(url, &isList, &id)) {
        if (url.find("/d/") != std::string::npos) {
            return MakeError(host, "Pixeldrain shared-directory (/d/) links are not supported yet. "
                                   "Send a file (/u/<id>) or list (/l/<id>) link instead.");
        }
        return MakeError(host, "Not a Pixeldrain file or list link.");
    }
    const std::vector<std::string> headers = AuthHeaders(apiKey);
    const bool hasKey = !apiKey.empty();

    if (isList) {
        download::FetchResult fr =
            fetcher.Get("https://pixeldrain.com/api/list/" + id, headers, 30);
        if (!fr.ok) return ApiError(host, fr, hasKey);
        std::vector<PixeldrainListEntry> files;
        std::string value;
        std::string message;
        if (!PixeldrainParseList(fr.body, nullptr, &files, &value, &message)) {
            return MakeError(host, ErrorMessage(value, message, fr.httpCode, hasKey));
        }
        if (files.empty()) return MakeError(host, "This Pixeldrain list is empty.");
        Result r;
        r.kind = Kind::Folder;
        r.host = host;
        r.headers = headers;
        for (const auto& entry : files) {
            Result item;
            item.kind = Kind::Direct;
            item.host = host;
            item.url = "https://pixeldrain.com/api/file/" + entry.id;
            item.sourceUrl = item.url;
            item.filename = util::SanitizeFilename(entry.name);
            item.size = entry.size;
            item.headers = headers;
            r.items.push_back(item);
        }
        return r;
    }

    download::FetchResult fr =
        fetcher.Get("https://pixeldrain.com/api/file/" + id + "/info", headers, 30);
    if (!fr.ok) return ApiError(host, fr, hasKey);
    PixeldrainFileInfo info;
    std::string value;
    std::string message;
    if (!PixeldrainParseFileInfo(fr.body, &info, &value, &message)) {
        return MakeError(host, ErrorMessage(value, message, fr.httpCode, hasKey));
    }
    if (!info.availability.empty()) {
        return MakeError(host, ErrorMessage(info.availability, info.availabilityMessage,
                                            fr.httpCode, hasKey));
    }
    if (info.hasCanDownload && !info.canDownload) {
        return MakeError(host, "Pixeldrain says this file cannot be downloaded "
                               "(open the link in a browser for details).");
    }

    Result r;
    r.kind = Kind::Direct;
    r.host = host;
    r.url = "https://pixeldrain.com/api/file/" + id;
    r.sourceUrl = r.url;
    r.filename = util::SanitizeFilename(info.name);
    r.size = info.size;
    r.headers = headers;

    // Resolve the CDN redirect up front. The Authorization header is only
    // kept when the final URL stays on pixeldrain.com; CDN links are
    // self-contained, so the key is never forwarded to another host.
    download::PreflightResult pre = fetcher.Preflight(r.url, headers);
    if (pre.ok) {
        if (!pre.finalUrl.empty()) r.url = pre.finalUrl;
        if (HostOfUrl(r.url) != "pixeldrain.com") r.headers.clear();
        if (info.name.empty() && !pre.filename.empty()) {
            r.filename = util::SanitizeFilename(pre.filename);
        }
        if (r.size < 0) r.size = pre.size;
    }
    return r;
}

}  // namespace litch::resolver
