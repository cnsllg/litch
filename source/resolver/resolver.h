#pragma once

#include <string>
#include <vector>

#include "download/http_fetcher.h"

// Resolver contract (plan §7.1): one typed result for every host.
namespace litch::resolver {

enum class Kind { Direct, Folder, NeedsBrowser, Error };

struct Result {
    Kind kind = Kind::Error;
    // Direct
    std::string url;          // download URL handed to aria2
    std::string filename;
    long long size = -1;
    // Per-item origin page URL for re-resolve after link expiry (folder
    // items resolve their own page/CDN link; empty = url itself).
    std::string sourceUrl;
    // Folder items only: sub-path inside the folder ("" = top level),
    // used to flatten duplicate file names into the download dir.
    std::string relativePath;
    // Folder (Phase 6)
    std::vector<Result> items;
    // Umum
    std::vector<std::string> headers;  // header aria2 per job (mis. Referer)
    int maxConnections = 0;            // 0 = use the split from config
    std::string host;
    std::string message;  // message for the user (NeedsBrowser/Error)
};

// Per-domain dispatcher (MLTB pattern): Pixeldrain / MediaFire /
// Vikingfile have dedicated resolvers (Phase 6), everything else uses
// the generic direct-link resolver. pixeldrainApiKey may be empty
// (anonymous access, rate limits apply).
Result Resolve(const std::string& url, download::HttpFetcher& fetcher,
               const std::string& pixeldrainApiKey);

// Resolver direct link generik (direct_link.cpp).
Result ResolveDirect(const std::string& url, download::HttpFetcher& fetcher,
                     const std::string& host,
                     const std::vector<std::string>& headers = {});

}  // namespace litch::resolver
