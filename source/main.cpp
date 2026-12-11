// Litch — aplikasi utama (Fase 2: kerangka).
//
// Urutan hidup: paths/dirs -> logger -> settings -> job_db -> jaringan
// (SceNetInit) -> aria2 engine (thread) -> renderer/pad/UI loop ->
// shutdown berurutan: engine shutdown(force) (control file ter-flush),
// lalu log terakhir. Download nyata via Telegram datang di Fase 3+.
#include <stdio.h>
#include <string.h>

#include "app/job_db.h"
#include "app/logger.h"
#include "app/settings.h"
#include "download/download_manager.h"
#include "platform/net_compat.h"
#include "platform/pad.h"
#include "platform/util_fs.h"
#include "storage/paths.h"
#include "ui/renderer.h"
#include "ui/ui_main.h"

namespace {

const char* kCaCertPath = "/app0/assets/cacert.pem";
const char* kFontPath = "/app0/assets/fonts/Gontserrat-Regular.ttf";

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);

    std::string dirError;
    if (!litch::paths::EnsureDirs(&dirError)) {
        printf("Litch: gagal membuat folder data: %s\n", dirError.c_str());
        return -1;
    }

    auto& log = litch::app::GetLogger();
    if (!log.Init(litch::paths::AppLogPath())) {
        printf("Litch: gagal membuka log: %s\n", litch::paths::AppLogPath().c_str());
        return -1;
    }
    log.Info("=== Litch starting (Fase 2 skeleton) ===");

    litch::app::Settings settings = litch::app::LoadSettings(litch::paths::ConfigPath());
    log.SetSecret(settings.bot_token);
    log.SetSecret(settings.pixeldrain_api_key);
    log.Info("config: chatId=%lld maxConcurrent=%d split=%d autoInstall=%d",
             settings.allowed_chat_id, settings.max_concurrent, settings.split,
             settings.auto_install ? 1 : 0);

    litch::app::JobDb jobDb;
    if (!jobDb.Load(litch::paths::JobsPath())) {
        log.Warn("job_db gagal dimuat, mulai kosong");
    }
    log.Info("jobs terdaftar: %zu", jobDb.Jobs().size());

    if (!litch::platform::NetInit()) {
        log.Error("init jaringan gagal — unduhan tidak akan berjalan (Fase 3+)");
    }

    litch::download::DownloadManager downloads;
    bool engineOk = downloads.Start(settings, kCaCertPath, litch::paths::Aria2LogPath());
    if (!engineOk) {
        log.Error("aria2 engine gagal start");
    }

    litch::ui::Renderer renderer;
    if (!renderer.Init(kFontPath)) {
        log.Error("renderer gagal init");
        downloads.Stop();
        return -1;
    }

    litch::platform::Pad pad;
    if (!pad.Init()) {
        log.Warn("pad tidak tersedia — navigasi tidak akan berfungsi");
    }

    litch::download::EngineSnapshot snap;
    for (int i = 0; i < 100; ++i) {  // tunggu engine ready maks ~5 dtk
        snap = downloads.Snapshot();
        if (snap.ready || snap.failed) break;
        // (loop sibuk singkat; platform pad belum di-poll di fase ini)
        for (volatile int spin = 0; spin < 100000; ++spin) {
        }
    }
    log.Info("engine ready=%d failed=%d", snap.ready ? 1 : 0, snap.failed ? 1 : 0);

    litch::ui::Ui ui(renderer);
    for (uint64_t frame = 0;; ++frame) {
        pad.Poll();
        if (ui.HandleInput(pad)) break;

        litch::download::EngineSnapshot es = downloads.Snapshot();
        litch::ui::UiModel model;
        model.settings = &settings;
        model.logLines = log.LastLines(22);
        model.freeBytes = litch::util::FreeSpaceBytes(litch::paths::DataRoot());
        model.engineReady = es.ready;
        model.engineFailed = es.failed;
        model.jobCount = jobDb.Jobs().size();
        ui.Draw(model);
        renderer.Present(frame);
    }

    log.Info("exit requested: shutting down engine (flush control files)");
    downloads.Stop();
    log.Info("shutdown complete");
    return 0;
}
