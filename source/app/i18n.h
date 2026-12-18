#pragma once

#include <atomic>
#include <string>
#include <utility>
#include <vector>

// UI localization (English source strings + compiled-in catalogs).
// English text is the lookup key, so a missing translation falls back
// to the English string itself - never to an empty label. Only display
// text goes through T()/TF(): log lines, persisted job statuses and
// technical identifiers stay English on purpose (diagnostics must be
// stable across languages).
namespace litch::app {

enum class Language { English = 0, Indonesian = 1 };

void SetLanguage(Language lang);  // thread-safe, applies immediately
Language GetLanguage();
const char* LanguageCode(Language lang);  // "en" / "id"
bool ParseLanguage(const std::string& code, Language* out);

// Translate an English source string (returns key itself when the
// current language has no entry).
const char* T(const char* key);

// Translate then format with printf-style arguments (placeholders keep
// their order from the English source).
std::string TF(const char* key, ...);

// The Indonesian catalog as (English, Indonesian) pairs; exposed for the
// host tests (duplicate keys, empty translations, coverage listing).
std::vector<std::pair<std::string, std::string>> CatalogEntries();

}  // namespace litch::app
