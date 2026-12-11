# Litch — Project Plan

**Nama proyek:** Litch\
**Jenis:** Aplikasi PS4 penuh (fpkg / `eboot.bin`, **bukan payload**, bukan program background)\
**Fungsi inti:** Menerima link download dari Telegram, menyelesaikan link hosting menjadi direct link, mengunduh file `.pkg` ke hardisk internal dengan aria2 (multi-koneksi + resume), lalu menginstallnya untuk dimainkan di konsol yang sama. **Tidak ada tahap upload/mirror ke cloud apa pun** (Google Drive, rclone, Telegram cloud, dll.) — berbeda dengan MLTB yang memang berorientasi mirror, Litch berhenti di penyimpanan lokal + install.\
**Status dokumen:** v1.0 — 11 Desember 2026 (dokumen rencana, bukan kode)\
**Target firmware:** **11.00** (terkunci) dengan GoldHEN terbaru — pengujian dan
perilaku API (terutama `sceAppInstUtil`) dipatok pada 11.00.\
**Pendahulu konteks:** riset MLTB (Anas), OrbisWeb, direct-stream-ps5, Remote PKG Installer — lihat [§17 Referensi lengkap](#17-referensi-lengkap)

---

## Daftar isi

1. [Ringkasan eksekutif](#1-ringkasan-eksekutif)
2. [Goals & non-goals](#2-goals--non-goals)
3. [Scope](#3-scope)
4. [Constraints, asumsi & batasan platform](#4-constraints-asumsi--batasan-platform)
5. [Arsitektur sistem](#5-arsitektur-sistem)
6. [Desain konfigurasi & keamanan](#6-desain-konfigurasi--keamanan)
7. [Desain resolver link](#7-desain-resolver-link)
8. [Desain bot Telegram](#8-desain-bot-telegram)
9. [Desain download engine (aria2)](#9-desain-download-engine-aria2)
10. [Desain installer PKG](#10-desain-installer-pkg)
11. [Desain UI/UX](#11-desain-uiux)
12. [Layout penyimpanan & runtime](#12-layout-penyimpanan--runtime)
13. [Dependensi lengkap](#13-dependensi-lengkap)
14. [Roadmap step-by-step (fase, task, checklist, exit criteria)](#14-roadmap-step-by-step)
15. [Strategi testing & QA](#15-strategi-testing--qa)
16. [Risiko & mitigasi](#16-risiko--mitigasi)
17. [Referensi lengkap](#17-referensi-lengkap)
18. [Keputusan terbuka](#18-keputusan-terbuka)
19. [Definisi selesai (Definition of Done)](#19-definisi-selesai-definition-of-done)
20. [Appendix](#20-appendix)

---

## 1. Ringkasan eksekutif

Litch adalah aplikasi homebrew PS4 yang berjalan sebagai **aplikasi penuh**
di firmware yang sudah ter-GoldHEN. Pengguna membuka Litch, lalu mengirim link
dari Telegram (mis. Pixeldrain, MediaFire, Vikingfile) ke bot Telegram
miliknya sendiri. Litch me-resolve link tersebut menjadi direct link, mengunduh
file `.pkg` ke hardisk internal menggunakan **aria2** (dikonversi menjadi
library statis `libaria2`, meniru cara OrbisWeb), menampilkan progres, dan
menginstall pkg setelah selesai.

Keputusan arsitektur utama yang sudah dikunci oleh pemilik proyek:

- ✅ Aplikasi PS4 penuh, bukan payload / bukan daemon background.
- ✅ Bot **tidak** harus hidup 24 jam; aplikasi hanya dibuka saat ingin mengunduh.
- ✅ **Tidak ada token/kunci hardcoded.** Setiap user membawa bot Telegram dan
  API key hosting-nya sendiri, diisi lewat Settings aplikasi atau file
  `config.json` yang diimpor dari USB.
- ✅ Tidak ada server perantara (relay/VPS). Bot Telegram diakses langsung oleh
  aplikasi dari PS4 via HTTPS long-polling.
- ✅ Download engine memakai **aria2 asli yang di-port ke PS4** (bukan engine
  tulisan sendiri), seperti download manager OrbisWeb.

---

## 2. Goals & non-goals

### 2.1 Goals (tujuan utama)

- [ ] User dapat mengirim link hosting apa pun dari Telegram dan file `.pkg`
      terunduh ke HDD internal PS4 tanpa perlu PC perantara manual.
- [ ] Progres download terlihat jelas di layar PS4 (persen, kecepatan, ETA,
      ukuran) ala download manager aria2, dan terpantau dari Telegram.
- [ ] Download dapat **pause/resume**, termasuk setelah aplikasi ditutup paksa
      di tengah jalan (resume lintas restart).
- [ ] Link yang direct-link-nya kedaluwarsa dapat di-resolve ulang dari URL asal
      dan download dilanjutkan, bukan diulang dari nol.
- [ ] Setelah file utuh terverifikasi, pkg **terinstall otomatis** dari dalam
      aplikasi (fallback manual yang terdokumentasi bila API install tertutup).
- [ ] Seluruh kredensial (token bot, API key) milik user sendiri dan tidak ikut
      terdistribusi di dalam fpkg.

### 2.2 Non-goals (sengaja di luar scope awal)

- Download berjalan di background saat game lain dimainkan (mustahil untuk
  aplikasi fpkg biasa di PS4 — lihat §4).
- Bot Telegram berjalan 24/7 atau menerima link saat aplikasi tutup lebih dari
  jendela antrean server Telegram (±24 jam).
- Mirror/leech/upload ke cloud **sama sekali tidak dikerjakan** — tidak ada
  upload ke Google Drive, rclone cloud, Telegram cloud, atau layanan sejenis
  seperti pada MLTB. Satu-satunya tujuan file adalah HDD internal konsol ini
  untuk diinstall dan dimainkan lokal.
- Melewati CAPTCHA/Turnstile/Cloudflare managed challenge secara otomatis.
  Host semacam itu memakai jalur `NeedsBrowser` (§7), bukan bypass.
- Mengunduh konten yang tidak dimiliki/diizinkan pengguna; Litch adalah alat
  unduh generik — tanggung jawab isi adalah pengguna.

---

## 3. Scope

### 3.1 In scope (MVP sampai rilis 1.0)

- Aplikasi fpkg penuh: boot dari home screen, UI DualShock 4, Settings, log.
- Klien Telegram langsung dari PS4: pairing chat, terima link, `/add`,
  `/status`, pause/resume/cancel, edit pesan progres, notifikasi selesai/gagal.
- Resolver host: **direct link generik**, **Pixeldrain** (API + folder/list),
  **MediaFire** (file, folder, password), **Vikingfile** (best-effort +
  `NeedsBrowser`).
- Engine aria2: segmented multi-connection, resume persisten, antrean beberapa
  job, kebijakan koneksi per-host (single-connection untuk host tertentu).
- Penyimpanan **hanya** di HDD internal (`/data/Litch/` atau setara), cek ruang kosong — tanpa tujuan cloud apa pun.
- Verifikasi file `.pkg` (magic header) sebelum install; cegah install file HTML/error.
- Auto-install via `sceAppInstUtil` bila terbukti bekerja di firmware target;
  fallback resmi: file disalin ke lokasi yang terbaca Package Installer GoldHEN.
- Import konfigurasi dari USB (`config.json`) + pengisian lewat IME di Settings.
- Dokumentasi pengguna: cara membuat bot (BotFather), pairing, menambah host.

### 3.2 Out of scope awal (backlog pasca-1.0)

- Torrent/magnet (aria2 mendukungnya, tapi produk berfokus pada file `.pkg`).
- Ekstraksi/gabungan arsip multipart otomatis (`.001`, `.part1.rar`, …).
- Web UI / kontrol dari HP/PC selain Telegram.
- USB keyboard/mouse penuh (dukungan dasar boleh menyusul).
- Banyak bahasa UI (mulai satu bahasa; teks dibuat mudah dilokalkan).

---

## 4. Constraints, asumsi & batasan platform

| # | Batasan / asumsi | Implikasi desain |
|---|---|---|
| C1 | Satu aplikasi foreground dalam satu waktu di PS4 | Download hanya berjalan saat Litch terbuka; UI harus memperjelas status ini ke pengguna |
| C2 | Firmware target **terkunci di 11.00** dengan GoldHEN terbaru (GoldHEN kini mendukung sampai 14.02, tetapi Litch hanya diuji pada 11.00 agar perilaku toolchain & `sceAppInstUtil` konsisten; portabilitas ke firmware lain adalah pekerjaan terpisah bila dibutuhkan) | Toolchain, header SDK, dan perilaku `sceAppInstUtil` diuji hanya pada 11.00 dulu |
| C3 | Aplikasi fpkg fake-signed hanya jalan di konsol exploited | Packaging memakai jalur fake-sign homebrew; bukan jalur retail resmi |
| C4 | Jaringan PS4 praktis IPv4 (resolver kit menjawab IPv4) | aria2 `disable-ipv6=true` seperti OrbisWeb; TLS wajib CA bundle terbaru |
| C5 | Jam sistem PS4 harus benar agar TLS valid | Saat `getMe`/fetch gagal karena cert, pesan error mengarahkan cek tanggal/jam |
| C6 | Direct link banyak host bersifat sementara / terikat IP | Job DB menyimpan **URL asal**; resume = re-resolve lalu `continue=true` |
| C7 | Kredensial adalah milik user perorangan | Tidak ada secret di repo/fpkg; config asli di `.gitignore`; log wajib redact |
| C8 | aria2 berlisensi GPLv2; MLTB berlisensi MIT | Bila fpkg dibagikan publik, source Litch wajib dibuka di bawah GPLv2; logika resolver ditulis ulang dalam C++ mengikuti pola MLTB |
| C9 | Sebagian host anti-bot berubah tanpa pemberitahuan | Resolver modular per-host; kegagalan satu host tidak menjatuhkan host lain |

---

## 5. Arsitektur sistem

### 5.1 Diagram komponen

```
                        ┌──────────────────────────────────────────────┐
                        │                 PS4 (Litch)                │
                        │                                              │
  HP pengguna           │  ┌─────────────┐   command queue           │
  ──Telegram──► api.telegram.org                                     │
                        │  │ telegram_   │──────────────┐            │
                        │  │ poller      │              ▼            │
                        │  └─────────────┘        ┌───────────┐      │
                        │         ▲               │ resolver  │      │
                        │         │ status        │ registry  │      │
                        │  ┌──────┴────────┐      └─────┬─────┘      │
                        │  │ download_     │            │ Direct/    │
                        │  │ manager       │◄───────────┘ Folder     │
                        │  └──────┬────────┘                          │
                        │         │ snapshot 0.5 dtk                  │
                        │  ┌──────▼────────┐      ┌──────────────┐   │
                        │  │ aria2_engine  │─────►│  /data/Litch │   │
                        │  │ (libaria2,    │ file │  downloads/  │   │
                        │  │  thread       │      └──────┬───────┘   │
                        │  │  RUN_ONCE)    │             ▼            │
                        │  └───────────────┘      ┌──────────────┐   │
                        │         ▲               │ pkg_installer│   │
                        │         │               └──────────────┘   │
                        │  UI thread (pad + renderer, baca snapshot)  │
                        │  job_db (URL asal <-> gid, status)          │
                        └──────────────────────────────────────────────┘
```

### 5.2 Model thread

Mengikuti pola download manager OrbisWeb (`app/src/ui/dm/dm.cpp`):

1. **Main/UI thread** — render VideoOut, input `scePad`, membaca snapshot job,
   mengirim command. Tidak pernah melakukan HTTP blocking.
2. **aria2 engine thread** — loop `aria2::run(session, RUN_ONCE)`; di antara
   turn memproses command queue (Add/Pause/Resume/Remove), tiap ±0,5 detik
   mengambil snapshot (`getDownloadHandle`) untuk UI & Telegram.
3. **Telegram poller thread** — `getUpdates` long-polling (timeout ±25 dtk),
   menerjemahkan pesan menjadi command; posting command tidak memblokir polling.
4. **Resolver invocation** — dijalankan di thread poller atau worker kecil
   terpisah (HTTP fetch blocking); hasilnya di-enqueue sebagai `Add` ke engine.
   Fetch halaman host **tidak** boleh dilakukan di engine thread maupun UI thread.

### 5.3 Modul (petakan ke struktur folder)

| Modul | Tanggung jawab | Dependensi utama |
|---|---|---|
| `source/main.cpp` | lifecycle aplikasi, urutan start/stop engine, shutdown bersih (save-session) | semua modul |
| `source/app/application.*` | konteks global, orkestrasi thread | telegram, download, ui |
| `source/app/settings.*` | muat/simpan `config.json`, masking, import USB, validasi | `cJSON`, `storage/paths` |
| `source/app/job_db.*` | job persisten (URL asal, gid, status, percobaan, target file) | `cJSON`, tulis atomik |
| `source/app/logger.*` | log file + ringkasan untuk layar Log; redact secret | — |
| `source/telegram/telegram_client.*` | REST: `getMe`, `getUpdates`, `sendMessage`, `editMessageText`, `answerCallbackQuery` | `http_fetcher`, `cJSON` |
| `source/telegram/telegram_poller.*` | loop polling, offset persisten, pairing whitelist | `telegram_client`, `settings`, `job_db` |
| `source/telegram/commands.*` | parsing `/add`, `/start`, `/pair`, callback tombol | `resolver`, `download_manager` |
| `source/resolver/*` | kontrak resolver + implementasi per host (§7) | `http_fetcher`, `cJSON` |
| `source/download/http_fetcher.*` | HTTP client libcurl bersama (GET/POST form/HEAD, cookie jar, redirect, ukuran) | libcurl, OpenSSL |
| `source/download/aria2_engine.*` | wrapper `libaria2`: session, thread, command queue, snapshot | `libaria2` (aria2 1.37.0) |
| `source/download/download_manager.*` | kebijakan antrean, konkurensi, retry, re-resolve saat expired | `aria2_engine`, `job_db`, `resolver` |
| `source/installer/pkg_verify.*` | magic `.pkg`, parse header (content-id, ukuran) pola `pkg.c` flatz | — |
| `source/installer/pkg_installer.*` | `sceAppInstUtilAppInstallPkg`; fallback `/data/pkg`; cek `AppExists` | libSceAppInstUtil |
| `source/storage/paths.*` | path `/data/Litch/...`, buat folder, cek ruang kosong | `util_fs` |
| `source/ui/*` | layar Queue/Settings/Log, progress bar, form input | renderer, pad, ime |
| `source/platform/*` | wrapper `scePad`, `sceImeDialog`, fs util, waktu | SDK PS4 |

Struktur folder lengkap ada di `README.md` proyek.

---

## 6. Desain konfigurasi & keamanan

### 6.1 Sumber konfigurasi (urutan prioritas)

1. `/data/Litch/config.json` — config aktif milik user.
2. Import dari USB: `<USB>/litch/config.json` (tombol di Settings) — jalur
   tercepat untuk token panjang.
3. Pengetikan manual lewat IME di layar Settings (satu-time setup).

Contoh skema tersedia di `config/config.example.json` (tanpa nilai asli).

### 6.2 Field konfigurasi

| Field | Wajib | Keterangan |
|---|---|---|
| `telegram.bot_token` | ya | Dari @BotFather milik user sendiri — format `id:secret` |
| `telegram.allowed_chat_id` | pairing | `0` = belum pairing; terisi otomatis via `/pair` (§8) |
| `hosts.pixeldrain.api_key` | tidak | Kosong = anonymous Pixeldrain (limit lebih ketat) |
| `download.max_concurrent` | default 3 | Job aktif bersamaan |
| `download.split` | default 8 | Koneksi per file (diturunkan untuk host single-connection) |
| `download.dir` | `/data/Litch/downloads` | Folder hasil unduhan |
| `download.auto_install` | ya | Coba install otomatis setelah verifikasi lolos |
| `download.delete_pkg_after_install` | tidak | Hapus file pkg setelah terinstall sukses |

### 6.3 Aturan keamanan (checklist implementasi)

- [ ] Tidak ada string token/secret yang tertanam di `eboot.bin` maupun repo;
      `config.json` asli masuk `.gitignore`.
- [ ] Token & API key **tidak pernah** ditulis ke log; tampil di UI hanya 4
      karakter terakhir (`•••••a1b2`).
- [ ] Chat yang tidak ter-whitelist diabaikan diam-diam (tidak ada balasan).
- [ ] Kode pairing 6 digit kedaluwarsa ≤5 menit dan sekali pakai.
- [ ] Verifikasi sertifikat TLS selalu ON (`check-certificate=true`,
      CA bundle dari paket); tidak ada mode insecure di build rilis.
- [ ] Folder config hanya di data aplikasi konsol itu sendiri; dokumentasi
      pengguna memperingatkan: jangan bagikan `config.json`.
- [ ] (Opsional lanjutan) Cookie/User-Agent kustom per domain untuk host
      tertentu — diperlakukan sebagai kredensial, default kosong.

---

## 7. Desain resolver link

### 7.1 Kontrak hasil resolver (satu untuk semua host)

```
ResolverResult =
  Direct       { url, filename?, size?, headers[], max_connections }
  Folder       { items[] { url asal, filename, path relatif, size? }, headers[] }
  NeedsBrowser { host, pesan_instruksi_untuk_user }   // mis. Vikingfile/Turnstile
  Error        { kode_string, pesan_untuk_user }      // mis. password salah, file hilang
```

Kontrak ini meniru pola MLTB (string direct / tuple `(url, header)` / dict
folder) tetapi diekspresikan sebagai varian bertipe di C++. Registry memetakan
domain → fungsi resolver (pola dispatcher MLTB `direct_link_generator()`).

### 7.2 Per-host

**A. Direct link generik** (`resolver/direct_link.*`)
- URL yang sudah berakhiran `.pkg` (atau path file biner jelas) diterima apa adanya.
- Dipakai juga untuk direct link hasil salinan dari browser (jalur `NeedsBrowser`).
- Preflight: `HEAD`/range ringan untuk mengambil nama file (`Content-Disposition`)
  dan ukuran bila server mendukung.

**B. Pixeldrain** (`resolver/pixeldrain.*`)
- File: `GET https://pixeldrain.com/api/file/<id>` dengan API key user bila diisi
  (format auth diverifikasi di Spike S5; tanpa key = anonymous).
- Folder/list: ekspansi `/api/list/<id>` menjadi daftar item `Folder`.
- Fallback gaya MLTB: ikuti redirect `https://cdn.pixeldrain.eu.cc/<id>` bila
  endpoint API gagal — URL CDN hasil redirect dipakai sebagai direct link.
- Catatan rate-limit anonymous: kegagalan 403/429 diterjemahkan ke pesan
  "coba lagi nanti / isi API key" di Telegram, bukan error mentah.

**C. MediaFire** (`resolver/mediafire.*`) — porting pola `mediafire()` MLTB:
- [ ] URL sudah `download<N>.mediafire.com/...` → pakai langsung.
- [ ] GET halaman file (UA browser modern, cookie jar, ikut redirect);
      ekstrak `href` dari `a[@aria-label="Download file"]` **atau**
      `a[@id="downloadButton"]`.
- [ ] Bila ada `data-scrambled-url`: decode base64 → direct link.
- [ ] `href` protocol-relative (`//...`) → GET sekali lagi (rekursi terbatas).
- [ ] Halaman error/password: file berpassword di-POST dengan field
      `downloadp` (password dari konvensi `url::password` dari pesan Telegram).
- [ ] Link `retry`/`continue-btn` (repair) diikuti satu lapis seperti MLTB.
- [ ] Folder: API MediaFire 1.5 `folder/get_info.php` + `folder/get_content.php`
      (rekursif), tiap file tetap di-resolve per-file.
- Referensi regex pendukung: `ChillQuant/direct-stream-ps5/resolver.py`
  membuktikan pola ekstraksi yang sama bekerja dengan fetch HTTP biasa.

**D. Vikingfile** (`resolver/vikingfile.*`)
- Dokumentasi resmi Vikingfile hanya menyediakan API upload/metadata, **tidak
  ada endpoint download**; direct link diterbitkan setelah Turnstile di browser.
- [ ] Best-effort: bila halaman sudah memuat `"link":"https://..."` atau
      tombol `download-link` berisi URL nyata, ekstrak dan pakai.
- [ ] Default: kembalikan `NeedsBrowser` dengan instruksi berbahasa jelas:
      "Buka link di browser, klik Download, salin direct link dari tab
      Downloads browser, lalu kirim direct link itu ke bot."
- [ ] Bila pada akhirnya direct link diterima: paksa kebijakan single-connection
      (§7.3) dan header `Referer: https://vikingfile.com/`.

### 7.3 Kebijakan per-host (hasil riset direct-stream-ps5)

| Host | split | Referer wajib | Catatan |
|---|---|---|---|
| MediaFire | multi (default user) | `https://www.mediafire.com/` | CDN mendukung range |
| Pixeldrain | multi | — | hormati 429 dari API |
| Vikingfile | **1** | `https://vikingfile.com/` | token sekali pakai, hindari multi-stream |
| 1fichier (lisan kelak) | **1** | `https://1fichier.com/` | ada wait-limit |

Daftar ini disimpan sebagai data konfigurasi internal dan dapat diperbarui
lewat update aplikasi, bukan hardcode tersebar.

### 7.4 Menambah host baru (prosedur baku)

- [ ] Dokumentasikan mekanisme host: API resmi / scrape pola apa / captcha?
- [ ] Bila captcha (Turnstile/hCaptcha/Cloudflare managed) → hanya jalur
      `NeedsBrowser`, jangan menjanjikan bypass.
- [ ] Tambah satu file `resolver/<host>.*` + satu baris registry; host lain tidak berubah.
- [ ] Tambah fixture HTML tersimpan (disanitasi) ke `tests/host/` dan uji ekstraksi offline.
- [ ] Tetapkan kebijakan split + Referer host tersebut.

---

## 8. Desain bot Telegram

### 8.1 Siklus hidup

1. User mengisi `bot_token` di Settings → tombol **Test** memanggil `getMe`;
   UI menampilkan `@username` bot bila sukses.
2. Thread poller mulai: `getUpdates?timeout=25&allowed_updates=["message","callback_query"]`.
3. **Pairing**: pesan pertama dari chat yang belum dikenal dibalas aplikasi
   dengan kode 6 digit yang tampil di layar TV; user mengirim
   `/pair <kode>` dalam ≤5 menit → `allowed_chat_id` tersimpan permanen.
   (Alternatif: user mengisi chat ID manual di Settings.)
4. Offset update disimpan di disk setelah setiap batch diproses → tidak ada
   perintah yang tereksekusi dua kali setelah restart (Telegram mengantrekan
   update ±24 jam, jadi link yang dikirim sebelum aplikasi dibuka tetap diterima).

### 8.2 Perintah & pesan

| Perintah / aksi | Perilaku |
|---|---|
| `/start` | Balas status pairing + bantuan singkat |
| `/pair <kode>` | Kaitkan chat ini sebagai satu-satunya chat yang diizinkan |
| `/add <url>` (atau kirim URL langsung) | Resolve → enqueue → balas kartu job dengan tombol Pause/Lanjutkan/Batal |
| `/status` | Daftar job aktif + progres |
| `/pause`, `/resume`, `/cancel` (+ parameter gid/job) | Kendalikan job terkait |
| Callback tombol job | Sama seperti perintah di atas, tanpa mengetik |
| Edit pesan progres | Tiap 5–10 detik per job (hormati rate limit Telegram; tangani `retry_after` 429) |
| Notifikasi akhir | Selesai (nama file + aksi install) / gagal (pesan manusiawi per §7) |

### 8.3 Penanganan error Telegram

- [ ] `401` token salah → poller berhenti, UI menandai "Token tidak valid".
- [ ] `409` conflict (token dipakai di tempat lain) → backoff, pesan jelas di layar Log.
- [ ] Link tidak didukung / `NeedsBrowser` → balasan instruksi, bukan traceback.
- [ ] Pesan berisi banyak URL → setiap URL menjadi job terpisah dalam satu antrean.
- [ ] Grup chat: hanya chat yang di-pair yang dilayani; dokumentasikan soal
      privacy mode bot di grup bila user mempair grup (umumnya pakai chat pribadi).

---

## 9. Desain download engine (aria2)

### 9.1 Integrasi `libaria2`

Meniru OrbisWeb (`scripts/build-aria2.sh` + `app/src/ui/dm/dm.cpp`):

- Build **aria2 1.37.0** sebagai library statis (`--enable-libaria2`), backend
  OpenSSL 3 + zlib + expat; tanpa GnuTLS/nettle/gmp/libgcrypt/libssh2/c-ares/
  sqlite/WebSocket/NLS. Terapkan patch PS4 OrbisWeb di
  `toolchain/patches/aria2/` (opsi soket FreeBSD, seed random dari OpenSSL,
  hook `fork()` dimatikan, perbaikan DHT).
- App hanya menautkan hasil build (`libaria2.a` + header `aria2/aria2.h` +
  dependensi statisnya) — source aria2 **tidak** di-vendor ke repo; diunduh
  oleh `scripts/fetch-deps.*` dengan verifikasi SHA-256.
- Pemakaian API: `aria2::libraryInit` → `sessionNew(options, config)` →
  `addUri(session, &gid, {uri}, perDownloadOptions)` →
  loop `aria2::run(session, RUN_ONCE)` di thread engine →
  `getDownloadHandle` untuk snapshot → `pauseDownload`/`unpauseDownload`/
  `removeDownload` → `shutdown(session, force)` + `sessionFinal` saat keluar.

### 9.2 Opsi sesi global (adaptasi dari OrbisWeb, sesuaikan nama path Litch)

| Opsi | Nilai | Alasan |
|---|---|---|
| `dir` | `/data/Litch/downloads` | folder hasil unduhan |
| `continue` | `true` | resume via file kontrol `.aria2` |
| `file-allocation` | `none` | PS4 libc tidak punya fallocate |
| `disable-ipv6` | `true` | resolver jaringan PS4 IPv4 |
| `ca-certificate` | `/app0/data/cacert.pem` | CA bundle tertanam di paket |
| `check-certificate` | `true` | keamanan TLS |
| `max-concurrent-downloads` | dari config (default 3) | batasi beban disk/jaringan |
| `split` / `max-connection-per-server` | dari config, **per-download dapat diturunkan** | kebijakan host §7.3 |
| `min-split-size` | `1M` | hindari potongan mikro |
| `save-session` | `/data/Litch/aria2/session.txt` | antrean sesi terakhir |
| `save-session-interval`, `auto-save-interval` | `20` | cegah kehilangan posisi saat crash |
| `input-file` | session.txt bila ada saat start | pulihkan sesi sebelumnya |
| `no-conf` | `true` | abaikan `~/.aria2/aria2.conf` |
| `max-tries` / `retry-wait` / `connect-timeout` / `timeout` | `5` / `3` / `20` / `40` | ketahanan jaringan rumah |
| `disk-cache` | `16M` | kurangi seek HDD 5400rpm pada konsol lama |
| `summary-interval` | `0` | matikan keluaran console aria2 |
| `log`, `console-log-level` | file log, `error` | tidak mengotori layar |
| `seed-time` | `0` | jangan seeding (torrent di luar scope awal) |

Opsi per-download saat `addUri`: `dir` (folder job), `out` (nama file final),
`header` (Referer/Cookie/UA hasil resolusi), `split`/`max-connection-per-server`
hasil kebijakan host.

### 9.3 Resume & direct-link kedaluwarsa

- [ ] `job_db` menyimpan per job: URL asal, nama file target, gid aria2 terakhir,
      header/kebijakan host, jumlah percobaan resolve.
- [ ] Saat aplikasi start: muat sesi aria2 (`input-file`) → job yang masih
      berjalan otomatis lanjut dengan `continue=true`.
- [ ] Bila job error karena link kedaluwarsa (403/404 setelah sebelumnya jalan):
      `download_manager` memanggil resolver ulang atas URL asal, menghapus
      entri aria2 lama **tanpa menghapus file bagian**, lalu `addUri` ulang
      dengan `out` yang sama + `continue=true`.
- [ ] Bila server tidak mendukung Range (resume ditolak): mulai ulang file itu
      dari nol dan catat di job (`restarted_not_resumable`), tetap lanjut job lain.
- [ ] Batas percobaan re-resolve (mis. 3×) → status `failed` + pesan Telegram ramah.

### 9.4 Antarmuka engine (kontrak internal)

```
class Aria2Engine {
  start(sessionOptions) / stop(forceSave)          // siklus thread
  add(command) -> gid / error                       // dari download_manager
  pause(gid) / resume(gid) / remove(gid, deleteFiles)
  snapshot() -> { gid: {status, completed, total, speed, connections, files[]} }
  onEvent callback (start/pause/complete/error) -> download_manager
}
```

---

## 10. Desain installer PKG

Urutan tahap setelah unduhan `complete` dari aria2:

1. **Verifikasi** (`pkg_verify.*`): file >= header minimum, magic header PKG
   cocok; bila parser header tersedia (pola `pkg.c` flatz) ambil content-id,
   judul, ukuran package untuk ditampilkan di UI & Telegram.
   File yang gagal verifikasi (mis. halaman HTML terselubung) **tidak** diinstall,
   status job menjadi `failed_verify` + pesan jelas.
2. **Cek terinstall**: `sceAppInstUtilAppExists(titleId)` — bila sudah ada,
   tawarkan/tandai "sudah terinstall" (perilaku overwrite mengikuti API; catat hasil spike).
3. **Install otomatis**: `sceAppInstUtilInitialize()` lalu
   `sceAppInstUtilAppInstallPkg(path, 0)`; poll progres bila API menyediakan.
   (Mekanisme ini dipakai homebrew loader modern; ketersediaannya bergantung
   firmware/HEN caller — dibuktikan di Spike S2.)
4. **Fallback resmi** (bila install otomatis gagal): file disiapkan di lokasi
   yang terbaca GoldHEN Package Installer (`/data/pkg/…`) dan pengguna diminta
   menginstall dari menu Package Installer; Litch menampilkan langkahnya.
   Alternatif lanjutan: jalur BGFT Remote PKG Installer (URL HTTP) — dicatat
   sebagai rencana cadangan, tidak dikerjakan sebelum S2 membuktikan kebutuhan.
5. **Pasca-install**: opsional hapus file pkg (`delete_pkg_after_install`),
   tandai job `installed`, kirim notifikasi Telegram "...sudah terinstall, selamat bermain".

---

## 11. Desain UI/UX

### 11.1 Layar

| Layar | Isi utama |
|---|---|
| **Queue** (home) | Daftar job: nama file (terpotong rapi), progress bar, %, kecepatan, ETA, ukuran selesai/total, ikon status (antre/unduh/pause/selesai/gagal/install). Header menampilkan status bot (@username / belum pairing / token invalid) dan ruang disk kosong. |
| **Job detail / opsi** | Rincian satu job + aksi: Pause/Lanjut/Batal/Hapus file/Install ulang. |
| **Settings** | Token bot (mask), status test `getMe`, chat pairing (+kode tampil), API key Pixeldrain, split & konkurensi, auto-install, tombol Import config USB, tombol Test Pixeldrain. |
| **Log** | Baris log terakhir (ter-redact) untuk diagnosis tanpa PC. |

### 11.2 Kontrol pad (usulan, final saat implementasi)

| Tombol | Aksi |
|---|---|
| D-pad / stick kiri | Navigasi daftar & menu |
| Cross (✕) | Pilih / buka detail / konfirmasi |
| Circle (O) | Kembali |
| Triangle (△) | Menu aksi job / opsi kontekstual |
| L1/R1 | Pindah tab (Queue · Settings · Log) |
| Options | Menu aplikasi (tentang, keluar) |
| R3/L3 | (cadangan) tampilkan log cepat |

### 11.3 Input teks

- Token panjang (±46 karakter) sangat tidak nyaman diketik via IME pad →
  jalur utama adalah **import `config.json` dari USB**; IME hanya fallback.
- Dukungan USB keyboard bila terdeteksi (pola OrbisWeb) sebagai peningkatan UX opsional Fase 8+.

### 11.4 Prinsip tampilan

- Bahasa Indonesia untuk teks pengguna (struktur string siap dilokalkan).
- Angka ukuran memakai satuan biner manusiawi (MiB/GiB), kecepatan B/dtk.
- Tidak ada animasi yang mengorbankan keterbacaan progres; snapshot UI 2×/detik cukup.

---

## 12. Layout penyimpanan & runtime

### 12.1 Di dalam paket (read-only, `/app0`)

```
/app0/data/cacert.pem        CA bundle Mozilla (perbarui berkala lewat rilis baru)
/app0/sce_sys/...            param, ikon, pic
```

### 12.2 Di HDD konsol (bisa-tulis, unsandboxed ala `/data/Wisp` OrbisWeb)

```
/data/Litch/
├── config.json              token bot, allowed_chat_id, api key, setelan
├── telegram_offset.txt      offset getUpdates terakhir
├── jobs.json                job persisten (URL asal <-> gid, status)
├── downloads/
│   ├── <file>.pkg           hasil akhir
│   ├── <file>.pkg.aria2     file kontrol resume aria2
│   └── <folder-job>/...     isi folder hasil resolusi (folder host)
├── aria2/
│   └── session.txt          save-session aria2
└── logs/
    ├── app.log
    └── aria2.log
```

Aturan tulis:

- [ ] Tulis atomik untuk `config.json` & `jobs.json` (tulis `.tmp` lalu rename).
- [ ] Buat folder secara idempotent saat start (`mkdir` aman bila sudah ada).
- [ ] Sebelum enqueue: cek ruang kosong (`statvfs`) ≥ ukuran file bila diketahui
      (atau margin aman bila ukuran tak diketahui) → gagal ramah, bukan di tengah jalan.
- [ ] Nama file dari server/host disanitasi (buang path traversal `../`, karakter ilegal FS PS4).

---

## 13. Dependensi lengkap

### 13.1 Platform & toolchain pengembangan

| Komponen | Pilihan / catatan | Dipilih di |
|---|---|---|
| Konsol uji | PS4 firmware **11.00** + GoldHEN terbaru (mendukung sampai 14.02) — target pengujian terkunci di 11.00 | Terkunci (pemilik proyek) |
| Toolchain PS4 | **ps4-kit** (iHaiDeeZ, turunan OpenOrbis, clang 21 + libc++) **atau** OpenOrbis stok + ports — salah satu, bukan keduanya | Spike S1 |
| Sistem build host | Windows + **WSL2 (Linux)** disarankan (mengikuti cara OrbisWeb membangun) | Fase 0 |
| Bahasa aplikasi | C++17/20 (library `libaria2` adalah C++), sedikit C untuk wrapper SDK | — |
| Pembungkus fpkg | skrip packaging toolchain terpilih (`gp4`/param) + **fake-sign** untuk GoldHEN | Fase 10 |
| Git | version control; repo privat sampai keputusan lisensi/distribusi diambil | Fase 0 |

### 13.2 Library native pada aplikasi

| Library | Peran | Sumber / versi patokan |
|---|---|---|
| **aria2 1.37.0** → `libaria2.a` | engine download: HTTP/HTTPS/FTP, segmented, resume, kontrol `.aria2` | upstream aria2; di-build statis mengikuti `build-aria2.sh` OrbisWeb (tarball terverifikasi SHA-256) |
| **OpenSSL 3.x** | TLS untuk aria2 & libcurl; CA bundle dari paket | dari sysroot ps4-kit/OpenOrbis ports (versi tepat dikunci saat build pertama) |
| **zlib** | kompresi aria2 | sysroot toolchain |
| **expat** | XML aria2 (metalink/RPC internal) | sysroot toolchain |
| **libcurl** | fetch resolver + REST Telegram, cookie jar, redirect, POST form | ports toolchain (kunci versi saat fetch-deps) — pastikan **satu** OpenSSL yang sama dengan aria2 agar tidak ada simbol TLS ganda |
| **cJSON** | parse JSON: config, Telegram, API Pixeldrain/MediaFire | vendored single-file, pin versi + checksum |
| **Dear ImGui** (opsional) | UI teks/overlay bila renderer terpilih mendukung | diputuskan di Spike S1 bersama backend render |
| **libarchive** (Fase lanjutan) | ekstrak arsip/ZIP bila file multipart ditangani | pola OrbisWeb; hanya bila scope multipart dibuka |

Backend render UI (VideoOut presenter ps4-kit vs rasterizer sampel OpenOrbis
vs SDL2 port) adalah keputusan Spike S1 — struktur modul `ui/` dibuat agar
backend dapat diganti tanpa menyentuh logika queue/settings.

### 13.3 Tooling PC & perangkat bantu

| Tool | Guna |
|---|---|
| `git`, compiler host (gcc/clang di WSL) | build deps host, test unit |
| `python3` | skrip packaging/utility toolchain |
| `curl` / `wget` di WSL | uji endpoint resolver dari PC sebelum di PS4 |
| PKG Sender / Package Installer (GoldHEN) | kirim fpkg uji ke konsol tanpa USB |
| USB flashdisk | jalur install awal + import `config.json` |
| FTP (server GoldHEN / client PC) | salin log & file uji dengan cepat |
| Wireshark (opsional) | diagnosis TLS/host saat resolver bermasalah |
| Simulator resolver di PC (script Python kecil) | reproduksi ekstraksi HTML host sebelum di-port ke C++ |

### 13.4 Layanan eksternal & akun milik user (bukan dependensi kode)

| Layanan | Kebutuhan |
|---|---|
| Telegram Bot API (`api.telegram.org`) | bot dari @BotFather per user; token di config user |
| Pixeldrain API | API key opsional milik user; tanpa key mode anonymous |
| MediaFire | halaman publik + API folder 1.5 (tanpa key, seperti MLTB) |
| VikingFile | halaman publik; download normal memerlukan Turnstile di browser |
| CA bundle Mozilla | file `cacert.pem` tertanam; perbarui saat rilis |

### 13.5 File `fetch-deps` harus mengunci

- [ ] Nama file, URL resmi, **SHA-256** untuk: tarball aria2, cJSON, ImGui (bila dipakai).
- [ ] Versi hasil build dari ports toolchain dicatat di `toolchain/env.mk`
      setelah build pertama sukses (libcurl/OpenSSL/zlib/expat).
- [ ] Semua unduhan masuk folder build lokal yang diabaikan git (mis. `~/.cache/litch-build` ala `~/wisp-build` OrbisWeb), **bukan** di-commit.

---

## 14. Roadmap step-by-step

> Urutan fase bersifat berurutan untuk spike; fase fitur boleh sedikit
> melompat setelah risiko utama (S1/S2) tertutup. Setiap fase memiliki
> **Exit criteria** — jangan lanjut sebelum terpenuhi atau dicatat sebagai risiko diterima.

### Fase 0 — Setup proyek & penguncian target

**Goal:** lingkungan build dapat diulang oleh siapa pun; target uji terkunci.

- [x] Firmware target **terkunci: 11.00 + GoldHEN terbaru** (GoldHEN mendukung sampai 14.02; pengujian dipatok di 11.00) — tertulis di README & dokumen ini.
- [x] Siapkan WSL2/Linux, toolchain terpilih (ps4-kit/OpenOrbis), verifikasi sampel "hello world" dapat menjadi fpkg & terinstall. *(Terverifikasi 11 Des 2026: WSL2 + OpenOrbis stok, fpkg hello-world Litch ter-build via `make`, terinstall & terbuka dari home screen di konsol target — palang hijau bergerak ter-render. Keputusan final ps4-kit vs OpenOrbis tetap di Spike S1.)*
- [x] `.gitignore`: `config.json` asli, folder build deps, artefak fpkg.
- [x] Tentukan title-id/content-id placeholder aplikasi di `resources/sce_sys/` (`PKGD00001` / `IV0000-PKGD00001_00-LITCH00000000000`; kanonis di `toolchain/env.mk`, cerminan di `resources/sce_sys/param.sjson`).
- [x] Salin struktur folder proyek (sudah dibuat) + `config.example.json` (dir diselaraskan ke `/data/Litch/downloads`).

**Deliverable:** fpkg "hello world" terinstall & tampil di home screen.
**Exit criteria:** build dari mesin bersih mengikuti README toolchain sukses ≤30 menit.

**Status Fase 0:** selesai & terverifikasi end-to-end pada 11 Des 2026 — build fpkg hello-world dari repo (`build/Litch-fase0-hello-world.pkg`, magic PKG `CNT`), terinstall di konsol 11.00 + GoldHEN, dan terbuka dari home screen (palang hijau bergerak ter-render di layar).

### Fase 1 — Spike S1: build `libaria2` + engine uji

**Goal:** membuktikan fondasi download sebelum menulis fitur di atasnya.

- [x] Adaptasi `scripts/build-aria2.sh` OrbisWeb ke environment proyek
      (`toolchain/env.mk`): configure flags §9.2, patch PS4 §9.1.
      *(Terbukti 11 Des 2026 dengan OpenOrbis stok + clang 18: deps OpenSSL/zlib/expat
      dibangun sendiri ke `~/litch-build/sysroot`, lalu `libaria2.a` 29 MB. Keputusan
      toolchain S1 dicatat di `docs/spike-checklist.md`.)*
- [x] Aplikasi uji minimal PS4: `sessionNew` → `addUri` satu file → loop
      `RUN_ONCE` di thread → snapshot printed ke layar/log.
      *(Ada di `tests/spike/aria2test/`, paket spike lolos `pkg_validate`.)*
- [x] Uji unduh file >100 MB (server Range-capable): catat kecepatan, CPU, stabilitas `split=8`.
      *(Terverifikasi di konsol: 2 file ±145 MB, ±27 MB/s, hash SHA-256 sama dengan
      checksum resmi kernel.org.)*
- [x] **Uji resume paksa**: matikan aplikasi di tengah unduhan (hentikan proses,
      bukan keluar bersih) → buka lagi → file selesai tanpa mengulang dari nol.
      *(Pause → Close Application → buka lagi: snapshot pertama persis di byte pause
      terakhir, berurutan di beberapa sesi.)*
- [x] Uji sesi: `save-session`/`input-file` memulihkan antrean 2 job.
      *(Diganti mekanisme yang terbukti: antrean 2 job dipulihkan lewat file kontrol
      `.aria2` + keputusan per-slot; jalur session libaria2 terbukti tidak andal —
      lihat `docs/spike-checklist.md`. Job_db Fase 2 menjadi sumber otoritatif.)*

**Deliverable:** program uji PS4 terpisah (boleh di `tests/spike/`) + catatan hasil.
**Exit criteria:** resume paksa lulus; bila gagal total, evaluasi engine alternatif
sebelum melanjutkan (keputusan tercatat di `docs/spike-checklist.md`).

**Status Fase 1: selesai & terverifikasi di konsol target (11 Des 2026).**
Libaria2 + deps ter-build untuk PS4 (OpenOrbis stok), unduhan >100 MB
`split=8` ±27 MB/s dengan hash resmi cocok, pause/resume dan resume
lintas force-close terbukti dari log, serta deteksi file-selesai per slot
bekerja. Temuan kunci untuk Fase 2: file kontrol aria2 hanya ter-flush
saat pause/shutdown (butuh siklus flush periodik) dan session restore
aria2 tidak andal (jangan pakai `input-file`; `job_db` otoritatif).

### Fase 2 — Kerangka aplikasi Litch

**Goal:** aplikasi kosong berwujud Litch: layar, pad, path, log, settings dasar.

- [x] `main.cpp`: inisialisasi, loop utama, shutdown berurutan yang memanggil
      `aria2 shutdown(force)` agar sesi tersimpan.
      *(Shutdown mem-flush file kontrol `.aria2` — temuan S1: session aria2
      tidak dipakai sama sekali, resume lewat `job_db` + control file.)*
- [x] `storage/paths` + `platform/util_fs`: buat `/data/Litch/...`, tulis atomik, cek ruang kosong.
- [x] `app/logger` (redact), `app/settings` baca `config.json` (atau default kosong) + tampilkan ringkasan termasking di Settings.
- [x] `platform/pad` + kerangka `ui/` tiga tab (Queue/Settings/Log) statis.
      *(Teks UI via FreeType modul sistem + font Gontserrat di `resources/fonts/`.)*
- [x] `app/job_db` format v1 (tulis/baca `jobs.json`) + unit test host.
      *(45 checks host lolos: settings/job_db/logger-redact/util_fs/paths.)*

**Deliverable:** Litch terbuka, navigasi pad jalan, log & config terbaca.
**Exit criteria:** restart aplikasi tidak kehilangan config/jobs kosong; tidak ada secret di log.

**Status Fase 2: selesai & terverifikasi di konsol target (11 Des 2026).**
Aplikasi terbuka dengan tiga tab berfungsi (navigasi pad), config default
terbuat di `/data/Litch/config.json`, `jobs.json` v1 tersimpan, engine
aria2 ready, log bersih tanpa secret, dan shutdown bersih via Options
tercatat di `app.log`. Persistensi antar-restart terbukti dari file di
disk setelah proses mati + unit test host (save/load).

### Fase 3 — `http_fetcher` + resolver generik + unduhan manual pertama

**Goal:** ujung-ke-ujung pertama: URL → file di HDD dengan progres di layar.

- [x] `download/http_fetcher`: GET/POST form/HEAD, cookie jar per sesi resolver,
      redirect, UA browser modern, timeout wajar, error diterjemahkan ke string manusiawi.
      *(Libcurl 8.12.1 statis dibangun ke sysroot; cookie via share handle.)*
- [x] `resolver/direct_link`: URL `.pkg` langsung + preflight nama/ukuran.
      *(HEAD dulu, fallback GET Range 0-0; nama dari Content-Disposition.)*
- [x] `aria2_engine` produksi (dari kode spike, dibersihkan) + `download_manager` dasar (1 job):
      Add dari UI (kolom URL debug sementara di Settings) → snapshot ke Queue.
      *(Resolve di worker thread; IME asli untuk Debug URL; job tercatat di job_db.)*
- [x] Verifikasi nama file hasil (sanitasi) & file `.aria2` ada selama berjalan.
      *(Sanitasi di util_fs + host test; `.aria2` hadir selama unduh aktif.)*

**Deliverable:** unduh satu file `.pkg` direct dari layar Litch sampai tuntas.
**Exit criteria:** file hasil identik (cek ukuran + magic header via `pkg_verify` kasar).

**Status Fase 3:** kode + build PS4 + host test (57 checks) selesai; verifikasi
unduh dari layar di konsol menunggu pemilik proyek — paket ter-deploy ke
`/data/pkg/Litch.pkg` via FTP.

### Fase 4 — Antrean, pause/resume, persistensi job & re-resolve

**Goal:** perilaku download manager yang dapat dipercaya lintas restart.

- [ ] `download_manager` penuh: konkurensi dari config, Pause/Resume/Cancel dari UI.
- [ ] `job_db` menyimpan URL asal + gid; saat start, sinkronkan dengan sesi aria2.
- [ ] Kebijakan retry aria2; kegagalan jaringan tidak membunuh antrean job lain.
- [ ] Re-resolve saat link expired (§9.3) + batas percobaan.
- [ ] UI Queue menampilkan status akhir job selesai/gagal dengan alasan ringkas.

**Deliverable:** antrean 3 job beragam (sukses, pause panjang, putus jaringan).
**Exit criteria:** skenario jeda paksa + kedaluwarsa buatan lulus sesuai §9.3.

### Fase 5 — Telegram: klien, pairing, perintah, status

**Goal:** seluruh kendali dapat dilakukan dari Telegram saat Litch terbuka.

- [ ] `telegram_client` berbasis `http_fetcher` + `cJSON`:
      `getMe`, `getUpdates`, `sendMessage`, `editMessageText`, `answerCallbackQuery`.
- [ ] `telegram_poller`: offset persisten (`telegram_offset.txt`), backoff 401/409 (§8.3).
- [ ] Pairing `/pair <kode>` + whitelist `allowed_chat_id`.
- [ ] `commands`: `/add <url>`, URL telanjang dalam pesan, `/status`,
      `/pause|/resume|/cancel`, callback tombol pada kartu job.
- [ ] Pesan progres terjadwal per job (throttle) + notifikasi akhir.
- [ ] URL::password diteruskan utuh ke resolver (MediaFire), tidak disimpan di log.

**Deliverable:** kirim link dari HP → file terunduh, progres terpantau via Telegram.
**Exit criteria:** restart aplikasi di tengah polling tidak menduplikasi perintah;
chat tak dikenal tidak mendapat respons.

### Fase 6 — Resolver host penuh

**Goal:** host utama bekerja tanpa PC perantara.

- [ ] **Pixeldrain** (§7.2B): API file + list folder memakai api key user;
      fallback redirect CDN; pesan 429 manusiawi.
- [ ] **MediaFire** (§7.2C): file (termasuk scrambled + password + repair link)
      dan folder API 1.5 rekursif.
- [ ] **Vikingfile** (§7.2D): ekstraksi best-effort + jalur `NeedsBrowser`
      dengan instruksi yang jelas; direct link tempelan diterima resolver generik.
- [ ] Kebijakan per-host (§7.3) diterapkan sebagai opsi per-download aria2.
- [ ] Fixture HTML host disimpan (disanitasi) untuk `tests/host/`; ekstraktor diuji offline.

**Deliverable:** satu contoh sukses per host dari Telegram (Vikingfile = jalur direct-tempelan).
**Exit criteria:** tidak ada host yang membuat aplikasi crash; semua kegagalan berbentuk pesan wajar.

### Fase 7 — Installer & verifikasi pkg

**Goal:** dari file utuh di HDD menjadi game terinstall.

- [ ] Spike S2 dieksekusi penuh di firmware target (install otomatis lulus/gagal dicatat).
- [ ] `pkg_verify`: magic + header (pola parser flatz) → content-id & label.
- [ ] `pkg_installer`: jalur `AppInstallPkg` bila S2 lulus; selain itu fallback
      `/data/pkg` + instruksi Package Installer di UI & Telegram (§10).
- [ ] Cek sudah-terinstall; opsi hapus file setelah sukses.
- [ ] Notifikasi Telegram tahap verifikasi/install terpisah dari tahap unduh.

**Deliverable:** unduh dari Telegram → terinstall (atau fallback satu ketukan yang terdokumentasi).
**Exit criteria:** file korup/HTML tidak pernah masuk tahap install.

### Fase 8 — Settings UX lengkap

**Goal:** pengguna awam dapat menyiapkan bot & key tanpa PC.

- [ ] Form Settings lengkap: token (mask), test `getMe` menampilkan @username,
      API key Pixeldrain + tombol test, split/konkurensi, auto-install on/off.
- [ ] Import `config.json` dari USB (`/mnt/usb*/litch/config.json`) + pesan hasil import.
- [ ] IME untuk field yang diketik manual; validasi format token sebelum simpan.
- [ ] Layar pairing menampilkan kode + hitung mundur kedaluwarsa yang jelas.
- [ ] Panduan singkat in-app: langkah membuat bot via @BotFather (3–4 baris per langkah).

**Deliverable:** setup dari nol sampai bot terhubung hanya memakai PS4 + HP.
**Exit criteria:** token salah ditolak dengan instruksi yang dapat ditindaklanjuti.

### Fase 9 — Folder, banyak file, dan ketahanan (opsional tapi direncanakan)

**Goal:** link folder menjadi unduhan multi-file yang rapi.

- [ ] Hasil `Folder` dipecah menjadi job-jobs anak dengan folder target bersama.
- [ ] Deteksi dasar file multipart (`.001`, `.partN`) — unduh semua bagian;
      penggabungan otomatis **belum** termasuk (catat backlog).
- [ ] Nama folder/file hasil ekspansi disanitasi & tidak bentrok antar-job.
- [ ] Ringkasan folder di Telegram (jumlah file, total ukuran) sebelum mengunduh.

**Deliverable:** folder Pixeldrain/MediaFire terunduh sebagai satu set.
**Exit criteria:** folder 10+ file selesai dari Telegram tanpa intervensi UI.

### Fase 10 — Packaging, QA menyeluruh, rilis

**Goal:** fpkg yang dapat dibagikan/diinstall bersih di konsol target.

- [ ] `scripts/package.*`: gp4/param final (nama aplikasi "Litch", ikon, pic),
      fake-sign, smoke-test install dari USB & PKG Sender.
- [ ] Jalankan matriks QA §15; perbaiki temuan kritis.
- [ ] Uji **upgrade**: install versi baru di atas lama — `/data/Litch` (config, jobs) utuh.
- [ ] Tulis panduan pengguna (`docs/user-guide.md`): BotFather, pairing,
      tambah link, Vikingfile `NeedsBrowser`, fallback install manual, FAQ error umum.
- [ ] Putuskan lisensi distribusi & penuhi kewajiban GPLv2 aria2 bila fpkg dibagikan.
- [ ] Tag rilis v1.0 + checksum fpkg; arsipkan artefak & catatan toolchain persisnya.

**Deliverable:** `Litch-v1.0.pkg` teruji + panduan pengguna.
**Exit criteria:** semua checklist §15 tercentang atau risikonya diterima tertulis.

### Backlog pasca-1.0

- Torrent/magnet via aria2 (DHT sudah didukung build, tinggal UI & seeding policy).
- Gabung/ekstrak arsip multipart (`libarchive`).
- Resolver host tambahan mengikuti prosedur §7.4.
- Dukungan USB keyboard/mouse penuh.
- Tema ikon & animasi UI.

---

## 15. Strategi testing & QA

### 15.1 Unit test host (PC)

- [ ] Ekstraksi resolver terhadap fixture HTML tersimpan per host & per varian
      (MediaFire normal/scrambled/password/folder; Pixeldrain list; Vikingfile embedded).
- [ ] `job_db`: simpan/muat, korupsi file (fallback aman), migrasi skema.
- [ ] `settings`: parse config contoh, masking token, validasi field.
- [ ] Sanitasi nama file (`../`, karakter ilegal) & parser ukuran manusiawi.
- [ ] Parser balasan Telegram (`getUpdates` batch berisi message + callback_query).

### 15.2 Test integrasi di konsol (matriks wajib)

| Skenario | Harapan |
|---|---|
| Unduh direct `.pkg` 1–5 GB, `split=8` | selesai, hash/ukuran cocok, kecepatan wajar |
| Aplikasi ditutup paksa di 30% | buka lagi → resume dari posisi terakhir |
| Wi-Fi diputus 2 menit di tengah unduh | retry otomatis, job tidak hilang |
| Direct link dibuat kedaluwarsa | re-resolve dari URL asal, lanjut unduhan |
| Telegram: kirim link sebelum Litch dibuka (<24 jam) | diproses setelah poller jalan, satu kali saja |
| Token bot salah / diganti di Settings | error jelas, tidak crash-loop |
| Chat asing mengirim pesan ke bot | diabaikan |
| Pixeldrain dengan & tanpa API key | tanpa key: sukses terbatas / pesan limit; dengan key: metadata benar |
| MediaFire berpassword (`url::password`) | ter-resolve; password salah → pesan yang tepat |
| Vikingfile biasa | balasan `NeedsBrowser` yang dapat diikuti; direct tempelan sukses (split=1) |
| File HTML menyamar sebagai `.pkg` | gagal di verifikasi, tidak diinstall |
| Ruang disk hampir penuh | enqueue ditolak lebih awal dengan pesan ruang kosong |
| Pkg sudah terinstall | perilaku sesuai hasil S2, tidak korup |
| Upgrade fpkg versi baru | config & antrean lama tetap terbaca |

### 15.3 Kriteria performa & stabilitas

- UI tetap responsif (snapshot engine tidak memblokir render) saat 3 job @ split 8.
- Konsumsi memori stabil selama unduhan besar (tanpa kebocoran terlihat dalam 1 jam).
- Edit pesan Telegram ≤1 per 5 detik per job; tidak ada flood/control warning di log.

---

## 16. Risiko & mitigasi

| Risiko | Dampak | Mitigasi |
|---|---|---|
| Build `libaria2` tidak beradaptasi ke toolchain terpilih | fondasi download tertunda | Spike S1 **pertama**; pola patch OrbisWeb sudah terdokumentasi; fallback engine curl kustom hanya bila S1 gagal total |
| `AppInstallPkg` ditolak untuk caller fpkg di firmware target | auto-install gagal | Fallback `/data/pkg` + Package Installer; jalur BGFT dicatat sebagai cadangan |
| Host mengubah struktur halaman/API | resolver rusak mendadak | Resolver per-host terisolasi; fixture + ekstraksi toleran multi-pola; pesan error per-host yang jelas |
| Host anti-bot memperkuat tantangan | link tak ter-resolve native | Jalur `NeedsBrowser` + terima direct link tempelan; tidak menjanjikan bypass |
| Direct link singkat umur / terikat IP | resume gagal | Re-resolve dari URL asal (§9.3), batas percobaan, lalu gagal ramah |
| Jam PS4 meleset → TLS gagal semua | tampak seperti "internet rusak" | Deteksi pola error cert → pesan khusus cek tanggal/jam konsol |
| Token/cookie bocor lewat log | akun pengguna terancam | Redact terpusat di `logger`, masking UI, review log sebelum rilis |
| Draft berlisensi GPL dipermasalahkan saat dibagikan | kewajiban hukum | Keputusan lisensi di Fase 10 sebelum distribusi publik; MLTB dipelajari polanya (MIT), bukan disalin mentah |
| Disk internal penuh di tengah folder besar | unduhan gagal di akhir | Preflight ruang kosong per job & per folder |

---

## 17. Referensi lengkap

Semua tautan berikut telah ditelusuri/dibaca saat riset konteks (Des 2026).

### 17.1 Referensi utama (langsung menjadi pola implementasi)

1. **MLTB — Mirror Leech Telegram Bot (Anas / anasty17)**
   https://github.com/anasty17/mirror-leech-telegram-bot
   - File kunci: `bot/helper/mirror_leech_utils/download_utils/direct_link_generator.py`
     — `mediafire()` (baris ±560), `mediafireFolder()` (±1601, MediaFire API 1.5:
     `folder/get_info.php`, `folder/get_content.php`), `pixeldrain()` (±726,
     redirect CDN), dispatcher per domain, konvensi `url::password`.
   - `bot/helper/mirror_leech_utils/download_utils/aria2_download.py` — pola
     `addUri` dengan opsi `dir/out/header` dan pembacaan `tellStatus`.
   - Lisensi: MIT.

2. **OrbisWeb (iHaiDeeZ)** — browser WPE WebKit untuk PS4 jailbroken
   https://github.com/iHaiDeeZ/OrbisWeb
   - `scripts/build-aria2.sh` — cara membangun aria2 1.37.0 sebagai `libaria2`
     statis untuk PS4 (OpenSSL 3, zlib, expat; daftar patch PS4 lengkap;
     tarball terverifikasi SHA-256 `60a420ad7085eb…66b`).
   - `app/src/ui/dm/dm.cpp` — download manager: loop `aria2::run(RUN_ONCE)`,
     command queue, snapshot `getDownloadHandle` 0,5 dtk, opsi sesi §9.2,
     `save-session`/`input-file` untuk resume, CA bundle `/app0/wisp/cacert.pem`.
   - README proyek — pola data `/data/Wisp/`, fpkg aplikasi penuh di GoldHEN.
   - Lisensi: GPLv2.

3. **ps4-kit (iHaiDeeZ)**
   https://github.com/iHaiDeeZ/ps4-kit
   - Base toolchain bersama port-port iHaiDeeZ (OpenOrbis clang 21 + libc++,
     runtime heap/file layer, presenter VideoOut, skrip packaging) — kandidat
     toolchain Litch bersama OrbisWeb.

### 17.2 Referensi pendukung

4. **direct-stream-ps5 (ChillQuant)** — resolver PS5 modern
   https://github.com/ChillQuant/direct-stream-ps5
   - `resolver.py`: ekstraksi regex MediaFire/Pixeldrain/Google Drive/dll,
     header Referer per domain, daftar host single-connection, hint
     `NeedsBrowser` (Vikingfile = Turnstile), deteksi file multipart.
     Bukti pola MediaFire bekerja dengan fetch HTTP biasa.

5. **Remote PKG Installer (flatz)**
   https://github.com/flatz/ps4_remote_pkg_installer
   - `installer.c`: `sceAppInstUtilInitialize`, registrasi tugas BGFT
     (`sceBgftDownloadRegisterTask` + `contentUrl` HTTP), cek `AppExists`.
   - `pkg.c`/`sfo.c`: parsing header pkg (content-id, judul, ikon).

6. **OpenOrbis PS4 Toolchain** (toolchain stok alternatif)
   https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain
   - Header `libSceAppInstUtil` (`sceAppInstUtilAppInstallPkg`), sampel
     jaringan/pad/render, ports (curl, openssl, zlib, expat).

7. **GoldHEN**
   https://github.com/GoldHEN/GoldHEN — enabler yang membuat fpkg homebrew dapat diinstall.

### 17.3 Upstream & API eksternal

8. **aria2 upstream** — https://github.com/aria2/aria2 (rilis 1.37.0 yang dipakai OrbisWeb) · dokumentasi opsi & RPC: https://aria2.github.io/manual/en/html/
9. **Telegram Bot API** — https://core.telegram.org/bots/api (`getMe`, `getUpdates` long-polling, `sendMessage`, `editMessageText`, `answerCallbackQuery`)
10. **Pixeldrain API** — endpoint `https://pixeldrain.com/api/file/<id>` dan `/api/list/<id>`
11. **MediaFire API 1.5** — `https://www.mediafire.com/api/1.5/folder/get_info.php`, `.../folder/get_content.php` (sebagaimana dipakai MLTB)
12. **VikingFile API** — https://vikingfile.com/api (hanya upload & metadata file; tidak ada endpoint download — dasar keputusan `NeedsBrowser`)
13. **cJSON** — https://github.com/DaveGamble/cJSON (parser JSON single-file)
14. **Dear ImGui** — https://github.com/ocornut/imgui (opsional, keputusan renderer)
15. **libarchive** — https://www.libarchive.org (opsional, backlog arsip/multipart)

---

## 18. Keputusan terbuka

| # | Keputusan | Opsi | Batas waktu |
|---|---|---|---|
| D1 | Firmware + GoldHEN target | **TERKUNCI: 11.00 + GoldHEN terbaru (dukungan s/d 14.02)** | Selesai — pemilik proyek, 11 Des 2026 |
| D2 | Toolchain | **OpenOrbis stok** (terbukti end-to-end di S1, 11 Des 2026) | Selesai — Spike S1 |
| D3 | Backend render UI | **VideoOut pola sampel OpenOrbis** (terbukti render di Fase 0/S1) | Selesai — Spike S1 |
| D4 | Title-ID & nama aplikasi final | placeholder `PKGD00001` → ID unik Litch | Fase 10 sebelum packaging final |
| D5 | Lisensi & bentuk distribusi | privat/pribadi vs publik (konsekuensi GPLv2 aria2) | Fase 10 |
| D6 | Torrent/magnet | backlog pasca-1.0 (usulan) vs masuk 1.0 | sebelum Fase 6 |

---

## 19. Definisi selesai (Definition of Done)

**MVP terpenuhi bila semua berikut benar di konsol uji target:**

- [ ] Litch terinstall sebagai fpkg, terbuka dari home screen, tiga tab UI dapat dinavigasi pad.
- [ ] Setup awal hanya dengan HP + PS4: bot dibuat via BotFather, token/API key diisi atau diimpor, `/pair` berhasil, test koneksi hijau.
- [ ] Dari Telegram, kirim contoh link **direct `.pkg`**, **Pixeldrain**, dan **MediaFire** — ketiganya ter-resolve & terunduh ke `/data/Litch/downloads` dengan progres benar di UI dan Telegram.
- [ ] Link **Vikingfile** menghasilkan balasan `NeedsBrowser` yang benar; direct link tempelan dari browser berhasil diunduh.
- [ ] Pause/resume dari UI dan Telegram bekerja; aplikasi dimatikan paksa di tengah unduhan → dibuka lagi → unduhan lanjut sampai tuntas.
- [ ] File selesai diverifikasi header `.pkg`; install otomatis bekerja **atau** fallback `/data/pkg` + Package Installer berjalan dan terdokumentasi.
- [ ] Tidak ada token/secret yang muncul di log, layar, maupun isi fpkg.
- [ ] Matriks QA §15.2 tercentang (atau risiko penerimaannya tertulis).
- [ ] Panduan pengguna + `docs/spike-checklist.md` final tersedia di repo.

---

## 20. Appendix

### 20.1 Pohon dependensi fase

```
Fase 0 ─► Fase 1 (S1 aria2) ─► Fase 2 (kerangka) ─► Fase 3 (unduh manual)
                                              │
                        Fase 4 (persistensi) ─┴─► Fase 5 (Telegram)
                                              │
                        Fase 6 (resolver) ────┘
                        Fase 7 (installer)  [S2 paralel sejak Fase 4]
                        Fase 8 (Settings UX)
                        Fase 9 (folder/multi-file)
                        Fase 10 (packaging & rilis)
```

### 20.2 Contoh `config.json` (ringkas; file penuh: `config/config.example.json`)

```json
{
  "telegram": { "bot_token": "<dari BotFather>", "allowed_chat_id": 0 },
  "hosts": { "pixeldrain": { "api_key": "" } },
  "download": {
    "max_concurrent": 3,
    "split": 8,
    "dir": "/data/Litch/downloads",
    "auto_install": true,
    "delete_pkg_after_install": false
  }
}
```

### 20.3 Glosarium

| Istilah | Arti |
|---|---|
| fpkg | package PS4 homebrew fake-signed yang hanya terinstall di konsol exploited |
| direct link | URL file biner siap unduh (hasil *resolve* dari halaman hosting) |
| gid | ID unduhan internal aria2 per job |
| NeedsBrowser | status resolver: host butuh interaksi browser manusia (mis. Turnstile) |
| re-resolve | menyelesaikan ulang URL asal menjadi direct link baru saat yang lama kedaluwarsa |
| save-session | file teks aria2 berisi daftar/antrean unduhan untuk dipulihkan (`input-file`) |
