#pragma once

#include <string>

// Pure Vikingfile page parsing (plan section 7.2D): best-effort
// extraction of an already-issued direct link from the file page HTML.
// No network; host-testable.
namespace litch::resolver {

// Looks for, in order:
//   1. a "link":"https://..." JSON field,
//   2. an anchor whose class/id mentions "download-link" with a real
//      http(s) href,
//   3. any anchor href containing "/download/" on a vikingfile host.
bool VikingExtractDirectLink(const std::string& html, std::string* out);

}  // namespace litch::resolver
