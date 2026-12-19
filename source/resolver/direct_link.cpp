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

namespace {

// eeur1.akirabox.com -> akirabox.com (drop subdomain labels when there
// are at least three). Used for the Referer retry below.
std::string ParentDomain(const std::string& host) {
    std::vector<std::string> labels;
    size_t start = 0;
    while (start <= host.size()) {
        size_t dot = host.find('.', start);
        labels.push_back(host.substr(start, dot == std::string::npos ? std::string::npos
                                                                    : dot - start));
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    if (labels.size() < 3) return host;
    std::string out;
    for (size_t i = 1; i < labels.size(); ++i) {
        if (!out.empty()) out += '.';
        out += labels[i];
    }
    return out;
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
    std::vector<std::string> effectiveHeaders = headers;
    download::PreflightResult pre = fetcher.Preflight(url, effectiveHeaders);
    if (!pre.ok && !host.empty()) {
        // Some hosts (file mirrors behind a browser-UA check) answer 403
        // "bad-referer" unless a Referer from their own site is sent.
        // Retry once with the parent domain as Referer.
        std::vector<std::string> retryHeaders = effectiveHeaders;
        retryHeaders.push_back("Referer: https://" + ParentDomain(host) + "/");
        download::PreflightResult retry = fetcher.Preflight(url, retryHeaders);
        if (retry.ok) {
            pre = retry;
            effectiveHeaders = retryHeaders;
        }
    }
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
    r.headers = effectiveHeaders;  // includes the Referer when the retry succeeded
    return r;
}

}  // namespace litch::resolver
