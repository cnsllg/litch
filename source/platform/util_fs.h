#pragma once

#include <string>

// Utilitas filesystem host+PS4 (POSIX). Sengaja tidak memakai struct stat
// untuk ukuran file: layout-nya terbukti salah offset di TU aplikasi PS4
// (st_size membaca st_blocks — temuan Spike S1).
namespace litch::util {

// mkdir -p untuk satu direktori (semua parent dibuat). Idempotent.
bool EnsureDir(const std::string& path);

// Tulis atomik: tulis ke "<path>.tmp" lalu rename ke path.
bool WriteFileAtomic(const std::string& path, const std::string& data);

bool ReadFile(const std::string& path, std::string* out);
bool FileExists(const std::string& path);

// Ukuran file via fopen+fseeko/ftello; -1 bila tidak ada.
long long FileSize(const std::string& path);

// Ruang kosong (bytes) di filesystem containing dir; -1 bila gagal.
long long FreeSpaceBytes(const std::string& dir);

// Sanitasi nama file dari server/host: basename saja, karakter di luar
// [A-Za-z0-9._\- ] -> '_', tanpa titik/spasi di depan. Kosong -> "download".
std::string SanitizeFilename(const std::string& input);

}  // namespace litch::util
