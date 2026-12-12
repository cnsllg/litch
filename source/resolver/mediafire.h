#pragma once

#include <string>

#include "resolver/resolver.h"

// MediaFire resolver (plan section 7.2C): page scraping per the MLTB
// pattern, password POST via the "url::password" convention, and
// recursive folder expansion through API 1.5.
namespace litch::resolver {

Result ResolveMediaFire(const std::string& url, const std::string& password,
                        download::HttpFetcher& fetcher, const std::string& host);
Result ResolveMediaFireFolder(const std::string& url, const std::string& password,
                              download::HttpFetcher& fetcher, const std::string& host);

}  // namespace litch::resolver
