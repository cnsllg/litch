#pragma once

#include <string>

#include "app/settings.h"
#include "download/aria2_engine.h"

// Kebijakan antrean di atas Aria2Engine (plan §5.3).
// Fase 2: hanya siklus hidup engine. Antrean job, pause/resume,
// re-resolve saat link kedaluwarsa, dan siklus flush periodik
// ditambahkan di Fase 3/4 (lihat catatan temuan Spike S1).
namespace litch::download {

class DownloadManager {
public:
    bool Start(const app::Settings& settings, const std::string& caCertPath,
               const std::string& aria2LogPath);
    void Stop();
    EngineSnapshot Snapshot() const { return engine_.Snapshot(); }

private:
    Aria2Engine engine_;
};

}  // namespace litch::download
