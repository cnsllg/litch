// Compat jaringan PS4 (dari Spike S1 — lihat net_compat.h).
// Berkas ini harus mengekspor getaddrinfo/freeaddrinfo/getentropy
// sebagai definisi kuat agar mengalahkan member arsip libc.a.
#include "platform/net_compat.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <orbis/Net.h>
#include <orbis/Sysmodule.h>

namespace litch::platform {

bool NetInit() {
    uint32_t mrc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    int32_t nrc = sceNetInit();
    int32_t prc = sceNetPoolCreate("litchNetPool", 4096, 0);
    printf("net init: loadModuleInternal=0x%08X sceNetInit=%d sceNetPoolCreate=%d\n", mrc, nrc, prc);
    return nrc == 0;
}

}  // namespace litch::platform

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

    if (host) {
        in6_addr a6;
        if (inet_pton(AF_INET6, host, &a6) == 1) {
            if (family == AF_INET) return EAI_ADDRFAMILY;
            addrinfo* ai6 = MakeAddrinfo6(a6, port, socktype, protocol,
                                          (flags & AI_CANONNAME) ? host : nullptr);
            if (!ai6) return EAI_MEMORY;
            *res = ai6;
            return 0;
        }
    }
    if (family == AF_INET6) return EAI_ADDRFAMILY;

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
    if (!have && numeric_only) return EAI_NONAME;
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
        if (nx || count == 0) return EAI_NONAME;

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
        return 0;
    }

    addrinfo* ai = MakeAddrinfo(addr, port, socktype, protocol,
                                (flags & AI_CANONNAME) && host ? host : nullptr);
    if (!ai) return EAI_MEMORY;
    *res = ai;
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
