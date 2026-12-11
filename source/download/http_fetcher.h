#pragma once

#include <string>
#include <vector>

// Klien HTTP bersama untuk resolver (plan §5.3): GET/POST form/HEAD,
// cookie jar per instance (sesi resolver), redirect, UA browser modern,
// timeout wajar, error diterjemahkan ke pesan manusiawi (Bahasa Indonesia).
namespace litch::download {

struct FetchResult {
    bool ok = false;
    long httpCode = 0;
    std::string body;
    std::string finalUrl;
    std::string error;  // pesan untuk user bila !ok
    std::string headerFilename;
    long long headerLength = -1;
    long long rangeTotal = -1;
    std::string contentType;
};

struct PreflightResult {
    bool ok = false;
    std::string filename;
    long long size = -1;
    std::string finalUrl;
    std::string contentType;
    std::string error;
};

class HttpFetcher {
public:
    explicit HttpFetcher(const std::string& caCertPath);
    ~HttpFetcher();

    HttpFetcher(const HttpFetcher&) = delete;
    HttpFetcher& operator=(const HttpFetcher&) = delete;

    FetchResult Get(const std::string& url, const std::vector<std::string>& headers = {},
                    int timeoutSec = 30, size_t maxBodyBytes = 8u << 20);
    FetchResult PostForm(const std::string& url, const std::string& formBody,
                         const std::vector<std::string>& headers = {}, int timeoutSec = 30);
    // HEAD dulu; bila server menolak (405/501/error), fallback GET Range 0-0.
    PreflightResult Preflight(const std::string& url,
                              const std::vector<std::string>& headers = {});

private:
    std::string caCertPath_;
    void* share_ = nullptr;  // CURLSH* (tanpa include curl di header)
};

}  // namespace litch::download
