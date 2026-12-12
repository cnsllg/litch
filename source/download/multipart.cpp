#include "download/multipart.h"

#include <string.h>

namespace litch::download {
namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsAlnum(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

std::string LowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return out;
}

}  // namespace

bool ParseMultipartName(const std::string& filename, MultipartInfo* out) {
    if (out) *out = MultipartInfo{};
    if (filename.size() < 6) return false;

    // Pattern A: ".part<N>.<ext>"
    {
        size_t dotPart = LowerAscii(filename).rfind(".part");
        if (dotPart != std::string::npos && dotPart > 0) {
            size_t i = dotPart + 5;
            size_t digitsStart = i;
            int index = 0;
            while (i < filename.size() && IsDigit(filename[i])) {
                index = index * 10 + (filename[i] - '0');
                ++i;
            }
            bool hasDigits = i > digitsStart;
            bool hasExt = i < filename.size() && filename[i] == '.' &&
                          i + 1 < filename.size();
            bool extOk = hasExt;
            if (hasExt) {
                for (size_t j = i + 1; j < filename.size(); ++j) {
                    if (!IsAlnum(filename[j])) extOk = false;
                }
            }
            if (hasDigits && hasExt && extOk) {
                if (out) {
                    out->isPart = true;
                    out->groupKey =
                        filename.substr(0, dotPart) + filename.substr(i);
                    out->partIndex = index;
                }
                return true;
            }
        }
    }

    // Pattern B: trailing ".NNN" (exactly three digits)
    {
        size_t dot = filename.rfind('.');
        if (dot != std::string::npos && dot > 0 && filename.size() - dot == 4 &&
            IsDigit(filename[dot + 1]) && IsDigit(filename[dot + 2]) &&
            IsDigit(filename[dot + 3])) {
            int index = (filename[dot + 1] - '0') * 100 + (filename[dot + 2] - '0') * 10 +
                        (filename[dot + 3] - '0');
            if (out) {
                out->isPart = true;
                out->groupKey = filename.substr(0, dot);
                out->partIndex = index;
            }
            return true;
        }
    }
    return false;
}

std::string MultipartSortKey(const std::string& filename) {
    MultipartInfo info;
    if (!ParseMultipartName(filename, &info)) return filename;
    char padded[16];
    snprintf(padded, sizeof(padded), "%06d", info.partIndex);
    return info.groupKey + "/" + padded;
}

}  // namespace litch::download
