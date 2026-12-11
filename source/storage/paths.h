#pragma once

#include <string>

// Layout penyimpanan konsol (plan §12): /data/Litch/...
// Override env LITCH_DATA_ROOT hanya untuk unit test host (tidak di-set di PS4).
namespace litch::paths {

std::string DataRoot();
std::string ConfigPath();
std::string JobsPath();
std::string TelegramOffsetPath();
std::string DownloadsDir();
std::string Aria2Dir();
std::string LogsDir();
std::string AppLogPath();
std::string Aria2LogPath();

// Buat DataRoot + subfolder downloads/aria2/logs secara idempotent.
// Mengembalikan false + pesan pada error nyata (bukan EEXIST).
bool EnsureDirs(std::string* error);

}  // namespace litch::paths
