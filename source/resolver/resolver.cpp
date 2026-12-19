#include "resolver/resolver.h"

#include "resolver/mediafire.h"
#include "resolver/mediafire_parse.h"
#include "resolver/rootz.h"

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

// Dispatcher policy (owner decision, Dec 2026): direct links first.
// Only MediaFire keeps a dedicated handler because its page scraping
// was verified live to produce direct links automatically. Every other
// URL goes through the generic direct resolver, which accepts anything
// that already serves the file (GitHub releases, signed CDN links such
// as fetchio.cc, browser-copied download links). Page links for hosts
// without a handler fail with the generic "Not a .pkg file" guidance;
// add a dedicated handler only when a host is proven to yield direct
// links automatically (plan section 7.4). Removed handlers (Pixeldrain,
// Vikingfile, Mocha) remain in git history if ever needed again.
Result Resolve(const std::string& url, download::HttpFetcher& fetcher) {
    std::string clean = url;
    std::string password;
    // Convention: <url>::<password> (MediaFire). The password is
    // forwarded intact to the host resolver and never logged (managers
    // log util::RedactUrlPassword forms of URLs).
    size_t sep = clean.find("::");
    if (sep != std::string::npos) {
        password = clean.substr(sep + 2);
        clean = clean.substr(0, sep);
    }

    const std::string host = HostOf(clean);
    if (host.find("rootz.so") != std::string::npos) {
        return ResolveRootz(clean, fetcher, host);
    }
    if (host.find("mediafire") != std::string::npos) {
        if (MediaFireIsFolderUrl(clean)) {
            return ResolveMediaFireFolder(clean, password, fetcher, host);
        }
        return ResolveMediaFire(clean, password, fetcher, host);
    }
    return ResolveDirect(clean, fetcher, host);
}

}  // namespace litch::resolver
