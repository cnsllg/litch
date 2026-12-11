// Litch Spike S1 — uji libaria2 di PS4 (tests/spike/aria2test).
//
// Tujuan: buktikan engine aria2 hasil scripts/build-aria2.sh dapat
// mengunduh file >100 MB (split=8), pause/resume, dan resume setelah
// aplikasi dimatikan paksa (jalur plan §9.3/§5.2: thread engine
// RUN_ONCE + command queue + snapshot; save-session/input-file).
//
// Kontrol pad:
//   Cross (X)  : pause/resume job pertama
//   Options    : keluar bersih (aria2 shutdown + session tersimpan)
//   Tombol PS  : paksa tutup (uji resume paksa — jangan pakai Options)
//
// Tampilan (tanpa font, pola Fase 0):
//   bar atas   : progres job 1 (hijau aktif/selesai, kuning pause/wait,
//                merah error)
//   bar bawah  : progres job 2 (antrean dulu, max-concurrent=1)
//   bar putih  : kecepatan relatif (skala maks 20 MB/s)
//   10 kotak   : kelipatan 10% job 1
// Detail teks ada di /data/Litch/logs/aria2-spike.log (ambil via FTP/USB).
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include <cstdarg>
#include <mutex>
#include <string>
#include <vector>

#include <pthread.h>

#include <aria2/aria2.h>
#include <orbis/libkernel.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>

// OpenSSL (libcrypto) mereferensikan getentropy secara weak. Tanpa definisi
// kuat di sini, referensi itu tak menarik implementasi musl dari libc.a
// dan create-fself menolak ELF ("missing library for symbol getentropy").
// Implementasi PS4: baca /dev/urandom (tersedia di proses app PS4).
// TODO Fase 2: pindahkan ke platform compat bersama modul random lain.
extern "C" int getentropy(void* buf, size_t len) {
    if (!buf) {
        errno = EFAULT;
        return -1;
    }
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return -1;
    unsigned char* p = static_cast<unsigned char*>(buf);
    size_t left = len;
    while (left > 0) {
        ssize_t n = read(fd, p, left);
        if (n <= 0) {
            close(fd);
            errno = EIO;
            return -1;
        }
        p += n;
        left -= static_cast<size_t>(n);
    }
    close(fd);
    return 0;
}

namespace {

const char* kDataRoot = "/data/Litch";
const char* kDownloads = "/data/Litch/downloads";
const char* kAria2Dir = "/data/Litch/aria2";
const char* kLogsDir = "/data/Litch/logs";
const char* kSession = "/data/Litch/aria2/session.txt";
const char* kSpikeLog = "/data/Litch/logs/aria2-spike.log";
const char* kAria2Log = "/data/Litch/logs/aria2.log";
// Spike: CA bundle di assets/ karena skeleton rootdir create-gp4 tidak
// mengenal folder data/ baru. Aplikasi utama (Fase 2) memakai
// /app0/data/cacert.pem sesuai plan §9.2 lewat packaging-nya.
const char* kCaCert = "/app0/assets/cacert.pem";

#ifndef SPIKE_URL1
#define SPIKE_URL1 "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.11.tar.xz"
#endif
#ifndef SPIKE_URL2
#define SPIKE_URL2 "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.10.tar.xz"
#endif

// ---------------------------------------------------------------- log
FILE* g_log = nullptr;  // hanya dipakai thread engine

void LogLine(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_log) {
        fputs(buf, g_log);
        fputc('\n', g_log);
        fflush(g_log);
    }
    printf("%s\n", buf);
}

const char* StatusName(int status) {
    switch (status) {
        case aria2::DOWNLOAD_ACTIVE: return "active";
        case aria2::DOWNLOAD_WAITING: return "waiting";
        case aria2::DOWNLOAD_PAUSED: return "paused";
        case aria2::DOWNLOAD_COMPLETE: return "complete";
        case aria2::DOWNLOAD_ERROR: return "error";
        case aria2::DOWNLOAD_REMOVED: return "removed";
    }
    return "?";
}

const char* EventName(aria2::DownloadEvent event) {
    switch (event) {
        case aria2::EVENT_ON_DOWNLOAD_START: return "start";
        case aria2::EVENT_ON_DOWNLOAD_PAUSE: return "pause";
        case aria2::EVENT_ON_DOWNLOAD_STOP: return "stop";
        case aria2::EVENT_ON_DOWNLOAD_COMPLETE: return "complete";
        case aria2::EVENT_ON_DOWNLOAD_ERROR: return "error";
        case aria2::EVENT_ON_BT_DOWNLOAD_COMPLETE: return "bt-complete";
    }
    return "?";
}

