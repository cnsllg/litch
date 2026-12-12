#pragma once

#include <string>

#include "resolver/resolver.h"

// Vikingfile resolver (plan section 7.2D): the site only issues direct
// links after a Turnstile check in a browser, so this is best-effort
// extraction with a NeedsBrowser fallback. A pasted direct link gets
// the single-connection + Referer policy.
namespace litch::resolver {

Result ResolveVikingfile(const std::string& url, download::HttpFetcher& fetcher,
                         const std::string& host);

}  // namespace litch::resolver
