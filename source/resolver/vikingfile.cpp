#include "resolver/vikingfile.h"

#include "platform/util_fs.h"
#include "resolver/vikingfile_parse.h"

namespace litch::resolver {
namespace {

const std::vector<std::string> kReferer = {"Referer: https://vikingfile.com/"};

const char* kNeedsBrowserMessage =
    "Open the link in a browser, click Download, copy the direct link from the "
    "browser's Downloads tab, then send that direct link to the bot.";

std::string UrlBasename(const std::string& url) {
    std::string u = url;
    size_t cut = u.find_first_of("?#");
    if (cut != std::string::npos) u = u.substr(0, cut);
    size_t slash = u.find_last_of('/');
    return slash == std::string::npos ? u : u.substr(slash + 1);
}

// Preflight a candidate direct link under the Vikingfile policy
// (single connection, Referer header; plan section 7.3).
bool DirectFromLink(const std::string& directUrl, download::HttpFetcher& fetcher,
                    const std::string& host, Result* out) {
    download::PreflightResult pre = fetcher.Preflight(directUrl, kReferer);
    if (!pre.ok) return false;
    out->kind = Kind::Direct;
    out->host = host;
    out->url = pre.finalUrl.empty() ? directUrl : pre.finalUrl;
    out->sourceUrl = directUrl;
    std::string name = pre.filename.empty() ? UrlBasename(directUrl) : pre.filename;
    out->filename = util::SanitizeFilename(name);
    out->size = pre.size;
    out->headers = kReferer;
    out->maxConnections = 1;  // single-use token: avoid multi-stream (7.3)
    return true;
}

}  // namespace

Result ResolveVikingfile(const std::string& url, download::HttpFetcher& fetcher,
                         const std::string& host) {
    // Already a direct download link (copied from the browser): use it
    // under the single-connection policy.
    if (url.find("/download/") != std::string::npos) {
        Result r;
        if (DirectFromLink(url, fetcher, host, &r)) return r;
    }

    download::FetchResult fr = fetcher.Get(url, kReferer, 30);
    if (fr.ok) {
        std::string direct;
        if (VikingExtractDirectLink(fr.body, &direct)) {
            Result r;
            if (DirectFromLink(direct, fetcher, host, &r)) {
                r.sourceUrl = url;  // re-resolve from the page on expiry
                return r;
            }
        }
    }

    Result r;
    r.kind = Kind::NeedsBrowser;
    r.host = host;
    r.message = kNeedsBrowserMessage;
    return r;
}

}  // namespace litch::resolver
