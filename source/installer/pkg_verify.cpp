#include "installer/pkg_verify.h"

#include <stdio.h>

#include "platform/util_fs.h"

namespace litch::installer {

bool VerifyPkgFile(const std::string& path, std::string* error) {
    long long size = util::FileSize(path);
    if (size < 0) {
        if (error) *error = "File hasil unduhan tidak ditemukan";
        return false;
    }
    if (size < 4096) {
        if (error) *error = "File terlalu kecil untuk .pkg (" +
                            std::to_string(size) + " byte)";
        return false;
    }
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        if (error) *error = "File hasil unduhan tidak bisa dibuka";
        return false;
    }
    unsigned char magic[4] = {0, 0, 0, 0};
    size_t n = fread(magic, 1, 4, f);
    fclose(f);
    if (n != 4 || magic[0] != 0x7F || magic[1] != 'C' || magic[2] != 'N' ||
        magic[3] != 'T') {
        if (error) *error = "Magic header .pkg tidak cocok (file bukan PKG PS4)";
        return false;
    }
    return true;
}

}  // namespace litch::installer
