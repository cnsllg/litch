#include "resolver/rootz.h"

#include <string>
#include <vector>

#include "app/logger.h"
#include "platform/util_fs.h"

namespace litch::resolver {
namespace {

// The site only serves browser-like clients on some paths; mirror the UA
// the preflight uses on the aria2 request too.
const char* kBrowserUa =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36";

}  // namespace

Result ResolveRootz(const std::string& url, download::HttpFetcher& fetcher,
                    const std::string& host) {
    std::string id;
    if (!RootzShortId(url, &id)) {
        return ResolveDirect(url, fetcher, host);
    }
    const std::string proxy = "https://www.rootz.so/api/files/proxy-download/" + id;
    const std::vector<std::string> headers = {"Referer: https://www.rootz.so/"};
    download::PreflightResult pre = fetcher.Preflight(proxy, headers);
    if (!pre.ok) {
        Result r;
        r.kind = Kind::Error;
        r.host = host;
        r.message = "Failed to inspect link: " + pre.error;
        app::GetLogger().Warn("rootz: preflight failed: %s", pre.error.c_str());
        return r;
    }
    Result r;
    r.kind = Kind::Direct;
    r.host = host;
    // Keep the proxy URL (not the signed redirect target): the site signs
    // a fresh R2 URL on every request, so the link never goes stale.
    r.url = proxy;
    r.filename = util::SanitizeFilename(pre.filename);
    if (r.filename.empty() || r.filename == "download") {
        r.filename = util::SanitizeFilename(id);
    }
    r.size = pre.size;
    r.headers = {"User-Agent: " + std::string(kBrowserUa),
                 "Referer: https://www.rootz.so/"};
    app::GetLogger().Info("rootz: %s -> %s (%lld bytes)", id.c_str(), r.filename.c_str(),
                          (long long)r.size);
    return r;
}

}  // namespace litch::resolver
