# Litch — PS4 PKG Downloader via Telegram

> Rencana pengembangan lengkap: [LITCH_PLAN.md](LITCH_PLAN.md)

Aplikasi PS4 penuh (fpkg/eboot.bin, **bukan payload**) yang menerima link
download dari Telegram, me-resolve link hosting menjadi direct link, mengunduh
file `.pkg` ke hardisk internal dengan aria2 (segmented + resume), lalu
menginstallnya — semuanya di konsol yang sama.

Prinsip konfigurasi: **tidak ada kredensial hardcoded.** Setiap user memakai
bot Telegram dan API key hosting miliknya sendiri, dimasukkan lewat Settings
aplikasi atau diimpor dari `config.json`. Aplikasi hanya hidup saat dibuka
untuk mengunduh; bot tidak ditujukan untuk berjalan 24 jam.

**Target:** firmware **11.00** + GoldHEN terbaru (GoldHEN kini mendukung sampai
14.02; pengujian Litch dipatok di 11.00). **Tidak ada mirror/upload ke cloud** —
file hanya disimpan di HDD internal lalu diinstall lokal.

## Status Fase 0 — hello-world (selesai & terverifikasi di konsol)

Fase 0 selesai end-to-end (build + install + launch terverifikasi di
konsol target, 11 Des 2026): `.gitignore` + git, placeholder title-ID
`PKGD00001` / content-ID `IV0000-PKGD00001_00-LITCH00000000000`
(`toolchain/env.mk` sebagai sumber kanonis, cerminan di
`resources/sce_sys/param.sjson`), art placeholder, dan fpkg hello-world
yang terbukti ter-build oleh `make`. Toolchain Fase 0 = **OpenOrbis stok**
di WSL2; keputusan final ps4-kit vs OpenOrbis (D2/D3) tetap di Spike S1.

**Build (dari WSL2, repo ini):**

```bash
make check-toolchain   # verifikasi OO_PS4_TOOLCHAIN/clang/ld.lld
make clean && make     # hasil: build/Litch-fase0-hello-world.pkg
```

