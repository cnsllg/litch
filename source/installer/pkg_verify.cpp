#include "installer/pkg_verify.h"

#include <stdio.h>
#include <string.h>

#include "platform/util_fs.h"

namespace litch::installer {
namespace {

constexpr long long kMinPkgSize = 4096;
constexpr long kContentIdOffset = 0x40;
constexpr size_t kContentIdLength = 36;

bool HasPkgMagic(const unsigned char* data, size_t n) {
    return n >= 4 && data[0] == 0x7F && data[1] == 'C' && data[2] == 'N' && data[3] == 'T';
}

}  // namespace

bool VerifyPkgFile(const std::string& path, std::string* error) {
    long long size = util::FileSize(path);
    if (size < 0) {
        if (error) *error = "Downloaded file not found";
        return false;
    }
    if (size < kMinPkgSize) {
        if (error) *error = "File too small to be a .pkg (" +
                             std::to_string(size) + " byte)";
        return false;
    }
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        if (error) *error = "Downloaded file could not be opened";
        return false;
    }
    unsigned char magic[4] = {0, 0, 0, 0};
    size_t n = fread(magic, 1, 4, f);
    fclose(f);
    if (n != 4 || !HasPkgMagic(magic, n)) {
        if (error) *error = "PKG magic header mismatch (not a PS4 PKG file)";
        return false;
    }
    return true;
}

bool ParsePkgHeader(const std::string& path, PkgInfo* out, std::string* error) {
    long long size = util::FileSize(path);
    if (size < 0) {
        if (error) *error = "Downloaded file not found";
        return false;
    }
    if (size < kMinPkgSize) {
        if (error) *error = "File too small to be a .pkg (" +
                             std::to_string(size) + " byte)";
        return false;
    }
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        if (error) *error = "Downloaded file could not be opened";
        return false;
    }
    unsigned char head[kContentIdOffset + kContentIdLength];
    size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    if (n != sizeof(head) || !HasPkgMagic(head, n)) {
        if (error) *error = "PKG magic header mismatch (not a PS4 PKG file)";
        return false;
    }

    std::string contentId(reinterpret_cast<const char*>(head + kContentIdOffset),
                          kContentIdLength);
    size_t nul = contentId.find('\0');
    if (nul != std::string::npos) contentId.resize(nul);
    // Layout "XX0000-TTTTTTTTT_00-...": '-' at 6, '_' at 16, title-id is
    // the 9 characters between them. Verified against real packages.
    if (contentId.size() < 18 || contentId[6] != '-' || contentId[16] != '_') {
        if (error) *error = "PKG header has no valid content id";
        return false;
    }
    if (out) {
        out->contentId = contentId;
        out->titleId = contentId.substr(7, 9);
        out->fileSize = size;
    }
    return true;
}

}  // namespace litch::installer
