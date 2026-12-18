#include "app/i18n.h"

#include <stdarg.h>
#include <stdio.h>

#include <cstring>

namespace litch::app {
namespace {

std::atomic<Language> g_language{Language::English};

struct Entry {
    const char* en;
    const char* id;
};

// Bahasa Indonesia catalog. Keys are the exact English source strings
// passed to T()/TF(); placeholders (%s/%d/%.1f...) must keep their
// order. Duplicate keys are rejected by the host test.
const Entry kIndonesian[] = {
    // Header / tabs
    {"Queue", "Antrean"},
    {"Settings", "Pengaturan"},
    {"Speed", "Kecepatan"},
    {"Log", "Log"},
    {"Engine ready", "Mesin siap"},
    {"Engine starting", "Mesin memulai"},
    {"Engine FAILED", "Mesin GAGAL"},
    {"Telegram off", "Telegram mati"},
    {"%s free", "%s bebas"},
    // Queue
    {"Downloads", "Unduhan"},
    {"%d downloading | %d paused | %d installed", "%d mengunduh | %d jeda | %d terinstal"},
    {"QUEUE", "ANTREAN"},
    {"OVERVIEW", "RINCIAN"},
    {"Resolving URL...", "Menyelesaikan URL..."},
    {"No downloads yet.", "Belum ada unduhan."},
    {"Triangle: actions / add from Debug URL (set in Settings)",
     "Segitiga: aksi / tambah dari Debug URL (atur di Pengaturan)"},
    {"Select a download to see its details.", "Pilih unduhan untuk melihat rinciannya."},
    {"Downloaded", "Terunduh"},
    {"Total size", "Ukuran total"},
    {"unknown", "tidak diketahui"},
    {"Progress", "Progres"},
    {"Time remaining", "Sisa waktu"},
    {"Source", "Sumber"},
    {"File", "File"},
    {"No log yet.", "Belum ada log."},
    {"Download dir: %s", "Folder unduhan: %s"},
    {"Free space: %s", "Ruang bebas: %s"},
    // Job status words
    {"Downloading", "Mengunduh"},
    {"Waiting", "Menunggu"},
    {"Paused", "Dijeda"},
    {"Complete", "Selesai"},
    {"Installing", "Menginstal"},
    {"Waiting for install", "Menunggu instalasi"},
    {"Installed", "Terinstal"},
    {"Install failed", "Instalasi gagal"},
    {"Failed", "Gagal"},
    // Action menu
    {"Pause", "Jeda"},
    {"Resume", "Lanjut"},
    {"Install", "Instal"},
    {"Reinstall", "Instal ulang"},
    {"Retry", "Coba lagi"},
    {"Move file...", "Pindah file..."},
    {"Delete", "Hapus"},
    {"Add from Debug URL", "Tambah dari Debug URL"},
    {"Actions", "Aksi"},
    {"Up/Down select | X confirm | Circle back",
     "Atas/Bawah pilih | X konfirmasi | Lingkaran kembali"},
    // Settings
    {"Bot token", "Token bot"},
    {"Chat ID", "Chat ID"},
    {"Status", "Status"},
    {"Test connection", "Uji koneksi"},
    {"Press X to test", "Tekan X untuk uji"},
    {"Pairing code", "Kode pairing"},
    {"DOWNLOADS", "UNDUHAN"},
    {"Max concurrent", "Maks. bersamaan"},
    {"Connections per file", "Koneksi per file"},
    {"Download storage", "Penyimpanan unduhan"},
    {"Auto-install", "Instal otomatis"},
    {"Delete pkg after install", "Hapus pkg setelah instal"},
    {"TOOLS", "ALAT"},
    {"Debug URL", "Debug URL"},
    {"Language", "Bahasa"},
    {"Not paired", "Belum pairing"},
    {"Off", "Mati"},
    {"Not set", "Belum diatur"},
    {"Internal", "Internal"},
    {"%s (not connected)", "%s (tidak terhubung)"},
    {"Yes", "Ya"},
    {"No", "Tidak"},
    {"X: edit bot token", "X: ubah token bot"},
    {"X: test the bot connection", "X: uji koneksi bot"},
    {"Left/Right: adjust (applies on restart)", "Kiri/Kanan: ubah (berlaku saat restart)"},
    {"Left/Right: choose download disk (new jobs only)",
     "Kiri/Kanan: pilih disk unduhan (job baru saja)"},
    {"Left/Right: choose language", "Kiri/Kanan: pilih bahasa"},
    {"X: toggle", "X: ubah"},
    {"X: edit URL", "X: ubah URL"},
    {"Config: %s", "Config: %s"},
    {"New bot: @BotFather > /newbot,", "Bot baru: @BotFather > /newbot,"},
    {"then paste the token here or on the TV.", "lalu tempel tokennya di sini atau di TV."},
    {"Pairing: message your bot, then", "Pairing: kirim pesan ke bot, lalu"},
    {"reply /pair <code shown above>.", "balas /pair <kode di atas>."},
    // Speed
    {"Speed test", "Tes kecepatan"},
    {"Downloads from Debian's mirrors as fast as it can and then",
     "Mengunduh dari mirror Debian secepat mungkin lalu"},
    {"throws the data away. Nothing is saved to disk.",
     "membuang datanya. Tidak ada yang disimpan ke disk."},
    {"Select a test with Up/Down and press X to run it.",
     "Pilih tes dengan Atas/Bawah lalu tekan X untuk menjalankan."},
    {"Not run", "Belum dijalankan"},
    {"Running...", "Berjalan..."},
    {"Failed: %s", "Gagal: %s"},
    {"%.1f Mbps  |  %s  |  %d conn", "%.1f Mbps  |  %s  |  %d koneksi"},
    {"%s  |  %d connections  |  %.0f / %.0f s  |  peak %.1f Mbps",
     "%s  |  %d koneksi  |  %.0f / %.0f dtk  |  puncak %.1f Mbps"},
    {"X: run selected test (10-15 seconds)", "X: jalankan tes terpilih (10-15 detik)"},
    {"X: stop test", "X: hentikan tes"},
    {"HTTPS - many connections", "HTTPS - banyak koneksi"},
    {"HTTP - many connections", "HTTP - banyak koneksi"},
    {"HTTPS - single connection", "HTTPS - satu koneksi"},
    {"HTTP - single connection", "HTTP - satu koneksi"},
    // Log page
    {"Latest application log lines (secrets are redacted).",
     "Baris log aplikasi terakhir (rahasia disamarkan)."},
    {"(empty)", "(kosong)"},
    // Update dialog
    {"Update", "Pembaruan"},
    {"New version v%s is available.", "Versi baru v%s tersedia."},
    {"Download it now?", "Unduh sekarang?"},
    {"X: Download    O: Later", "X: Unduh    O: Nanti"},
    {"Update downloaded.", "Pembaruan terunduh."},
    {"Close Litch, then install it from GoldHEN Package Installer.",
     "Tutup Litch, lalu instal dari GoldHEN Package Installer."},
    {"X: OK", "X: OK"},
    // Footers
    {"L1/R1 tab | Options exit", "L1/R1 tab | Options keluar"},
    {"L1/R1 tab | Triangle actions | Options exit", "L1/R1 tab | Segitiga aksi | Options keluar"},
    {"L1/R1 tab | Up/Down select | X confirm | Left/Right adjust | Options exit",
     "L1/R1 tab | Atas/Bawah pilih | X konfirmasi | Kiri/Kanan ubah | Options keluar"},
    {"L1/R1 tab | Up/Down select | X run/stop test | Options exit",
     "L1/R1 tab | Atas/Bawah pilih | X jalankan/hentikan tes | Options keluar"},
    // Notices / IME
    {"Settings saved from web browser", "Pengaturan disimpan dari browser"},
    {"%s saved", "%s disimpan"},
    {"Max concurrent saved (applies on restart)",
     "Maks. bersamaan disimpan (berlaku saat restart)"},
    {"Split saved (applies on restart)", "Koneksi per file disimpan (berlaku saat restart)"},
    {"Download storage: %s (new jobs only)", "Penyimpanan unduhan: %s (job baru saja)"},
    {"Language: %s", "Bahasa: %s"},
    {"Download URL (.pkg)", "URL unduhan (.pkg)"},
    {"Destination directory", "Folder tujuan"},
    {"Bot token unchanged", "Token bot tidak berubah"},
    {"Invalid bot token format", "Format token bot tidak valid"},
    {"Testing bot connection...", "Menguji koneksi bot..."},
    {"Update download queued", "Unduhan pembaruan masuk antrean"},
    {"Could not queue the update download", "Tidak bisa memasukkan unduhan pembaruan"},
    {"Speed test running...", "Tes kecepatan berjalan..."},
    {"Speed test stopped", "Tes kecepatan dihentikan"},
    {"Speed test could not start", "Tes kecepatan tidak bisa dimulai"},
    {"Checking for updates...", "Memeriksa pembaruan..."},
};

const char* Lookup(const char* key) {
    if (g_language.load(std::memory_order_relaxed) == Language::English) return key;
    for (const auto& e : kIndonesian) {
        if (std::strcmp(e.en, key) == 0) return e.id;
    }
    return key;  // fallback: English source string
}

}  // namespace

void SetLanguage(Language lang) { g_language.store(lang, std::memory_order_relaxed); }

Language GetLanguage() { return g_language.load(std::memory_order_relaxed); }

const char* LanguageCode(Language lang) {
    return lang == Language::Indonesian ? "id" : "en";
}

bool ParseLanguage(const std::string& code, Language* out) {
    if (code == "en") {
        if (out) *out = Language::English;
        return true;
    }
    if (code == "id") {
        if (out) *out = Language::Indonesian;
        return true;
    }
    return false;
}

const char* T(const char* key) { return Lookup(key); }

std::string TF(const char* key, ...) {
    const char* fmt = Lookup(key);
    char buf[1024];
    va_list ap;
    va_start(ap, key);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

std::vector<std::pair<std::string, std::string>> CatalogEntries() {
    std::vector<std::pair<std::string, std::string>> out;
    out.reserve(sizeof(kIndonesian) / sizeof(kIndonesian[0]));
    for (const auto& e : kIndonesian) out.push_back({e.en, e.id});
    return out;
}

}  // namespace litch::app
