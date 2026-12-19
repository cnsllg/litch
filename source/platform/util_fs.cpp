#include "platform/util_fs.h"

#include "app/logger.h"
#include "platform/ps4_syscall.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace litch::util {
namespace {

const char kBase64Alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int Base64Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

}  // namespace

std::string Base64Encode(const std::string& input) {
    std::string out;
    size_t i = 0;
    while (i + 3 <= input.size()) {
        uint32_t n = ((uint32_t)(unsigned char)input[i] << 16) |
                     ((uint32_t)(unsigned char)input[i + 1] << 8) |
                     (uint32_t)(unsigned char)input[i + 2];
        out += kBase64Alphabet[(n >> 18) & 63];
        out += kBase64Alphabet[(n >> 12) & 63];
        out += kBase64Alphabet[(n >> 6) & 63];
        out += kBase64Alphabet[n & 63];
        i += 3;
    }
    size_t rem = input.size() - i;
    if (rem == 1) {
        uint32_t n = (uint32_t)(unsigned char)input[i] << 16;
        out += kBase64Alphabet[(n >> 18) & 63];
        out += kBase64Alphabet[(n >> 12) & 63];
        out += '=';
        out += '=';
    } else if (rem == 2) {
        uint32_t n = ((uint32_t)(unsigned char)input[i] << 16) |
                     ((uint32_t)(unsigned char)input[i + 1] << 8);
        out += kBase64Alphabet[(n >> 18) & 63];
        out += kBase64Alphabet[(n >> 12) & 63];
        out += kBase64Alphabet[(n >> 6) & 63];
        out += '=';
    }
    return out;
}

std::string Base64Decode(const std::string& input) {
    std::string clean;
    for (char c : input) {
        if (c == '=' || Base64Value(c) >= 0) clean += c;
    }
    // One padding group may be missing entirely in the wild; normalize.
    while (!clean.empty() && clean.size() % 4 != 0) clean += '=';
    std::string out;
    for (size_t i = 0; i + 4 <= clean.size(); i += 4) {
        int a = Base64Value(clean[i]);
        int b = Base64Value(clean[i + 1]);
        int c = Base64Value(clean[i + 2]);
        int d = Base64Value(clean[i + 3]);
        if (a < 0 || b < 0) return "";
        uint32_t n = ((uint32_t)a << 18) | ((uint32_t)b << 12) |
                     ((uint32_t)(c < 0 ? 0 : c) << 6) | (uint32_t)(d < 0 ? 0 : d);
        out += (char)((n >> 16) & 0xFF);
        if (clean[i + 2] != '=') out += (char)((n >> 8) & 0xFF);
        if (clean[i + 3] != '=') out += (char)(n & 0xFF);
    }
    return out;
}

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

bool ToStoragePath(const std::string& appPath, std::string* out) {
    if (!out) return false;
    const std::string kDataPrefix = "/data/";
    const std::string kPhysicalPrefix = "/user/data/";
    if (appPath.rfind(kPhysicalPrefix, 0) == 0) {
        if (appPath.size() <= kPhysicalPrefix.size() || appPath.back() == '/') return false;
        *out = appPath;
        return true;
    }
    if (appPath.rfind(kDataPrefix, 0) != 0) return false;
    const std::string rest = appPath.substr(kDataPrefix.size());
    if (rest.empty() || rest[0] == '/' || rest.back() == '/') return false;
    // Reject ".." segments so the physical path stays under /user/data.
    size_t segStart = 0;
    while (segStart <= rest.size()) {
        size_t slash = rest.find('/', segStart);
        std::string seg = rest.substr(segStart, slash == std::string::npos
                                                   ? std::string::npos
                                                   : slash - segStart);
        if (seg == "..") return false;
        if (slash == std::string::npos) break;
        segStart = slash + 1;
    }
    *out = kPhysicalPrefix + rest;
    return true;
}

std::vector<std::string> ParseMountNames(const std::string& buf, int count) {
    // Kernel statfs layout (measured on console): stride 472 bytes,
    // f_mntonname (88 chars, NUL-terminated) at offset 384.
    constexpr size_t kStride = 472;
    constexpr size_t kNameOff = 384;
    constexpr size_t kNameLen = 88;
    std::vector<std::string> out;
    if (count < 0) return out;
    for (int i = 0; i < count; ++i) {
        const size_t off = (size_t)i * kStride + kNameOff;
        if (off >= buf.size()) break;
        const size_t avail = std::min(kNameLen, buf.size() - off);
        std::string name = buf.substr(off, avail);
        const size_t nul = name.find('\0');
        if (nul != std::string::npos) name.resize(nul);
        if (!name.empty() && name[0] == '/') out.push_back(name);
    }
    return out;
}

