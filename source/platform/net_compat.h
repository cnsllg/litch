#pragma once

// PS4 network compat — Spike S1 lessons (proven on console):
//  - The network must be initialized (NET module + sceNetInit + pool) before
//    socket/DNS apa pun dipakai.
//  - OpenOrbis musl getaddrinfo always fails for hostnames in the app sandbox
//    (/etc/resolv.conf does not exist) — this file provides
//    getaddrinfo/freeaddrinfo pengganti berbasis query DNS UDP manual
//    to the server from sceNetGetDnsInfo, and honors AI_NUMERICHOST
//    (used by aria2 for SNI/verification decisions).
//  - getentropy is provided via /dev/urandom (a weak reference from
//    OpenSSL does not pull the musl implementation when statically linking).
namespace litch::platform {

bool NetInit();

}  // namespace litch::platform
