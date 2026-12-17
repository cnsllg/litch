#pragma once

#include <string>

// Pure helpers for the auto updater (host-tested, no curl/SDK
// dependencies): GitHub "latest release" manifest parsing and
// semver-style comparison. The network/thread orchestration lives
// in app/updater.*.
namespace litch::app {

// The app's own version, from the build (-DLITCH_VERSION, env.mk).
#ifndef LITCH_VERSION
#define LITCH_VERSION "0.0.0"
#endif
#ifndef LITCH_UPDATE_REPO
#define LITCH_UPDATE_REPO "cnsllg/litch"
#endif

inline const char* UpdateRepo() { return LITCH_UPDATE_REPO; }
inline const char* AppVersion() { return LITCH_VERSION; }

struct ReleaseInfo {
    std::string tag;    // "v1.2.3"
    std::string version;  // "1.2.3" (tag without the leading v)
    std::string pkgName;  // asset file name, e.g. Litch-v1.2.3.pkg
    std::string pkgUrl;   // asset download URL
    std::string sha256Name;
    std::string sha256Url;
    long long pkgSize = -1;
};

// Strip a leading "v" and keep a dotted numeric version
// ("v1.2.3" -> "1.2.3"). Returns "" when any part is not numeric.
std::string NormalizeVersion(const std::string& tag);

// -1 when a < b, 0 when equal, 1 when a > b. Missing components count
// as 0 ("1.2" == "1.2.0"). Non-numeric input compares as 0.0.0.
int CompareVersions(const std::string& a, const std::string& b);

// Parse the JSON of https://api.github.com/repos/<repo>/releases/latest.
// Picks the .pkg asset (preferring Litch-<tag>.pkg) and the matching
// .sha256 asset. False + reason when the JSON is malformed or has no
// usable .pkg asset.
bool ParseLatestReleaseJson(const std::string& json, ReleaseInfo* out, std::string* errorOut);

}  // namespace litch::app
