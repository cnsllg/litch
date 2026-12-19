#include <string>

#include "platform/util_fs.h"
#include "resolver/resolver.h"

namespace litch::resolver {
namespace {

bool EndsWithPkg(const std::string& name) {
    if (name.size() < 4) return false;
    std::string tail = name.substr(name.size() - 4);
    for (char& c : tail) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return tail == ".pkg";
}

std::string UrlBasename(const std::string& url) {
    std::string u = url;
    size_t cut = u.find_first_of("?#");
    if (cut != std::string::npos) u = u.substr(0, cut);
    size_t slash = u.find_last_of('/');
    return slash == std::string::npos ? u : u.substr(slash + 1);
}

Result MakeError(const std::string& host, const std::string& message) {
    Result r;
    r.kind = Kind::Error;
    r.host = host;
    r.message = message;
    return r;
}

}  // namespace

Result ResolveDirect(const std::string& url, download::HttpFetcher& fetcher,
                     const std::string& host, const std::vector<std::string>& headers) {
    if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) {
        return MakeError(host, "URL must start with http:// or https://");
    }
    {
        // Bare host ("https://host/"): servers answer 403/404 for it, which
        // hides the real problem - the link is incomplete.
        const size_t scheme = url.find("://");
        const size_t slash = url.find('/', scheme + 3);
        if (slash == std::string::npos || slash + 1 >= url.size() || url[slash + 1] == '?') {
            return MakeError(host, "This is only a host address - send the full file link.");
        }
    }
    download::PreflightResult pre = fetcher.Preflight(url, headers);
    if (!pre.ok) {
        return MakeError(host, "Failed to inspect link: " + pre.error);
    }
    std::string name = util::SanitizeFilename(pre.filename);
    if (pre.filename.empty()) {
        name = util::SanitizeFilename(UrlBasename(url));
    }
    bool isPkg = EndsWithPkg(name);
    bool isOctet = pre.contentType.find("octet-stream") != std::string::npos;
    if (!isPkg && !isOctet) {
        return MakeError(host, "Not a .pkg file (" + name + "). Send a direct .pkg link.");
    }
    Result r;
    r.kind = Kind::Direct;
    r.host = host;
    r.url = pre.finalUrl.empty() ? url : pre.finalUrl;
    r.filename = name;
    r.size = pre.size;
    r.headers = headers;
    return r;
}

}  // namespace litch::resolver
