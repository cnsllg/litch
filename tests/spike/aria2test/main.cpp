// Litch Spike S1 — uji libaria2 di PS4 (tests/spike/aria2test).
//
// Tujuan: buktikan engine aria2 hasil scripts/build-aria2.sh dapat
// mengunduh file >100 MB (split=8), pause/resume, dan resume setelah
// aplikasi dimatikan paksa (jalur plan §9.3/§5.2: thread engine
// RUN_ONCE + command queue + snapshot; save-session/input-file).
//
// Kontrol pad:
//   Cross (X)  : pause/resume job yang sedang aktif (atau retry bila error)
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
#include <stdlib.h>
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
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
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
            LogLine("diag: getaddrinfo %s rc=%d", t.label, grc);
        }
    }
}

// Probe TLS langsung (diagnostik Spike S1): hubungkan ke cdn.kernel.org:443
// dengan SNI + verifikasi hostname OpenSSL, lalu cetak SAN/CN sertifikat.
// Memisahkan masalah TLS OpenSSL/server dari logika hostname aria2.
void TlsProbe() {
    addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    int grc = getaddrinfo("cdn.kernel.org", "443", &hints, &res);
    if (grc != 0 || !res) {
        LogLine("tlsprobe: getaddrinfo rc=%d", grc);
        return;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    int crc = connect(fd, res->ai_addr, res->ai_addrlen);
    LogLine("tlsprobe: connect rc=%d errno=%d", crc, errno);
    if (crc != 0) {
        close(fd);
        freeaddrinfo(res);
        return;
    }
    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    int lrc = SSL_CTX_load_verify_locations(ctx, kCaCert, nullptr);
    LogLine("tlsprobe: load_verify_locations rc=%d", lrc);
    SSL* ssl = SSL_new(ctx);
    SSL_set_fd(ssl, fd);
    SSL_set_tlsext_host_name(ssl, "cdn.kernel.org");
    SSL_set1_host(ssl, "cdn.kernel.org");
    int src = SSL_connect(ssl);
    unsigned long err = ERR_get_error();
    LogLine("tlsprobe: SSL_connect rc=%d err=%s verify=%ld (%s)", src,
            err ? ERR_error_string(err, nullptr) : "(none)",
            SSL_get_verify_result(ssl),
            X509_verify_cert_error_string(SSL_get_verify_result(ssl)));
    X509* cert = SSL_get1_peer_certificate(ssl);
    if (cert) {
        GENERAL_NAMES* sans = (GENERAL_NAMES*)X509_get_ext_d2i(
            cert, NID_subject_alt_name, nullptr, nullptr);
        if (sans) {
            int n = sk_GENERAL_NAME_num(sans);
            for (int i = 0; i < n; ++i) {
                GENERAL_NAME* gn = sk_GENERAL_NAME_value(sans, i);
                if (gn->type == GEN_DNS) {
                    LogLine("tlsprobe: SAN DNS=%.*s",
                            (int)ASN1_STRING_length(gn->d.ia5),
                            (const char*)ASN1_STRING_get0_data(gn->d.ia5));
                } else {
                    LogLine("tlsprobe: SAN type=%d", gn->type);
                }
            }
            GENERAL_NAMES_free(sans);
        } else {
            LogLine("tlsprobe: SAN none");
        }
        char cn[256];
        int cnlen = X509_NAME_get_text_by_NID(X509_get_subject_name(cert),
                                              NID_commonName, cn, sizeof(cn));
        LogLine("tlsprobe: CN=%.*s", cnlen > 0 ? cnlen : 0, cn);
        X509_free(cert);
    }
    SSL_shutdown(ssl);
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    close(fd);
    freeaddrinfo(res);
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
    TlsProbe();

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
        {"save-session-interval", "5"},   // spike: sesi singkat; Fase 2 pakai 20 dtk (plan §9.2)
        {"auto-save-interval", "5"},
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

    // aria2 memuat input-file pada turn run() pertama (bukan di sessionNew):
    // beri beberapa turn agar download hasil restore terdaftar sebelum
    // memutuskan per-slot mana yang di-addUri (tanpa ini addUri menduplikasi
    // job hasil restore — terbukti di log run sebelumnya).
    uint64_t known[2] = {0, 0};
    const char* job_urls[2] = {SPIKE_URL1, SPIKE_URL2};
    const char* job_names[2] = {"linux-6.11.tar.xz", "linux-6.10.tar.xz"};
    const int64_t kExpectedSize[2] = {146900704, 145142812};  // ukuran resmi kernel.org (spike)
    auto assign_slot = [&](uint64_t gid) -> int {
        if (gid == known[0]) return 0;
        if (gid == known[1]) return 1;
        int pref = -1;
        if (aria2::DownloadHandle* dh = aria2::getDownloadHandle(session, gid)) {
            auto files = dh->getFiles();
            if (!files.empty()) {
                if (files[0].path.find("6.11") != std::string::npos) pref = 0;
                else if (files[0].path.find("6.10") != std::string::npos) pref = 1;
            }
            aria2::deleteDownloadHandle(dh);
        }
        int slot = (pref >= 0 && known[pref] == 0)
                       ? pref
                       : (known[0] == 0 ? 0 : (known[1] == 0 ? 1 : -1));
        if (slot >= 0) known[slot] = gid;
        return slot;
    };

    aria2::GlobalStat stat0 = aria2::getGlobalStat(session);
    for (int i = 0; i < 10 &&
                    stat0.numActive + stat0.numWaiting + stat0.numStopped == 0;
         ++i) {
        aria2::run(session, aria2::RUN_ONCE);
        stat0 = aria2::getGlobalStat(session);
        if (has_session && i < 3) {
            LogLine("startup turn %d: active=%d waiting=%d stopped=%d runActive=%zu", i,
                    stat0.numActive, stat0.numWaiting, stat0.numStopped,
                    aria2::getActiveDownload(session).size());
        }
    }
    LogLine("restored (after initial turns): active=%d waiting=%d stopped=%d down=%d B/s",
            stat0.numActive, stat0.numWaiting, stat0.numStopped, stat0.downloadSpeed);
    for (aria2::A2Gid gid : aria2::getActiveDownload(session)) {
        int slot = assign_slot(gid);
        if (slot >= 0) {
            LogLine("restored gid=%s -> slot %d", aria2::gidToHex(gid).c_str(), slot);
        }
    }

    // Keputusan per slot: hasil restore (known) > file lengkap di disk
    // (job selesai dari sesi sebelumnya tidak diunduh ulang) > addUri baru.
    for (int i = 0; i < 2; ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", kDownloads, job_names[i]);
        char ctrl[560];
        snprintf(ctrl, sizeof(ctrl), "%s.aria2", path);
        struct stat fst, cst;
        bool fexists = stat(path, &fst) == 0;
        bool cexists = stat(ctrl, &cst) == 0;
        LogLine("startup slot%d known=%llu fileSize=%lld ctrl=%s", i,
                (unsigned long long)known[i], fexists ? (long long)fst.st_size : -1LL,
                cexists ? "yes" : "no");
        if (known[i] != 0) continue;
        if (fexists && fst.st_size == kExpectedSize[i] && !cexists) {
            known[i] = ~0ULL;  // sentinel selesai-di-disk (tanpa gid aria2)
            std::lock_guard<std::mutex> lock(g_shared.m);
            g_shared.jobs[i].known = true;
            g_shared.jobs[i].gid = 0;
            g_shared.jobs[i].total = kExpectedSize[i];
            g_shared.jobs[i].done = kExpectedSize[i];
            g_shared.jobs[i].status = aria2::DOWNLOAD_COMPLETE;
            g_shared.jobs[i].error = 0;
            LogLine("slot%d already complete on disk (%lld bytes) - skip addUri", i,
                    (long long)kExpectedSize[i]);
            continue;
        }
        aria2::A2Gid gid = 0;
        aria2::KeyVals per = {{"split", "8"}, {"max-connection-per-server", "8"}};
        int rv = aria2::addUri(session, &gid, {job_urls[i]}, per);
        known[i] = gid;
        LogLine("addUri[%d] rv=%d gid=%s %s", i, rv, aria2::gidToHex(gid).c_str(), job_urls[i]);
    }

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
                // Targetkan job yang benar-benar aktif/paused (slot mana pun),
                // berdasarkan status snapshot terakhir — bukan job yang sudah
                // selesai/error. Job error: Cross = coba lagi dari URL asal.
                int slot = -1;
                for (int i = 0; i < 2; ++i) {
                    int st = last_logged_status[i];
                    if (known[i] && (st == aria2::DOWNLOAD_ACTIVE ||
                                     st == aria2::DOWNLOAD_PAUSED ||
                                     st == aria2::DOWNLOAD_WAITING)) {
                        slot = i;
                        break;
                    }
                }
                if (slot >= 0) {
                    aria2::A2Gid target = known[slot];
                    if (last_logged_status[slot] == aria2::DOWNLOAD_PAUSED) {
                        int rv = aria2::unpauseDownload(session, target);
                        LogLine("resume slot%d gid=%s rv=%d", slot,
                                aria2::gidToHex(target).c_str(), rv);
                    } else {
                        int rv = aria2::pauseDownload(session, target, false);
                        LogLine("pause slot%d gid=%s rv=%d", slot,
                                aria2::gidToHex(target).c_str(), rv);
                    }
                } else {
                    int eslot = -1;
                    for (int i = 0; i < 2; ++i) {
                        if (known[i] && last_logged_status[i] == aria2::DOWNLOAD_ERROR) {
                            eslot = i;
                            break;
                        }
                    }
                    if (eslot >= 0) {
                        // Job error (mis. DNS gagal): Cross = coba lagi dari URL asal
                        // (remove + addUri baru; strategi re-resolve plan Fase 4).
                        aria2::A2Gid target = known[eslot];
                        aria2::removeDownload(session, target, true);
                        aria2::A2Gid ngid = 0;
                        aria2::KeyVals per = {{"split", "8"}, {"max-connection-per-server", "8"}};
                        int rv = aria2::addUri(session, &ngid, {job_urls[eslot]}, per);
                        known[eslot] = ngid;
                        last_logged_status[eslot] = -2;
                        last_logged_done[eslot] = 0;
                        LogLine("retry slot%d after error: rv=%d gid=%s %s", eslot, rv,
                                aria2::gidToHex(ngid).c_str(), job_urls[eslot]);
                    } else if (known[0] == 0 && known[1] == 0) {
                        std::vector<aria2::A2Gid> active = aria2::getActiveDownload(session);
                        if (!active.empty()) {
                            int rv = aria2::pauseDownload(session, active[0], false);
                            LogLine("pause (pre-snapshot) gid=%s rv=%d",
                                    aria2::gidToHex(active[0]).c_str(), rv);
                        } else {
                            LogLine("toggle-pause: no gid yet");
                        }
                    } else {
                        LogLine("toggle-pause: no active/paused/error job");
                    }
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

        // Temukan download hasil restore yang belum dikenal slot-nya
        // (assign_slot memetakan berdasarkan nama file: 6.11 -> 0, 6.10 -> 1).
        for (aria2::A2Gid gid : aria2::getActiveDownload(session)) {
            if (gid == known[0] || gid == known[1]) continue;
            int slot = assign_slot(gid);
            if (slot >= 0) {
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

// ---------------------------------------------------------------- getaddrinfo shim (PS4)
// Musl getaddrinfo OpenOrbis selalu gagal -11 (System error) untuk hostname
// apa pun di sandbox aplikasi (terbukti diagnostik: /etc/resolv.conf tidak
// ada, semua varian hostname gagal, numerik berhasil). Shim ini menggantikan
// getaddrinfo untuk seluruh aplikasi: resolusi A record via query DNS UDP
// manual ke server dari sceNetGetDnsInfo(). Definisi kuat di objek utama
// mengalahkan member arsip libc.a saat static link.
// TODO Fase 2: pindahkan ke source/platform/net_compat.cpp.
namespace {

int g_dns_calls = 0;  // hanya untuk membatasi log diagnostik

bool ParseServicePort(const char* serv, uint16_t* out) {
    if (!serv) { *out = 0; return true; }
    char* end = nullptr;
    long v = strtol(serv, &end, 10);
    if (end && *end == '\0' && v >= 0 && v <= 65535) { *out = (uint16_t)v; return true; }
    struct NamedSvc { const char* name; uint16_t port; };
    static const NamedSvc kNamed[] = {
        {"http", 80}, {"https", 443}, {"ftp", 21}, {"ssh", 22}, {"telnet", 23},
        {"smtp", 25}, {"domain", 53}, {"pop3", 110}, {"imap", 143},
        {"imaps", 993}, {"pop3s", 995},
    };
    for (auto& s : kNamed) {
        if (strcasecmp(serv, s.name) == 0) { *out = s.port; return true; }
    }
    return false;
}

bool SkipDnsName(const uint8_t* buf, size_t len, size_t off, size_t* next) {
    for (;;) {
        if (off >= len) return false;
        uint8_t label = buf[off];
        if (label == 0) { *next = off + 1; return true; }
        if ((label & 0xC0) == 0xC0) {
            if (off + 2 > len) return false;
            *next = off + 2;
            return true;
        }
        if ((label & 0xC0) != 0) return false;
        off += 1 + label;
    }
}

bool DnsQueryA(const in_addr& server, const char* host, in_addr* out, int* count,
               bool* nxdomain) {
    *count = 0;
    *nxdomain = false;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    timeval tv;
    tv.tv_sec = 3;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    uint8_t packet[512];
    memset(packet, 0, sizeof(packet));
    uint16_t id = 0;
    if (getentropy(&id, sizeof(id)) != 0) {
        id = (uint16_t)(getpid() ^ (uint16_t)(uintptr_t)packet ^ 0x4C49);
    }
    packet[0] = (uint8_t)(id >> 8);
    packet[1] = (uint8_t)(id & 0xFF);
    packet[2] = 0x01;  // RD
    packet[5] = 1;     // qdcount = 1
    size_t pos = 12;
    const char* p = host;
    while (*p) {
        const char* dot = strchr(p, '.');
        size_t lablen = dot ? (size_t)(dot - p) : strlen(p);
        if (lablen == 0 || lablen > 63 || pos + 1 + lablen + 5 > sizeof(packet)) {
            close(fd);
            return false;
        }
        packet[pos++] = (uint8_t)lablen;
        memcpy(packet + pos, p, lablen);
        pos += lablen;
        if (!dot) break;
        p = dot + 1;
    }
    packet[pos++] = 0;
    packet[pos++] = 0;
    packet[pos++] = 1;  // QTYPE A
    packet[pos++] = 0;
    packet[pos++] = 1;  // QCLASS IN

    sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    dst.sin_addr = server;
    if (sendto(fd, packet, pos, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) < 0) {
        close(fd);
        return false;
    }
    for (int tries = 0; tries < 3; ++tries) {
        sockaddr_in from;
        socklen_t flen = sizeof(from);
        ssize_t n = recvfrom(fd, packet, sizeof(packet), 0,
                             reinterpret_cast<sockaddr*>(&from), &flen);
        if (n < 12) { close(fd); return false; }
        uint16_t rid = (uint16_t)((packet[0] << 8) | packet[1]);
        if (rid != id) continue;
        uint16_t flags = (uint16_t)((packet[2] << 8) | packet[3]);
        uint16_t qd = (uint16_t)((packet[4] << 8) | packet[5]);
        uint16_t an = (uint16_t)((packet[6] << 8) | packet[7]);
        int rcode = flags & 0xF;
        if (rcode == 3) { *nxdomain = true; close(fd); return true; }
        if (rcode != 0) { close(fd); return false; }
        size_t off = 12;
        for (int i = 0; i < qd; ++i) {
            size_t nx = 0;
            if (!SkipDnsName(packet, (size_t)n, off, &nx) || nx + 4 > (size_t)n) {
                close(fd);
                return false;
            }
            off = nx + 4;
        }
        for (int i = 0; i < an; ++i) {
            size_t nx = 0;
            if (!SkipDnsName(packet, (size_t)n, off, &nx)) { close(fd); return false; }
            off = nx;
            if (off + 10 > (size_t)n) { close(fd); return false; }
            uint16_t type = (uint16_t)((packet[off] << 8) | packet[off + 1]);
            uint16_t rdlen = (uint16_t)((packet[off + 8] << 8) | packet[off + 9]);
            off += 10;
            if (off + rdlen > (size_t)n) { close(fd); return false; }
            if (type == 1 && rdlen == 4 && *count < 8) {
                memcpy(&out[*count], packet + off, 4);
                ++(*count);
            }
            off += rdlen;
        }
        close(fd);
        return true;
    }
    close(fd);
    return false;
}

addrinfo* MakeAddrinfo(const in_addr& addr, uint16_t port, int socktype, int protocol,
                       const char* canonname) {
    addrinfo* ai = (addrinfo*)calloc(1, sizeof(addrinfo));
    if (!ai) return nullptr;
    sockaddr_in* sin = (sockaddr_in*)calloc(1, sizeof(sockaddr_in));
    if (!sin) { free(ai); return nullptr; }
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    sin->sin_addr = addr;
    ai->ai_family = AF_INET;
    ai->ai_socktype = socktype;
    ai->ai_protocol = protocol;
    ai->ai_addrlen = sizeof(*sin);
    ai->ai_addr = reinterpret_cast<sockaddr*>(sin);
    if (canonname) ai->ai_canonname = strdup(canonname);
    return ai;
}

addrinfo* MakeAddrinfo6(const in6_addr& addr, uint16_t port, int socktype, int protocol,
                        const char* canonname) {
    addrinfo* ai = (addrinfo*)calloc(1, sizeof(addrinfo));
    if (!ai) return nullptr;
    sockaddr_in6* sin6 = (sockaddr_in6*)calloc(1, sizeof(sockaddr_in6));
    if (!sin6) { free(ai); return nullptr; }
    sin6->sin6_family = AF_INET6;
    sin6->sin6_port = htons(port);
    sin6->sin6_addr = addr;
    ai->ai_family = AF_INET6;
    ai->ai_socktype = socktype;
    ai->ai_protocol = protocol;
    ai->ai_addrlen = sizeof(*sin6);
    ai->ai_addr = reinterpret_cast<sockaddr*>(sin6);
    if (canonname) ai->ai_canonname = strdup(canonname);
    return ai;
}

}  // namespace

extern "C" int getaddrinfo(const char* host, const char* serv, const addrinfo* hints,
                           addrinfo** res) {
    if (!res) return EAI_BADFLAGS;
    *res = nullptr;
    uint16_t port = 0;
    if (!ParseServicePort(serv, &port)) return EAI_SERVICE;
    const int family = hints ? hints->ai_family : AF_UNSPEC;
    const int flags = hints ? hints->ai_flags : 0;
    const bool numeric_only = (flags & AI_NUMERICHOST) != 0;
    const int socktype = (hints && hints->ai_socktype) ? hints->ai_socktype : SOCK_STREAM;
    const int protocol = (hints && hints->ai_protocol)
                             ? hints->ai_protocol
                             : (socktype == SOCK_DGRAM ? IPPROTO_UDP : IPPROTO_TCP);
    const bool log_it = (g_dns_calls++ < 30);
    auto finish_log = [&](int rc, const char* ipstr) {
        if (log_it) {
            LogLine("shim getaddrinfo host=%s svc=%s fam=%d -> rc=%d %s",
                    host ? host : "(null)", serv ? serv : "-", family, rc, ipstr);
        }
    };
    if (host) {
        in6_addr a6;
        if (inet_pton(AF_INET6, host, &a6) == 1) {
            if (family == AF_INET) {
                finish_log(EAI_ADDRFAMILY, "");
                return EAI_ADDRFAMILY;
            }
            addrinfo* ai6 = MakeAddrinfo6(a6, port, socktype, protocol,
                                          (flags & AI_CANONNAME) ? host : nullptr);
            if (!ai6) return EAI_MEMORY;
            *res = ai6;
            char ipbuf6[64];
            inet_ntop(AF_INET6, &a6, ipbuf6, sizeof(ipbuf6));
            finish_log(0, ipbuf6);
            return 0;
        }
    }
    if (family == AF_INET6) {
        finish_log(EAI_ADDRFAMILY, "");
        return EAI_ADDRFAMILY;
    }

    in_addr addr;
    memset(&addr, 0, sizeof(addr));
    bool have = false;
    if (!host) {
        if (!(flags & AI_PASSIVE)) addr.s_addr = htonl(INADDR_LOOPBACK);
        have = true;
    } else if (inet_pton(AF_INET, host, &addr) == 1) {
        have = true;
    } else if (!numeric_only && strcmp(host, "localhost") == 0) {
        addr.s_addr = htonl(INADDR_LOOPBACK);
        have = true;
    }
    if (!have && numeric_only) {
        // AI_NUMERICHOST: hanya literal numerik yang sah (dipakai
        // aria2 isNumericHost untuk memutuskan SNI/verifikasi TLS).
        finish_log(EAI_NONAME, "numeric-only");
        return EAI_NONAME;
    }
    if (!have) {
        in_addr servers[2];
        int nservers = 0;
        OrbisNetDnsInfo dinfo;
        memset(&dinfo, 0, sizeof(dinfo));
        sceNetGetDnsInfo(&dinfo, 0);
        in_addr prim, sec;
        memcpy(&prim, &dinfo.primary_dns, sizeof(prim));
        memcpy(&sec, &dinfo.secondary_dns, sizeof(sec));
        if (prim.s_addr != 0) servers[nservers++] = prim;
        if (sec.s_addr != 0 && sec.s_addr != prim.s_addr) servers[nservers++] = sec;
        if (nservers == 0) { servers[0].s_addr = inet_addr("1.1.1.1"); nservers = 1; }

        in_addr ips[8];
        int count = 0;
        bool nx = false;
        for (int i = 0; i < nservers && count == 0; ++i) {
            DnsQueryA(servers[i], host, ips, &count, &nx);
            if (nx) break;
        }
        if (nx) { finish_log(EAI_NONAME, "nxdomain"); return EAI_NONAME; }
        if (count == 0) { finish_log(EAI_NONAME, "no A record"); return EAI_NONAME; }

        addrinfo* head = nullptr;
        addrinfo** tail = &head;
        for (int i = 0; i < count; ++i) {
            addrinfo* ai = MakeAddrinfo(ips[i], port, socktype, protocol,
                                        (i == 0 && (flags & AI_CANONNAME)) ? host : nullptr);
            if (!ai) {
                freeaddrinfo(head);
                return EAI_MEMORY;
            }
            *tail = ai;
            tail = &ai->ai_next;
        }
        *res = head;
        char ipbuf[64];
        inet_ntop(AF_INET, &ips[0], ipbuf, sizeof(ipbuf));
        finish_log(0, ipbuf);
        return 0;
    }

    addrinfo* ai = MakeAddrinfo(addr, port, socktype, protocol,
                                (flags & AI_CANONNAME) && host ? host : nullptr);
    if (!ai) return EAI_MEMORY;
    *res = ai;
    char ipbuf[64];
    inet_ntop(AF_INET, &addr, ipbuf, sizeof(ipbuf));
    finish_log(0, ipbuf);
    return 0;
}

extern "C" void freeaddrinfo(addrinfo* res) {
    while (res) {
        addrinfo* nxt = res->ai_next;
        free(res->ai_addr);
        free(res->ai_canonname);
        free(res);
        res = nxt;
    }
}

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