#if defined(__PS4__)
namespace {

// FreeBSD 9 struct statfs exactly as the PS4 kernel writes it (472 bytes).
// 64-bit fields: f_bsize @16, f_blocks @32, f_bfree @40, f_bavail @48;
// f_fstypename @280 (16 chars), f_mntonname @384 (88 chars).
constexpr size_t kKernelStatfsSize = 472;
constexpr size_t kKernelStatfsBsizeOff = 16;
constexpr size_t kKernelStatfsBlocksOff = 32;
constexpr size_t kKernelStatfsBavailOff = 48;
constexpr size_t kKernelStatfsMntonnameOff = 384;
constexpr size_t kKernelStatfsMntonnameLen = 88;
constexpr long kSysGetFsStat = 395;
constexpr long kSysStatFs = 396;
constexpr long kSysFStatFs = 397;
constexpr long kMntNowait = 2;

bool ParseKernelStatfs(const unsigned char* b, long long* freeBytesOut) {
    uint64_t bsize = 0;
    uint64_t blocks = 0;
    int64_t bavail = 0;
    memcpy(&bsize, b + kKernelStatfsBsizeOff, sizeof(bsize));
    memcpy(&blocks, b + kKernelStatfsBlocksOff, sizeof(blocks));
    memcpy(&bavail, b + kKernelStatfsBavailOff, sizeof(bavail));
    if (bsize < 512 || bsize > (16ULL << 20) || (bsize & (bsize - 1)) != 0) return false;
    if (blocks == 0 || bavail < 0 || (uint64_t)bavail > blocks) return false;
    if ((uint64_t)bavail > (uint64_t)LLONG_MAX / bsize) return false;
    *freeBytesOut = (long long)((uint64_t)bavail * bsize);
    return true;
}

std::string MountName(const unsigned char* entry) {
    char name[kKernelStatfsMntonnameLen + 1];
    memcpy(name, entry + kKernelStatfsMntonnameOff, kKernelStatfsMntonnameLen);
    name[kKernelStatfsMntonnameLen] = '\0';
    return name;
}

// Mount-list fallback (syscall 395): pick the mount whose f_mntonname is
// the longest prefix of dir; /user is tried next because /data lives on
// the user partition even when it has no mount entry of its own.
bool FreeSpaceViaMountList(const std::string& dir, long long* freeBytesOut) {
    // Oversized on purpose: the console reports 698 mounts at the
    // 472-byte kernel stride (~330 KB written, measured by
    // DebugMountListDump). A 64-entry buffer truncated that list and
    // corrupted the heap (crash after getfsstat returned rc=64).
    const size_t bufSize = 1u << 20;
    unsigned char* all = (unsigned char*)malloc(bufSize);
    if (!all) return false;
    memset(all, 0, bufSize);
    long count = platform::Ps4Syscall3(kSysGetFsStat, (long)(intptr_t)all, (long)bufSize, kMntNowait);
    bool ok = false;
    if (count > 0) {
        const long maxEntries = (long)(bufSize / kKernelStatfsSize);
        if (count > maxEntries) count = maxEntries;
        int best = -1;
        size_t bestLen = 0;
        for (long i = 0; i < count; ++i) {
            const unsigned char* entry = all + (size_t)i * kKernelStatfsSize;
            std::string mnt = MountName(entry);
            if (mnt.empty() || mnt[0] != '/') continue;
            bool match = mnt == "/";
            if (!match && dir.size() >= mnt.size() && dir.compare(0, mnt.size(), mnt) == 0 &&
                (dir.size() == mnt.size() || dir[mnt.size()] == '/')) {
                match = true;
            }
            if (match && mnt.size() >= bestLen) {
                best = (int)i;
                bestLen = mnt.size();
            }
        }
        if (best >= 0 && ParseKernelStatfs(all + (size_t)best * kKernelStatfsSize, freeBytesOut)) {
            ok = true;
        } else {
            const char* fallbacks[] = {"/user", "/data"};
            for (const char* want : fallbacks) {
                bool done = false;
                for (long i = 0; i < count && !done; ++i) {
                    const unsigned char* entry = all + (size_t)i * kKernelStatfsSize;
                    if (MountName(entry) == want &&
                        ParseKernelStatfs(entry, freeBytesOut)) {
                        ok = true;
                        done = true;
                    }
                }
                if (ok) break;
            }
        }
    }
    free(all);
    return ok;
}

}  // namespace
#endif  // defined(__PS4__)

std::string StripUrlQuery(const std::string& url) {
    const size_t q = url.find('?');
    if (q == std::string::npos) return url;
    return url.substr(0, q) + "?...";
}