int OnEvent(aria2::Session*, aria2::DownloadEvent event, aria2::A2Gid gid, void* userData) {
    FILE* log = static_cast<FILE*>(userData);
    if (log) {
        fprintf(log, "event %s gid %s\n", EventName(event), aria2::gidToHex(gid).c_str());
        fflush(log);
    }
    return 0;
}

// ---------------------------------------------------------------- net diagnostic
// Mencatat lapisan mana yang gagal untuk getaddrinfo di PS4: NetCtl info,
// sceNetGetDnsInfo, /etc/resolv.conf, dan varian getaddrinfo. Hasilnya di
// aria2-spike.log (dipisahkan dari log aria2 sendiri).
void NetDiag() {
    int32_t rc = sceNetCtlInit();
    LogLine("diag: sceNetCtlInit=%d", rc);
    struct CtlItem { int code; const char* label; };
    const CtlItem items[] = {{14, "ip"}, {17, "dns1"}, {18, "dns2"}};
    for (auto& it : items) {
        OrbisNetCtlInfo info;
        memset(&info, 0, sizeof(info));
        int32_t grc = sceNetCtlGetInfo(it.code, &info);
        char buf[264];
        memset(buf, 0, sizeof(buf));
        memcpy(buf, info.ip_address, sizeof(info.ip_address) < sizeof(buf) ? sizeof(info.ip_address) : sizeof(buf) - 1);
        // Semua item diagnostik ini kolom string 16 byte pada offset union
        // yang sama dengan ip_address untuk kode 14/17/18.
        LogLine("diag: netctl %s rc=%d val=%s", it.label, grc, grc == 0 ? buf : "?");
    }
    OrbisNetDnsInfo dns;
    memset(&dns, 0, sizeof(dns));
    int32_t drc = sceNetGetDnsInfo(&dns, 0);
    LogLine("diag: sceNetGetDnsInfo rc=%d primary=0x%08X secondary=0x%08X", drc,
            static_cast<uint32_t>(dns.primary_dns), static_cast<uint32_t>(dns.secondary_dns));

    FILE* f = fopen("/etc/resolv.conf", "r");
    if (f) {
        char line[160];
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            LogLine("diag: resolv.conf: %s", line);
        }
        fclose(f);
    } else {
        LogLine("diag: resolv.conf fopen gagal errno=%d", errno);
    }

    struct Trial { const char* label; const char* host; const char* svc; int family; int flags; };
    const Trial trials[] = {
        {"kernel-443", "cdn.kernel.org", "443", AF_INET, 0},
        {"kernel-443-unspec", "cdn.kernel.org", "443", AF_UNSPEC, 0},
        {"kernel-nosvc", "cdn.kernel.org", nullptr, AF_INET, 0},
        {"kernel-addrconfig", "cdn.kernel.org", "443", AF_UNSPEC, AI_ADDRCONFIG},
        {"numeric-1.1.1.1", "1.1.1.1", "443", AF_INET, 0},
        {"localhost", "localhost", "443", AF_INET, 0},
    };
    for (auto& t : trials) {
        addrinfo hints;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = t.family;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_flags = t.flags;
        addrinfo* res = nullptr;
        int grc = getaddrinfo(t.host, t.svc, &hints, &res);
        if (grc == 0 && res) {
            char addr[64] = "?";
            if (res->ai_family == AF_INET) {
                auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
                inet_ntop(AF_INET, &sin->sin_addr, addr, sizeof(addr));
                LogLine("diag: getaddrinfo %s rc=0 %s:%d", t.label, addr, ntohs(sin->sin_port));
            } else {
                LogLine("diag: getaddrinfo %s rc=0 family=%d", t.label, res->ai_family);
            }
            freeaddrinfo(res);
        } else {
            LogLine("diag: getaddrinfo %s rc=%d (%s)", t.label, grc, gai_strerror(grc));
        }
    }
}

// ---------------------------------------------------------------- shared state
struct JobSnap {
    bool known = false;
    uint64_t gid = 0;
    int64_t total = 0, done = 0;
    int speed = 0, conn = 0, status = -1, error = 0;
};

