#include "download/http_fetcher.h"

#include <chrono>
#include <mutex>
#include <sys/socket.h>
#include <thread>

#include <curl/curl.h>

#include "app/logger.h"
#include "platform/util_fs.h"

namespace litch::download {
namespace {

std::atomic<bool> g_httpShutdown{false};
std::atomic<int> g_cleanupActive{0};

const char* kUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36";

struct BodySink {
    std::string* body;
    size_t cap;
    bool discard;
};

struct DiscardSink {
    std::atomic<uint64_t>* counter;
    const std::atomic<bool>* stopFlag;
    std::chrono::steady_clock::time_point deadline;
};

// Mirror aria2's default socket receive buffer (4 MiB): curl's
// default receive buffer is far smaller and makes per-connection
// throughput window/RTT-limited in a way real downloads are not.
// One-shot marker so a crash inside the sockopt callback (first
// connection setup) is distinguishable in app.log from later stages.
void LogSockOptOnce() {
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true, std::memory_order_relaxed)) {
        app::GetLogger().Info("curl: stream sockopt callback reached");
    }
}

int DiscardSockOpt(void*, curl_socket_t fd, curlsocktype purpose) {
    LogSockOptOnce();
    if (purpose == CURLSOCKTYPE_IPCXN) {
        int sz = 4 << 20;
        setsockopt((int)fd, SOL_SOCKET, SO_RCVBUF, (const char*)&sz, sizeof(sz));
    }
    return CURLE_OK;
}

size_t DiscardCb(void*, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<DiscardSink*>(userdata);
    if (sink->stopFlag && sink->stopFlag->load(std::memory_order_relaxed)) return 0;
    if (std::chrono::steady_clock::now() >= sink->deadline) return 0;
    sink->counter->fetch_add((uint64_t)(size * nmemb), std::memory_order_relaxed);
    return size * nmemb;
}

size_t WriteCb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    BodySink* sink = static_cast<BodySink*>(userdata);
    size_t total = size * nmemb;
    if (sink->discard) return total;
    if (sink->body->size() + total > sink->cap) return 0;  // CURLE_WRITE_ERROR
    sink->body->append(static_cast<char*>(ptr), total);
    return total;
}

struct HeaderSink {
    std::string filename;
    long long length = -1;
    long long rangeTotal = -1;
    std::string contentType;
};

