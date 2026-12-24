#include "app/web_config_server.h"

#if defined(__PS4__)

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>

#include "app/i18n.h"
#include "app/logger.h"
#include "app/web_parse.h"
#include "cJSON.h"
#include "storage/paths.h"
#include "ui/job_menu.h"

namespace litch::app {
namespace {

long long NowEpoch() { return (long long)time(nullptr); }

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
        if (s[i] == '+') {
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

std::map<std::string, std::string> ParseForm(const std::string& body) {
    std::map<std::string, std::string> form;
    size_t start = 0;
    while (start <= body.size()) {
        size_t amp = body.find('&', start);
        std::string pair =
            body.substr(start, amp == std::string::npos ? std::string::npos : amp - start);
        size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            form[UrlDecode(pair.substr(0, eq))] = UrlDecode(pair.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return form;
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

std::string RandomToken(size_t length) {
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
    for (size_t i = 0; i < length; ++i) token += kAlphabet[dist(rng)];
    return token;
}

std::string GenerateAccessCode() {
    uint32_t seed = (uint32_t)time(nullptr) * 2654435761u ^ 0x9E3779B9u;
    try {
        std::random_device rd;
        seed ^= rd() ^ (rd() << 16);
    } catch (...) {
        // Fall back to the time-based seed.
    }
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> dist(0, 999999);
    char buf[16];
    snprintf(buf, sizeof(buf), "%06d", dist(rng));
    return buf;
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

std::string FormatFree(long long freeBytes) {
    if (freeBytes < 0) return T("unknown");
    return WebFormatBytes(freeBytes);
}

// The phone pages mirror the TV UI palette (ui_main.cpp) exactly:
// same backgrounds, rows, accent and status colors, no decoration
// beyond what the TV screen has. Layout is mobile-first.
const char* kCss = R"CSS(
:root{--bg:#141B2A;--panel:#0E1320;--panelbg:#1A2434;--row:#1D2A3E;--sel:#26385C;
--bar:#3A4A5F;--text:#ECF2F5;--dim:#9AA6B3;--tile:#9FC6EE;--accent:#2ECC71;
--warn:#E8C83A;--bad:#E03B3B;--info:#2E86DE;--divider:#2A384C;--tabsel:#1E3A2A}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);font-family:-apple-system,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;line-height:1.45}
a{color:var(--tile)}
.bar{background:var(--panel);padding:10px 16px 0}
.bar .top{display:flex;flex-wrap:wrap;align-items:baseline;gap:4px 16px}
.word{font-size:26px;font-weight:600}
.hdrstatus{color:var(--dim);font-size:13px;margin-left:auto;text-align:right}
nav.tabs{display:flex;margin-top:6px}
nav.tabs a{flex:1;text-align:center;color:var(--dim);text-decoration:none;font-size:16px;padding:13px 4px 11px;border-bottom:4px solid transparent;min-height:48px}
nav.tabs a.on{color:var(--text);border-bottom-color:var(--accent)}
main{max-width:720px;margin:0 auto;padding:18px 16px 48px}
h1{font-size:26px;font-weight:600;margin:2px 0 4px}
h2{font-size:18px;margin:0 0 6px}
.sub{color:var(--dim);font-size:14px;margin:0 0 10px}
.panel{background:var(--panelbg);border-radius:12px;padding:16px;margin:14px 0}
label{display:block;font-size:15px;margin-top:14px}
label:first-child{margin-top:0}
input[type=text],input[type=password],input[type=number],input[type=tel],select,textarea{width:100%;min-height:48px;padding:11px 12px;margin-top:6px;background:var(--row);color:var(--text);border:1px solid var(--divider);border-radius:8px;font-size:16px;font-family:inherit}
textarea{min-height:64px}
input:focus,select:focus,textarea:focus{border-color:var(--accent);outline:none}
button,.btn{min-height:48px;padding:12px 22px;font-size:16px;background:var(--sel);color:var(--text);border:0;border-radius:8px;font-family:inherit}
button:active{background:var(--tabsel)}
button.primary{background:var(--accent);color:var(--panel);font-weight:700;width:100%}
button.wide{width:100%}
.check{display:flex;gap:12px;align-items:center;min-height:48px;margin-top:8px}
.check input[type=checkbox]{width:24px;height:24px;flex:none;accent-color:var(--accent);margin:0}
.banner{padding:12px 14px;border-radius:8px;background:var(--row);border-left:5px solid var(--accent);margin:14px 0;font-size:15px}
.banner.err{border-left-color:var(--bad)}
.banner.warnbox{border-left-color:var(--warn);color:var(--warn);font-size:14px}
.section{color:var(--dim);font-size:13px;letter-spacing:.08em;margin:26px 0 4px}
.setrow{padding:10px 0;border-top:1px solid var(--divider)}
.setrow .k{color:var(--tile)}
.setrow .v{color:var(--text);overflow-wrap:anywhere}
@media(min-width:640px){.setrow{display:grid;grid-template-columns:200px 1fr;gap:16px;align-items:center}.setrow label{margin-top:0}}
.job{background:var(--panelbg);border-radius:12px;padding:14px 16px;margin:12px 0}
.job h3{font-size:17px;margin:0 0 4px;overflow-wrap:anywhere}
.statusline{font-size:15px;margin:0}
.track{height:10px;background:var(--bar);border-radius:5px;margin:10px 0;overflow:hidden}
.fill{height:100%;border-radius:5px}
.ok{color:var(--accent)} .bad{color:var(--bad)} .warn{color:var(--warn)}
.info{color:var(--info)} .dim{color:var(--dim)}
.fill.ok{background:var(--accent)} .fill.bad{background:var(--bad)}
.fill.warn{background:var(--warn)} .fill.info{background:var(--info)} .fill.dim{background:var(--bar)}
.meta{margin-top:4px}
.meta .row{display:flex;justify-content:space-between;gap:16px;padding:8px 0;border-top:1px solid var(--divider);font-size:15px}
.meta .k{color:var(--dim);flex:none}
.meta .v{text-align:right;overflow-wrap:anywhere}
details{margin-top:6px}
summary{min-height:44px;display:flex;align-items:center;color:var(--tile);font-size:15px}
.actions{display:flex;flex-wrap:wrap;gap:8px;margin-top:10px}
.actions button{min-height:44px;padding:10px 18px}
.logline{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;font-size:13px;overflow-wrap:anywhere;padding:4px 0;border-top:1px solid var(--divider)}
.login{max-width:380px;margin:8vh auto 0}
.login input{text-align:center;font-size:28px;letter-spacing:.25em}
.logout{margin-left:auto}
.logout button{background:transparent;color:var(--dim);min-height:44px;padding:8px 6px;font-size:14px}
.hint{color:var(--dim);font-size:14px}
.errtext{color:var(--bad);overflow-wrap:anywhere}
)CSS";

// Shared AJAX form handling (dashboard + settings): forms marked
// data-ajax are submitted via fetch and the server answers JSON when
// the X-Litch-Ajax header is present, so saving never reloads the
// page. Without JS the same forms fall back to POST + redirect. The
// inline confirm() on Delete cancels via defaultPrevented, which the
// delegated listener honors. Pages may define window.litchAfterAjax
// to run after a successful submit (immediate state refresh).
const char* kAjaxJs = R"JS(<script>
function showBanner(msg,ok){var b=document.getElementById('banner');if(!b)return;if(!msg){b.hidden=true;return;}b.textContent=msg;b.className='banner'+(ok?'':' err');b.hidden=false;}
function litchAjax(form){var btn=form.querySelector('button[type=submit]');if(btn)btn.disabled=true;var ctl=window.AbortController?new AbortController():null;var tm=ctl?setTimeout(function(){ctl.abort();},15000):0;var params=new URLSearchParams();new FormData(form).forEach(function(v,k){params.append(k,v);});var opt={method:'POST',body:params,headers:{'X-Litch-Ajax':'1','Accept':'application/json'}};if(ctl)opt.signal=ctl.signal;var p=fetch(form.getAttribute('action'),opt).then(function(r){return r.json().catch(function(){return{ok:false};});}).catch(function(){return{ok:false,message:document.body.dataset.failMsg||''};});var done=function(){if(tm)clearTimeout(tm);if(btn)btn.disabled=false;};if(p.finally){return p.finally(done);}p.then(done,done);return p;}
document.addEventListener('submit',function(e){if(e.defaultPrevented)return;var f=e.target;if(!f.hasAttribute||!f.hasAttribute('data-ajax'))return;e.preventDefault();litchAjax(f).then(function(j){if(j&&j.ok){showBanner(j.message||'',true);if(f.getAttribute('action')=='/add')f.reset();if(window.litchAfterAjax)window.litchAfterAjax(f,j);}else{showBanner((j&&j.message)||document.body.dataset.failMsg||'',false);}});});
</script>)JS";

std::string SummaryLine(const WebConfigSnapshot& snap) {
    int downloading = 0, paused = 0, installed = 0;
    for (const auto& j : snap.jobs) {
        if (j.statusText == "active" || j.statusText == "waiting") ++downloading;
        else if (j.statusText == "paused") ++paused;
        else if (j.statusText == "installed") ++installed;
    }
    return TF("%d downloading | %d paused | %d installed", downloading, paused, installed);
}

std::string RateLine(const WebJobSnapshot& j) {
    const int pct = WebJobPercent(j.done, j.total);
    std::string out = pct < 0 ? "--%" : std::to_string(pct) + "%";
    if (j.statusText == "active" && j.speed > 0) out += "  |  " + WebFormatSpeed(j.speed);
    return out;
}

std::string HeaderStatusLine(const WebConfigSnapshot& snap) {
    std::string engine = snap.engineFailed ? T("Engine FAILED")
                       : snap.engineReady ? T("Engine ready")
                                          : T("Engine starting");
    return engine + "  |  " +
           (snap.telegramStatus.empty() ? std::string(T("Telegram off")) : snap.telegramStatus) +
           "  |  " + TF("%s free", FormatFree(snap.freeBytes).c_str());
}

// JSON reply for AJAX form posts: {ok, message}. The pages also work
// without JS (plain POST + redirect), so the server branches on the
// X-Litch-Ajax header instead of per-endpoint form fields.
std::string JsonResult(bool ok, const std::string& message) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", ok ? 1 : 0);
    cJSON_AddStringToObject(o, "message", message.c_str());
    char* text = cJSON_PrintUnformatted(o);
    std::string out = text ? text : "{}";
    if (text) free(text);
    cJSON_Delete(o);
    return out;
}

cJSON* JobJson(const WebJobSnapshot& j) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", j.id.c_str());
    cJSON_AddStringToObject(o, "rawStatus", j.statusText.c_str());
    cJSON_AddStringToObject(o, "status", T(WebStatusWordKey(j.statusText).c_str()));
    cJSON_AddStringToObject(o, "wordClass", WebStatusWordClass(j.statusText));
    cJSON_AddStringToObject(o, "rate", RateLine(j).c_str());
    const int pct = WebJobPercent(j.done, j.total);
    cJSON_AddNumberToObject(o, "percent", pct < 0 ? 0 : pct);
    return o;
}

}  // namespace

WebConfigServer::~WebConfigServer() { Stop(); }

bool WebConfigServer::Start(int preferredPort, const std::string& caCertPath) {
    if (running_.load()) return false;
    caCertPath_ = caCertPath;
    localIp_ = LocalIpv4();
    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        sessions_.clear();
        access_ = WebAccessState{};
        EnsureWebAccessCode(&access_, NowEpoch(), GenerateAccessCode());
    }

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
            listen(fd, 16) != 0) {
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
    // The URL carries no secret now: log the address plainly. The code
    // itself is only ever shown on the TV screen.
    app::GetLogger().Info("web: listening on %s:%d (web code shown on TV screen)",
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
    return "http://" + localIp_ + ":" + std::to_string(port_) + "/";
}

std::string WebConfigServer::WebCodeText() {
    std::lock_guard<std::mutex> lock(sessionMutex_);
    const long long now = NowEpoch();
    if (access_.code.empty() || now > access_.expiryEpoch) {
        EnsureWebAccessCode(&access_, now, GenerateAccessCode());
    }
    return WebAccessCodeText(access_, now);
}

void WebConfigServer::SetSnapshot(WebConfigSnapshot snapshot) {
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_ = std::move(snapshot);
}

WebConfigSnapshot WebConfigServer::SnapshotCopy() {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

std::optional<Settings> WebConfigServer::TakePendingSettings() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::optional<Settings> pending = pending_;
    pending_.reset();
    return pending;
}

std::vector<WebCommand> WebConfigServer::TakePendingCommands() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<WebCommand> out = pendingCommands_;
    pendingCommands_.clear();
    return out;
}

std::string WebConfigServer::SessionCookie(const std::string& headerBlock) {
    std::string lower = headerBlock;
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    size_t pos = lower.find("cookie:");
    if (pos == std::string::npos) return "";
    size_t start = pos + 7;
    size_t end = lower.find("\r\n", start);
    std::string all = (end == std::string::npos) ? headerBlock.substr(start)
                                                 : headerBlock.substr(start, end - start);
    size_t at = 0;
    while (at <= all.size()) {
        size_t semi = all.find(';', at);
        std::string part =
            Trim(all.substr(at, semi == std::string::npos ? std::string::npos : semi - at));
        const std::string name = "litch_session=";
        if (part.rfind(name, 0) == 0) return Trim(part.substr(name.size()));
        if (semi == std::string::npos) break;
        at = semi + 1;
    }
    return "";
}

bool WebConfigServer::ValidSession(const std::string& token, Session* out) {
    if (token.empty()) return false;
    std::lock_guard<std::mutex> lock(sessionMutex_);
    auto it = sessions_.find(token);
    if (it == sessions_.end()) return false;
    if (NowEpoch() > it->second.expiryEpoch) {
        sessions_.erase(it);
        return false;
    }
    if (out) *out = it->second;
    return true;
}

std::string WebConfigServer::CreateSession() {
    const std::string token = RandomToken(32);
    Session s;
    s.expiryEpoch = NowEpoch() + 24 * 3600;  // dies with the process anyway
    s.csrf = RandomToken(24);
    std::lock_guard<std::mutex> lock(sessionMutex_);
    if (sessions_.size() >= 32) sessions_.clear();
    sessions_[token] = s;
    return token;
}

void WebConfigServer::DropSession(const std::string& token) {
    std::lock_guard<std::mutex> lock(sessionMutex_);
    sessions_.erase(token);
}

bool WebConfigServer::CheckCsrf(const std::string& token, const std::string& csrf) {
    Session s;
    if (!ValidSession(token, &s)) return false;
    const bool ok = !csrf.empty() && csrf == s.csrf;
    if (!ok) app::GetLogger().Info("web: csrf mismatch (postedLen=%zu)", csrf.size());
    return ok;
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
                                   const std::string& contentType, const std::string& body,
                                   const std::string& extraHeaders) {
    std::string header = "HTTP/1.1 " + std::to_string(statusCode) + " " + statusText +
                         "\r\nContent-Type: " + contentType +
                         "\r\nContent-Length: " + std::to_string(body.size()) +
                         "\r\nConnection: close\r\nCache-Control: no-store\r\n" + extraHeaders +
                         "\r\n";
    SendAll(fd, header);
    SendAll(fd, body);
}

void WebConfigServer::SendRedirect(int fd, const std::string& location,
                                   const std::string& extraHeaders) {
    SendResponse(fd, 302, "Found", "text/html; charset=utf-8",
                 "<p><a href=\"" + HtmlEscape(location) + "\">" + HtmlEscape(T("Continue")) +
                     "</a></p>",
                 "Location: " + location + "\r\n" + extraHeaders);
}

std::string WebConfigServer::PageHead(const std::string& title, const std::string& activeTab,
                                      const WebConfigSnapshot& snap) {
    std::string html = "<!DOCTYPE html><html lang=\"" +
                       std::string(LanguageCode(GetLanguage())) +
                       "\"><head><meta charset=\"utf-8\">"
                       "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
                       "<title>" +
                       HtmlEscape(title) + " - Litch</title><style>" + kCss +
                       "</style></head><body data-fail-msg=\"" +
                       HtmlEscape(T("Connection failed. Check the PS4 and Wi-Fi, then try again.")) +
                       "\" data-resolving-msg=\"" + HtmlEscape(T("Resolving URL...")) +
                       "\"><header class=\"bar\"><div class=\"top\">"
                       "<span class=\"word\">Litch</span>";
    html += "<span id=\"hdrstatus\" class=\"hdrstatus" +
            std::string(snap.engineFailed ? " bad" : "") + "\">" +
            HtmlEscape(HeaderStatusLine(snap)) + "</span></div>";
    if (!activeTab.empty()) {
        auto tab = [&](const char* path, const char* label) {
            html += "<a href=\"" + std::string(path) + "\"" +
                    std::string(activeTab == label ? " class=\"on\"" : "") + ">" +
                    HtmlEscape(T(label)) + "</a>";
        };
        html += "<nav class=\"tabs\">";
        tab("/dashboard", "Dashboard");
        tab("/settings", "Settings");
        tab("/log", "Log");
        html += "</nav>";
    }
    html += "</header><main>";
    return html;
}

std::string WebConfigServer::RenderMessagePage(const std::string& title,
                                               const std::string& bodyHtml) {
    WebConfigSnapshot snap = SnapshotCopy();
    return PageHead(title, "", snap) + "<h1>" + HtmlEscape(title) + "</h1>" + bodyHtml +
           "</main></body></html>";
}

std::string WebConfigServer::RenderLoginPage(const std::string& banner, bool bannerOk) {
    WebConfigSnapshot snap = SnapshotCopy();
    std::string html = PageHead(T("Log in"), "", snap);
    html += "<div class=\"login\"><h1>" + HtmlEscape(T("Log in")) + "</h1>";
    if (!banner.empty()) {
        html += "<div class=\"banner" + std::string(bannerOk ? "" : " err") + "\">" +
                HtmlEscape(banner) + "</div>";
    }
    html += "<p class=\"hint\">" +
            HtmlEscape(T("Enter the code shown on the TV screen next to the QR code.")) +
            "</p><form method=\"post\" action=\"/login\">";
    html += "<label>" + HtmlEscape(T("Web code")) +
            "<input type=\"tel\" inputmode=\"numeric\" autocomplete=\"one-time-code\" "
            "name=\"code\" maxlength=\"6\" required></label>";
    html += "<p><button class=\"primary\" type=\"submit\">" + HtmlEscape(T("Log in")) +
            "</button></p></form></div></main></body></html>";
    return html;
}

std::string WebConfigServer::JobActionsHtml(const WebJobSnapshot& job,
                                            const std::string& csrf) {
    const WebConfigSnapshot snap = SnapshotCopy();
    const std::vector<ui::JobMenuItem> items =
        ui::BuildJobMenuItems(job.statusText, !snap.settings.debug_url.empty());
    std::string html = "<div class=\"actions\">";
    auto formFor = [&](const char* action, const std::string& label, const std::string& confirm) {
        html += "<form method=\"post\" action=\"/job/action\" data-ajax";
        if (!confirm.empty()) {
            html += " onsubmit=\"return confirm('" + HtmlEscape(confirm) + "')\"";
        }
        html += "><input type=\"hidden\" name=\"csrf\" value=\"" + HtmlEscape(csrf) +
                "\"><input type=\"hidden\" name=\"job_id\" value=\"" + HtmlEscape(job.id) +
                "\"><input type=\"hidden\" name=\"job_action\" value=\"" + action +
                "\"><button type=\"submit\">" + HtmlEscape(label) + "</button></form>";
    };
    for (const auto& item : items) {
        if (item.action == ui::JobAction::AddDebugUrl) continue;  // global button below
        switch (item.action) {
            case ui::JobAction::Pause: formFor("pause", item.label, ""); break;
            case ui::JobAction::Resume: formFor("resume", item.label, ""); break;
            case ui::JobAction::Install: formFor("install", item.label, ""); break;
            case ui::JobAction::Retry: formFor("retry", item.label, ""); break;
            case ui::JobAction::Delete:
                formFor("delete", item.label,
                        T("Delete this download and its partial file?"));
                break;
            case ui::JobAction::MoveFile: break;  // rendered as details below
            case ui::JobAction::AddDebugUrl: break;
        }
    }
    html += "</div>";
    for (const auto& item : items) {
        if (item.action != ui::JobAction::MoveFile) continue;
        html += "<details><summary>" + HtmlEscape(item.label) +
                "</summary><form method=\"post\" action=\"/job/action\" data-ajax>"
                "<input type=\"hidden\" name=\"csrf\" value=\"" +
                HtmlEscape(csrf) + "\"><input type=\"hidden\" name=\"job_id\" value=\"" +
                HtmlEscape(job.id) +
                "\"><input type=\"hidden\" name=\"job_action\" value=\"move\">"
                "<label>" +
                HtmlEscape(T("Destination directory")) +
                "<input type=\"text\" name=\"dest_dir\" value=\"/data/pkg\"></label>"
                "<p><button type=\"submit\">" +
                HtmlEscape(item.label) + "</button></p></form></details>";
    }
    return html;
}

// The job list as a standalone fragment: the dashboard embeds it and
// the polling script swaps it in when job structure/status changes,
// so the page itself never reloads (scroll, open details and form
// state survive; open details are restored by the script).
std::string WebConfigServer::RenderJobsHtml(const WebConfigSnapshot& snap,
                                            const std::string& csrf) {
    std::string html;
    if (snap.jobs.empty()) {
        html += "<p>" + HtmlEscape(T("No downloads yet.")) + "</p>";
    }
    for (const auto& j : snap.jobs) {
        const int pct = WebJobPercent(j.done, j.total);
        html += "<article class=\"job\" data-job-id=\"" + HtmlEscape(j.id) +
                "\" data-status=\"" + HtmlEscape(j.statusText) + "\">";
        html += "<h3>" + HtmlEscape(j.filename) + "</h3>";
        html += "<p class=\"statusline\"><span data-f=\"status\" class=\"" +
                std::string(WebStatusWordClass(j.statusText)) + "\">" +
                HtmlEscape(T(WebStatusWordKey(j.statusText).c_str())) +
                "</span> <span data-f=\"rate\" class=\"dim\">" + HtmlEscape(RateLine(j)) +
                "</span></p>";
        html += "<div class=\"track\"><div class=\"fill " +
                std::string(WebStatusBarClass(j.statusText)) + "\" data-f=\"fill\" style=\"width:" +
                std::to_string(pct < 0 ? 0 : pct) + "%\"></div></div>";
        html += JobActionsHtml(j, csrf);
        html += "<details><summary>" + HtmlEscape(T("Details")) + "</summary><div class=\"meta\">";
        auto row = [&](const std::string& k, const std::string& v) {
            html += "<div class=\"row\"><span class=\"k\">" + HtmlEscape(k) +
                    "</span><span class=\"v\">" + HtmlEscape(v) + "</span></div>";
        };
        row(T("Downloaded"), WebFormatBytes(j.done));
        row(T("Total size"), j.total > 0 ? WebFormatBytes(j.total) : std::string(T("unknown")));
        row(T("Progress"), pct < 0 ? "--%" : std::to_string(pct) + "%");
        row(T("Speed"), j.speed > 0 ? WebFormatSpeed(j.speed) : "-");
        const std::string eta = WebFormatEta(j.done, j.total, j.speed);
        row(T("Time remaining"), eta.empty() ? "-" : eta);
        row(T("Source"), j.host.empty() ? "-" : j.host);
        if (!j.contentId.empty()) row("Content ID", j.contentId);
        if (!j.titleId.empty()) row("Title ID", j.titleId);
        html += "</div>";
        if (!j.errorText.empty()) {
            html += "<p class=\"errtext\">" + HtmlEscape(j.errorText) + "</p>";
        }
        if (!j.logLines.empty()) {
            html += "<p class=\"section\">LOG</p>";
            const size_t shown = j.logLines.size() > 6 ? j.logLines.size() - 6 : 0;
            for (size_t i = shown; i < j.logLines.size(); ++i) {
                html += "<div class=\"logline dim\">" + HtmlEscape(j.logLines[i]) + "</div>";
            }
        }
        html += "</details></article>";
    }
    return html;
}

std::string WebConfigServer::RenderDashboardPage(const std::string& csrf) {
    const WebConfigSnapshot snap = SnapshotCopy();
    std::string html = PageHead(T("Dashboard"), "Dashboard", snap);
    html += "<h1>" + HtmlEscape(T("Downloads")) + "</h1>";
    html += "<p class=\"sub\" id=\"summary\">" + HtmlEscape(SummaryLine(snap)) + "</p>";
    html += "<div id=\"banner\" class=\"banner\" hidden></div>";
    html += "<form class=\"logout\" method=\"post\" action=\"/logout\">"
            "<input type=\"hidden\" name=\"csrf\" value=\"" +
            HtmlEscape(csrf) + "\"><button type=\"submit\">" + HtmlEscape(T("Log out")) +
            "</button></form>";
    html += "<p class=\"errtext\" id=\"lastError\"" +
            std::string(snap.lastError.empty() ? " hidden" : "") + ">" +
            HtmlEscape(snap.lastError) + "</p>";
    html += "<p class=\"warn\" id=\"resolving\"" + std::string(snap.resolving ? "" : " hidden") +
            ">" + HtmlEscape(T("Resolving URL...")) + "</p>";
    // Add by URL: one link per line, like a multi-link Telegram message.
    html += "<div class=\"panel\"><form method=\"post\" action=\"/add\" data-ajax>"
            "<input type=\"hidden\" name=\"csrf\" value=\"" +
            HtmlEscape(csrf) + "\"><label>" + HtmlEscape(T("Add download")) +
            "<textarea name=\"urls\" rows=\"3\" placeholder=\"https://...\"></textarea></label>"
            "<p class=\"hint\">" +
            HtmlEscape(T("One link per line. For a password-protected MediaFire file, append "
                         "::yourpassword to the link.")) +
            "</p><button class=\"primary\" type=\"submit\">" +
            HtmlEscape(T("Add download")) + "</button></form>";
    if (!snap.settings.debug_url.empty()) {
        html += "<form method=\"post\" action=\"/job/action\" style=\"margin-top:10px\" data-ajax>"
                "<input type=\"hidden\" name=\"csrf\" value=\"" +
                HtmlEscape(csrf) +
                "\"><input type=\"hidden\" name=\"job_action\" value=\"add_debug\">"
                "<button class=\"wide\" type=\"submit\">" +
                HtmlEscape(T("Add from Debug URL")) + "</button></form>";
    }
    html += "</div>";

    html += "<div id=\"jobs\">" + RenderJobsHtml(snap, csrf) + "</div>";
    html += kAjaxJs;
    html += R"JS(<script>
function typing(){var a=document.activeElement;return a&&(a.tagName=='TEXTAREA'||a.tagName=='INPUT'||a.tagName=='SELECT');}
var timer=0,curSig='';
(function(){var parts=[];document.querySelectorAll('[data-job-id]').forEach(function(e){parts.push(e.dataset.jobId+':'+(e.dataset.status||''));});curSig=parts.join(',');})();
function schedule(ms){clearTimeout(timer);timer=setTimeout(poll,ms);}
function pollNow(){clearTimeout(timer);poll();}
function nextDelay(s){if(s.resolving)return 1500;for(var i=0;i<s.jobs.length;i++){var r=s.jobs[i].rawStatus;if(r=='active'||r=='waiting')return 1500;}return s.engineFailed?4000:10000;}
function swapFragment(){
fetch('/api/jobs.html',{cache:'no-store'}).then(function(r){return r.text();}).then(function(h){
var open={};document.querySelectorAll('[data-job-id]').forEach(function(el){var o=[];el.querySelectorAll('details').forEach(function(d,i){if(d.open)o.push(i);});open[el.dataset.jobId]=o;});
var y=window.scrollY;var box=document.getElementById('jobs');if(box)box.innerHTML=h;
document.querySelectorAll('[data-job-id]').forEach(function(el){var o=open[el.dataset.jobId];if(!o)return;el.querySelectorAll('details').forEach(function(d,i){if(o.indexOf(i)>=0)d.open=true;});});
window.scrollTo(0,y);}).catch(function(){});}
function poll(){
if(document.hidden){schedule(5000);return;}
if(typing()){schedule(2000);return;}
var ctl=window.AbortController?new AbortController():null;var tm=ctl?setTimeout(function(){ctl.abort();},6000):0;var opt={cache:'no-store'};if(ctl)opt.signal=ctl.signal;
fetch('/api/state',opt).then(function(r){if(r.status==401){location.href='/';return null;}return r.json();}).then(function(s){
if(tm)clearTimeout(tm);if(!s||!s.headerStatus)return;
var hdr=document.getElementById('hdrstatus');if(hdr){hdr.textContent=s.headerStatus;hdr.className='hdrstatus'+(s.engineFailed?' bad':'');}
var sum=document.getElementById('summary');if(sum)sum.textContent=s.summary;
var le=document.getElementById('lastError');if(le){le.textContent=s.lastError||'';le.hidden=!s.lastError;}
var rz=document.getElementById('resolving');if(rz){rz.hidden=!s.resolving;if(s.resolving)rz.textContent=document.body.dataset.resolvingMsg||'';}
var sig=s.jobs.map(function(j){return j.id+':'+j.rawStatus;}).join(',');
if(sig!==curSig){curSig=sig;swapFragment();}
else{s.jobs.forEach(function(j){var el=document.querySelector('[data-job-id="'+j.id+'"]');if(!el)return;
var st=el.querySelector('[data-f=status]');if(st){st.textContent=j.status;st.className=j.wordClass;}
var rate=el.querySelector('[data-f=rate]');if(rate)rate.textContent=j.rate;
var fill=el.querySelector('[data-f=fill]');if(fill)fill.style.width=j.percent+'%';});}
schedule(nextDelay(s));
}).catch(function(){if(tm)clearTimeout(tm);schedule(4000);});}
window.litchAfterAjax=function(){pollNow();};
document.addEventListener('visibilitychange',function(){if(!document.hidden)pollNow();});
schedule(1500);
</script>)JS";
    html += "</main></body></html>";
    return html;
}

std::string WebConfigServer::RenderSettingsPage(const std::string& banner, bool bannerOk,
                                                const Settings* draft,
                                                const std::string& csrf) {
    const WebConfigSnapshot snap = SnapshotCopy();
    const Settings s = draft ? *draft : snap.settings;
    std::string html = PageHead(T("Settings"), "Settings", snap);
    html += "<h1>" + HtmlEscape(T("Settings")) + "</h1>";
    if (!banner.empty()) {
        html += "<div id=\"banner\" class=\"banner" + std::string(bannerOk ? "" : " err") + "\">" +
                HtmlEscape(banner) + "</div>";
    } else {
        html += "<div id=\"banner\" class=\"banner\" hidden></div>";
    }
    // Telegram status block (display-only rows mirror the TV tab). The
    // value spans carry ids so the page poll can update them live
    // (external TV/Telegram changes, bot-test results) without reload.
    html += "<p class=\"section\">TELEGRAM</p><div class=\"panel\">";
    auto infoRow = [&](const std::string& k, const std::string& v, const char* cls = "",
                       const char* id = "") {
        html += "<div class=\"setrow\"";
        if (id[0]) html += std::string(" id=\"") + id + "Row\"";
        html += "><span class=\"k\">" + HtmlEscape(k) + "</span><span";
        if (id[0]) html += std::string(" id=\"") + id + "\"";
        html += " class=\"v " + std::string(cls) + "\">" + HtmlEscape(v) + "</span></div>";
    };
    infoRow(T("Chat ID"),
            s.allowed_chat_id == 0 ? std::string(T("Not paired")) : std::to_string(s.allowed_chat_id),
            "", "rowChat");
    infoRow(T("Status"), snap.telegramStatus.empty() ? std::string(T("Off")) : snap.telegramStatus,
            "", "rowStatus");
    {
        const std::string pairStyle = snap.pairCodeText.empty() ? " style=\"display:none\"" : "";
        html += "<div class=\"setrow\" id=\"rowPairRow\"" + pairStyle + "><span class=\"k\">" +
                HtmlEscape(T("Pairing code")) +
                "</span><span id=\"rowPair\" class=\"v ok\">" + HtmlEscape(snap.pairCodeText) +
                "</span></div>";
    }
    infoRow(T("Test connection"),
            snap.testStatus.empty() ? std::string(T("Press Test bot connection")) : snap.testStatus,
            "", "rowTest");
    html += "<form method=\"post\" action=\"/settings/test\" style=\"margin-top:12px\" data-ajax>"
            "<input type=\"hidden\" name=\"csrf\" value=\"" +
            HtmlEscape(csrf) + "\"><button class=\"wide\" type=\"submit\">" +
            HtmlEscape(T("Test bot connection")) + "</button></form></div>";

    html += "<p class=\"section\">" + HtmlEscape(T("Downloads")) +
            "</p><form method=\"post\" action=\"/settings/save\" data-ajax>"
            "<input type=\"hidden\" name=\"csrf\" value=\"" +
            HtmlEscape(csrf) + "\"><div class=\"panel\">";
    html += "<label>" +
            HtmlEscape(TF("Bot token (currently %s)", MaskSecret(s.bot_token).c_str())) +
            "<input type=\"password\" name=\"bot_token\" autocomplete=\"new-password\" "
            "placeholder=\"" +
            HtmlEscape(T("Leave blank to keep the current token")) + "\"></label>";
    html += "<label>" + HtmlEscape(T("Max concurrent")) +
            "<input type=\"number\" inputmode=\"numeric\" name=\"max_concurrent\" min=\"1\" "
            "max=\"10\" value=\"" +
            std::to_string(s.max_concurrent) + "\"></label>";
    html += "<p class=\"hint\">" + HtmlEscape(T("Left/Right: adjust (applies on restart)")) +
            "</p>";
    html += "<label>" + HtmlEscape(T("Connections per file")) +
            "<input type=\"number\" inputmode=\"numeric\" name=\"split\" min=\"1\" "
            "max=\"16\" value=\"" +
            std::to_string(s.split) + "\"></label>";
    html += "<p class=\"hint\">" + HtmlEscape(T("Left/Right: adjust (applies on restart)")) +
            "</p>";
    html += "<label>" + HtmlEscape(T("Speed limit (Mbps)")) +
            "<input type=\"number\" inputmode=\"decimal\" name=\"download_limit_mbps\" min=\"0\" "
            "max=\"1000\" step=\"any\" value=\"" +
            HtmlEscape(FormatDownloadLimitMbps(s.download_limit_bps)) + "\"></label>";
    html += "<p class=\"hint\">" +
            HtmlEscape(T("Total download speed cap for the aria2 queue. 0 means unlimited. "
                         "Background install is not limited.")) +
            "</p>";
    {
        std::vector<std::string> targets = snap.storageTargets;
        bool hasCurrent = false;
        for (const auto& t : targets) hasCurrent = hasCurrent || t == s.storage_target;
        html += "<label>" + HtmlEscape(T("Download storage")) +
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
    auto checkRow = [&](const char* name, bool checked, const std::string& label) {
        html += "<label class=\"check\"><input type=\"checkbox\" name=\"" + std::string(name) +
                "\"" + std::string(checked ? " checked" : "") + "><span>" + HtmlEscape(label) +
                "</span></label>";
    };
    checkRow("auto_install", s.auto_install, T("Auto-install"));
    checkRow("delete_pkg_after_install", s.delete_pkg_after_install,
             T("Delete pkg after install"));
    html += "<div class=\"banner warnbox\">";
    html += HtmlEscape(T("Uses the console's system install service. While a transfer is active:")) + "<br>";
    html += HtmlEscape(T("Closing Litch from the home screen can sometimes crash the PS4.")) + "<br>";
    html += HtmlEscape(T("Exit with the Options button inside Litch instead.")) + "<br>";
    html += HtmlEscape(T("Not every host supports it: unsupported links fall back to the normal download.")) + "<br>";
    html += HtmlEscape(T("Download speed may drop while the console is in Rest Mode."));
    html += "</div>";
    checkRow("background_install", s.background_install, T("Background install"));
    checkRow("update_check_on_start", s.update_check_on_start, T("Check for Litch updates on start"));
    html += "</div>";
    html += "<p class=\"section\">INTERFACE</p><div class=\"panel\">";
    html += "<label>" + HtmlEscape(T("Language")) + "<select name=\"language\">" +
            "<option value=\"en\"" + std::string(s.language == "en" ? " selected" : "") +
            ">English</option><option value=\"id\"" +
            std::string(s.language == "id" ? " selected" : "") + ">Bahasa Indonesia</option>"
            "</select></label>";
    html += "</div>";
    html += "<p class=\"section\">TOOLS</p><div class=\"panel\">";
    html += "<label>" + HtmlEscape(T("Debug URL")) +
            "<input type=\"text\" name=\"debug_url\" value=\"" + HtmlEscape(s.debug_url) +
            "\"></label></div>";
    html += "<button class=\"primary\" type=\"submit\">" + HtmlEscape(T("Save settings")) +
            "</button></form>";
    html += "<div class=\"panel hint\">" +
            HtmlEscape(T("New bot: in Telegram open @BotFather, send /newbot, follow the steps, then paste the token here.")) +
            "<br>" +
            HtmlEscape(T("Pairing: send any message to your bot, read the 6-digit code on the TV, then reply /pair <code>.")) +
            "</div>";
    html += kAjaxJs;
    html += R"JS(<script>
var timer=0,testPending=false,lastTest='';
(function(){var e=document.getElementById('rowTest');if(e)lastTest=e.textContent;})();
function schedule(ms){clearTimeout(timer);timer=setTimeout(poll,ms);}
function pollNow(){clearTimeout(timer);poll();}
function poll(){
if(document.hidden){schedule(5000);return;}
var ctl=window.AbortController?new AbortController():null;var tm=ctl?setTimeout(function(){ctl.abort();},6000):0;var opt={cache:'no-store'};if(ctl)opt.signal=ctl.signal;
fetch('/api/state',opt).then(function(r){if(r.status==401){location.href='/';return null;}return r.json();}).then(function(s){
if(tm)clearTimeout(tm);if(!s||!s.headerStatus)return;
var hdr=document.getElementById('hdrstatus');if(hdr){hdr.textContent=s.headerStatus;hdr.className='hdrstatus'+(s.engineFailed?' bad':'');}
var set=function(id,v){var e=document.getElementById(id);if(e)e.textContent=v;};
set('rowChat',s.chatIdText);set('rowStatus',s.telegramText);set('rowTest',s.testText);set('rowPair',s.pairCodeText);
var pr=document.getElementById('rowPairRow');if(pr)pr.style.display=s.pairCodeText?'':'none';
if(s.testStatus!==lastTest){testPending=false;lastTest=s.testStatus;}
schedule(testPending?2000:10000);
}).catch(function(){if(tm)clearTimeout(tm);schedule(4000);});}
window.litchAfterAjax=function(f){if(f.getAttribute('action')=='/settings/test')testPending=true;if(f.getAttribute('action')=='/settings/save'){var t=f.querySelector('input[name=bot_token]');if(t)t.value='';}pollNow();};
document.addEventListener('visibilitychange',function(){if(!document.hidden)pollNow();});
schedule(3000);
</script>)JS";
    html += "</main></body></html>";
    return html;
}

std::string WebConfigServer::RenderLogPage() {
    const WebConfigSnapshot snap = SnapshotCopy();
    std::string html = PageHead(T("Log"), "Log", snap);
    html += "<h1>" + HtmlEscape(T("Log")) + "</h1>";
    html += "<p class=\"sub\">" +
            HtmlEscape(T("Latest application log lines (secrets are redacted).")) + "</p>";
    if (snap.logLines.empty()) {
        html += "<p class=\"dim\">" + HtmlEscape(T("(empty)")) + "</p>";
    }
    for (const auto& line : snap.logLines) {
        const char* cls = "";
        if (line.find("[WARN]") != std::string::npos) cls = "warn";
        else if (line.find("[ERROR]") != std::string::npos) cls = "bad";
        html += "<div class=\"logline " + std::string(cls) + "\">" + HtmlEscape(line) + "</div>";
    }
    html += "</main></body></html>";
    return html;
}

std::string WebConfigServer::RenderStateJson(const WebConfigSnapshot& snap) {
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "summary", SummaryLine(snap).c_str());
    cJSON_AddStringToObject(root, "telegram", snap.telegramStatus.c_str());
    cJSON_AddStringToObject(root, "free",
                            (snap.freeBytes < 0 ? std::string(T("unknown"))
                                                : WebFormatBytes(snap.freeBytes))
                                .c_str());
    cJSON_AddNumberToObject(root, "freeBytes", (double)snap.freeBytes);
    cJSON_AddBoolToObject(root, "engineReady", snap.engineReady ? 1 : 0);
    cJSON_AddBoolToObject(root, "engineFailed", snap.engineFailed ? 1 : 0);
    cJSON_AddBoolToObject(root, "resolving", snap.resolving ? 1 : 0);
    cJSON_AddStringToObject(root, "lastError", snap.lastError.c_str());
    cJSON_AddStringToObject(root, "headerStatus", HeaderStatusLine(snap).c_str());
    cJSON_AddStringToObject(root, "testStatus", snap.testStatus.c_str());
    cJSON_AddStringToObject(root, "testText",
                            (snap.testStatus.empty() ? std::string(T("Press Test bot connection"))
                                                     : snap.testStatus)
                                .c_str());
    cJSON_AddStringToObject(root, "pairCodeText", snap.pairCodeText.c_str());
    cJSON_AddStringToObject(
        root, "telegramText",
        (snap.telegramStatus.empty() ? std::string(T("Off")) : snap.telegramStatus).c_str());
    cJSON_AddStringToObject(
        root, "chatIdText",
        (snap.settings.allowed_chat_id == 0
             ? std::string(T("Not paired"))
             : std::to_string(snap.settings.allowed_chat_id))
            .c_str());
    cJSON* jobs = cJSON_AddArrayToObject(root, "jobs");
    for (const auto& j : snap.jobs) cJSON_AddItemToArray(jobs, JobJson(j));
    char* text = cJSON_PrintUnformatted(root);
    std::string out = text ? text : "{}";
    if (text) free(text);
    cJSON_Delete(root);
    return out;
}

