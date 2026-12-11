#include "resolver/resolver.h"

namespace litch::resolver {
namespace {

std::string HostOf(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 3);
    size_t slash = rest.find_first_of("/?#");
    std::string host = slash == std::string::npos ? rest : rest.substr(0, slash);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    size_t colon = host.rfind(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    for (char& c : host) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return host;
}

Result MakeError(const std::string& host, const std::string& message) {
    Result r;
    r.kind = Kind::Error;
    r.host = host;
    r.message = message;
    return r;
}

}  // namespace

Result Resolve(const std::string& rawUrl, download::HttpFetcher& fetcher) {
    std::string url = rawUrl;
    // Konvensi MLTB: url::password — Phase 3 abaikan password (Phase 6 MediaFire).
    size_t sep = url.find("::");
    if (sep != std::string::npos) url = url.substr(0, sep);

    const std::string host = HostOf(url);
    if (host.find("pixeldrain") != std::string::npos ||
        host.find("mediafire") != std::string::npos ||
        host.find("vikingfile") != std::string::npos) {
        return MakeError(host, "Host " + host +
                                   " is supported from Phase 6. Phase 3 only "
                                   "accepts direct .pkg links");
    }
    return ResolveDirect(url, fetcher, host);
}

}  // namespace litch::resolver
