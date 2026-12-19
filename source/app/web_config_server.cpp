#include "app/web_config_server.h"

#if defined(__PS4__)

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <cstring>
#include <map>
#include <random>

#include "app/i18n.h"
#include "app/logger.h"
#include "download/http_fetcher.h"
#include "storage/paths.h"
#include "telegram/telegram_client.h"

namespace litch::app {
namespace {

std::string HtmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

std::string UrlDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+' ) {
            out += ' ';
        } else if (s[i] == '%' && i + 2 < s.size()) {
            out += (char)(HexValue(s[i + 1]) * 16 + HexValue(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

std::string LocalIpv4() {
    // UDP connect trick: no traffic is sent, getsockname reveals the
    // address of the route the LAN would use.
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd >= 0) {
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(80);
        inet_pton(AF_INET, "223.5.5.5", &dst.sin_addr);
        if (connect(fd, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) == 0) {
            sockaddr_in local{};
            socklen_t len = sizeof(local);
            if (getsockname(fd, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
                char buf[64] = {};
                inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf));
                close(fd);
                if (std::string(buf) != "0.0.0.0") return buf;
            }
        }
        close(fd);
    }
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) == 0 && list) {
        std::string found;
        for (ifaddrs* it = list; it; it = it->ifa_next) {
            if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
            char buf[64] = {};
            inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(it->ifa_addr)->sin_addr, buf,
                      sizeof(buf));
            std::string ip = buf;
            if (ip != "127.0.0.1" && ip != "0.0.0.0") {
                found = ip;
                break;
            }
        }
        freeifaddrs(list);
        if (!found.empty()) return found;
    }
    return "127.0.0.1";
}

std::string GenerateConfigToken() {
    static const char* kAlphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    uint32_t seed = (uint32_t)time(nullptr) * 2654435761u ^ 0x85EBCA6Bu;
    try {
        std::random_device rd;
        seed ^= rd() ^ (rd() << 16);
    } catch (...) {
        // Fall back to the time-based seed.
    }
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> dist(0, 61);
    std::string token;
    for (int i = 0; i < 10; ++i) token += kAlphabet[dist(rng)];
    return token;
}

bool ParseBoundedInt(const std::string& text, int minValue, int maxValue, int* out) {
    std::string t = Trim(text);
    if (t.empty()) return false;
    for (char c : t) {
        if (c < '0' || c > '9') return false;
    }
    long value = strtol(t.c_str(), nullptr, 10);
    if (value < minValue || value > maxValue) return false;
    *out = (int)value;
    return true;
}

}  // namespace

WebConfigServer::~WebConfigServer() { Stop(); }

bool WebConfigServer::Start(int preferredPort, const std::string& caCertPath) {
    if (running_.load()) return false;
    caCertPath_ = caCertPath;
    configToken_ = GenerateConfigToken();
    localIp_ = LocalIpv4();

    for (int port = preferredPort; port < preferredPort + 5; ++port) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) continue;
        int reuse = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons((uint16_t)port);
        if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
            listen(fd, 4) != 0) {
            close(fd);
            continue;
        }
        listenFd_ = fd;
        port_ = port;
        break;
    }
    if (listenFd_ < 0) {
        app::GetLogger().Warn("web: no free port found from %d", preferredPort);
        return false;
    }
    stop_.store(false);
    running_.store(true);
    thread_ = std::thread([this]() { AcceptLoop(); });
    // The URL path carries the config token: log the address without it.
    app::GetLogger().Info("web: listening on %s:%d (config token shown on TV screen)",
                          localIp_.c_str(), port_);
    return true;
}

void WebConfigServer::Stop() {
    stop_.store(true);
    if (thread_.joinable()) thread_.join();
    if (listenFd_ >= 0) {
        close(listenFd_);
        listenFd_ = -1;
    }
    running_.store(false);
}

std::string WebConfigServer::UrlText() const {
    if (!running_.load() || port_ == 0) return "";
    return "http://" + localIp_ + ":" + std::to_string(port_) + "/c/" + configToken_;
}

std::string WebConfigServer::ConfigToken() const { return configToken_; }

void WebConfigServer::SetSnapshot(WebConfigSnapshot snapshot) {
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_ = std::move(snapshot);
}