bool StartsWithCI(const std::string& s, const char* prefix) {
    size_t n = strlen(prefix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        char a = s[i], b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

std::string ParseDispositionFilename(const std::string& v) {
    size_t pos = v.find("filename=");
    if (pos == std::string::npos) return "";
    pos += 9;
    while (pos < v.size() && v[pos] == ' ') ++pos;
    if (pos < v.size() && v[pos] == '"') {
        size_t end = v.find('"', pos + 1);
        if (end == std::string::npos) return "";
        return v.substr(pos + 1, end - pos - 1);
    }
    size_t end = v.find(';', pos);
    std::string name = v.substr(pos, end == std::string::npos ? end : end - pos);
    while (!name.empty() && name.back() == ' ') name.pop_back();
    return name;
}

size_t HeaderCb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    HeaderSink* hs = static_cast<HeaderSink*>(userdata);
    std::string line(static_cast<char*>(ptr), size * nmemb);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
    if (StartsWithCI(line, "content-disposition:")) {
        hs->filename = ParseDispositionFilename(line);
    } else if (StartsWithCI(line, "content-length:")) {
        hs->length = strtoll(line.c_str() + 15, nullptr, 10);
    } else if (StartsWithCI(line, "content-range:")) {
        const char* slash = strrchr(line.c_str(), '/');
        if (slash) hs->rangeTotal = strtoll(slash + 1, nullptr, 10);
    } else if (StartsWithCI(line, "content-type:")) {
        std::string ct = line.substr(14);
        size_t b = ct.find_first_not_of(" \t");
        hs->contentType = b == std::string::npos ? "" : ct.substr(b);
    }
    return size * nmemb;
}

std::string TranslateError(CURLcode code, long httpCode) {
    switch (code) {
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_RESOLVE_PROXY:
            return "DNS failed: hostname could not be resolved";
        case CURLE_COULDNT_CONNECT:
            return "Failed to connect to the server";
        case CURLE_OPERATION_TIMEDOUT:
            return "Timeout: the server did not respond in time";
        case CURLE_SSL_CONNECT_ERROR:
            return "TLS handshake failed";
        case CURLE_PEER_FAILED_VERIFICATION:
            return "TLS certificate verification failed (check the PS4 date/time)";
        case CURLE_GOT_NOTHING:
            return "The server closed the connection without responding";
        case CURLE_SEND_ERROR:
        case CURLE_RECV_ERROR:
            return "Connection dropped during transfer";
        case CURLE_TOO_MANY_REDIRECTS:
            return "Too many redirects from the server";
        case CURLE_WRITE_ERROR:
            return "Server response too large";
        case CURLE_URL_MALFORMAT:
            return "Invalid URL";
        case CURLE_OK:
            break;
        default:
            break;
    }
    if (httpCode == 401 || httpCode == 403) return "The server refused access (HTTP " +
                                                  std::to_string(httpCode) + ")";
    if (httpCode == 400) {
        return "The server rejected the request (HTTP 400): the link may be incomplete or "
               "expired";
    }
    if (httpCode == 404) return "File not found on the server (HTTP 404)";
    if (httpCode == 429) return "Server rate limit (HTTP 429), try again later";
    if (httpCode >= 500) return "Server error (HTTP " + std::to_string(httpCode) + ")";
    if (httpCode >= 400) return "HTTP error " + std::to_string(httpCode);
    return std::string("Error HTTP: ") + curl_easy_strerror(code);
}

int DebugCb(CURL*, curl_infotype type, char* data, size_t size, void*) {
    // Resolver-only verbose transfer (not aria2 downloads): shows where it
    // hangs (DNS/connect/TLS/headers) in app.log. Only TEXT (0) and
    // HEADER_IN (1) are logged: the outgoing headers would print signed
    // URL query strings (credentials), and there is no binary TLS data here.
    if (type == CURLINFO_TEXT || type == CURLINFO_HEADER_IN) {
        app::GetLogger().Info("curl[%d] %.*s", (int)type, (int)size, data);
    }
    return 0;
}

// Spawn (or deliberately skip at shutdown) the cleanup of a finished
// easy handle. Never reuse the handle.
void ScheduleCleanup(CURL* c) {
    if (g_httpShutdown.load(std::memory_order_relaxed)) {
        app::GetLogger().Info("curl: cleanup skipped at shutdown");
        return;
    }
    g_cleanupActive.fetch_add(1, std::memory_order_relaxed);
    std::thread([c]() {
        curl_easy_cleanup(c);
        g_cleanupActive.fetch_sub(1, std::memory_order_relaxed);
    }).detach();
    app::GetLogger().Info("curl: cleanup detached");
}

void EnsureGlobalInit() {
    static std::once_flag once;
    std::call_once(once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

enum class Method { Get, PostForm, PostJson, Head, RangeGet };

FetchResult Perform(void* share, const std::string& caCertPath, const std::string& url,
                    Method method, const std::string& postBody,
                    const std::vector<std::string>& headers, int timeoutSec,
                    size_t maxBodyBytes, bool verbose = true) {
    EnsureGlobalInit();
    FetchResult out;
    CURL* c = curl_easy_init();
    if (!c) {
        out.error = "HTTP initialization failed";
        return out;
    }
    BodySink sink{&out.body, maxBodyBytes, method == Method::Head || method == Method::RangeGet};
    HeaderSink hsink;
    char errbuf[CURL_ERROR_SIZE] = {0};

    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, (long)timeoutSec);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, timeoutSec < 15L ? (long)timeoutSec : 15L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!caCertPath.empty()) curl_easy_setopt(c, CURLOPT_CAINFO, caCertPath.c_str());
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, errbuf);
    if (verbose) {
        curl_easy_setopt(c, CURLOPT_VERBOSE, 1L);
        curl_easy_setopt(c, CURLOPT_DEBUGFUNCTION, DebugCb);
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, WriteCb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, HeaderCb);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &hsink);
    curl_easy_setopt(c, CURLOPT_COOKIEFILE, "");
    if (share) curl_easy_setopt(c, CURLOPT_SHARE, static_cast<CURLSH*>(share));

    struct curl_slist* hlist = nullptr;
    for (const auto& h : headers) hlist = curl_slist_append(hlist, h.c_str());
    if (method == Method::PostForm) {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, postBody.c_str());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)postBody.size());
    } else if (method == Method::PostJson) {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, postBody.c_str());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)postBody.size());
        hlist = curl_slist_append(hlist, "Content-Type: application/json");
    } else if (method == Method::Head) {
        curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    } else if (method == Method::RangeGet) {
        hlist = curl_slist_append(hlist, "Range: bytes=0-0");
    }
    if (hlist) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hlist);

    // Logged URL is password-redacted (bot tokens are additionally masked
    // by the logger's secret redaction).
    app::GetLogger().Info("curl: perform start %s",
                          util::StripUrlQuery(util::RedactUrlPassword(url)).c_str());
    CURLcode rc = curl_easy_perform(c);
    app::GetLogger().Info("curl: perform done rc=%d", (int)rc);
    long http = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &http);
    char* eff = nullptr;
    curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff);
    out.httpCode = http;
    out.finalUrl = eff ? eff : url;
    out.headerFilename = hsink.filename;
    out.headerLength = hsink.length;
    out.rangeTotal = hsink.rangeTotal;
    out.contentType = hsink.contentType;
    bool httpOk = (http >= 200 && http < 300) || http == 206;
    out.ok = (rc == CURLE_OK && httpOk);
    if (!out.ok) {
        out.error = TranslateError(rc, http);
    }
    if (hlist) curl_slist_free_all(hlist);
    // curl_easy_cleanup proved able to hang on PS4 (SSL shutdown of cached
    // connections waiting on peers): ScheduleCleanup detaches it on a thread
    // so a finished perform does not block the resolve (and skips it at
    // shutdown). The handle is let go, never reused.
    ScheduleCleanup(c);
    return out;
}

}  // namespace