std::string RedactUrlPassword(const std::string& url) {
    std::string out = url;
    size_t scheme = out.find("://");
    if (scheme == std::string::npos) return out;
    size_t authority = scheme + 3;

    // "url::password" convention (see resolver): mask from "::" on.
    size_t sep = out.find("::", authority);
    if (sep != std::string::npos) out = out.substr(0, sep + 2) + "***";

    // Userinfo password: ://user:pass@host
    scheme = out.find("://");
    authority = scheme + 3;
    size_t at = out.find('@', authority);
    size_t slash = out.find('/', authority);
    if (at != std::string::npos && (slash == std::string::npos || at < slash)) {
        size_t colon = out.find(':', authority);
        if (colon != std::string::npos && colon < at) {
            out = out.substr(0, colon + 1) + "***" + out.substr(at);
        }
    }
    return out;
}

long long FreeSpaceBytes(const std::string& dir) {
#if defined(__PS4__)
    // Direct kernel syscalls, in order: statfs(396) by path, fstatfs(397)
    // on an open fd, then the mount list (395). Path-based statfs is
    // refused in the app sandbox on some paths; the fallbacks cover it.
    unsigned char buf[4096];
    long long freeBytes = -1;

    memset(buf, 0, sizeof(buf));
    long r = platform::Ps4Syscall3(kSysStatFs, (long)(intptr_t)dir.c_str(), (long)(intptr_t)buf, 0);
    if (r >= 0 && ParseKernelStatfs(buf, &freeBytes)) return freeBytes;

    int fd = open(dir.c_str(), O_RDONLY);
    if (fd >= 0) {
        memset(buf, 0, sizeof(buf));
        r = platform::Ps4Syscall3(kSysFStatFs, (long)fd, (long)(intptr_t)buf, 0);
        close(fd);
        if (r >= 0 && ParseKernelStatfs(buf, &freeBytes)) return freeBytes;
    }

    if (FreeSpaceViaMountList(dir, &freeBytes)) return freeBytes;
    return -1;
#else
    struct statvfs vfs;
    memset(&vfs, 0, sizeof(vfs));
    if (statvfs(dir.c_str(), &vfs) != 0) return -1;
    // Sanity checks: implausible fields mean "unknown", and callers skip
    // the precheck instead of blocking every download. (On PS4 the libc
    // statvfs is a broken stub that never fills the buffer — the __PS4__
    // branch above uses direct kernel syscalls instead.)
    unsigned long fr = vfs.f_frsize;
    if (fr < 512 || fr > (16UL << 20) || (fr & (fr - 1)) != 0) return -1;
    if (vfs.f_blocks > 0 && vfs.f_bavail > vfs.f_blocks) return -1;
    if ((unsigned long long)vfs.f_bavail > (unsigned long long)LLONG_MAX / fr) return -1;
    return (long long)(vfs.f_bavail * vfs.f_frsize);
#endif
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
    // Step markers go straight to the log (not the returned lines) so a
    // crash mid-dump still identifies the failing step from the log tail.
    auto& log = app::GetLogger();

    unsigned char vbuf[1024];
    memset(vbuf, 0, sizeof(vbuf));
    errno = 0;
    log.Info("fsdump step: libc statvfs begin");
    int vrc = statvfs(dir.c_str(), reinterpret_cast<struct statvfs*>(vbuf));
    log.Info("fsdump step: libc statvfs done");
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
    log.Info("fsdump step: libc statfs begin");
    int src = statfs(dir.c_str(), reinterpret_cast<struct statfs*>(sbuf));
    log.Info("fsdump step: libc statfs done");
    int serr = errno;
    snprintf(buf, sizeof(buf), "statfs rc=%d errno=%d", src, serr);
    lines.push_back(buf);

    words = "statfs words:";
    AppendWords(&words, sbuf, 8);
    lines.push_back(words);

#if defined(__PS4__)
    // Direct-syscall probe results (the path FreeSpaceBytes actually uses):
    // one line per method with the parsed kernel fields.
    {
        unsigned char kbuf[4096];
        long long parsedFree = -1;
        uint64_t bsize = 0;
        uint64_t blocks = 0;
        int64_t bavail = 0;

        memset(kbuf, 0, sizeof(kbuf));
        log.Info("fsdump step: sys396 begin");
        long r396 = platform::Ps4Syscall3(kSysStatFs, (long)(intptr_t)dir.c_str(), (long)(intptr_t)kbuf, 0);
        log.Info("fsdump step: sys396 done");
        memcpy(&bsize, kbuf + kKernelStatfsBsizeOff, sizeof(bsize));
        memcpy(&blocks, kbuf + kKernelStatfsBlocksOff, sizeof(blocks));
        memcpy(&bavail, kbuf + kKernelStatfsBavailOff, sizeof(bavail));
        snprintf(buf, sizeof(buf),
                 "sys396 statfs rc=%ld bsize=%llu blocks=%llu bavail=%lld parsed=%d",
                 r396, (unsigned long long)bsize, (unsigned long long)blocks,
                 (long long)bavail, ParseKernelStatfs(kbuf, &parsedFree) ? 1 : 0);
        lines.push_back(buf);

        log.Info("fsdump step: sys397 open begin");
        int fd = open(dir.c_str(), O_RDONLY);
        log.Info("fsdump step: sys397 open done fd=%d", fd);
        if (fd >= 0) {
            memset(kbuf, 0, sizeof(kbuf));
            long r397 = platform::Ps4Syscall3(kSysFStatFs, (long)fd, (long)(intptr_t)kbuf, 0);
            close(fd);
            log.Info("fsdump step: sys397 done");
            memcpy(&bsize, kbuf + kKernelStatfsBsizeOff, sizeof(bsize));
            memcpy(&blocks, kbuf + kKernelStatfsBlocksOff, sizeof(blocks));
            memcpy(&bavail, kbuf + kKernelStatfsBavailOff, sizeof(bavail));
            snprintf(buf, sizeof(buf),
                     "sys397 fstatfs rc=%ld bsize=%llu blocks=%llu bavail=%lld parsed=%d",
                     r397, (unsigned long long)bsize, (unsigned long long)blocks,
                     (long long)bavail, ParseKernelStatfs(kbuf, &parsedFree) ? 1 : 0);
            lines.push_back(buf);
        }

    }
#endif
    return lines;
}

