#include "resolver/mocha.h"

#include "app/logger.h"
#include "platform/util_fs.h"
#include "resolver/mocha_parse.h"

namespace litch::resolver {
namespace {

const char* kApiBase = "https://api.mocha.my";

Result MakeError(const std::string& host, const std::string& message) {
    Result r;
    r.kind = Kind::Error;
    r.host = host;
    r.message = message;
    return r;
}

std::string UrlEncodeComponent(const std::string& s) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (safe) {
            out += (char)c;
        } else {
            out += '%';
            out += kHex[(c >> 4) & 0xF];
            out += kHex[c & 0xF];
        }
    }
    return out;
}

std::string UrlBasename(const std::string& url) {
    std::string u = url;
    size_t cut = u.find_first_of("?#");
    if (cut != std::string::npos) u = u.substr(0, cut);
    size_t slash = u.find_last_of('/');
    return slash == std::string::npos ? u : u.substr(slash + 1);
}

Result NeedsBrowser(const std::string& host, const std::string& originalName,
                    bool passwordProtected) {
    std::string name = util::SanitizeFilename(originalName);
    std::string message;
    if (!originalName.empty() && name != "download") {
        message = "Mocha file '" + name + "' requires a browser verification";
    } else {
        message = "Mocha requires a browser verification";
    }
    message += " (Turnstile) before downloading";
    if (passwordProtected) message += " and its password";
    message +=
        ". Open the link in a browser, pass the verification, copy the direct "
        "download link from the browser's Downloads tab, then send that direct "
        "link to the bot.";
    Result r;
    r.kind = Kind::NeedsBrowser;
    r.host = host;
    r.message = message;
    return r;
}

}  // namespace

Result ResolveMocha(const std::string& url, const std::string& password,
                    download::HttpFetcher& fetcher, const std::string& host) {
    std::string token;
    if (!MochaExtractToken(url, &token)) {
        return MakeError(host, "Not a Mocha share link.");
    }
    const std::string shareUrl = std::string(kApiBase) + "/api/shares/" + token;

    download::FetchResult fr = fetcher.Get(shareUrl, {}, 30);
    MochaShareInfo info;
    std::string parseError;
    if (!MochaParseShareJson(fr.body, &info, &parseError)) {
        if (fr.httpCode == 404) {
            return MakeError(host, "Mocha share not found (the link may have expired or been deleted).");
        }
        std::string msg = parseError.empty() ? parseError : fr.error;
        if (msg.empty() || msg == "Unexpected Mocha response") {
            msg = "Failed to load Mocha share: " + fr.error;
        }
        return MakeError(host, msg);
    }
    if (info.dmcaLocked) {
        return MakeError(host, "This Mocha file is locked and cannot be downloaded.");
    }
    if (!info.isActive) {
        return MakeError(host, "This Mocha share is no longer active (it may have expired).");
    }
    if (info.status == "finalizing") {
        return MakeError(host, "Mocha is still processing this file. Try again in a few minutes.");
    }
    if (info.status == "failed") {
        return MakeError(host, "Mocha processing failed for this file.");
    }

    std::string accessToken;
    if (info.passwordProtected) {
        if (password.empty()) {
            return NeedsBrowser(host, info.originalName, true);
        }
        std::string body = "{\"password\":\"" + password + "\"}";
        // Password is sent only in the request body (never logged).
        download::FetchResult pf =
            fetcher.PostJson(shareUrl + "/verify-password", body, 30);
        if (!pf.ok) {
            return MakeError(host, "Wrong Mocha password or the share is unavailable.");
        }
        // accessToken is read without logging the response body.
        size_t keyPos = pf.body.find("\"accessToken\"");
        if (keyPos != std::string::npos) {
            size_t q1 = pf.body.find('"', pf.body.find(':', keyPos));
            if (q1 != std::string::npos) {
                size_t q2 = pf.body.find('"', q1 + 1);
                if (q2 != std::string::npos) accessToken = pf.body.substr(q1 + 1, q2 - q1 - 1);
            }
        }
        if (accessToken.empty()) {
            return MakeError(host, "Mocha password was accepted but no access token was issued.");
        }
    }

    // Best effort: ask for a download-manager link. Without a Turnstile
    // ticket the API answers 403 "Verification required" (verified live),
    // which maps to the NeedsBrowser instructions below.
    std::string downloadUrl = shareUrl + "/download?format=json";
    if (!accessToken.empty()) {
        downloadUrl += "&accessToken=" + UrlEncodeComponent(accessToken);
    }
    download::FetchResult dr = fetcher.Get(downloadUrl, {}, 30);
    std::string direct;
    std::string downloadError;
    if (dr.ok && MochaParseDownloadJson(dr.body, &direct, &downloadError)) {
        download::PreflightResult pre = fetcher.Preflight(direct, {});
        if (pre.ok) {
            Result r;
            r.kind = Kind::Direct;
            r.host = host;
            r.url = pre.finalUrl.empty() ? direct : pre.finalUrl;
            r.sourceUrl = url;
            std::string name = !info.originalName.empty() ? info.originalName
                               : !pre.filename.empty()     ? pre.filename
                                                           : UrlBasename(direct);
            r.filename = util::SanitizeFilename(name);
            r.size = info.fileSize >= 0 ? info.fileSize : pre.size;
            return r;
        }
        app::GetLogger().Warn("mocha: download link for %s failed preflight: %s",
                              util::SanitizeFilename(info.originalName).c_str(),
                              pre.error.c_str());
    } else {
        app::GetLogger().Info("mocha: download link refused for %s (%s)",
                              util::SanitizeFilename(info.originalName).c_str(),
                              downloadError.c_str());
    }
    return NeedsBrowser(host, info.originalName, info.passwordProtected);
}

}  // namespace litch::resolver
