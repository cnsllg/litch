#include "platform/util_fs.h"

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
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
    memset(&vfs, 0, sizeof(vfs));
    if (statvfs(dir.c_str(), &vfs) != 0) return -1;
    // Sanity checks: the statvfs layout is untrusted on PS4 (a field
    // offset mismatch produced "384 bytes free" on a disk that had just
    // accepted a 13 MB upload). Implausible fields mean "unknown", and
    // callers skip the precheck instead of blocking every download.
    unsigned long fr = vfs.f_frsize;
    if (fr < 512 || fr > (16UL << 20) || (fr & (fr - 1)) != 0) return -1;
    if (vfs.f_blocks > 0 && vfs.f_bavail > vfs.f_blocks) return -1;
    if ((unsigned long long)vfs.f_bavail > (unsigned long long)LLONG_MAX / fr) return -1;
    return (long long)(vfs.f_bavail * vfs.f_frsize);
}

namespace {

void AppendWords(std::string* out, const unsigned char* buf, int words) {
    char tmp[32];
    for (int i = 0; i < words; ++i) {
        uint64_t w = 0;
        memcpy(&w, buf + i * sizeof(w), sizeof(w));
        snprintf(tmp, sizeof(tmp), " %016llx", (unsigned long long)w);
        *out += tmp;
    }
}

}  // namespace

std::vector<std::string> DebugFsDump(const std::string& dir) {
    std::vector<std::string> lines;
    char buf[256];

    unsigned char vbuf[1024];
    memset(vbuf, 0, sizeof(vbuf));
    errno = 0;
    int vrc = statvfs(dir.c_str(), reinterpret_cast<struct statvfs*>(vbuf));
    int verr = errno;
    const struct statvfs* v = reinterpret_cast<const struct statvfs*>(vbuf);
    snprintf(buf, sizeof(buf),
             "statvfs rc=%d errno=%d bsize=%lu frsize=%lu blocks=%llu bfree=%llu "
             "bavail=%llu files=%llu ffree=%llu favail=%llu",
             vrc, verr, v->f_bsize, v->f_frsize, (unsigned long long)v->f_blocks,
             (unsigned long long)v->f_bfree, (unsigned long long)v->f_bavail,
             (unsigned long long)v->f_files, (unsigned long long)v->f_ffree,
             (unsigned long long)v->f_favail);
    lines.push_back(buf);

    std::string words = "statvfs words:";
    AppendWords(&words, vbuf, 8);
    lines.push_back(words);

    unsigned char sbuf[4096];
    memset(sbuf, 0, sizeof(sbuf));
    errno = 0;
    int src = statfs(dir.c_str(), reinterpret_cast<struct statfs*>(sbuf));
    int serr = errno;
    snprintf(buf, sizeof(buf), "statfs rc=%d errno=%d", src, serr);
    lines.push_back(buf);

    words = "statfs words:";
    AppendWords(&words, sbuf, 8);
    lines.push_back(words);
    return lines;
}

}  // namespace litch::util
