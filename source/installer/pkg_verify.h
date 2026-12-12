#pragma once

#include <string>

// .pkg verification and header parsing (plan section 10, Phase 7).
namespace litch::installer {

// true when the file exists, is >= 4096 bytes, and has the PS4 PKG magic (0x7F 'C' 'N' 'T').
// On failure, *error receives a human-readable message.
bool VerifyPkgFile(const std::string& path, std::string* error);

struct PkgInfo {
    std::string contentId;  // e.g. "IV0000-APOL00004_00-APOLLO0000000PS4"
    std::string titleId;    // e.g. "APOL00004" (content-id segment 7..15)
    long long fileSize = -1;
};

// Parse the PKG header: magic plus the 36-byte ASCII content-id at
// offset 0x40 (layout verified against real packages on console).
// Returns false with a human-readable message when the file is not a
// structurally valid PKG.
bool ParsePkgHeader(const std::string& path, PkgInfo* out, std::string* error);

}  // namespace litch::installer
