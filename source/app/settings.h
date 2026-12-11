#pragma once

#include <string>

// Konfigurasi pengguna (plan §6.2). File: /data/Litch/config.json.
// Tidak ada kredensial bawaan: token/key selalu milik pengguna sendiri.
namespace litch::app {

struct Settings {
    std::string bot_token;
    long long allowed_chat_id = 0;
    std::string pixeldrain_api_key;
    int max_concurrent = 3;
    int split = 8;
    std::string download_dir;  // kosong = default paths::DownloadsDir()
    bool auto_install = true;
    bool delete_pkg_after_install = false;
    std::string debug_url;  // URL uji Fase 3 (config "debug.debug_url", bukan skema utama)
};

// Baca config dari path. File tidak ada -> buat file default (atomik) dan
// kembalikan default. JSON rusak -> log warn, kembalikan default tanpa
// menimpa file yang ada.
Settings LoadSettings(const std::string& configPath);
bool SaveSettings(const Settings& settings, const std::string& configPath);

// "" -> "(not set)"; <=4 char -> "****"; selainnya "*****" + 4 char terakhir.
std::string MaskSecret(const std::string& secret);

}  // namespace litch::app
