#include "resolver/mediafire.h"

#include "app/logger.h"
#include "platform/util_fs.h"
#include "resolver/mediafire_parse.h"

namespace litch::resolver {
namespace {

const std::vector<std::string> kReferer = {"Referer: https://www.mediafire.com/"};
constexpr int kMaxFolderItems = 200;
constexpr int kMaxFolderDepth = 3;

Result MakeError(const std::string& host, const std::string& message) {
    Result r;
    r.kind = Kind::Error;
    r.host = host;
    r.message = message;
    return r;
}

bool StartsWith(const std::string& s, const char* prefix) {
    size_t n = strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

std::string HostOfUrl(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 3);
    size_t slash = rest.find('/');
    std::string host = slash == std::string::npos ? rest : rest.substr(0, slash);
    for (char& c : host) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return host;
}

std::string UrlBasename(const std::string& url) {
    std::string u = url;
    size_t cut = u.find_first_of("?#");
    if (cut != std::string::npos) u = u.substr(0, cut);
    size_t slash = u.find_last_of('/');
    return slash == std::string::npos ? u : u.substr(slash + 1);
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

// Preflight a resolved CDN link and build the Direct result. The
// Referer policy header travels with the job (plan section 7.3).
Result DirectFromLink(const std::string& directUrl, const std::string& pageUrl,
                      download::HttpFetcher& fetcher, const std::string& host) {
    download::PreflightResult pre = fetcher.Preflight(directUrl, kReferer);
    if (!pre.ok) {
        return MakeError(host, "MediaFire download link could not be verified: " + pre.error);
    }
    Result r;
    r.kind = Kind::Direct;
    r.host = host;
    r.url = pre.finalUrl.empty() ? directUrl : pre.finalUrl;
    r.sourceUrl = pageUrl;
    std::string name = pre.filename.empty() ? UrlBasename(directUrl) : pre.filename;
    r.filename = util::SanitizeFilename(name);
    r.size = pre.size;
    r.headers = kReferer;
    r.maxConnections = 0;  // MediaFire CDN supports the user split (7.3)
    return r;
}

// Resolve one MediaFire file page (also used per file inside folders).
Result ResolveMediaFirePage(const std::string& pageUrl, const std::string& password,
                            download::HttpFetcher& fetcher, const std::string& host) {
    std::string currentUrl = pageUrl;
    // Bounded: first the page itself, then at most one intermediate
    // www.mediafire.com "continue/repair" layer (plan section 7.2C).
    for (int attempt = 0; attempt < 2; ++attempt) {
        download::FetchResult fr = fetcher.Get(currentUrl, kReferer, 30);
        if (!fr.ok) {
            std::string msg = fr.httpCode == 404
                                  ? "MediaFire file not found (the link may have been deleted)."
                                  : "Failed to load MediaFire page: " + fr.error;
            return MakeError(host, msg);
        }

        std::string direct;
        bool found = MediaFireExtractDirectLink(fr.body, &direct);
        if (!found && MediaFirePageNeedsPassword(fr.body)) {
            if (password.empty()) {
                return MakeError(
                    host, "This MediaFire file is password-protected. Send it as "
                          "<url>::<password> (in Telegram: /add https://...::password).");
            }
            download::FetchResult pf = fetcher.PostForm(
                currentUrl, "downloadp=" + UrlEncodeComponent(password), kReferer, 30);
            if (pf.body.empty() && !pf.ok) {
                return MakeError(host, "Failed to submit the MediaFire password: " + pf.error);
            }
            found = MediaFireExtractDirectLink(pf.body, &direct);
            if (!found) {
                return MakeError(host, "Wrong password or the file is unavailable on MediaFire.");
            }
        }
        if (!found) {
            return MakeError(host, "Could not find a download link on the MediaFire page "
                                   "(file removed or browser verification required).");
        }

        const std::string directHost = HostOfUrl(direct);
        const bool intermediate = directHost == "www.mediafire.com";
        if (intermediate && attempt == 0) {
            currentUrl = direct;  // continue/repair layer: follow once
            continue;
        }
        return DirectFromLink(direct, pageUrl, fetcher, host);
    }
    return MakeError(host, "MediaFire download link could not be resolved.");
}

struct FolderWork {
    std::string key;
    std::string relativePath;
    int depth = 0;
};

}  // namespace

Result ResolveMediaFire(const std::string& url, const std::string& password,
                        download::HttpFetcher& fetcher, const std::string& host) {
    // Already a direct CDN link (download<N>.mediafire.com/...).
    if (MediaFireIsDirectCdnUrl(url)) {
        return DirectFromLink(url, url, fetcher, host);
    }
    return ResolveMediaFirePage(url, password, fetcher, host);
}

Result ResolveMediaFireFolder(const std::string& url, const std::string& password,
                              download::HttpFetcher& fetcher, const std::string& host) {
    const std::string rootKey = MediaFireExtractFolderKey(url);
    if (rootKey.empty()) return MakeError(host, "Could not read the MediaFire folder key from the link.");

    const std::string infoUrl = "https://www.mediafire.com/api/1.5/folder/get_info.php";
    const std::string contentUrl = "https://www.mediafire.com/api/1.5/folder/get_content.php";

    std::string title;
    {
        download::FetchResult fr = fetcher.PostForm(
            infoUrl, "folder_key=" + rootKey + "&response_json=true", kReferer, 30);
        if (fr.ok) {
            std::string ignoredError;
            MediaFireParseFolderInfo(fr.body, &title, &ignoredError);
        }
    }

    Result folder;
    folder.kind = Kind::Folder;
    folder.host = host;
    folder.headers = kReferer;
    if (!title.empty()) folder.message = title;

    std::vector<FolderWork> work{{rootKey, "", 0}};
    int skippedFiles = 0;
    for (size_t wi = 0; wi < work.size() && (int)folder.items.size() < kMaxFolderItems; ++wi) {
        const FolderWork current = work[wi];
        for (int chunk = 1;; ++chunk) {
            std::string form = "folder_key=" + current.key +
                               "&content_type=all&chunk=" + std::to_string(chunk) +
                               "&response_json=true";
            download::FetchResult fr = fetcher.PostForm(contentUrl, form, kReferer, 30);
            if (!fr.ok) {
                return MakeError(host, "MediaFire folder API failed: " + fr.error);
            }
            std::vector<MediaFireFolderFile> files;
            std::vector<MediaFireFolderEntry> subfolders;
            int chunkNumber = 1;
            int chunkCount = 1;
            std::string apiError;
            if (!MediaFireParseFolderContent(fr.body, &files, &subfolders, &chunkNumber,
                                             &chunkCount, &apiError)) {
                return MakeError(host, apiError.empty() ? "Unexpected MediaFire folder response."
                                                        : apiError);
            }

            for (const auto& file : files) {
                if ((int)folder.items.size() >= kMaxFolderItems) break;
                std::string pageUrl = "https://www.mediafire.com/file/" + file.quickkey + "/" +
                                      UrlEncodeComponent(file.filename);
                Result item = ResolveMediaFirePage(pageUrl, password, fetcher, host);
                if (item.kind != Kind::Direct) {
                    ++skippedFiles;
                    app::GetLogger().Warn("mediafire folder: skipped %s (%s)",
                                          util::SanitizeFilename(file.filename).c_str(),
                                          item.message.c_str());
                    continue;
                }
                item.relativePath = current.relativePath;
                if (item.filename.empty()) item.filename = util::SanitizeFilename(file.filename);
                folder.items.push_back(item);
            }

            if (current.depth < kMaxFolderDepth) {
                for (const auto& sub : subfolders) {
                    FolderWork next;
                    next.key = sub.key;
                    next.relativePath = current.relativePath.empty()
                                             ? sub.name
                                             : current.relativePath + "/" + sub.name;
                    next.depth = current.depth + 1;
                    work.push_back(next);
                }
            }
            if (chunk >= chunkCount) break;
        }
    }

    if (folder.items.empty()) {
        return MakeError(host, "This MediaFire folder is empty or could not be read.");
    }
    if (skippedFiles > 0) {
        app::GetLogger().Warn("mediafire folder: %d file(s) could not be resolved, skipped",
                              skippedFiles);
    }
    return folder;
}

}  // namespace litch::resolver
