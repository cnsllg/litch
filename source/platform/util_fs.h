#pragma once

#include <string>
#include <vector>

// Host+PS4 filesystem utilities (POSIX). Deliberately avoids struct stat
// for file sizes: its layout proved misaligned in the app TU on PS4
// (st_size read st_blocks — Spike S1 finding).
namespace litch::util {

// mkdir -p for one directory (all parents created). Idempotent.
bool EnsureDir(const std::string& path);

// Atomic write: write to "<path>.tmp" then rename to path.
bool WriteFileAtomic(const std::string& path, const std::string& data);

bool ReadFile(const std::string& path, std::string* out);
bool FileExists(const std::string& path);

// File size via fopen+fseeko/ftello; -1 when missing.
long long FileSize(const std::string& path);

// Free space (bytes) on the filesystem containing dir; -1 on failure or
// when the statvfs fields fail sanity checks (the struct layout is not
// trusted on PS4 — same lesson class as struct stat st_size).
long long FreeSpaceBytes(const std::string& dir);

// Raw statvfs/statfs dump lines for diagnosing the layout on console.
// Each returned string fits one log line.
std::vector<std::string> DebugFsDump(const std::string& dir);

// getfsstat (395) mount-list probe with a sentinel-filled oversized
// buffer: reports the return count, bytes actually written, and where
// "/user"/"/data" mount names land, to measure the kernel struct stride.
std::vector<std::string> DebugMountListDump(const std::string& dir);

// Drop a URL's query string for logging (signed URLs carry credentials
// there): "https://h/p?token=x&e=1" -> "https://h/p?...".
std::string StripUrlQuery(const std::string& url);

// Mask passwords in a URL for logging: the "url::password" convention
// (full URL is forwarded intact to the resolver, never the log) and
// userinfo passwords ("://user:pass@host"). Non-URL text passes through.
std::string RedactUrlPassword(const std::string& url);

// Standard Base64 (with padding). Decode returns "" on invalid input
// and tolerates missing padding / whitespace (MediaFire scrambled URLs).
std::string Base64Encode(const std::string& input);
std::string Base64Decode(const std::string& input);

// Sanitize server/host file names: basename only, chars outside
// [A-Za-z0-9._\- ] -> '_', no leading dots/spaces. Empty -> "download".
std::string SanitizeFilename(const std::string& input);

// Map an app-view path to the physical storage path the BGFT install
// service expects: "/data/<rest>" -> "/user/data/<rest>" (an already
// physical "/user/data/<rest>" passes through). Returns false for
// paths outside /data with no physical equivalent.
bool ToStoragePath(const std::string& appPath, std::string* out);

// Parse mountpoint names (f_mntonname @384, stride 472) out of a raw
// kernel statfs list buffer (getfsstat output). Pure; host-tested.
std::vector<std::string> ParseMountNames(const std::string& buf, int count);

// All currently mounted filesystem paths (getfsstat syscall 395 on
// PS4; empty on host). Used to enumerate attached USB disks.
std::vector<std::string> MountedPaths();

}  // namespace litch::util
