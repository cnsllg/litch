#pragma once

#include <string>

// Console storage layout (plan §12): /data/Litch/...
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

// Create DataRoot + downloads/aria2/logs subfolders idempotently.
// Returns false + message on a real error (not EEXIST).
bool EnsureDirs(std::string* error);

}  // namespace litch::paths