HttpFetcher::HttpFetcher(const std::string& caCertPath) : caCertPath_(caCertPath) {
    EnsureGlobalInit();
    share_ = curl_share_init();
    if (share_) curl_share_setopt(share_, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE);
}

HttpFetcher::~HttpFetcher() {
    // The share handle is intentionally not cleaned up: detached easy-handle
    // cleanups on other threads may still reference it (cookie lock).
    // Small leak per resolve session, gone when the process exits.
}

FetchResult HttpFetcher::Get(const std::string& url, const std::vector<std::string>& headers,
                             int timeoutSec, size_t maxBodyBytes) {
    return Perform(share_, caCertPath_, url, Method::Get, "", headers, timeoutSec, maxBodyBytes);
}

FetchResult HttpFetcher::PostForm(const std::string& url, const std::string& formBody,
                                  const std::vector<std::string>& headers, int timeoutSec) {
    return Perform(share_, caCertPath_, url, Method::PostForm, formBody, headers, timeoutSec,
                   8u << 20);
}

FetchResult HttpFetcher::PostJson(const std::string& url, const std::string& jsonBody,
                                  int timeoutSec) {
    // No curl verbose: API clients (Telegram long-poll) call this every
    // few seconds and would flood app.log with header lines.
    return Perform(share_, caCertPath_, url, Method::PostJson, jsonBody, {}, timeoutSec,
                   8u << 20, false);
}