std::optional<Settings> WebConfigServer::TakePendingSettings() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::optional<Settings> pending = pending_;
    pending_.reset();
    return pending;
}

void WebConfigServer::AcceptLoop() {
    while (!stop_.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenFd_, &readSet);
        timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 500000;
        int ready = select(listenFd_ + 1, &readSet, nullptr, nullptr, &timeout);
        if (ready <= 0) continue;
        int fd = accept(listenFd_, nullptr, nullptr);
        if (fd < 0) continue;
        HandleConnection(fd);
        close(fd);
    }
}

bool WebConfigServer::SendAll(int fd, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t n = send(fd, data.data() + sent, data.size() - sent, 0);
        if (n <= 0) return false;
        sent += (size_t)n;
    }
    return true;
}

void WebConfigServer::SendResponse(int fd, int statusCode, const std::string& statusText,
                                   const std::string& contentType, const std::string& body) {
    std::string header = "HTTP/1.1 " + std::to_string(statusCode) + " " + statusText +
                         "\r\nContent-Type: " + contentType +
                         "\r\nContent-Length: " + std::to_string(body.size()) +
                         "\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n";
    SendAll(fd, header);
    SendAll(fd, body);
}

std::string WebConfigServer::RenderMessagePage(const std::string& title,
                                               const std::string& bodyHtml) {
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>" +
           HtmlEscape(title) +
           "</title><style>body{background:#14181d;color:#e8edf2;font-family:sans-serif;"
           "margin:24px;line-height:1.5}a{color:#7dd3fc}</style></head><body><h2>" +
           HtmlEscape(title) + "</h2>" + bodyHtml + "</body></html>";
}

