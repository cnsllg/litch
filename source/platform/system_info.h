#pragma once

#include <string>

// Best-effort system identification for diagnostics (error reports,
// startup log): firmware version of the console. The struct layout is
// not fully trusted, so the raw fields are logged too and can be
// decoded from a log when the parsed string looks wrong.
namespace litch::platform {

struct FirmwareInfo {
    std::string version;  // trimmed VersionString, e.g. "11.00" ("" = unknown)
    std::string raw;      // rc + hex dump for layout debugging
};

FirmwareInfo GetFirmwareInfo();

}  // namespace litch::platform
