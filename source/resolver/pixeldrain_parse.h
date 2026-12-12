#pragma once

#include <string>
#include <vector>

// Pure Pixeldrain API response parsing (plan section 7.2B): no network,
// host-testable. API envelope: {"success":bool, ...} on success, or
// {"success":false,"value":"<error code>","message":"..."} on failure.
namespace litch::resolver {

struct PixeldrainFileInfo {
    std::string id;
    std::string name;
    long long size = -1;
    std::string availability;          // "" = downloadable normally
    std::string availabilityMessage;
    bool canDownload = true;
    bool hasCanDownload = false;
};

struct PixeldrainListEntry {
    std::string id;
    std::string name;
    long long size = -1;
};

// Extract the API error (value/message) from a failure envelope.
// Returns false when the body is not a Pixeldrain error envelope.
bool PixeldrainParseError(const std::string& json, std::string* valueOut,
                          std::string* messageOut);

// Parse GET /api/file/<id>/info. On failure returns false and fills the
// error outputs (when non-null).
bool PixeldrainParseFileInfo(const std::string& json, PixeldrainFileInfo* infoOut,
                             std::string* errorValueOut, std::string* errorMessageOut);

// Parse GET /api/list/<id> (title + files array).
bool PixeldrainParseList(const std::string& json, std::string* titleOut,
                         std::vector<PixeldrainListEntry>* filesOut,
                         std::string* errorValueOut, std::string* errorMessageOut);

// Recognize viewer/API URL forms and extract the id:
//   /u/<id> (file)  /api/file/<id> (file)
//   /l/<id> (list)  /api/list/<id> (list)
// Returns false for other forms (e.g. /d/<id> shared filesystem links).
bool PixeldrainExtractId(const std::string& url, bool* isListOut, std::string* idOut);

}  // namespace litch::resolver