std::string WebConfigServer::RenderFormPage(const std::string& banner, bool bannerOk,
                                            const Settings* draft) {
    WebConfigSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap = snapshot_;
    }
    const Settings s = draft ? *draft : snap.settings;
    std::string html = "<!DOCTYPE html><html lang=\"" +
                       std::string(LanguageCode(GetLanguage())) +
                       "\"><head><meta charset=\"utf-8\">"
                       "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
                       "<title>" + HtmlEscape(T("Litch configuration")) + "</title><style>"
                       "body{background:#14181d;color:#e8edf2;font-family:sans-serif;margin:24px;line-height:1.5}"
                       "label{display:block;margin-top:16px;font-weight:bold}"
                       "input[type=text],input[type=password],input[type=number],select{width:100%;padding:10px;"
                       "margin-top:6px;background:#1e242c;color:#e8edf2;border:1px solid #3a4450;border-radius:6px}"
                       "button{background:#2563eb;color:#fff;border:0;padding:12px 22px;border-radius:6px;"
                       "margin-top:20px;font-size:16px}"
                       ".banner{padding:10px 14px;border-radius:6px;margin:16px 0}"
                       ".ok{background:#14532d}.err{background:#7f1d1d}"
                       ".info{background:#1e242c;padding:12px 14px;border-radius:6px;margin-top:20px;font-size:14px}"
                       "a{color:#7dd3fc}</style></head><body><h2>" +
                       HtmlEscape(T("Litch configuration")) + "</h2>";
    if (!banner.empty()) {
        html += "<div class=\"banner " + std::string(bannerOk ? "ok" : "err") + "\">" +
                HtmlEscape(banner) + "</div>";
    }
    html += std::string("<p>") + HtmlEscape(T("Telegram status")) + ": <b>" +
            HtmlEscape(snap.telegramStatus) + "</b>";
    if (!snap.pairCodeText.empty()) {
        html += std::string("<br>") + HtmlEscape(T("Pairing code (also on TV)")) + ": <b>" +
                HtmlEscape(snap.pairCodeText) + "</b>";
    }
    if (!snap.testStatus.empty()) {
        html += std::string("<br>") + HtmlEscape(T("Bot test")) + ": <b>" +
                HtmlEscape(snap.testStatus) + "</b>";
    }
    html += "</p>";
    html += "<form method=\"post\" action=\"/c/" + configToken_ + "/save\">";
    html += std::string("<label>") +
            HtmlEscape(TF("Bot token (currently %s)", MaskSecret(s.bot_token).c_str())) +
            "<input type=\"password\" name=\"bot_token\" autocomplete=\"new-password\" "
            "placeholder=\"" + HtmlEscape(T("Leave blank to keep the current token")) +
            "\"></label>";
    html += std::string("<label>") + HtmlEscape(T("Max concurrent downloads")) +
            "<input type=\"number\" name=\"max_concurrent\" min=\"1\" "
            "max=\"10\" value=\"" + std::to_string(s.max_concurrent) + "\"></label>";
    html += std::string("<label>") + HtmlEscape(T("Connections per file (split)")) +
            "<input type=\"number\" name=\"split\" min=\"1\" "
            "max=\"16\" value=\"" + std::to_string(s.split) + "\"></label>";
    html += "<label><input type=\"checkbox\" name=\"auto_install\"" +
            std::string(s.auto_install ? " checked" : "") + "> " +
            HtmlEscape(T("Install automatically after download")) + "</label>";
    html += "<label><input type=\"checkbox\" name=\"delete_pkg_after_install\"" +
            std::string(s.delete_pkg_after_install ? " checked" : "") + "> " +
            HtmlEscape(T("Delete the .pkg file after successful install")) + "</label>";
    html += "<label><input type=\"checkbox\" name=\"update_check_on_start\"" +
            std::string(s.update_check_on_start ? " checked" : "") + "> " +
            HtmlEscape(T("Check for Litch updates on start")) + "</label>";
    html += "<label><input type=\"checkbox\" name=\"background_install\"" +
            std::string(s.background_install ? " checked" : "") + "> " +
            HtmlEscape(T("Background install via the system service (keeps downloading after "
                         "Litch closes)")) + "</label>";
    {
        // Disk picker only: disks currently mounted (plus the current
        // choice when its disk is not connected right now).
        std::vector<std::string> targets = snap.storageTargets;
        bool hasCurrent = false;
        for (const auto& t : targets) hasCurrent = hasCurrent || t == s.storage_target;
        html += std::string("<label>") + HtmlEscape(T("Download storage")) +
                "<select name=\"storage_target\">";
        auto addOption = [&](const std::string& t, bool connected) {
            std::string label = t == "internal" ? T("Internal") : paths::StorageLabel(t);
            if (!connected) label = TF("%s (not connected)", label.c_str());
            html += "<option value=\"" + HtmlEscape(t) + "\"" +
                    std::string(t == s.storage_target ? " selected" : "") + ">" +
                    HtmlEscape(label) + "</option>";
        };
        addOption("internal", true);
        for (const auto& t : targets) {
            if (t != "internal") addOption(t, true);
        }
        if (!hasCurrent && s.storage_target != "internal") {
            addOption(s.storage_target, false);
        }
        html += "</select></label>";
    }
    html += std::string("<label>") + HtmlEscape(T("Debug URL")) +
            "<input type=\"text\" name=\"debug_url\" value=\"" + HtmlEscape(s.debug_url) +
            "\"></label>";
    html += std::string("<button type=\"submit\">") + HtmlEscape(T("Save settings")) +
            "</button></form>";
    html += std::string("<p><a href=\"/c/") + configToken_ + "/test\">" +
            HtmlEscape(T("Test bot connection")) + "</a></p>";
    html += std::string("<div class=\"info\">") +
            T("New bot: in Telegram open @BotFather, send /newbot, follow the steps, then "
              "paste the token here.") +
            "<br>" +
            T("Pairing: send any message to your bot, read the 6-digit code on the TV, then "
              "reply /pair &lt;code&gt;.") +
            "</div>";
    html += "</body></html>";
    return html;
}

std::string WebConfigServer::RunBotTest(const std::string& token) {
    if (token.empty()) return T("No bot token configured yet.");
    download::HttpFetcher fetcher(caCertPath_);
    telegram::TelegramClient client(fetcher, token);
    std::string username;
    telegram::ApiResult raw;
    // "OK" stays untranslated: the caller detects success by it.
    if (client.GetMe(&username, &raw)) return "@" + username + " OK";
    if (!raw.description.empty()) return TF("Bot test failed: %s", raw.description.c_str());
    return TF("Bot test failed (HTTP %ld)", raw.httpCode);
}