void WebConfigServer::HandleConnection(int fd) {
    // Short first-byte timeout (Garlic LLM's spare-connection guard):
    // browsers open connections that send nothing, and this server
    // answers connections in turn, so such a socket must not stall
    // the queue. Relaxed to 5s once the headers are in.
    timeval recvTimeout{};
    recvTimeout.tv_sec = 3;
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
    {
        timeval relaxed{};
        relaxed.tv_sec = 5;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &relaxed, sizeof(relaxed));
    }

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
    // Some mobile browsers send Expect: 100-continue or a chunked body
    // instead of Content-Length; answer the handshake and dechunk so
    // form posts are not lost.
    const bool expectContinue = lowerHeader.find("expect: 100-continue") != std::string::npos;
    if (expectContinue) {
        SendAll(fd, "HTTP/1.1 100 Continue\r\n\r\n");
    }
    const size_t tePos = lowerHeader.find("transfer-encoding:");
    const bool chunked = tePos != std::string::npos &&
                         lowerHeader.find("chunked", tePos) != std::string::npos;
    const bool hasContentLength = lowerHeader.find("content-length:") != std::string::npos;
    const size_t initialBodyLen = body.size();
    if (chunked) {
        while (body.size() < 65536 &&
               body.find("\r\n0\r\n\r\n") == std::string::npos &&
               body.find("\r\n0\r\n") == std::string::npos) {
            ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) break;
            body.append(chunk, (size_t)n);
        }
        std::string decoded;
        size_t at = 0;
        while (at < body.size()) {
            size_t eol = body.find("\r\n", at);
            if (eol == std::string::npos) break;
            long chunkSize = strtol(body.c_str() + at, nullptr, 16);
            if (chunkSize <= 0) break;
            size_t dataStart = eol + 2;
            decoded.append(body, dataStart, (size_t)chunkSize);
            at = dataStart + (size_t)chunkSize + 2;
        }
        body = decoded;
    } else {
        while ((long)body.size() < contentLength) {
            ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) break;
            body.append(chunk, (size_t)n);
        }
        if (contentLength > 0) {
            body.resize((size_t)contentLength);
        } else if (method == "POST") {
            // No usable Content-Length: the body may still arrive in a
            // following segment, or already have arrived with the
            // headers. Never truncate what we have; grace-read briefly.
            // (GETs skip this: they never carry a body.)
            timeval grace{};
            grace.tv_sec = 2;
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &grace, sizeof(grace));
            while (body.size() < 4096) {
                ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
                if (n <= 0) break;
                body.append(chunk, (size_t)n);
                if ((long)body.size() >= contentLength && contentLength > 0) break;
            }
        }
        // contentLength == 0 on a GET: keep any already-received bytes
        // (none expected) instead of truncating.
    }

    std::string pathNoQuery = path;
    size_t qPos = pathNoQuery.find('?');
    if (qPos != std::string::npos) pathNoQuery = pathNoQuery.substr(0, qPos);

    // Request log: the path never carries secrets now (no code in the
    // URL), but keep logging to method + path only, never bodies.
    app::GetLogger().Info("web: %s %s", method.c_str(), pathNoQuery.c_str());

    const std::string cookieToken = SessionCookie(headerBlock);
    Session session;
    const bool authed = ValidSession(cookieToken, &session);
    auto form = ParseForm(body);
    auto field = [&](const char* name) -> std::string {
        auto it = form.find(name);
        return it == form.end() ? std::string() : it->second;
    };
    auto hasField = [&](const char* name) { return form.find(name) != form.end(); };

    // Old token-in-URL bookmarks: explain instead of serving anything.
    if (pathNoQuery.rfind("/c/", 0) == 0) {
        SendResponse(fd, 404, "Not Found", "text/html; charset=utf-8",
                     RenderMessagePage(
                         T("Litch web control"),
                         "<p>" +
                             HtmlEscape(T("Open the web address shown on the PS4 Settings "
                                          "screen (QR code) and log in with the code shown "
                                          "there.")) +
                             "</p>"));
        return;
    }

    // Login page and submission (the only unauthenticated routes).
    if (pathNoQuery == "/" || pathNoQuery == "/login") {
        if (method == "POST" && pathNoQuery == "/login") {
            bool ok = false;
            {
                std::lock_guard<std::mutex> lock(sessionMutex_);
                const long long now = NowEpoch();
                if (access_.code.empty() || now > access_.expiryEpoch) {
                    EnsureWebAccessCode(&access_, now, GenerateAccessCode());
                }
                ok = CheckWebAccessCode(&access_, field("code"), now);
            }
            if (!ok) {
                // Diagnostics only: sizes and flags, never the code or
                // the entered value.
                const std::string entered = field("code");
                bool allDigits = !entered.empty();
                for (char c : entered) {
                    if (c < '0' || c > '9') allDigits = false;
                }
                bool lockedNow = false;
                bool expiredNow = false;
                int failuresNow = 0;
                {
                    std::lock_guard<std::mutex> lock(sessionMutex_);
                    lockedNow = WebAccessLocked(access_, NowEpoch());
                    expiredNow = NowEpoch() > access_.expiryEpoch;
                    failuresNow = access_.failures;
                }
                std::string headerNames;
                {
                    size_t at = headerBlock.find("\r\n");
                    while (at != std::string::npos && at + 2 < headerBlock.size()) {
                        size_t eol = headerBlock.find("\r\n", at + 2);
                        std::string line = headerBlock.substr(
                            at + 2, eol == std::string::npos ? std::string::npos : eol - at - 2);
                        size_t colon = line.find(':');
                        if (colon != std::string::npos) {
                            if (!headerNames.empty()) headerNames += ",";
                            headerNames += line.substr(0, colon);
                        }
                        if (eol == std::string::npos) break;
                        at = eol;
                    }
                }
                app::GetLogger().Info(
                    "web: login rejected (enteredLen=%zu digits=%d locked=%d expired=%d "
                    "failures=%d bodyLen=%zu chunked=%d expect=%d hasCL=%d cl=%ld initBody=%zu hdrs=%s)",
                    entered.size(), allDigits ? 1 : 0, lockedNow ? 1 : 0,
                    expiredNow ? 1 : 0, failuresNow, body.size(), chunked ? 1 : 0,
                    expectContinue ? 1 : 0, hasContentLength ? 1 : 0, contentLength,
                    initialBodyLen, headerNames.c_str());
                SendResponse(fd, 401, "Unauthorized", "text/html; charset=utf-8",
                             RenderLoginPage(T("Incorrect or expired code."), false));
                return;
            }
            const std::string token = CreateSession();
            app::GetLogger().Info("web: login accepted");
            SendRedirect(fd, "/dashboard",
                         "Set-Cookie: litch_session=" + token +
                             "; Path=/; HttpOnly; SameSite=Strict\r\n");
            return;
        }
        if (authed) {
            SendRedirect(fd, "/dashboard");
            return;
        }
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8", RenderLoginPage("", true));
        return;
    }

    if (!authed) {
        if (pathNoQuery == "/api/state") {
            SendResponse(fd, 401, "Unauthorized", "application/json", "{}");
        } else {
            SendRedirect(fd, "/");
        }
        return;
    }
    const std::string csrf = session.csrf;
    // AJAX form posts (fetch from the pages) get JSON instead of a
    // redirect/render, so saving never reloads the page. Plain posts
    // keep the redirect behavior as the no-JS fallback.
    const bool ajax = lowerHeader.find("x-litch-ajax:") != std::string::npos;
    auto sendJsonResult = [&](int code, bool ok, const std::string& message) {
        SendResponse(fd, code, code == 200 ? "OK" : code == 403 ? "Forbidden" : "Bad Request",
                     "application/json", JsonResult(ok, message));
    };

    if (method == "POST" && pathNoQuery == "/logout") {
        if (!CheckCsrf(cookieToken, field("csrf"))) {
            SendResponse(fd, 403, "Forbidden", "text/plain", "Forbidden");
            return;
        }
        DropSession(cookieToken);
        SendRedirect(fd, "/",
                     "Set-Cookie: litch_session=; Path=/; HttpOnly; SameSite=Strict; "
                     "Max-Age=0\r\n");
        return;
    }

    if (method == "GET" && pathNoQuery == "/dashboard") {
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8",
                     RenderDashboardPage(csrf));
        return;
    }
    if (method == "GET" && pathNoQuery == "/api/state") {
        SendResponse(fd, 200, "OK", "application/json", RenderStateJson(SnapshotCopy()));
        return;
    }
    if (method == "GET" && pathNoQuery == "/api/jobs.html") {
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8",
                     RenderJobsHtml(SnapshotCopy(), csrf));
        return;
    }
    if (method == "POST" && pathNoQuery == "/add") {
        if (!CheckCsrf(cookieToken, field("csrf"))) {
            if (ajax) sendJsonResult(403, false, T("Action failed."));
            else SendResponse(fd, 403, "Forbidden", "text/plain", "Forbidden");
            return;
        }
        const std::string urls = field("urls");
        std::vector<WebCommand> queued;
        size_t start = 0;
        while (start <= urls.size()) {
            size_t nl = urls.find('\n', start);
            std::string line = Trim(
                urls.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
            if (nl == std::string::npos) start = urls.size() + 1;
            else start = nl + 1;
            if (line.empty()) continue;
            if (line.rfind("http://", 0) != 0 && line.rfind("https://", 0) != 0) {
                app::GetLogger().Warn("web: add URL ignored (not http/https)");
                continue;
            }
            WebCommand cmd;
            cmd.kind = WebCommand::Kind::AddUrl;
            cmd.url = line;
            queued.push_back(cmd);
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& c : queued) pendingCommands_.push_back(c);
        }
        app::GetLogger().Info("web: add requested (%zu link(s))", queued.size());
        if (ajax) {
            if (queued.empty()) {
                sendJsonResult(400, false, T("No valid link was entered."));
            } else {
                sendJsonResult(200, true,
                               TF("%d link(s) queued", (int)queued.size()));
            }
        } else {
            SendRedirect(fd, "/dashboard");
        }
        return;
    }
    if (method == "POST" && pathNoQuery == "/job/action") {
        if (!CheckCsrf(cookieToken, field("csrf"))) {
            if (ajax) sendJsonResult(403, false, T("Action failed."));
            else SendResponse(fd, 403, "Forbidden", "text/plain", "Forbidden");
            return;
        }
        const std::string action = field("job_action");
        WebCommand cmd;
        bool known = true;
        cmd.jobId = field("job_id");
        if (action == "pause") cmd.kind = WebCommand::Kind::Pause;
        else if (action == "resume") cmd.kind = WebCommand::Kind::Resume;
        else if (action == "cancel" || action == "delete") cmd.kind = WebCommand::Kind::Cancel;
        else if (action == "install") cmd.kind = WebCommand::Kind::Install;
        else if (action == "retry") cmd.kind = WebCommand::Kind::Retry;
        else if (action == "move") {
            cmd.kind = WebCommand::Kind::Move;
            cmd.destDir = Trim(field("dest_dir"));
            if (cmd.destDir.empty()) known = false;
        } else if (action == "add_debug") {
            // Executed on the UI thread from settings.debug_url.
            cmd.kind = WebCommand::Kind::AddUrl;
        } else {
            known = false;
        }
        if (known && (cmd.jobId.empty() &&
                      !(cmd.kind == WebCommand::Kind::AddUrl && action == "add_debug"))) {
            known = false;
        }
        bool queuedCmd = false;
        if (known) {
            if (cmd.kind == WebCommand::Kind::AddUrl) {
                const WebConfigSnapshot snap = SnapshotCopy();
                if (!snap.settings.debug_url.empty()) {
                    cmd.url = snap.settings.debug_url;
                    std::lock_guard<std::mutex> lock(mutex_);
                    pendingCommands_.push_back(cmd);
                    queuedCmd = true;
                }
            } else {
                std::lock_guard<std::mutex> lock(mutex_);
                pendingCommands_.push_back(cmd);
                queuedCmd = true;
            }
            app::GetLogger().Info("web: job action %s queued", action.c_str());
        }
        if (ajax) {
            sendJsonResult(queuedCmd ? 200 : 400, queuedCmd,
                           queuedCmd ? "" : T("Action failed."));
        } else {
            SendRedirect(fd, "/dashboard");
        }
        return;
    }
    if (method == "GET" && pathNoQuery == "/settings") {
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8",
                     RenderSettingsPage("", true, nullptr, csrf));
        return;
    }
    if (method == "POST" && pathNoQuery == "/settings/test") {
        if (!CheckCsrf(cookieToken, field("csrf"))) {
            if (ajax) sendJsonResult(403, false, T("Action failed."));
            else SendResponse(fd, 403, "Forbidden", "text/plain", "Forbidden");
            return;
        }
        WebCommand cmd;
        cmd.kind = WebCommand::Kind::TestBot;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pendingCommands_.push_back(cmd);
        }
        if (ajax) {
            sendJsonResult(200, true, T("Testing bot connection..."));
        } else {
            SendResponse(fd, 200, "OK", "text/html; charset=utf-8",
                         RenderSettingsPage(T("Testing bot connection..."), true, nullptr, csrf));
        }
        return;
    }
    if (method == "POST" && pathNoQuery == "/settings/save") {
        if (!CheckCsrf(cookieToken, field("csrf"))) {
            if (ajax) sendJsonResult(403, false, T("Action failed."));
            else SendResponse(fd, 403, "Forbidden", "text/plain", "Forbidden");
            return;
        }
        Settings next = SnapshotCopy().settings;
        std::string error;
        if (hasField("bot_token")) {
            std::string token = Trim(field("bot_token"));
            if (!token.empty()) {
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
        if (error.empty() && hasField("download_limit_mbps")) {
            const std::string text = Trim(field("download_limit_mbps"));
            char* end = nullptr;
            const double mbps = text.empty() ? -1 : strtod(text.c_str(), &end);
            if (text.empty() || end == text.c_str() || *end != '\0' || mbps != mbps || mbps < 0 || mbps > 1000) {
                error = "Speed limit must be a number between 0 and 1000 Mbps. Nothing was saved.";
            } else {
                next.download_limit_bps = DownloadLimitBpsFromMbps(mbps);
            }
        }
        if (error.empty() && hasField("language")) {
            const std::string lang = Trim(field("language"));
            if (lang == "en" || lang == "id") {
                next.language = lang;
            } else {
                error = "Invalid language selection. Nothing was saved.";
            }
        }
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
            if (error.empty() && hasField("debug_url")) {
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
            if (ajax) {
                sendJsonResult(400, false, T(error.c_str()));
            } else {
                SendResponse(fd, 400, "Bad Request", "text/html; charset=utf-8",
                             RenderSettingsPage(T(error.c_str()), false, &next, csrf));
            }
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pending_ = next;
        }
        app::GetLogger().Info("web: settings submitted from web UI (pending apply)");
        if (ajax) {
            sendJsonResult(200, true,
                           T("Settings saved and are being applied on the PS4 now. If the "
                             "bot token changed, Telegram reconnects automatically."));
        } else {
            SendResponse(fd, 200, "OK", "text/html; charset=utf-8",
                         RenderMessagePage(
                             T("Saved"),
                             "<p>" +
                                 HtmlEscape(T("Settings saved and are being applied on the PS4 now. If the "
                                              "bot token changed, Telegram reconnects automatically.")) +
                                 "</p><p><a href=\"/settings\">" + HtmlEscape(T("Settings")) +
                                 "</a></p>"));
        }
        return;
    }
    if (method == "GET" && pathNoQuery == "/log") {
        SendResponse(fd, 200, "OK", "text/html; charset=utf-8", RenderLogPage());
        return;
    }

    SendResponse(fd, 404, "Not Found", "text/html; charset=utf-8",
                 RenderMessagePage(T("Not found"),
                                   "<p>" + HtmlEscape(T("Unknown address.")) + "</p>"));
}

}  // namespace litch::app

#else  // !defined(__PS4__)

namespace litch::app {
bool WebConfigServer::Start(int, const std::string&) { return false; }
void WebConfigServer::Stop() {}
std::string WebConfigServer::UrlText() const { return ""; }
std::string WebConfigServer::WebCodeText() { return ""; }
void WebConfigServer::SetSnapshot(WebConfigSnapshot) {}
std::optional<Settings> WebConfigServer::TakePendingSettings() { return std::nullopt; }
std::vector<WebCommand> WebConfigServer::TakePendingCommands() { return {}; }
}  // namespace litch::app

#endif
