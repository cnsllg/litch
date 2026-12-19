#pragma once

#include <string>

// Pure parsing for Rootz.so short links (host-testable, no curl/SDK
// dependencies): "https://www.rootz.so/d/<id>" -> "<id>".
namespace litch::resolver {

inline bool RootzShortId(const std::string& url, std::string* idOut) {
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return false;
    const size_t slash = url.find('/', scheme + 3);
    if (slash == std::string::npos) return false;
    std::string path = url.substr(slash);
    const size_t cut = path.find_first_of("?#");
    if (cut != std::string::npos) path = path.substr(0, cut);
    const std::string prefix = "/d/";
    if (path.rfind(prefix, 0) != 0) return false;
    const std::string id = path.substr(prefix.size());
    if (id.empty() || id.find('/') != std::string::npos) return false;
    if (idOut) *idOut = id;
    return true;
}

}  // namespace litch::resolver
