#pragma once

#include <string>

#include "resolver/resolver.h"

// Pixeldrain resolver (plan section 7.2B): file info + list expansion
// over the official API, with the user's API key when configured.
namespace litch::resolver {

Result ResolvePixeldrain(const std::string& url, const std::string& apiKey,
                         download::HttpFetcher& fetcher, const std::string& host);

}  // namespace litch::resolver