struct Shared {
    std::mutex m;
    JobSnap jobs[2];
    bool ready = false, failed = false, finished = false;
    int num_active = 0, num_waiting = 0, num_stopped = 0;
};
Shared g_shared;

enum Command { kTogglePause = 1, kCleanStop = 2 };
std::mutex g_cmd_mutex;
std::vector<Command> g_cmds;

void PostCommand(Command cmd) {
    std::lock_guard<std::mutex> lock(g_cmd_mutex);
    g_cmds.push_back(cmd);
}

// ---------------------------------------------------------------- engine thread
void* EngineMain(void*) {
    const char* dirs[] = {kDataRoot, kDownloads, kAria2Dir, kLogsDir};
    for (const char* d : dirs) mkdir(d, 0777);

    g_log = fopen(kSpikeLog, "a");
    LogLine("=== aria2 spike engine start ===");

    // PS4 wajib init jaringan sebelum socket/DNS apa pun dipakai
    // (pola sampel net_http OpenOrbis): tanpa ini getaddrinfo gagal
    // ("Failed to resolve the hostname", errorCode 19 di aria2.log).
    {
        uint32_t mrc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
        int32_t nrc = sceNetInit();
        int32_t prc = sceNetPoolCreate("litchSpikeNetPool", 4096, 0);
        LogLine("net init: loadModuleInternal=0x%08X sceNetInit=%d (0x%08X) sceNetPoolCreate=%d",
                mrc, nrc, static_cast<uint32_t>(nrc), prc);
    }
    NetDiag();

    if (aria2::libraryInit() != 0) {
        LogLine("libraryInit FAILED");
        std::lock_guard<std::mutex> lock(g_shared.m);
        g_shared.failed = true;
        g_shared.finished = true;
        return nullptr;
    }

    aria2::KeyVals options = {
        {"dir", kDownloads},
        {"no-conf", "true"},
        {"disable-ipv6", "true"},
        {"file-allocation", "none"},
        {"continue", "true"},
        {"max-concurrent-downloads", "1"},
        {"split", "8"},
        {"max-connection-per-server", "8"},
        {"min-split-size", "1M"},
        {"ca-certificate", kCaCert},
        {"check-certificate", "true"},
        {"auto-file-renaming", "true"},
        {"allow-overwrite", "false"},
        {"max-tries", "5"},
        {"retry-wait", "3"},
        {"connect-timeout", "20"},
        {"timeout", "40"},
        {"disk-cache", "16M"},
        {"summary-interval", "0"},
        {"console-log-level", "error"},
        {"log", kAria2Log},
        {"log-level", "notice"},
        {"enable-dht", "false"},
        {"seed-time", "0"},
        {"save-session", kSession},
        {"save-session-interval", "20"},
        {"auto-save-interval", "20"},
        {"force-save", "false"},
    };
    struct stat st;
    const bool has_session = stat(kSession, &st) == 0 && st.st_size > 0;
    if (has_session) options.emplace_back("input-file", kSession);
    LogLine("sessionNew (input-file=%s)", has_session ? "yes" : "no");

    aria2::SessionConfig config;
    config.keepRunning = true;
    config.useSignalHandler = false;
    config.downloadEventCallback = OnEvent;
    config.userData = g_log;
    aria2::Session* session = aria2::sessionNew(options, config);
    if (!session) {
        LogLine("sessionNew FAILED");
        std::lock_guard<std::mutex> lock(g_shared.m);
        g_shared.failed = true;
        g_shared.finished = true;
        aria2::libraryDeinit();
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(g_shared.m);
        g_shared.ready = true;
    }

    aria2::GlobalStat stat0 = aria2::getGlobalStat(session);
    LogLine("restored: active=%d waiting=%d stopped=%d down=%d B/s", stat0.numActive,
            stat0.numWaiting, stat0.numStopped, stat0.downloadSpeed);

    uint64_t known[2] = {0, 0};
    const char* job_urls[2] = {SPIKE_URL1, SPIKE_URL2};
    if (stat0.numActive + stat0.numWaiting + stat0.numStopped == 0) {
        const char** urls = job_urls;
        for (int i = 0; i < 2; ++i) {
            aria2::A2Gid gid = 0;
            aria2::KeyVals per = {{"split", "8"}, {"max-connection-per-server", "8"}};
            int rv = aria2::addUri(session, &gid, {urls[i]}, per);
            known[i] = gid;
            LogLine("addUri[%d] rv=%d gid=%s %s", i, rv, aria2::gidToHex(gid).c_str(), urls[i]);
        }
    }

    bool paused_by_user = false;
    uint64_t last_snap = 0;
    int64_t last_logged_done[2] = {0, 0};
    int last_logged_status[2] = {-2, -2};
    bool stop = false;

    while (!stop) {
        aria2::run(session, aria2::RUN_ONCE);

        std::vector<Command> todo;
        {
            std::lock_guard<std::mutex> lock(g_cmd_mutex);
            todo.swap(g_cmds);
        }
        for (Command cmd : todo) {
            if (cmd == kTogglePause) {
                aria2::A2Gid target = known[0];
                if (target == 0) {
                    std::vector<aria2::A2Gid> active = aria2::getActiveDownload(session);
                    if (!active.empty()) target = active[0];
                }
                if (target == 0) {
                    LogLine("toggle-pause: no gid yet");
                } else if (target == known[0] &&
                           last_logged_status[0] == aria2::DOWNLOAD_ERROR) {
                    // Job error (mis. DNS gagal): Cross = coba lagi dari URL asal
                    // (remove + addUri baru; strategi re-resolve plan Fase 4).
                    aria2::removeDownload(session, target, true);
                    aria2::A2Gid ngid = 0;
                    aria2::KeyVals per = {{"split", "8"}, {"max-connection-per-server", "8"}};
                    int rv = aria2::addUri(session, &ngid, {job_urls[0]}, per);
                    known[0] = ngid;
                    paused_by_user = false;
                    last_logged_status[0] = -2;
                    last_logged_done[0] = 0;
                    LogLine("retry job0 after error: rv=%d gid=%s %s", rv,
                            aria2::gidToHex(ngid).c_str(), job_urls[0]);
                } else if (!paused_by_user) {
                    int rv = aria2::pauseDownload(session, target, false);
                    paused_by_user = true;
                    LogLine("pause gid=%s rv=%d", aria2::gidToHex(target).c_str(), rv);
                } else {
                    int rv = aria2::unpauseDownload(session, target);
                    paused_by_user = false;
                    LogLine("resume gid=%s rv=%d", aria2::gidToHex(target).c_str(), rv);
                }
            } else if (cmd == kCleanStop) {
                LogLine("clean stop requested: shutdown(force) ...");
                aria2::shutdown(session, true);
                for (int turns = 0; turns < 10; ++turns) {
                    if (aria2::run(session, aria2::RUN_ONCE) != 1) break;
                }
                stop = true;
            }
        }
        if (stop) break;

        uint64_t now = sceKernelGetProcessTime();
        if (last_snap != 0 && now - last_snap < 500000) continue;  // ~0.5 dtk (µs)
        last_snap = now;

        // Temukan download hasil restore yang belum dikenal slot-nya.
        for (aria2::A2Gid gid : aria2::getActiveDownload(session)) {
            if (gid == known[0] || gid == known[1]) continue;
            int slot = known[0] == 0 ? 0 : (known[1] == 0 ? 1 : -1);
            if (slot >= 0) {
                known[slot] = gid;
                LogLine("discovered restored gid=%s -> slot %d", aria2::gidToHex(gid).c_str(), slot);
            }
        }

        JobSnap snaps[2];
        for (int i = 0; i < 2; ++i) {
            if (known[i] == 0) continue;
            aria2::DownloadHandle* dh = aria2::getDownloadHandle(session, known[i]);
            if (!dh) continue;
            snaps[i].known = true;
            snaps[i].gid = known[i];
            snaps[i].total = dh->getTotalLength();
            snaps[i].done = dh->getCompletedLength();
            snaps[i].speed = dh->getDownloadSpeed();
            snaps[i].conn = dh->getConnections();
            snaps[i].status = dh->getStatus();
            snaps[i].error = dh->getErrorCode();
            aria2::deleteDownloadHandle(dh);

            int64_t delta = snaps[i].done - last_logged_done[i];
            if (delta < 0) delta = -delta;
            if (snaps[i].status != last_logged_status[i] || delta >= (1 << 20)) {
                LogLine("job%d %s done=%lld total=%lld speed=%d conn=%d err=%d", i,
                        StatusName(snaps[i].status), (long long)snaps[i].done,
                        (long long)snaps[i].total, snaps[i].speed, snaps[i].conn, snaps[i].error);
                last_logged_done[i] = snaps[i].done;
                last_logged_status[i] = snaps[i].status;
            }
        }
        aria2::GlobalStat gs = aria2::getGlobalStat(session);
        {
            std::lock_guard<std::mutex> lock(g_shared.m);
            for (int i = 0; i < 2; ++i)
                if (snaps[i].known) g_shared.jobs[i] = snaps[i];
            g_shared.num_active = gs.numActive;
            g_shared.num_waiting = gs.numWaiting;
            g_shared.num_stopped = gs.numStopped;
        }
    }

    int fin = aria2::sessionFinal(session);
    LogLine("sessionFinal=%d (session tersimpan di %s)", fin, kSession);
    aria2::libraryDeinit();
    {
        std::lock_guard<std::mutex> lock(g_shared.m);
        g_shared.finished = true;
    }
    if (g_log) fclose(g_log);
    g_log = nullptr;
    return nullptr;
}

