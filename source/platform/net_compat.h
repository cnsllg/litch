#pragma once

// Compat jaringan PS4 — pelajaran Spike S1 (terbukti di konsol):
//  - Jaringan wajib di-init (modul NET + sceNetInit + pool) sebelum
//    socket/DNS apa pun dipakai.
//  - getaddrinfo musl OpenOrbis selalu gagal untuk hostname di sandbox
//    aplikasi (/etc/resolv.conf tidak ada) — file ini menyediakan
//    getaddrinfo/freeaddrinfo pengganti berbasis query DNS UDP manual
//    ke server dari sceNetGetDnsInfo, dan menghormati AI_NUMERICHOST
//    (dipakai aria2 untuk keputusan SNI/verifikasi TLS).
//  - getentropy disediakan lewat /dev/urandom (referensi weak dari
//    OpenSSL tidak menarik implementasi musl saat static link).
namespace litch::platform {

bool NetInit();

}  // namespace litch::platform
