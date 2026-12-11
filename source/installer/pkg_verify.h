#pragma once

#include <string>

// Verifikasi awal file .pkg sebelum install (plan §10 tahap 1, versi kasar
// Fase 3: magic header + ukuran minimum; parsing header lengkap di Fase 7).
namespace litch::installer {

// true bila file ada, >= 4096 byte, dan magic header PKG PS4 (0x7F 'C' 'N' 'T').
// Bila gagal, *error diisi pesan manusiawi.
bool VerifyPkgFile(const std::string& path, std::string* error);

}  // namespace litch::installer