// ---------------------------------------------------------------- renderer (pola Fase 0)
constexpr int kWidth = 1920;
constexpr int kHeight = 1080;
constexpr int kNumBuffers = 2;
constexpr size_t kAlignment = 0x200000;

uint32_t PackColor(uint8_t r, uint8_t g, uint8_t b) {
    return 0x80000000u | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

size_t AlignUp(size_t value, size_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

struct Renderer {
    int video = -1;
    void* base = nullptr;
    void* buffers[kNumBuffers] = {};
    OrbisKernelEqueue flip_queue = {};
    int active = 0;

    bool Init() {
        video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
        if (video < 0) return false;
        const size_t frame_size = static_cast<size_t>(kWidth) * kHeight * 4;
        const size_t alloc_size = AlignUp(frame_size * kNumBuffers, kAlignment);
        off_t off = 0;
        if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), alloc_size,
                                          kAlignment, 3, &off) < 0)
            return false;
        if (sceKernelMapDirectMemory(&base, alloc_size, 0x33, 0, off, kAlignment) < 0)
            return false;
        uintptr_t cursor = reinterpret_cast<uintptr_t>(base);
        for (int i = 0; i < kNumBuffers; ++i) {
            buffers[i] = reinterpret_cast<void*>(cursor);
            cursor += frame_size;
        }
        OrbisVideoOutBufferAttribute attr;
        memset(&attr, 0, sizeof(attr));
        sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, kWidth, kHeight, kWidth);
        if (sceVideoOutRegisterBuffers(video, 0, reinterpret_cast<void* const*>(buffers),
                                       kNumBuffers, &attr) < 0)
            return false;
        if (sceKernelCreateEqueue(&flip_queue, "litch spike flip") == 0)
            sceVideoOutAddFlipEvent(flip_queue, video, 0);
        sceVideoOutSetFlipRate(video, 0);
        return true;
    }

    void Draw(const JobSnap jobs[2], bool ready, bool failed, uint64_t frame) {
        uint32_t* fb = static_cast<uint32_t*>(buffers[active]);
        const uint32_t bg = PackColor(failed ? 0x4A : 0x14, failed ? 0x14 : 0x1B, 0x2A);
        const uint32_t total = static_cast<uint32_t>(kWidth) * kHeight;
        for (uint32_t i = 0; i < total; ++i) fb[i] = bg;

        auto rect = [&](int x, int y, int w, int h, uint32_t color) {
            if (w <= 0 || h <= 0) return;
            for (int row = y; row < y + h; ++row) {
                uint32_t* line = fb + row * kWidth + x;
                for (int col = 0; col < w; ++col) line[col] = color;
            }
        };
        auto fracOf = [](const JobSnap& j) {
            if (!j.known || j.total <= 0) return 0.0;
            double f = static_cast<double>(j.done) / static_cast<double>(j.total);
            return f < 0 ? 0 : (f > 1 ? 1 : f);
        };
        auto statusColor = [](const JobSnap& j, uint32_t activeColor) {
            switch (j.status) {
                case aria2::DOWNLOAD_ERROR: return PackColor(0xE0, 0x3B, 0x3B);
                case aria2::DOWNLOAD_PAUSED:
                case aria2::DOWNLOAD_WAITING: return PackColor(0xE8, 0xC8, 0x3A);
                default: return activeColor;
            }
        };
        auto bar = [&](int y, double frac, uint32_t fill) {
            rect(160, y, 1600, 56, PackColor(0x3A, 0x4A, 0x5F));
            rect(160, y, static_cast<int>(1600 * frac), 56, fill);
        };

        rect(160, 120, 1600, 12, PackColor(0xEC, 0xF2, 0xF5));
        rect(160, 148, 640, 8, PackColor(0x2E, 0xCC, 0x71));

        if (!ready && !failed) {
            // denyut sebelum sessionNew selesai
            int w = static_cast<int>((frame * 10) % 1600);
            bar(220, 0, PackColor(0x2E, 0xCC, 0x71));
            rect(160, 220, w, 56, PackColor(0x2E, 0xCC, 0x71));
        } else {
            bar(220, fracOf(jobs[0]), statusColor(jobs[0], PackColor(0x2E, 0xCC, 0x71)));
            bar(360, fracOf(jobs[1]), statusColor(jobs[1], PackColor(0x2E, 0x86, 0xDE)));
        }

        double speed_frac = jobs[0].known ? jobs[0].speed / (20.0 * 1024 * 1024) : 0;
        if (speed_frac > 1) speed_frac = 1;
        bar(500, speed_frac, PackColor(0xEC, 0xF2, 0xF5));

        double f0 = fracOf(jobs[0]);
        for (int i = 0; i < 10; ++i) {
            uint32_t c = (f0 * 10 > i) ? PackColor(0x2E, 0xCC, 0x71) : PackColor(0x2B, 0x33, 0x42);
            rect(160 + i * 168, 620, 120, 40, c);
        }
        (void)frame;
    }

    void FlipAndWait(int64_t frame_id) {
        sceVideoOutSubmitFlip(video, active, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame_id);
        for (;;) {
            OrbisVideoOutFlipStatus status;
            sceVideoOutGetFlipStatus(video, &status);
            if (status.flipArg == frame_id) break;
            OrbisKernelEvent event;
            int32_t count = 0;
            if (sceKernelWaitEqueue(flip_queue, &event, 1, &count, 0) != 0) break;
        }
        active = (active + 1) % kNumBuffers;
    }
};

