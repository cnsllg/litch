#pragma once

#include <string>
#include <vector>

#include "download/http_fetcher.h"

// Kontrak resolver (plan §7.1): satu hasil bertipe untuk semua host.
namespace litch::resolver {

enum class Kind { Direct, Folder, NeedsBrowser, Error };

struct Result {
    Kind kind = Kind::Error;
    // Direct
    std::string url;
    std::string filename;
    long long size = -1;
    // Folder (Fase 6)
    std::vector<Result> items;
    // Umum
    std::vector<std::string> headers;  // header aria2 per job (mis. Referer)
    int maxConnections = 0;            // 0 = pakai split dari config
    std::string host;
    std::string message;  // pesan untuk user (NeedsBrowser/Error)
};

// Dispatcher per domain (pola MLTB). Fase 3: hanya direct link generik;
// host khusus menyusul di Fase 6 dengan pesan yang jelas.
Result Resolve(const std::string& url, download::HttpFetcher& fetcher);

// Resolver direct link generik (direct_link.cpp).
Result ResolveDirect(const std::string& url, download::HttpFetcher& fetcher,
                     const std::string& host);

}  // namespace litch::resolver