Prasyarat: `OO_PS4_TOOLCHAIN` ter-export (atau fallback
`~/Code/ps4-toolchain` bila ada), `clang`, `ld.lld`. Tahap `pkg_build`
memakai `PkgTool.Core.dll` toolchain lewat dotnet Windows
(`DOTNET_ROLL_FORWARD=LatestMajor`, mode `auto` di `toolchain/env.mk`)
karena `PkgTool.Core` Linux gagal di Ubuntu 24.04 ("No usable version
of libssl"); host Linux murni bisa memakai `PKGTOOL_MODE=linux`.

**Install di konsol (terverifikasi 11 Des 2026):** salin
`build/Litch-fase0-hello-world.pkg` ke USB atau kirim via GoldHEN PKG
Sender → install dari Package Installer → buka **Litch** dari home
screen. Tampil: layar gelap, garis judul, palang hijau bergerak
horizontal; `Options` untuk keluar, tombol PS untuk paksa tutup.

**Spike S1 (Fase 1) — libaria2 terbukti ter-build:** `bash
scripts/build-aria2.sh all` membangun OpenSSL/zlib/expat + `libaria2.a`
ke `~/litch-build/` (OpenOrbis stok; keputusan toolchain di
`docs/spike-checklist.md`), lalu `make` di `tests/spike/aria2test/`
menghasilkan `build/Litch-aria2-spike.pkg` untuk uji unduh/resume di
konsol (langkah lengkap di `docs/spike-checklist.md` §S1).

**Fase 2 — kerangka aplikasi:** `make` di root membangun aplikasi utama
(`build/Litch.pkg`, title-ID `PKGD00001`): tiga tab UI (Queue/Settings/
Log) dengan teks FreeType, `config.json` termasking di Settings (default
dibuat otomatis di `/data/Litch/config.json` — bisa diedit via FTP),
`jobs.json` v1, log ter-redact di `/data/Litch/logs/app.log`, engine
aria2 jalan di thread sendiri (shutdown bersih via Options). Unit test
modul host: `make -C tests/host run`. Navigasi: **L1/R1** pindah tab,
**Options** keluar.

**Fase 3 — unduhan manual pertama:** tab Settings → **Cross** membuka
keyboard untuk Debug URL (atau isi `"debug": {"debug_url": "..."}` di
`config.json` via FTP). Tab Queue → **Triangle** menambahkannya sebagai
job: resolver memeriksa link (HEAD/Range), aria2 mengunduh ke
`/data/Litch/downloads`, progres tampil di Queue, **Cross** =
pause/resume job terpilih, **Square** = batal. Selesai → magic `.pkg`
terverifikasi sebelum status `complete`.

## Struktur proyek

```
litch/
├── README.md                  <- dokumen ini: peta proyek
├── LITCH_PLAN.md              <- rencana lengkap: goals, arsitektur, fase & checklist
├── Makefile                   <- entry build Fase 0 (OpenOrbis; final diputuskan di Spike-1)
├── config/
│   └── config.example.json    <- contoh config user (tanpa nilai asli)
├── docs/
│   ├── references.md          <- daftar referensi riset (MLTB, OrbisWeb, dll)
│   └── spike-checklist.md     <- verifikasi mekanisme berisiko sebelum fitur penuh
├── toolchain/
│   ├── env.mk                 <- variabel toolchain (adaptasi ps4-kit/OpenOrbis)
│   └── patches/aria2/         <- patch PS4 untuk aria2 1.37.0 (dari build-aria2.sh OrbisWeb)
├── scripts/
│   ├── fetch-deps.ps1/.sh     <- unduh dependensi terverifikasi checksum (aria2, cJSON, ImGui)
│   ├── build-aria2.sh         <- build libaria2 statis untuk PS4 (adaptasi OrbisWeb)
│   └── package.ps1/.sh        <- bungkus eboot.bin menjadi fpkg + fake-sign
├── resources/
│   ├── sce_sys/               <- param.sjson, icon0.png, pic0.png (title-id placeholder)
│   └── data/cacert.pem        <- CA bundle Mozilla untuk TLS (diakses via /app0)
├── source/
│   ├── main.cpp               <- lifecycle aplikasi, loop utama, urutan shutdown bersih
│   ├── app/
│   │   ├── application.*      <- orkestrasi thread & konteks global
│   │   ├── settings.*         <- load/save config user, masking token di UI/log
│   │   ├── job_db.*           <- jobs persisten: origin URL -> gid aria2, status, retry
│   │   └── logger.*           <- log file + overlay; wajib redact token/kunci
│   ├── telegram/
│   │   ├── telegram_client.*  <- REST libcurl: getMe, getUpdates, send/editMessage, callback
│   │   ├── telegram_poller.*  <- thread long-polling, offset persisten, pairing chat-id
│   │   └── commands.*         <- /add, /start, /pair, tombol pause/resume/cancel
│   ├── resolver/
│   │   ├── resolver.h         <- kontrak hasil: Direct | Folder | NeedsBrowser | Error
│   │   ├── resolver_registry.*<- dispatch per domain (pola MLTB)
│   │   ├── mediafire.*        <- scrape tombol download + API folder 1.5 + password form
│   │   ├── pixeldrain.*       <- API resmi (key user) + fallback CDN redirect
│   │   ├── vikingfile.*       <- cek pola link tertanam; default NeedsBrowser (Turnstile)
│   │   └── direct_link.*      <- URL .pkg langsung / tempelan direct link dari browser
│   ├── download/
│   │   ├── aria2_engine.*     <- wrapper libaria2: session, thread RUN_ONCE, command queue
│   │   ├── download_manager.* <- antrean, konkurensi, retry & re-resolve link kedaluwarsa
│   │   └── http_fetcher.*     <- klien HTTP libcurl bersama: cookie, redirect, POST form, HEAD/range
│   ├── installer/
│   │   ├── pkg_verify.*       <- magic header PKG, content-id & ukuran dari header pkg
│   │   └── pkg_installer.*    <- sceAppInstUtilAppInstallPkg; fallback salin ke /data/pkg
│   ├── storage/
│   │   └── paths.*            <- path /data/<app> (config, jobs, downloads, aria2 session)
│   ├── ui/
│   │   ├── ui_main.*          <- layar utama: tabs Queue / Settings / Log
│   │   ├── ui_queue.*         <- daftar job + progress bar, kecepatan, ETA (snapshot engine)
│   │   ├── ui_settings.*      <- form token/key, test koneksi, import config USB
│   │   └── renderer.*         <- backend gambar (keputusan Spike-1: ps4-kit presenter / rasterizer sampel)
│   └── platform/
│       ├── pad.*              <- wrapper scePad (+USB keyboard bila tersedia)
│       ├── ime.*              <- wrapper sceImeDialog untuk input teks panjang
│       └── util_fs.*          <- mkdir, statvfs (cek ruang kosong), tulis atomik (tmp+rename)
└── tests/
    └── host/                  <- unit test sisi PC: parsing resolver, job_db, config schema
```

## Alur data & thread

```
Pengguna ──Telegram──► telegram_poller ──command──► resolver (http_fetcher)
                                                        │ Direct/Folder/NeedsBrowser
                                                        ▼
UI thread ◄──snapshot 0.5s── aria2_engine (thread RUN_ONCE + command queue)
                                                        │ tulis file
                                                        ▼
                              downloads/*.pkg ──► pkg_verify ──► pkg_installer
                                                        │
Telegram ◄── editMessage berkala (5–10 dtk) ◄── download_manager (job_db)
```

Tiga thread kerja yang tidak saling memblokir: **poller Telegram**,
**resolver** (HTTP blocking), dan **engine aria2**. UI hanya membaca snapshot
dan mengirim command lewat queue — pola yang sama dengan download manager
OrbisWeb (`app/src/ui/dm/dm.cpp`).

## Layout data saat runtime (di konsol)

```
/data/Litch/                   <- data aplikasi (unsandboxed, pola /data/Wisp OrbisWeb)
├── config.json                  <- token bot, api key, setelan user (jangan dibagikan)
├── jobs.json                    <- job persisten: url asal, gid, status, percobaan
├── downloads/                   <- file .pkg hasil unduhan (+ file kontrol .aria2)
├── aria2/
│   ├── session.txt              <- save-session aria2 (interval 20 dtk)
│   └── dht.dat                  <- (opsional, hanya jika torrent diaktifkan kelak)
└── logs/                        <- aria2.log, app.log (token selalu di-redact)
```

## Keputusan yang masih terbuka (ditutup lewat spike)

1. Toolchain: adopsi **ps4-kit** ala OrbisWeb vs adaptasi ke **OpenOrbis stok**.
2. Backend render UI: presenter ps4-kit vs jalur sampel OpenOrbis.
3. Jalur install otomatis: `sceAppInstUtilAppInstallPkg` vs fallback `/data/pkg`.

Lihat `docs/spike-checklist.md`. Lisensi catatan: aria2 = GPLv2 (fpkg yang
dibagikan ikut terseret), logika resolver ditulis ulang dari pola MLTB (MIT).
