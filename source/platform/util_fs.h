#pragma once

#include <string>

// Host+PS4 filesystem utilities (POSIX). Deliberately avoids struct stat
// for file sizes: its layout proved misaligned in the app TU on PS4
// (st_size membaca st_blocks — temuan Spike S1).
namespace litch::util {

// mkdir -p for one directory (all parents created). Idempotent.
bool EnsureDir(const std::string& path);

// Atomic write: write to "<path>.tmp" then rename to path.
bool WriteFileAtomic(const std::string& path, const std::string& data);

bool ReadFile(const std::string& path, std::string* out);
bool FileExists(const std::string& path);

// File size via fopen+fseeko/ftello; -1 when missing.
long long FileSize(const std::string& path);

// Free space (bytes) on the filesystem containing dir; -1 on failure.
long long FreeSpaceBytes(const std::string& dir);

// Sanitize server/host file names: basename only, chars outside
// [A-Za-z0-9._\- ] -> '_', no leading dots/spaces. Empty -> "download".
std::string SanitizeFilename(const std::string& input);

}  // namespace litch::util
