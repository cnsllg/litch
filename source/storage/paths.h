#pragma once

#include <string>
#include <vector>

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

// Download storage target (Settings download.storage_target): the user
// picks a disk, never a free-form path. Values are "internal" or a USB
// mountpoint "/mnt/usb0".."/mnt/usb7". The download directory layout
// under the chosen disk is fixed by Litch:
//   internal -> /data/Litch/downloads
//   /mnt/usbN -> /mnt/usbN/Litch/downloads
bool IsValidStorageTarget(const std::string& target);
std::string DownloadsDirForTarget(const std::string& target);
std::string StorageLabel(const std::string& target);  // "Internal" / "USB 0"
std::string StorageTargetFromLegacyDir(const std::string& dir);
// "internal" first, then each currently mounted USB disk.
std::vector<std::string> AvailableStorageTargets();

// Create DataRoot + downloads/aria2/logs subfolders idempotently.
// Returns false + message on a real error (not EEXIST).
bool EnsureDirs(std::string* error);

}  // namespace litch::paths
