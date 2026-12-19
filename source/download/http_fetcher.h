#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Shared HTTP client for resolvers (plan §5.3): GET/POST form/HEAD,
// cookie jar per instance (sesi resolver), redirect, UA browser modern,
// sensible timeouts, errors translated to human-readable messages.
namespace litch::download {

// Process-exit coordination for the detached curl-cleanup threads
// (curl_easy_cleanup can hang in SSL shutdown on PS4, so it runs on a
// detached thread). At shutdown no new cleanup threads are spawned and
// the exit path can wait briefly for the running ones.
void SetHttpShutdown(bool shutdown);
// Waits up to maxMillis for running cleanup threads; returns how many
// are still active afterwards.
int WaitForHttpCleanup(int maxMillis);

struct FetchResult {
    bool ok = false;
    long httpCode = 0;
    std::string body;
    std::string finalUrl;
    std::string error;  // message for the user when !ok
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
    // JSON body (Telegram Bot API). Body is never logged.
    FetchResult PostJson(const std::string& url, const std::string& jsonBody,
                         int timeoutSec = 30);
    // multipart/form-data POST with one file part plus text fields
    // (Telegram sendDocument). The file is streamed by libcurl, never
    // loaded whole into memory. The URL is not logged (it may embed a
    // bot token; the logger redacts registered secrets anyway).
    FetchResult PostFile(const std::string& url, const std::string& fileField,
                         const std::string& filePath, const std::string& fileContentType,
                         const std::vector<std::pair<std::string, std::string>>& fields,
                         int timeoutSec = 120);
    // HEAD first; if the server rejects it (405/501/error), fall back to GET Range 0-0.
    PreflightResult Preflight(const std::string& url,
                              const std::vector<std::string>& headers = {});

    // Streaming download that discards the body (speed tests): adds
    // every received byte to counter, refilling with a fresh request
    // whenever a body completes, until durationSec elapses or
    // stopFlag is set. HTTP error bodies are not counted. Returns
    // false only when no bytes flowed (errorOut set); runs aborted
    // by the duration/stop checks still report true with the counted
    // bytes.
    bool StreamDiscard(const std::string& url, int durationSec,
                       const std::atomic<bool>* stopFlag, std::atomic<uint64_t>* counter,
                       std::string* errorOut);

private:
    std::string caCertPath_;
    void* share_ = nullptr;  // CURLSH* (no curl include in the header)
};

}  // namespace litch::download