FetchResult HttpFetcher::PostFile(const std::string& url, const std::string& fileField,
                                  const std::string& filePath,
                                  const std::string& fileContentType,
                                  const std::vector<std::pair<std::string, std::string>>& fields,
                                  int timeoutSec) {
    EnsureGlobalInit();
    FetchResult out;
    CURL* c = curl_easy_init();
    if (!c) {
        out.error = "HTTP initialization failed";
        return out;
    }
    BodySink sink{&out.body, 8u << 20, false};
    HeaderSink hsink;
    char errbuf[CURL_ERROR_SIZE] = {0};

    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, (long)timeoutSec);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!caCertPath_.empty()) curl_easy_setopt(c, CURLOPT_CAINFO, caCertPath_.c_str());
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, WriteCb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, HeaderCb);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &hsink);

    // The multipart body is built by hand instead of curl_mime: this
    // libcurl build produced a request the Telegram edge rejected with
    // an empty HTTP 400, while the identical form works from a PC
    // client. Report files are small (bounded below), so in-memory is
    // fine and the bytes are fully deterministic.
    const size_t kMaxFileBytes = 8u << 20;
    std::string fileData;
    if (!util::ReadFile(filePath, &fileData)) {
        out.error = "cannot read the file to upload";
        curl_easy_cleanup(c);
        return out;
    }
    if (fileData.size() > kMaxFileBytes) {
        out.error = "file too large to upload";
        curl_easy_cleanup(c);
        return out;
    }
    const std::string boundary = "------------------------litchformboundary";
    std::string body;
    for (const auto& [name, value] : fields) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"" + name + "\"\r\n\r\n";
        body += value + "\r\n";
    }
    size_t slash = filePath.find_last_of('/');
    const std::string baseName = slash == std::string::npos ? filePath : filePath.substr(slash + 1);
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"" + fileField + "\"; filename=\"" +
            baseName + "\"\r\n";
    if (!fileContentType.empty()) body += "Content-Type: " + fileContentType + "\r\n";
    body += "\r\n";
    body += fileData;
    body += "\r\n--" + boundary + "--\r\n";

    struct curl_slist* hlist = nullptr;
    hlist = curl_slist_append(hlist, ("Content-Type: multipart/form-data; boundary=" + boundary).c_str());
    hlist = curl_slist_append(hlist, "Expect:");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hlist);
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size());

    app::GetLogger().Info("curl: multipart start file=%s size=%zu", filePath.c_str(),
                          fileData.size());
    CURLcode rc = curl_easy_perform(c);
    long http = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &http);
    out.httpCode = http;
    out.contentType = hsink.contentType;
    app::GetLogger().Info("curl: multipart done rc=%d http=%ld", (int)rc, http);
    bool httpOk = (http >= 200 && http < 300);
    out.ok = (rc == CURLE_OK && httpOk);
    if (!out.ok) out.error = TranslateError(rc, http);
    out.finalUrl = url;
    curl_slist_free_all(hlist);
    ScheduleCleanup(c);
    return out;
}

PreflightResult HttpFetcher::Preflight(const std::string& url,
                                       const std::vector<std::string>& headers) {
    PreflightResult out;
    FetchResult head = Perform(share_, caCertPath_, url, Method::Head, "", headers, 8, 0);
    std::string filename = head.headerFilename;
    long long size = head.rangeTotal >= 0 ? head.rangeTotal : head.headerLength;
    std::string finalUrl = head.finalUrl;
    std::string contentType = head.contentType;
    bool headUsable = head.ok && (!filename.empty() || size >= 0);
    if (!headUsable) {
        FetchResult range = Perform(share_, caCertPath_, url, Method::RangeGet, "", headers, 8, 0);
        if (range.ok) {
            if (filename.empty()) filename = range.headerFilename;
            if (range.rangeTotal >= 0) size = range.rangeTotal;
            else if (size < 0) size = range.headerLength;
            finalUrl = range.finalUrl;
            contentType = range.contentType;
            out.ok = true;
        } else {
            out.error = range.error.empty() ? head.error : range.error;
            out.finalUrl = finalUrl;
            return out;
        }
    } else {
        out.ok = true;
    }
    out.filename = filename;
    out.size = size;
    out.finalUrl = finalUrl;
    out.contentType = contentType;
    return out;
}

