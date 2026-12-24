#pragma once

#include <cstdint>
#include <string>

// Pure helpers for the web control pages (login code, job status words
// and formatting). No PS4 SDK or HTTP dependencies, so host tests can
// cover them. The status word/color mapping mirrors ui_main.cpp's
// JobStatusWord/StatusColor; keep the two in sync.
namespace litch::app {

// Web login code state: a 6-digit code shown on the TV, rotating every
// 5 minutes. After 5 wrong entries the current code is locked until it
// rotates. Sessions outlive a rotation once established.
struct WebAccessState {
    std::string code;
    long long expiryEpoch = 0;
    int failures = 0;
};

// Returns the live code, installing freshCode (5-minute window) when
// there is none or the old one expired. freshCode is only used then.
std::string EnsureWebAccessCode(WebAccessState* state, long long nowEpoch,
                                const std::string& freshCode);
// True when entered matches the live code and it is not locked out.
bool CheckWebAccessCode(WebAccessState* state, const std::string& entered,
                        long long nowEpoch);
bool WebAccessLocked(const WebAccessState& state, long long nowEpoch);
// "<code> (expires in m:ss)" for the TV Settings screen, "" when none.
std::string WebAccessCodeText(const WebAccessState& state, long long nowEpoch);

// Host part of a URL for display: strips path, query, userinfo, port and
// any "::password" suffix, so no credential material ever reaches a page.
std::string WebHostLabel(const std::string& url);

// Status -> English source string for app::T (same words as the TV UI).
std::string WebStatusWordKey(const std::string& statusText);
// CSS class names for the status word color / progress bar fill.
const char* WebStatusWordClass(const std::string& statusText);
const char* WebStatusBarClass(const std::string& statusText);

int WebJobPercent(int64_t done, int64_t total);  // -1 when total unknown
std::string WebFormatBytes(long long bytes);
std::string WebFormatSpeed(int bytesPerSec);
std::string WebFormatEta(int64_t done, int64_t total, int speed);

}  // namespace litch::app
