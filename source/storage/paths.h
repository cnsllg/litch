#pragma once

#include <string>

// Layout penyimpanan konsol (plan §12): /data/Litch/...
// LITCH_DATA_ROOT env override is for host unit tests only (unset on PS4).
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
// Returns false + message on a real error (not EEXIST).
bool EnsureDirs(std::string* error);

}  // namespace litch::paths
