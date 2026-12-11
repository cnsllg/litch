#pragma once

#include <string>

// Initial .pkg file verification before install (plan §10 step 1, rough version:
// Phase 3: magic header + minimum size; full header parsing in Phase 7).
namespace litch::installer {

// true when the file exists, is >= 4096 bytes, and has the PS4 PKG magic (0x7F 'C' 'N' 'T').
// On failure, *error receives a human-readable message.
bool VerifyPkgFile(const std::string& path, std::string* error);

}  // namespace litch::installer
