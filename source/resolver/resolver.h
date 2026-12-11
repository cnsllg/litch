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
    std::string url;
    std::string filename;
    long long size = -1;
    // Folder (Phase 6)
    std::vector<Result> items;
    // Umum
    std::vector<std::string> headers;  // header aria2 per job (mis. Referer)
    int maxConnections = 0;            // 0 = use the split from config
    std::string host;
    std::string message;  // message for the user (NeedsBrowser/Error)
};

// Per-domain dispatcher (MLTB pattern). Phase 3: generic direct links only;
// dedicated hosts follow in Phase 6 with clear messages.
Result Resolve(const std::string& url, download::HttpFetcher& fetcher);

// Resolver direct link generik (direct_link.cpp).
Result ResolveDirect(const std::string& url, download::HttpFetcher& fetcher,
                     const std::string& host);

}  // namespace litch::resolver