void WebConfigServer::HandleConnection(int fd) {
    timeval recvTimeout{};
    recvTimeout.tv_sec = 5;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &recvTimeout, sizeof(recvTimeout));

    std::string request;
    char chunk[4096];
    size_t headerEnd = std::string::npos;
    while (request.size() < 65536) {
        ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) break;
        request.append(chunk, (size_t)n);
        headerEnd = request.find("\r\n\r\n");
        if (headerEnd != std::string::npos) break;
    }
    if (headerEnd == std::string::npos) {
        SendResponse(fd, 400, "Bad Request", "text/plain",
                     "Bad request: incomplete HTTP header (or larger than 64 KB). Reload the "
                     "page from the PS4 screen URL and try again.");
        return;
    }
    std::string headerBlock = request.substr(0, headerEnd);
    std::string body = request.substr(headerEnd + 4);

    // Request line + Content-Length (case-insensitive header scan).
    std::string lowerHeader = headerBlock;
    for (char& c : lowerHeader) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    size_t lineEnd = headerBlock.find("\r\n");
    std::string requestLine = headerBlock.substr(0, lineEnd);
    std::string method;
    std::string path;
    {
        size_t sp1 = requestLine.find(' ');
        size_t sp2 = sp1 == std::string::npos ? std::string::npos : requestLine.find(' ', sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos) {
            SendResponse(fd, 400, "Bad Request", "text/plain",
                         "Bad request line (malformed HTTP request).");
            return;
        }
        method = requestLine.substr(0, sp1);
        path = requestLine.substr(sp1 + 1, sp2 - sp1 - 1);
    }
    long contentLength = 0;
    {
        size_t pos = lowerHeader.find("content-length:");
        if (pos != std::string::npos) {
            contentLength = strtol(lowerHeader.c_str() + pos + 15, nullptr, 10);
            if (contentLength < 0) contentLength = 0;
            if (contentLength > 65536) contentLength = 65536;
        }
    }
    while ((long)body.size() < contentLength) {
        ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) break;
        body.append(chunk, (size_t)n);
    }
    body.resize((size_t)contentLength);

    std::string pathNoQuery = path;
    size_t qPos = pathNoQuery.find('?');
    if (qPos != std::string::npos) pathNoQuery = pathNoQuery.substr(0, qPos);

    // Request log with the config token masked out (never log /c/<token>).
    {
        std::string sanitized = pathNoQuery;
        if (sanitized.rfind("/c/", 0) == 0) {
            size_t next = sanitized.find('/', 3);
            sanitized = "/c/***" + (next == std::string::npos ? std::string()
                                                                : sanitized.substr(next));
        }
        app::GetLogger().Info("web: %s %s", method.c_str(), sanitized.c_str());
    }

    const std::string route = "/c/" + configToken_;
    if (pathNoQuery == "/") {
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8",
                     RenderMessagePage(
                         T("Litch web configuration"),
                         std::string("<p>") +
                             T("Open the web address shown on the PS4 Settings screen "
                               "(QR code) to configure Litch from this phone.") +
                             "</p>"));
        return;
    }
    if (pathNoQuery != route && pathNoQuery.rfind(route + "/", 0) != 0) {
        SendResponse(fd, 404, "Not Found", "text/html; charset=utf-8",
                     RenderMessagePage(T("Not found"),
                                       std::string("<p>") + T("Unknown address.") + "</p>"));
        return;
    }
    const std::string rest = pathNoQuery.substr(route.size());

    if (method == "GET" && (rest.empty() || rest == "/")) {
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8", RenderFormPage("", true));
        return;
    }
    if (method == "GET" && rest == "/test") {
        std::string token;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            token = snapshot_.settings.bot_token;
        }
        std::string result = RunBotTest(token);
        const bool ok = result.find(" OK") != std::string::npos;
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8", RenderFormPage(result, ok));
        return;
    }
    if (method == "POST" && rest == "/save") {
        // Parse application/x-www-form-urlencoded body.
        std::map<std::string, std::string> form;
        size_t start = 0;
        while (start <= body.size()) {
            size_t amp = body.find('&', start);
            std::string pair = body.substr(start, amp == std::string::npos ? std::string::npos
                                                                            : amp - start);
            size_t eq = pair.find('=');
            if (eq != std::string::npos) {
                form[UrlDecode(pair.substr(0, eq))] = UrlDecode(pair.substr(eq + 1));
            }
            if (amp == std::string::npos) break;
            start = amp + 1;
        }

        Settings next;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            next = snapshot_.settings;
        }
        std::string error;
        auto field = [&](const char* name) -> std::string {
            auto it = form.find(name);
            return it == form.end() ? std::string() : it->second;
        };
        auto hasField = [&](const char* name) { return form.find(name) != form.end(); };

        if (hasField("bot_token")) {
            std::string token = Trim(field("bot_token"));
            if (!token.empty()) {
                // Recover the token from pasted BotFather text / invisible
                // characters before validating the shape.
                if (!IsValidBotTokenFormat(token)) token = NormalizeBotToken(token);
                if (!IsValidBotTokenFormat(token)) {
                    error = "No valid bot token found in the entered text (expected "
                            "<bot id>:<35 characters> from BotFather). Nothing was saved.";
                } else {
                    next.bot_token = token;
                }
            }
        }
        int intValue = 0;
        if (error.empty() && hasField("max_concurrent") &&
            !ParseBoundedInt(field("max_concurrent"), 1, 10, &intValue)) {
            error = "Max concurrent must be a number between 1 and 10. Nothing was saved.";
        }
        if (error.empty() && hasField("max_concurrent")) next.max_concurrent = intValue;
        if (error.empty() && hasField("split") &&
            !ParseBoundedInt(field("split"), 1, 16, &intValue)) {
            error = "Split must be a number between 1 and 16. Nothing was saved.";
        }
        if (error.empty() && hasField("split")) next.split = intValue;
        if (error.empty()) {
            next.auto_install = hasField("auto_install");
            next.delete_pkg_after_install = hasField("delete_pkg_after_install");
            next.update_check_on_start = hasField("update_check_on_start");
            next.background_install = hasField("background_install");
            if (hasField("storage_target")) {
                const std::string t = Trim(field("storage_target"));
                if (!paths::IsValidStorageTarget(t)) {
                    error = "Invalid download storage selection. Nothing was saved.";
                } else {
                    next.storage_target = t;
                    next.download_dir = paths::DownloadsDirForTarget(t);
                }
            }
            if (hasField("debug_url")) {
                std::string dbg = Trim(field("debug_url"));
                if (!dbg.empty() && dbg.rfind("http://", 0) != 0 &&
                    dbg.rfind("https://", 0) != 0) {
                    error = "Debug URL must start with http:// or https://. Nothing was saved.";
                } else if (!dbg.empty()) {
                    next.debug_url = dbg;
                }
            }
        }
        if (!error.empty()) {
            app::GetLogger().Warn("web: settings save rejected: %s", error.c_str());
            SendResponse(fd, 400, "Bad Request", "text/html; charset=utf-8",
                         RenderFormPage(T(error.c_str()), false, &next));
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pending_ = next;
        }
        app::GetLogger().Info("web: settings submitted from web UI (pending apply)");
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8",
                     RenderMessagePage(
                         T("Saved"),
                         std::string("<p>") +
                             T("Settings saved and are being applied on the PS4 now. If the "
                               "bot token changed, Telegram reconnects automatically.") +
                             "</p><p><a href=\"/c/" + configToken_ + "/\">" +
                             T("Back to the form") + "</a></p>"));
        return;
    }

    SendResponse(fd, 404, "Not Found", "text/html; charset=utf-8",
                 RenderMessagePage(T("Not found"),
                                   std::string("<p>") + T("Unknown address.") + "</p>"));
}

}  // namespace litch::app

#else  // !defined(__PS4__)

namespace litch::app {
bool WebConfigServer::Start(int, const std::string&) { return false; }
void WebConfigServer::Stop() {}
std::string WebConfigServer::UrlText() const { return ""; }
std::string WebConfigServer::ConfigToken() const { return ""; }
void WebConfigServer::SetSnapshot(WebConfigSnapshot) {}
std::optional<Settings> WebConfigServer::TakePendingSettings() { return std::nullopt; }
}  // namespace litch::app

#endif
