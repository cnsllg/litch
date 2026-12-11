#include "download/download_manager.h"

#include "storage/paths.h"

namespace litch::download {

bool DownloadManager::Start(const app::Settings& settings, const std::string& caCertPath,
                            const std::string& aria2LogPath) {
    const std::string dir = settings.download_dir.empty() ? paths::DownloadsDir()
                                                          : settings.download_dir;
    return engine_.Start(dir, caCertPath, aria2LogPath, settings.max_concurrent,
                         settings.split);
}

void DownloadManager::Stop() { engine_.Stop(); }

}  // namespace litch::download
