# Referensi riset

Ditelusuri dan dibaca langsung source-nya saat penyusunan konteks.

| Referensi | URL | Dipakai untuk |
|---|---|---|
| MLTB (Anas / anasty17) | https://github.com/anasty17/mirror-leech-telegram-bot | Pola dispatcher resolver per domain, solver MediaFire (`direct_link_generator.py` → `mediafire()`, `mediafireFolder()` via API 1.5, konvensi `url::password`), Pixeldrain via redirect CDN, pola folder `{contents:[{filename,path,url}]}`, opsi aria2 (`dir`, `out`, `header`) |
| OrbisWeb (iHaiDeeZ) | https://github.com/iHaiDeeZ/OrbisWeb | Bukti aria2 1.37.0 bisa di-build statis untuk PS4 (`scripts/build-aria2.sh`, patch PS4, backend OpenSSL 3), model integrasi libaria2 (`app/src/ui/dm/dm.cpp`: thread RUN_ONCE + command queue + snapshot status), `save-session`/`input-file` untuk resume, pola data `/data/Wisp/`, CA bundle di `/app0` |
| ps4-kit (iHaiDeeZ) | https://github.com/iHaiDeeZ/ps4-kit | Toolchain bersama di balik OrbisWeb (clang 21 + libc++, runtime, pkg scripts) — kandidat toolchain proyek ini |
| direct-stream-ps5 (ChillQuant) | https://github.com/ChillQuant/direct-stream-ps5 | Resolver PS5 modern: pola regex MediaFire/Pixeldrain, `Referer` per domain, kebijakan `is_single_connection_host`, hint `NeedsBrowser` untuk VikingFile (Turnstile), deteksi file multipart |
| Remote PKG Installer (flatz) | https://github.com/flatz/ps4_remote_pkg_installer | Mekanisme BGFT (`sceBgftDownloadRegisterTask` dengan URL HTTP) sebagai jalur install alternatif; struktur `installer.c`/`pkg.c` |
| OpenOrbis Toolchain | https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain | Toolchain stok alternatif; header `sceAppInstUtilAppInstallPkg` |
| Pixeldrain API | https://pixeldrain.com/api | Endpoint file/list untuk resolver berbasis API key user |
| VikingFile API | https://vikingfile.com/api | Dokumentasi resmi: hanya upload/metadata — tidak ada endpoint download |

## Lisensi

- aria2: GPLv2 → fpkg yang menautkan libaria2 secara statis ikut wajib GPLv2.
- MLTB: MIT — pola/endpoint diikuti, kode ditulis ulang dalam C++.
- OrbisWeb: GPLv2.