int OpenPad() {
    if (scePadInit() != 0) return -1;
    OrbisUserServiceInitializeParams param;
    param.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    if (sceUserServiceInitialize(&param) != 0) return -1;
    int32_t user_id = -1;
    if (sceUserServiceGetInitialUser(&user_id) != 0) return -1;
    return scePadOpen(user_id, 0, 0, nullptr);
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);

    Renderer renderer;
    if (!renderer.Init()) {
        printf("Litch spike: renderer gagal\n");
        return -1;
    }

    pthread_t engine;
    if (pthread_create(&engine, nullptr, EngineMain, nullptr) != 0) {
        printf("Litch spike: pthread_create gagal\n");
        return -1;
    }

    const int pad = OpenPad();
    uint32_t prev_buttons = 0;
    bool clean_exit = false;

    for (uint64_t frame = 0;; ++frame) {
        JobSnap jobs[2];
        bool ready = false, failed = false;
        {
            std::lock_guard<std::mutex> lock(g_shared.m);
            jobs[0] = g_shared.jobs[0];
            jobs[1] = g_shared.jobs[1];
            ready = g_shared.ready;
            failed = g_shared.failed;
        }

        if (pad >= 0) {
            OrbisPadData pad_data;
            if (scePadReadState(pad, &pad_data) == 0) {
                uint32_t pressed = pad_data.buttons & ~prev_buttons;
                prev_buttons = pad_data.buttons;
                if (pressed & ORBIS_PAD_BUTTON_CROSS) PostCommand(kTogglePause);
                if (pressed & ORBIS_PAD_BUTTON_OPTIONS) {
                    PostCommand(kCleanStop);
                    clean_exit = true;
                    break;
                }
            }
        }

        renderer.Draw(jobs, ready, failed, frame);
        renderer.FlipAndWait(static_cast<int64_t>(frame));
    }

    if (clean_exit) {
        printf("Litch spike: menunggu engine berhenti bersih...\n");
        pthread_join(engine, nullptr);
        printf("Litch spike: selesai.\n");
    }
    return 0;
}
