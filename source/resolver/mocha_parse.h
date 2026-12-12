#pragma once

#include <string>

// Pure Mocha (mocha.my) share parsing: no network, host-testable.
// The public API is https://api.mocha.my/api/shares/<token> returning
// {"share":{...}} (or {"publicShare":{...}}); downloads are gated by a
// Cloudflare Turnstile ticket, so this layer only reads metadata and
// the format=json download response shape.
namespace litch::resolver {

struct MochaShareInfo {
    std::string originalName;
    long long fileSize = -1;
    std::string mimeType;
    std::string status;  // ready|finalizing|failed|...
    bool passwordProtected = false;
    bool dmcaLocked = false;
    bool isActive = false;
};

// Extract the share token from mocha.my/share/<token> or
// api.mocha.my/api/shares/<token> URLs.
bool MochaExtractToken(const std::string& url, std::string* tokenOut);

// Parse the shares API response (either wrapper). False on malformed
// JSON / missing share object; errorOut gets the server "error" text
// when present.
bool MochaParseShareJson(const std::string& json, MochaShareInfo* infoOut,
                         std::string* errorOut);

// Parse a download?format=json response: {"url":"https://..."}.
bool MochaParseDownloadJson(const std::string& json, std::string* urlOut,
                            std::string* errorOut);

}  // namespace litch::resolver
