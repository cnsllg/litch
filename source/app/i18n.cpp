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
    // Telegram bot (Fase B)
    {"Cancelled", "Dibatalkan"},
    {"Cancel", "Batal"},
    {"Download complete", "Unduhan selesai"},
    {"Download failed", "Unduhan gagal"},
    {"User", "Pengguna"},
    {"Time / ETA", "Waktu / ETA"},
    {"Download from", "Unduh dari"},
    {"Engine", "Mesin"},
    {"Mode", "Mode"},
    {"Status System", "Status Sistem"},
    {"Free disk", "Disk bebas"},
    {"Download", "Unduh"},
    {"Uptime", "Uptime"},
    {"Total download", "Total unduhan"},
    {"Download complete: %s (%s)", "Unduhan selesai: %s (%s)"},
    {"Download cancelled: %s", "Unduhan dibatalkan: %s"},
    {"Download complete and installed: %s (%s)", "Unduhan selesai dan terinstal: %s (%s)"},
    {"Download complete but install failed: %s - %s",
     "Unduhan selesai tetapi instalasi gagal: %s - %s"},
    {"Download failed: %s - %s", "Unduhan gagal: %s - %s"},
    {"No jobs yet. Send a download link to add one.",
     "Belum ada job. Kirim link unduhan untuk menambah."},
    {"Jobs (%d):", "Job (%d):"},
    {"Litch download bot\n"
     "Send a download link (or several, one per line) and it will be queued on the PS4.\n\n"
     "Commands:\n"
     "/add <url> - queue a download\n"
     "/status - list jobs with progress\n"
     "/pause [no|id] - pause a job (default: the downloading one)\n"
     "/resume [no|id] - resume a paused job\n"
     "/cancel [no|id] - cancel and delete partial files\n"
     "/help - this text\n"
     "Job numbers are the ones shown by /status.",
     "Bot unduhan Litch\n"
     "Kirim link unduhan (boleh beberapa, satu per baris) dan link akan diantrekan di PS4.\n\n"
     "Perintah:\n"
     "/add <url> - antrekan unduhan\n"
     "/status - daftar job beserta progres\n"
     "/pause [no|id] - jeda job (default: yang sedang mengunduh)\n"
     "/resume [no|id] - lanjutkan job yang dijeda\n"
     "/cancel [no|id] - batalkan dan hapus file parsial\n"
     "/help - teks ini\n"
     "Nomor job sama dengan yang tampil di /status."},
    {"This bot is not paired with a console yet.\n"
     "A 6-digit pairing code is shown on the TV (Settings tab).\n"
     "Send: /pair <code> within 5 minutes.",
     "Bot ini belum dipasangkan dengan konsol.\n"
     "Kode pairing 6 digit tampil di TV (tab Pengaturan).\n"
     "Kirim: /pair <kode> dalam 5 menit."},
    {"Incorrect or expired pairing code. Look at the TV screen (Settings tab) for the current "
     "code, then send /pair <code>.",
     "Kode pairing salah atau kedaluwarsa. Lihat layar TV (tab Pengaturan) untuk kode terbaru, "
     "lalu kirim /pair <kode>."},
    {"Paired! Send a download link, or /help for commands.",
     "Terpasangkan! Kirim link unduhan, atau /help untuk daftar perintah."},
    {"Paired with this console.\n%s", "Terpasangkan dengan konsol ini.\n%s"},
    {"Already paired with this chat.", "Sudah terpasangkan dengan chat ini."},
    {"Job not found. Send /status to list jobs.",
     "Job tidak ditemukan. Kirim /status untuk daftar job."},
    {"pause", "menjeda"},
    {"resume", "melanjutkan"},
    {"cancel", "membatalkan"},
    {"Resumed", "Dilanjutkan"},
    {"%s: %s", "%s: %s"},
    {"Could not %s %s.", "Tidak bisa %s %s."},
    {"No link found. Send a URL like https://example.com/file.pkg",
     "Tidak ada link. Kirim URL seperti https://example.com/file.pkg"},
    {"Queued: %s", "Diantrekan: %s"},
    {"Already queued or downloading: %s", "Sudah di antrean atau sedang diunduh: %s"},
    {"Send a download link, or /help for commands.",
     "Kirim link unduhan, atau /help untuk perintah."},
    {"Unknown action", "Aksi tidak dikenal"},
    {"Job no longer exists", "Job sudah tidak ada"},
    {"Could not pause", "Tidak bisa menjeda"},
    {"Could not resume", "Tidak bisa melanjutkan"},
    {"Could not cancel", "Tidak bisa membatalkan"},
    {"Could not resolve the link from %s. Check the link and try again.",
     "Tidak bisa menyelesaikan link dari %s. Periksa link lalu coba lagi."},
    {"Litch update v%s is available. Open Litch to download it.",
     "Pembaruan Litch v%s tersedia. Buka Litch untuk mengunduhnya."},
    {"Litch update downloaded to /data/pkg. Close Litch, then install it from GoldHEN "
     "Package Installer.",
     "Pembaruan Litch terunduh ke /data/pkg. Tutup Litch, lalu instal dari GoldHEN "
     "Package Installer."},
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
