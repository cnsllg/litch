#pragma once

#include <string>

#include "resolver/resolver.h"
#include "resolver/rootz_parse.h"

// Rootz.so resolver. Short links "https://www.rootz.so/d/<id>" are
// rewritten to the site's own proxy-download endpoint, which answers 302
// with a freshly signed R2 URL - so keeping the proxy URL as the download
// URL keeps the signature fresh on every request.
namespace litch::resolver {

Result ResolveRootz(const std::string& url, download::HttpFetcher& fetcher,
                    const std::string& host);

}  // namespace litch::resolver
