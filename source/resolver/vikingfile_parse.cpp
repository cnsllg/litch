#include "resolver/vikingfile_parse.h"

#include <string.h>

namespace litch::resolver {
namespace {

std::string LowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return out;
}

bool StartsWith(const std::string& s, const char* prefix) {
    size_t n = strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

// Read a quoted attribute value from a tag segment (case-insensitive name).
bool TagAttr(const std::string& tag, const std::string& lowerTag, const char* name,
             std::string* valueOut) {
    std::string needle = std::string(name) + "=";
    size_t pos = lowerTag.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < tag.size() && (tag[pos] == ' ' || tag[pos] == '\t')) ++pos;
    if (pos >= tag.size() || (tag[pos] != '"' && tag[pos] != '\'')) return false;
    char quote = tag[pos++];
    size_t end = tag.find(quote, pos);
    if (end == std::string::npos) return false;
    *valueOut = tag.substr(pos, end - pos);
    return true;
}

std::string UnescapeAmp(const std::string& s) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (s.compare(i, 5, "&amp;") == 0) {
            out += '&';
            i += 5;
        } else {
            out += s[i++];
        }
    }
    return out;
}

bool ExtractJsonLinkField(const std::string& html, std::string* out) {
    size_t pos = 0;
    while (true) {
        size_t key = html.find("\"link\"", pos);
        if (key == std::string::npos) return false;
        size_t colon = html.find(':', key + 6);
        if (colon == std::string::npos) return false;
        size_t q1 = html.find('"', colon);
        if (q1 == std::string::npos) return false;
        size_t q2 = html.find('"', q1 + 1);
        if (q2 == std::string::npos) return false;
        std::string value = html.substr(q1 + 1, q2 - q1 - 1);
        if (StartsWith(value, "http://") || StartsWith(value, "https://")) {
            *out = value;
            return true;
        }
        pos = q2 + 1;
    }
}

}  // namespace

bool VikingExtractDirectLink(const std::string& html, std::string* out) {
    if (ExtractJsonLinkField(html, out)) return true;

    std::string byClass;
    std::string byPath;
    size_t pos = 0;
    while (pos < html.size()) {
        size_t lt = html.find('<', pos);
        if (lt == std::string::npos) break;
        size_t gt = html.find('>', lt);
        if (gt == std::string::npos) break;
        std::string tag = html.substr(lt, gt - lt + 1);
        std::string lowerTag = LowerAscii(tag);
        pos = gt + 1;
        if (lowerTag.rfind("<a", 0) != 0) continue;

        std::string href;
        if (!TagAttr(tag, lowerTag, "href", &href)) continue;
        href = UnescapeAmp(href);
        if (!StartsWith(href, "http://") && !StartsWith(href, "https://")) continue;

        if (byClass.empty() && lowerTag.find("download-link") != std::string::npos) {
            byClass = href;
        }
        if (byPath.empty() && href.find("/download/") != std::string::npos &&
            href.find("vikingfile") != std::string::npos) {
            byPath = href;
        }
    }
    if (!byClass.empty()) {
        *out = byClass;
        return true;
    }
    if (!byPath.empty()) {
        *out = byPath;
        return true;
    }
    return false;
}

}  // namespace litch::resolver