std::vector<std::string> DebugMountListDump(const std::string& dir) {
    std::vector<std::string> lines;
#if defined(__PS4__)
    auto& log = app::GetLogger();
    char buf[256];
    const size_t bufSize = 1u << 20;
    unsigned char* all = (unsigned char*)malloc(bufSize);
    if (!all) {
        log.Warn("mountlist step: malloc %zu failed", bufSize);
        return lines;
    }
    memset(all, 0x5A, bufSize);
    log.Info("mountlist step: getfsstat begin dir=%s", dir.c_str());
    long rc = platform::Ps4Syscall3(kSysGetFsStat, (long)(intptr_t)all, (long)bufSize, kMntNowait);
    log.Info("mountlist step: getfsstat done rc=%ld", rc);

    // Bytes written: structs are mostly zero-filled by the kernel, so the
    // overwritten region ends where the 0x5A sentinel survives.
    size_t written = bufSize;
    while (written > 0 && all[written - 1] == 0x5A) --written;

    char name0[kKernelStatfsMntonnameLen + 1];
    memcpy(name0, all + kKernelStatfsMntonnameOff, kKernelStatfsMntonnameLen);
    name0[kKernelStatfsMntonnameLen] = '\0';
    snprintf(buf, sizeof(buf), "getfsstat rc=%ld written~%zu entry0@384=%.88s", rc, written, name0);
    lines.push_back(buf);

    const char* needles[] = {"/user", "/data"};
    for (const char* needle : needles) {
        const size_t nlen = strlen(needle);
        std::string offsets;
        int found = 0;
        if (written >= nlen) {
            for (size_t i = 0; i + nlen <= written && found < 4; ++i) {
                if (memcmp(all + i, needle, nlen) == 0) {
                    char tmp[32];
                    snprintf(tmp, sizeof(tmp), " %zu", i);
                    offsets += tmp;
                    ++found;
                }
            }
        }
        lines.push_back(std::string("mountlist offsets of ") + needle + ":" + offsets);
    }
    log.Info("mountlist step: scan done");
    free(all);
#endif
    return lines;
}

std::vector<std::string> MountedPaths() {
#if defined(__PS4__)
    // Same oversized buffer as FreeSpaceViaMountList (698 mounts at
    // the 472-byte stride on the target console; a small buffer
    // truncates the list and corrupts the heap).
    const size_t bufSize = 1u << 20;
    unsigned char* all = (unsigned char*)malloc(bufSize);
    if (!all) return {};
    memset(all, 0, bufSize);
    long count = platform::Ps4Syscall3(kSysGetFsStat, (long)(intptr_t)all, (long)bufSize, kMntNowait);
    std::vector<std::string> out;
    if (count > 0) {
        const long maxEntries = (long)(bufSize / kKernelStatfsSize);
        if (count > maxEntries) count = maxEntries;
        const std::string buf(reinterpret_cast<const char*>(all),
                              std::min(bufSize, (size_t)count * kKernelStatfsSize));
        out = ParseMountNames(buf, (int)count);
    }
    free(all);
    return out;
#else
    return {};
#endif
}

}  // namespace litch::util
