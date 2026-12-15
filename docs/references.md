# Research references

Traced and read directly from source while compiling the context. Some rows
record options that were evaluated and later dropped (marked below); the final
resolver policy is direct-link-first (MediaFire + generic direct only).

| Reference | URL | Used for |
|---|---|---|
| MLTB (Anas / anasty17) | https://github.com/anasty17/mirror-leech-telegram-bot | Per-domain resolver dispatcher pattern, MediaFire solver (`direct_link_generator.py` → `mediafire()`, `mediafireFolder()` via API 1.5, `url::password` convention), folder pattern `{contents:[{filename,path,url}]}`, aria2 options (`dir`, `out`, `header`). Its Pixeldrain pattern was studied but the Litch Pixeldrain handler was later removed in the direct-link-first cleanup. |
| OrbisWeb (iHaiDeeZ) | https://github.com/iHaiDeeZ/OrbisWeb | Proof aria2 1.37.0 can be built statically for PS4 (`scripts/build-aria2.sh`, PS4 patches, OpenSSL 3 backend), libaria2 integration model (`app/src/ui/dm/dm.cpp`: RUN_ONCE thread + command queue + status snapshots), `/data/Wisp/` data pattern, CA bundle at `/app0`. Its `save-session`/`input-file` resume path was evaluated and rejected in Spike S1 — Litch uses `job_db` + `.aria2` control files, and ships the CA bundle at `/app0/assets/cacert.pem` (copied to `/data/Litch/cacert.pem` before leaving the sandbox). |
| ps4-kit (iHaiDeeZ) | https://github.com/iHaiDeeZ/ps4-kit | Shared toolchain behind OrbisWeb (clang 21 + libc++, runtime, pkg scripts) — evaluated as a project toolchain candidate and rejected in Spike S1 (not standalone). |
| direct-stream-ps5 (ChillQuant) | https://github.com/ChillQuant/direct-stream-ps5 | Modern PS5 resolver: MediaFire regex patterns, per-domain `Referer`, `is_single_connection_host` policy, `NeedsBrowser` hint for VikingFile (Turnstile), multipart file detection. The Vikingfile/Turnstile path was evaluated; its handler was removed in the direct-link-first cleanup. |
| Remote PKG Installer (flatz) | https://github.com/flatz/ps4_remote_pkg_installer | BGFT mechanism (`sceBgftDownloadRegisterTask` with an HTTP URL) as an alternative install path; `installer.c`/`pkg.c` structure. Litch's working automatic path uses a BGFT storage task (`RegisterTaskByStorageEx` on `/user/data/...`, Spike S2). |
| OpenOrbis Toolchain | https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain | Chosen stock toolchain; `sceAppInstUtilAppInstallPkg` header, VideoOut/pad/network samples, ports. |
| Pixeldrain API | https://pixeldrain.com/api | File/list endpoints evaluated during planning; the Pixeldrain handler was removed in the direct-link-first cleanup (never live-verified). |
| VikingFile API | https://vikingfile.com/api | Official documentation: upload/metadata only — no download endpoint. Handler removed in the direct-link-first cleanup (Turnstile-gated). |

## Licenses

- aria2: GPLv2 → project code is MIT; aria2 GPLv2 obligations are fulfilled via the pinned tarball + build scripts in this repository.
- MLTB: MIT — patterns/endpoints followed, code rewritten in C++.
- OrbisWeb: GPLv2.
