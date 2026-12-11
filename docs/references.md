# Research references

Traced and read directly from source while compiling the context.

| Reference | URL | Used for |
|---|---|---|
| MLTB (Anas / anasty17) | https://github.com/anasty17/mirror-leech-telegram-bot | Per-domain resolver dispatcher pattern, MediaFire solver (`direct_link_generator.py` → `mediafire()`, `mediafireFolder()` via API 1.5, `url::password` convention), Pixeldrain via CDN redirect, folder pattern `{contents:[{filename,path,url}]}`, aria2 options (`dir`, `out`, `header`) |
| OrbisWeb (iHaiDeeZ) | https://github.com/iHaiDeeZ/OrbisWeb | Proof aria2 1.37.0 can be built statically for PS4 (`scripts/build-aria2.sh`, PS4 patches, OpenSSL 3 backend), libaria2 integration model (`app/src/ui/dm/dm.cpp`: RUN_ONCE thread + command queue + status snapshots), `save-session`/`input-file` for resume, `/data/Wisp/` data pattern, CA bundle at `/app0` |
| ps4-kit (iHaiDeeZ) | https://github.com/iHaiDeeZ/ps4-kit | Shared toolchain behind OrbisWeb (clang 21 + libc++, runtime, pkg scripts) — project toolchain candidate |
| direct-stream-ps5 (ChillQuant) | https://github.com/ChillQuant/direct-stream-ps5 | Modern PS5 resolver: MediaFire/Pixeldrain regex patterns, per-domain `Referer`, `is_single_connection_host` policy, `NeedsBrowser` hint for VikingFile (Turnstile), multipart file detection |
| Remote PKG Installer (flatz) | https://github.com/flatz/ps4_remote_pkg_installer | BGFT mechanism (`sceBgftDownloadRegisterTask` with an HTTP URL) as an alternative install path; `installer.c`/`pkg.c` structure |
| OpenOrbis Toolchain | https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain | Alternative stock toolchain; `sceAppInstUtilAppInstallPkg` header |
| Pixeldrain API | https://pixeldrain.com/api | File/list endpoints for the resolver based on the user's API key |
| VikingFile API | https://vikingfile.com/api | Official documentation: upload/metadata only — no download endpoint |

## Licenses

- aria2: GPLv2 → an fpkg statically linking libaria2 must follow GPLv2.
- MLTB: MIT — patterns/endpoints followed, code rewritten in C++.
- OrbisWeb: GPLv2.
