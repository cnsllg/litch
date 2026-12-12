#pragma once

#include <string>

#include "resolver/resolver.h"

// Mocha (mocha.my) resolver (plan section 7.2D pattern, §7.4 captcha
// rule): share metadata comes from the public API, but downloading is
// gated by a Cloudflare Turnstile ticket that only a browser can
// obtain. When the download endpoint refuses without a ticket this
// returns NeedsBrowser with instructions instead of pretending a
// bypass exists.
namespace litch::resolver {

Result ResolveMocha(const std::string& url, const std::string& password,
                    download::HttpFetcher& fetcher, const std::string& host);

}  // namespace litch::resolver
