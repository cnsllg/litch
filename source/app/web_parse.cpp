#include "app/web_parse.h"

#include <stdio.h>

namespace litch::app {
namespace {

constexpr long long kCodeLifetimeSec = 300;  // same window as Telegram pairing
constexpr int kMaxFailures = 5;

bool ConstantTimeEqual(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned int diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= (unsigned int)(unsigned char)a[i] ^ (unsigned int)(unsigned char)b[i];
    }
    return diff == 0;
}

}  // namespace

std::string EnsureWebAccessCode(WebAccessState* state, long long nowEpoch,
                                const std::string& freshCode) {
    if (!state) return "";
    if (state->code.empty() || nowEpoch > state->expiryEpoch) {
        state->code = freshCode;
        state->expiryEpoch = nowEpoch + kCodeLifetimeSec;
        state->failures = 0;
    }
    return state->code;
}

bool WebAccessLocked(const WebAccessState& state, long long nowEpoch) {
    return !state.code.empty() && nowEpoch <= state.expiryEpoch &&
           state.failures >= kMaxFailures;
}

bool CheckWebAccessCode(WebAccessState* state, const std::string& entered,
                        long long nowEpoch) {
    if (!state || state->code.empty() || nowEpoch > state->expiryEpoch) return false;
    if (WebAccessLocked(*state, nowEpoch)) return false;
    // Accept the exact 6-digit form; strip whitespace anywhere (some
    // phone keyboards group tel input with a space).
    std::string code;
    for (char c : entered) {
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') code += c;
    }
    bool digits = code.size() == 6;
    for (char c : code) digits = digits && c >= '0' && c <= '9';
    if (digits && ConstantTimeEqual(code, state->code)) {
        state->failures = 0;
        return true;
    }
    ++state->failures;
    return false;
}

std::string WebAccessCodeText(const WebAccessState& state, long long nowEpoch) {
    if (state.code.empty() || nowEpoch > state.expiryEpoch) return "";
    long long remain = state.expiryEpoch - nowEpoch;
    if (remain < 0) remain = 0;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s (expires in %lld:%02lld)", state.code.c_str(),
             remain / 60, remain % 60);
    return buf;
}

std::string WebHostLabel(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 3);
    size_t sep = rest.find("::");
    if (sep != std::string::npos) rest = rest.substr(0, sep);
    size_t end = rest.find_first_of("/?#");
    std::string host = end == std::string::npos ? rest : rest.substr(0, end);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    size_t colon = host.rfind(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    return host;
}

std::string WebStatusWordKey(const std::string& statusText) {
    if (statusText == "active") return "Downloading";
    if (statusText == "waiting") return "Waiting";
    if (statusText == "paused") return "Paused";
    if (statusText == "complete") return "Complete";
    if (statusText == "installing") return "Installing";
    if (statusText == "waiting_install") return "Waiting for install";
    if (statusText == "installed") return "Installed";
    if (statusText == "bgft") return "Background install";
    if (statusText == "install_failed") return "Install failed";
    if (statusText == "error" || statusText == "failed_verify") return "Failed";
    return statusText;
}

const char* WebStatusWordClass(const std::string& statusText) {
    // Mirrors statusTextColor in ui_main.cpp (the Queue detail panel).
    if (statusText == "active" || statusText == "installing") return "info";
    if (statusText == "paused") return "warn";
    if (statusText == "installed") return "ok";
    if (statusText == "install_failed" || statusText == "error" ||
        statusText == "failed_verify") {
        return "bad";
    }
    return "dim";  // waiting / complete / others
}

const char* WebStatusBarClass(const std::string& statusText) {
    // Mirrors StatusColor in ui_main.cpp (progress fills).
    if (statusText == "complete" || statusText == "installed") return "ok";
    if (statusText == "error" || statusText == "failed_verify" ||
        statusText == "install_failed") {
        return "bad";
    }
    if (statusText == "paused") return "warn";
    if (statusText == "waiting" || statusText == "installing" ||
        statusText == "waiting_install" || statusText == "bgft") {
        return "info";
    }
    return "ok";  // active
}

int WebJobPercent(int64_t done, int64_t total) {
    if (total <= 0) return -1;
    long long pct = (long long)(100.0 * (double)done / (double)total);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return (int)pct;
}

std::string WebFormatBytes(long long bytes) {
    if (bytes < 0) return "unknown";
    char buf[64];
    if (bytes >= (1LL << 30)) {
        snprintf(buf, sizeof(buf), "%.2f GiB", bytes / 1073741824.0);
    } else if (bytes >= (1LL << 20)) {
        snprintf(buf, sizeof(buf), "%.1f MiB", bytes / 1048576.0);
    } else {
        snprintf(buf, sizeof(buf), "%lld B", bytes);
    }
    return buf;
}

std::string WebFormatSpeed(int bytesPerSec) { return WebFormatBytes(bytesPerSec) + "/s"; }

std::string WebFormatEta(int64_t done, int64_t total, int speed) {
    if (speed <= 0 || total <= done) return "";
    long long secs = (long long)((total - done) / speed);
    char buf[64];
    if (secs < 60) {
        snprintf(buf, sizeof(buf), "~%llds", secs);
    } else if (secs < 3600) {
        snprintf(buf, sizeof(buf), "~%lldm %02llds", secs / 60, secs % 60);
    } else {
        snprintf(buf, sizeof(buf), "~%lldh %02lldm", secs / 3600, (secs % 3600) / 60);
    }
    return buf;
}

}  // namespace litch::app
