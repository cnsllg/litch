#pragma once

#include <string>
#include <vector>

#include <stdint.h>

// Pure MediaFire page/API parsing (plan section 7.2C): no network,
// host-testable. Extraction follows the documented page patterns
// (downloadButton anchor, aria-label="Download file", data-scrambled-url
// base64 variant, direct download*.mediafire.com hrefs).
namespace litch::resolver {

// Find the direct download URL on a MediaFire file page. Handles
// protocol-relative hrefs by adding https:. Returns false when no
// usable link is present (password page, removed file, ...).
bool MediaFireExtractDirectLink(const std::string& html, std::string* out);

// True when the page is the password-entry form (field "downloadp").
bool MediaFirePageNeedsPassword(const std::string& html);

bool MediaFireIsDirectCdnUrl(const std::string& url);
bool MediaFireIsFolderUrl(const std::string& url);
std::string MediaFireExtractFolderKey(const std::string& url);

struct MediaFireFolderFile {
    std::string quickkey;
    std::string filename;
    long long size = -1;
};

struct MediaFireFolderEntry {
    std::string key;
    std::string name;
};

// API 1.5 folder/get_info.php response: folder title only.
bool MediaFireParseFolderInfo(const std::string& json, std::string* titleOut,
                              std::string* errorOut);

// API 1.5 folder/get_content.php response: files[] + folders[] of one chunk.
bool MediaFireParseFolderContent(const std::string& json,
                                 std::vector<MediaFireFolderFile>* filesOut,
                                 std::vector<MediaFireFolderEntry>* foldersOut,
                                 int* chunkNumberOut, int* chunkCountOut,
                                 std::string* errorOut);

}  // namespace litch::resolver
