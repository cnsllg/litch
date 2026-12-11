#include "platform/util_fs.h"

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace litch::util {

bool EnsureDir(const std::string& path) {
    if (path.empty()) return false;
    std::string cur;
    size_t i = 0;
    if (path[0] == '/') {
        cur = "/";
        i = 1;
    }
    while (i <= path.size()) {
        size_t slash = path.find('/', i);
        std::string part = path.substr(i, slash == std::string::npos ? slash : slash - i);
        if (!part.empty() && part != ".") {
            if (!cur.empty() && cur.back() != '/') cur += "/";
            cur += part;
            if (mkdir(cur.c_str(), 0777) != 0 && errno != EEXIST) return false;
        }
        if (slash == std::string::npos) break;
        i = slash + 1;
    }
    return true;
}

bool WriteFileAtomic(const std::string& path, const std::string& data) {
    const std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    if (fflush(f) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok) return false;
    return rename(tmp.c_str(), path.c_str()) == 0;
}

bool ReadFile(const std::string& path, std::string* out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[8192];
    out->clear();
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
    bool ok = ferror(f) == 0;
    fclose(f);
    return ok;
}

bool FileExists(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

long long FileSize(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return -1;
    if (fseeko(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    long long sz = (long long)ftello(f);
    fclose(f);
    return sz;
}

std::string SanitizeFilename(const std::string& input) {
    size_t slash = input.find_last_of("/\\");
    std::string name = slash == std::string::npos ? input : input.substr(slash + 1);
    std::string out;
    for (char c : name) {
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == ' ';
        out += ok ? c : '_';
    }
    size_t start = 0;
    while (start < out.size() && (out[start] == ' ' || out[start] == '.')) ++start;
    size_t end = out.size();
    while (end > start && out[end - 1] == ' ') --end;
    out = out.substr(start, end - start);
    if (out.empty()) return "download";
    if (out.size() > 128) out.resize(128);
    return out;
}

long long FreeSpaceBytes(const std::string& dir) {
    struct statvfs vfs;
    if (statvfs(dir.c_str(), &vfs) != 0) return -1;
    return (long long)(vfs.f_bavail * vfs.f_frsize);
}

}  // namespace litch::util
