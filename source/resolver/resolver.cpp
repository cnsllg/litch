#include "resolver/resolver.h"

#include "resolver/mediafire.h"
#include "resolver/mediafire_parse.h"
#include "resolver/mocha.h"
#include "resolver/pixeldrain.h"
#include "resolver/vikingfile.h"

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

}  // namespace

Result Resolve(const std::string& url, download::HttpFetcher& fetcher,
               const std::string& pixeldrainApiKey) {
    std::string clean = url;
    std::string password;
    // Convention: <url>::<password> (MediaFire, Phase 6). The password is
    // forwarded intact to the host resolver and never logged (managers
    // log util::RedactUrlPassword forms of URLs).
    size_t sep = clean.find("::");
    if (sep != std::string::npos) {
        password = clean.substr(sep + 2);
        clean = clean.substr(0, sep);
    }

    const std::string host = HostOf(clean);
    if (host.find("pixeldrain") != std::string::npos) {
        return ResolvePixeldrain(clean, pixeldrainApiKey, fetcher, host);
    }
    if (host.find("mediafire") != std::string::npos) {
        if (MediaFireIsFolderUrl(clean)) {
            return ResolveMediaFireFolder(clean, password, fetcher, host);
        }
        return ResolveMediaFire(clean, password, fetcher, host);
    }
    if (host.find("mocha.my") != std::string::npos) {
        return ResolveMocha(clean, password, fetcher, host);
    }
    if (host.find("vikingfile") != std::string::npos ||
        host.find("vik1ngfile") != std::string::npos) {
        return ResolveVikingfile(clean, fetcher, host);
    }
    return ResolveDirect(clean, fetcher, host);
}

}  // namespace litch::resolver
