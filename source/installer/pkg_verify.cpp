#include "installer/pkg_verify.h"

#include <stdio.h>

#include "platform/util_fs.h"

namespace litch::installer {

bool VerifyPkgFile(const std::string& path, std::string* error) {
    long long size = util::FileSize(path);
    if (size < 0) {
        if (error) *error = "Downloaded file not found";
        return false;
    }
    if (size < 4096) {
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
    if (n != 4 || magic[0] != 0x7F || magic[1] != 'C' || magic[2] != 'N' ||
        magic[3] != 'T') {
        if (error) *error = "PKG magic header mismatch (not a PS4 PKG file)";
        return false;
    }
    return true;
}

}  // namespace litch::installer