bool HttpFetcher::StreamDiscard(const std::string& url, int durationSec,
                                const std::atomic<bool>* stopFlag,
                                std::atomic<uint64_t>* counter, std::string* errorOut) {
    EnsureGlobalInit();
    if (!counter) {
        if (errorOut) *errorOut = "Missing byte counter";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(durationSec > 0 ? durationSec : 1);
    const uint64_t countedAtStart = counter->load(std::memory_order_relaxed);
    std::string lastError;
    int consecutiveFailures = 0;

    // Refill loop: one perform per generated payload; when a body
    // completes before the deadline, immediately request the next
    // one. Keeps the connection count busy for the whole duration
    // regardless of the endpoint's per-request size cap, and rides
    // out transient transport failures with a bounded retry streak.
    while (std::chrono::steady_clock::now() < deadline &&
           !(stopFlag && stopFlag->load(std::memory_order_relaxed))) {
        CURL* c = curl_easy_init();
        if (!c) {
            lastError = "HTTP initialization failed";
            break;
        }
        DiscardSink sink{counter, stopFlag, deadline};
        char errbuf[CURL_ERROR_SIZE] = {0};
        const long remaining = (long)std::chrono::duration_cast<std::chrono::seconds>(
                                   deadline - std::chrono::steady_clock::now())
                                   .count() +
                               6;
        curl_easy_setopt(c, CURLOPT_URL, url.c_str());
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
        curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c, CURLOPT_TIMEOUT, remaining);
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(c, CURLOPT_USERAGENT, kUserAgent);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
        if (!caCertPath_.empty()) curl_easy_setopt(c, CURLOPT_CAINFO, caCertPath_.c_str());
        curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(c, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
        curl_easy_setopt(c, CURLOPT_SOCKOPTFUNCTION, DiscardSockOpt);
        curl_easy_setopt(c, CURLOPT_ERRORBUFFER, errbuf);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, DiscardCb);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);

        const uint64_t beforeIter = counter->load(std::memory_order_relaxed);
        app::GetLogger().Info("curl: stream iter start remaining=%lds", remaining);
        CURLcode rc = curl_easy_perform(c);
        app::GetLogger().Info("curl: stream iter done rc=%d", (int)rc);
        long http = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &http);
        const uint64_t delta = counter->load(std::memory_order_relaxed) - beforeIter;
        ScheduleCleanup(c);

        if (http >= 400) {
            // Error bodies are not throughput: uncount this round.
            if (delta > 0) counter->fetch_sub(delta, std::memory_order_relaxed);
            lastError = TranslateError(rc, http);
            if (++consecutiveFailures >= 5) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            continue;
        }
        if (rc == CURLE_OK) {
            consecutiveFailures = 0;
            lastError.clear();
            continue;  // body completed; refill until the deadline
        }
        if (std::chrono::steady_clock::now() >= deadline ||
            (stopFlag && stopFlag->load(std::memory_order_relaxed))) {
            break;  // aborted by DiscardCb at the deadline / stop request
        }
        lastError = TranslateError(rc, http);
        if (++consecutiveFailures >= 5) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }

    const bool anyBytes = counter->load(std::memory_order_relaxed) > countedAtStart;
    app::GetLogger().Info("curl: stream done counted=%llu any=%d error=%s",
                          (unsigned long long)(counter->load(std::memory_order_relaxed) -
                                               countedAtStart),
                          anyBytes ? 1 : 0, lastError.c_str());
    if (!anyBytes && errorOut) {
        *errorOut = lastError.empty() ? "No data received" : lastError;
    }
    return anyBytes;
}

void SetHttpShutdown(bool shutdown) {
    g_httpShutdown.store(shutdown, std::memory_order_relaxed);
}

int WaitForHttpCleanup(int maxMillis) {
    int waited = 0;
    while (g_cleanupActive.load(std::memory_order_relaxed) > 0 && waited < maxMillis) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        waited += 50;
    }
    return g_cleanupActive.load(std::memory_order_relaxed);
}

}  // namespace litch::download
