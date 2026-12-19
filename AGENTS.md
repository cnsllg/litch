# AGENTS.md — working agreements for coding agents

Read this file first, before touching code. It is the project's
development standard: architecture, conventions, build/test/deploy
commands, and the hard-won platform lessons from Spike S1 → post-1.0.
If this file and `LITCH_PLAN.md` disagree on **scope**, the plan wins;
on **style/process**, this file wins. Update this file whenever a
lesson is learned the hard way.

---

## 1. Project in one paragraph

Litch is a full homebrew PS4 application (fpkg / `eboot.bin`, **not** a
payload, not a background daemon) on firmware **11.00** with GoldHEN.
The user sends download links from Telegram; the app resolves hosting
links to direct links, downloads `.pkg` files to the internal HDD with
aria2 (segmented, resumable), verifies them, and installs them locally.
**There is no cloud mirror/upload stage of any kind.** The app only runs
while open. Full plan: `LITCH_PLAN.md`. Research trail:
`docs/references.md`, `docs/spike-checklist.md`.

## 2. Language policy (non-negotiable)

- **Everything in the repo is English**: code comments, UI strings,
  log messages, error messages, commit messages, docs, scripts, config
  comments. No exceptions for new text.
- The only exception is the human conversation with the maintainer,
  which may be in another language. That never leaks into the repo.
- Runtime UI translations are catalog **data** in `source/app/i18n.cpp`
  (English source strings are the lookup keys). Repo prose, comments,
  log lines, persisted statuses and technical identifiers stay English.
- Use `Phase` (not `Fase`) in comments and docs.

## 3. Build, test, deploy — canonical commands

Host is Windows + WSL2 (Ubuntu). Build the PS4 app from WSL2 only.

```bash
# One-time dependency builds (cached in ~/litch-build, outside the repo)
bash scripts/build-aria2.sh all     # OpenSSL, zlib, expat, curl, libaria2

# Host unit tests (platform-independent modules) — must stay green
make -C tests/host run              # 327 checks and counting

# PS4 app
make check-toolchain                 # verifies toolchain + dependencies
make clean && make                   # -> build/Litch.pkg

# Verify the pkg (Windows PowerShell, dotnet roll-forward is required)
dotnet <toolchain>/bin/windows/PkgTool.Core.dll pkg_validate build\Litch.pkg
dotnet <toolchain>/bin/windows/PkgTool.Core.dll pkg_extract  build\Litch.pkg <outdir>
# extract and compare eboot.bin hash against build/stage/eboot.bin
```

Deploy to the test console (PS4 IP known to the maintainer, GoldHEN FTP
on port 2121): delete the old file in `/data/pkg/` and upload the new
`.pkg` there, then verify the remote SIZE matches. Uploading does **not**
install the app — the maintainer installs from GoldHEN Package Installer.
Never claim console behaviour is "done" without a console run; the build
host cannot execute PS4 binaries.

## 4. Toolchain decisions (closed — do not re-litigate casually)

- **Stock OpenOrbis** (`~/Code/ps4-toolchain`, host clang/lld 18) +
  self-built static deps sysroot in `~/litch-build/sysroot`.
  ps4-kit was evaluated in Spike S1 and rejected: it is not standalone
  (needs its own sysroot build + clang 21). Revisit only with a new spike.
- Dependencies are built from source by `scripts/build-aria2.sh`
  (OpenSSL 3.5 `BSD-x86_64` cross, zlib, expat, curl, aria2 1.37.0).
  **Never vendor dependency sources into the repo.** Tarballs are pinned
  by SHA-256 in `scripts/fetch-deps.sh`; build cache lives in
  `~/litch-build/` (never on the Windows drive — paths break on spaces).
- `.pkg` creation uses the Windows `PkgTool.Core.dll` via dotnet
  roll-forward (`PKGTOOL_MODE=auto` in `toolchain/env.mk`). Linux
  `PkgTool.Core` fails on Ubuntu 24.04 ("No usable version of libssl") —
  it is only used for `sfo_*` steps with
  `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1`.

## 5. Architecture map

```
source/
  main.cpp            lifecycle: dirs -> logger -> settings -> job_db
                      -> CA copy + renderer/font -> pad thread -> LeaveSandbox
                      -> NetInit -> downloads -> telegram -> web config
                      -> UI loop -> clean stop (restore sandbox)
  app/                settings (config.json), job_db (jobs.json), logger (redact),
                      web_config_server (LAN form, per-launch URL token),
                      updater + updater_parse (GitHub release check, version compare)
  download/           aria2_engine (libaria2 thread), download_manager
                      (queue policy, resolve worker, install worker, job_db sync),
                      http_fetcher (libcurl client), multipart detection,
                      speed_test (discard-mode throughput, Speed tab)
  resolver/           result contract + dispatch, direct_link, mediafire(+_parse)
  installer/          pkg_verify (magic/header), pkg_installer (AppInstallPkg,
                      BGFT storage task, AppExists)
  telegram/           client / parse / poller / commands
  storage/            paths (/data/Litch/...) — no PS4 SDK deps
  platform/           pad, ime, util_fs, net_compat (NetInit, DNS shim),
                      sandbox (GoldHEN syscall 500), qr_code,
                      system_info (firmware version)
  ui/                 renderer (VideoOut + FreeType + frame snapshot),
                      ui_main (tabs), job_menu (status -> action items)
  third_party/cJSON   vendored 1.7.18 (see third_party/README.md)
tests/host/           PC unit tests for platform-independent modules
tests/spike/aria2test Spike S1 harness (kept as reference, not shipped)
```

Threading model (never violate):

1. **UI thread** — VideoOut rendering + input consumption. Never blocks
   on HTTP. Owns the live `Settings` struct and all `job_db` writes.
2. **Pad input thread** — samples the DualShock every 5 ms and latches
   button edges (`platform/pad.cpp`); the UI thread only drains them via
   `Poll()`. Per-frame sampling loses taps shorter than a frame.
3. **aria2 engine thread** — only thread allowed to call libaria2
   (`run(RUN_ONCE)` loop, command queue, snapshot every ~0.5s, periodic
   60s pause/unpause control-file flush cycle).
4. **Telegram poller thread** — long-polls, posts commands, edits cards.
5. **Resolve worker thread** — blocking HTTP for resolvers
   (`download_manager`'s worker), never on UI/engine threads.
6. **Install worker thread** — the only thread that calls the installer
   (AppInstallPkg/BGFT can block for minutes); single task at a time.
7. **Web config server thread** — accepts LAN requests, reads snapshots,
   queues pending settings for the UI thread; never mutates `Settings`
   or writes `config.json`.
8. **Updater thread** (`app/updater.*`) — blocking GitHub version check
   and BGFT registration for self-updates; owns only its own status
   under a mutex. Job/status marking stays on the UI thread, and the
   update package is downloaded through the normal queue.

UI ⇄ engine communication goes through command queues + mutex-guarded
snapshots. Job state lives in `job_db` (our JSON, atomic writes) — it,
not aria2, is the source of truth for jobs.

## 6. Coding standards

- **C++17**, no exceptions across module boundaries; report failures with
  `bool` + error string / logger, in the style already in the tree.
- Naming: files `snake_case`; classes `PascalCase`; methods `PascalCase`;
  members `snake_case_`; constants `kPascalCase`; namespaces
  `litch::<module>`.
- Platform-independent modules (`app/`, `storage/`, `util_fs`,
  `pkg_verify` logic) must stay compilable and testable on the host —
  keep PS4 SDK includes out of them. New logic that can be host-tested
  gets a host test in `tests/host/` in the same change.
- Includes: own header first, then C headers, then C++ headers, then
  third-party/SDK headers (follow existing files).
- Comments: concise, English, why-not-what. No banner comments, no
  commented-out code, no TODO without a phase reference.
- User-visible strings: English, sentence case, no emoji.
  Log lines via `app::GetLogger()` only — never raw `printf` for app
  logs (stdout `printf` is acceptable only in platform shims where
  the logger is not available yet, e.g. early NetInit).
- Secrets: URL query strings can be credentials (signed links) - log
  them through `util::StripUrlQuery`, and keep curl verbose logging to
  response headers (`HEADER_IN`) only, never the outgoing request.
  **never** hardcoded credentials (one documented exception:
  the Phase 3 `debug_url` test default in `settings.cpp`, still used as
  the convenience test link). Secrets are always redacted in logs
  (`Logger::SetSecret` + generic bot-token pattern) and masked in UI
  (`MaskSecret`). `config.json` on the console belongs to the user;
  never commit a real one (`.gitignore` covers it).
- TLS verification is always ON. The CA bundle ships in the package at
  `/app0/assets/cacert.pem` (see §7.3 for why `assets/`).

## 7. PS4 platform lessons (the expensive ones — do not relearn)

### 7.1 Packaging

- `create-fself --eboot "eboot.bin"` writes **two** outputs in the cwd:
  the `.oelf` intermediate and the real SELF named by `--eboot`.
  Package the SELF, never the `.oelf`. Packaging raw ELF renamed to
  `eboot.bin` installs fine but the kernel rejects exec:
  **CE-30008-1 (ENOEXEC)**. Always verify the staged
  `eboot.bin` starts with `4f 15 3d 1d` and that the extracted eboot
  from the built pkg hashes identically to the stage copy.
- `create-gp4` generates a fixed rootdir skeleton
  (`sce_sys/about`, `sce_module`, `assets/...`). Files under new
  top-level folders (e.g. `data/`) make `pkg_build` fail in
  `BuildFSTree`. Put extra payload under `assets/` (fonts, CA bundle).
- PkgTool verification: use `pkg_extract` directly. The two-step
  `pkg_extractinnerpfs` + `pfs_extract` path silently drops blocks on
  large files in LibOrbisPkg.

### 7.2 Filesystem & struct stat

- **Never trust `struct stat.st_size` in app translation units** — its
  layout is misaligned on PS4 (it reads `st_blocks`: a complete
  146,900,704-byte file "reads" as 287,168). Use
  `util::FileSize()` (fopen + fseeko/ftello) for sizes and
  `util::FileExists()` (fopen probe) for existence. **Libc `statvfs` is a
  broken stub on this toolchain**: disassembly of `libc.a` shows it calls
  the kernel into a stack buffer and returns without copying anything to
  the output (Phase 4: "384 bytes free" was stack garbage), and libc
  `statfs()` returns 15 with a zeroed buffer in the app sandbox. Get free
  space with direct FreeBSD syscalls instead (see
  `util::FreeSpaceBytes()`): 396 `statfs` by path, 397 `fstatfs` on an
  open fd, 395 `getfsstat` mount list as fallback. **Raw syscalls return
  EPERM in the app sandbox** (396/397/395 all `-1` on console) — the app
  leaves the sandbox once at startup via GoldHEN syscall 500
  (`platform/sandbox.cpp`: version probe, then jailbreak cmd 2, restore
  cmd 3 at shutdown; layouts from the MIT GoldHEN Plugin SDK header).
  A missing syscall raises SIGSYS and kills the process, so probes run
  under a SIG_IGN guard installed through libkernel's `sigaction` with
  the kernel's FreeBSD signal number/struct (12), not musl's (31).
  Kernel struct statfs
  is 472 bytes; `f_bsize` @16, `f_blocks` @32, `f_bfree` @40, `f_bavail`
  @48 (all 64-bit), `f_mntonname` @384 (88 chars). Sanity-check parsed
  fields (block size power-of-two in range, `bavail <= blocks`, no
  overflow) and fall back to unknown (-1) so the free-space precheck is
  skipped rather than blocking downloads. `fsdump:` log lines at startup
  record all of the above for console diagnosis. The console reports
  **698 mounts**; a 64-entry getfsstat buffer truncated the list and
  crashed the heap — size the buffer for the full list (~330 KB written
  at the confirmed 472-byte stride, measured via sentinel dump).
- **Leaving the sandbox breaks `/app0`**: the jailbreak replaces
  rootdir/prison with the system's, after which the `/app0` bind path no
  longer resolves (Phase 4: font load failed post-jailbreak, UI rendered
  shapes without any text — and frames got faster, which masked the
  pad-edge-miss bug). In `main`, copy the CA bundle into `/data/Litch/`
  and init the renderer (font load) **before** `LeaveSandbox()`.
- Runtime data lives in `/data/Litch/` (unsandboxed pattern like
  OrbisWeb's `/data/Wisp`). Writes go through `util::WriteFileAtomic`
  (tmp + rename). Sanitise every server-supplied filename with
  `util::SanitizeFilename` before use as a path.

### 7.3 Network

- Call `platform::NetInit()` (load NET module → `sceNetInit` →
  `sceNetPoolCreate`) before any socket/DNS use — in `main`, before the
  engine starts.
- **musl `getaddrinfo` is broken in the app sandbox** (no
  `/etc/resolv.conf`; every hostname lookup returns EAI_SYSTEM).
  `platform/net_compat.cpp` provides the app-wide `getaddrinfo` /
  `freeaddrinfo` shim: manual DNS-over-UDP A/AAAA-literal resolution
  against `sceNetGetDnsInfo` servers. The shim **must** honour
  `AI_NUMERICHOST` (aria2's `isNumericHost` depends on it for SNI/TLS
  decisions) and return `EAI_NONAME` for non-numeric hosts in that mode.
- `getentropy` is provided by `net_compat.cpp` via `/dev/urandom`
  (OpenSSL's weak reference otherwise pulls nothing and
  `create-fself` rejects the ELF).
- **libcurl**: build with `ENABLE_THREADED_RESOLVER=OFF` (the threaded
  resolver's socketpair signalling hangs/fails on PS4; synchronous
  resolution uses the shim above). `curl_easy_cleanup` can hang in SSL
  shutdown waiting on peers — detach it on a thread after `perform`
  and do not `curl_share_cleanup` (detached cleanups may still use the
  share). These are deliberate, documented leaks per resolve session.
- DNS servers: read them live via `sceNetGetDnsInfo` (values are in
  network byte order in memory), never hardcode a resolver IP except as
  last-resort fallback.

### 7.4 aria2 & resume semantics

- **Do not use `save-session`/`input-file`.** Proven unreliable in
  libaria2: restored jobs are invisible via
  `getGlobalStat`/`getActiveDownload`, and a completed job from an old
  session gets restarted while its complete file is truncated on disk.
  Authoritative resume = `job_db` + re-`addUri` with `continue=true` +
  `.aria2` control files, decided per slot **before** the first
  `run()` turn (completed-on-disk detection: size matches and no
  `.aria2` file present).
- The `.aria2` control file is flushed by aria2 **only on
  pause/finish/shutdown** — there is no periodic flush. Force-killing
  mid-download therefore loses progress back to the last flush (the
  initial empty bitfield if never paused). The engine's periodic
  pause/unpause flush cycle bounds that loss; keep it.
- Session options that must stay: `file-allocation=none` (no fallocate
  on PS4 libc), `disable-ipv6=true`, `continue=true`,
  `check-certificate=true`, `summary-interval=0`, `seed-time=0`,
  DHT off until torrent scope opens. The IPPROTO/socket and fork()
  patches in `toolchain/patches/aria2/` are load-bearing — do not
  drop them when rebasing aria2.

### 7.5 UI, input, font

- Renderer: VideoOut double buffer, pixel format
  `0x80000000 | r<<16 | g<<8 | b`. Text via system FreeType
  (`-lSceFreeType`): include `<proto-include.h>` (the PS4 subset
  header), size via `FT_Set_Char_Size` (26.6 fixed point), render via
  `FT_Get_Char_Index` + `FT_Load_Glyph` + `FT_Render_Glyph` with
  `ft_render_mode_normal`. The stock `ft2build.h` path does not expose
  the needed declarations on this toolchain.
- IME (`sceImeDialogInit`): load `ORBIS_SYSMODULE_IME_DIALOG` and
  `ORBIS_SYSMODULE_LIBIME` first; pass a real zeroed
  `OrbisImeSettingsExtended` (never `nullptr` — it crashes inside init,
  CE-34878-0); panel position is anchored at (posx,posy) — CENTER at
  (0,0) puts the panel in the top-left corner, so anchor bottom-center
  explicitly (960, 1080, `ORBIS_V_VALIGN_BOTTOM`). Log every IME step
  (user id, load modules, init rc, result) to `app.log` — stdout-only
  diagnostics are invisible on console. **IME text buffers are
  UTF-16 code units on the console**, regardless of musl's 32-bit
  `wchar_t`: feeding 32-bit units renders only the first character
  of the title/prefill (proven Dec 2026: title showed `D`, default
  `/`); `platform/ime.cpp` converts explicitly to/from `uint16_t`
  and uses the caller's title. After `sceImeDialogAbort()`, **wait
  for the status to leave RUNNING before `sceImeDialogTerm()`** —
  terminating early leaves the dialog initialized and every later
  Init fails `0x80BC0001` for the rest of the process (the code also
  retries Init once after a Term when it sees that rc). Modal
  full-screen effects must not blend/redraw the whole frame every
  frame: the Queue action menu freezes the scene in a renderer
  snapshot (`CaptureFrame`/`RestoreFrame`) and redraws only its
  panel, which is what makes its navigation feel like the Settings
  tab instead of dragging.
- Pad edge detection lives in `platform/pad.cpp`
  (`IsPressed` = edge, `IsDown` = level). UserService is initialized
  once by pad init; IME code must tolerate that (fetch user first,
  init only if needed).

### 7.6 Crypto / TLS

- OpenSSL is built for the `BSD-x86_64` target, no-asm, no-module.
  The `strerror_r` POSIX patch (`toolchain/patches/openssl/`) is
  required (musl declares the POSIX signature).
- System clock skew breaks TLS verification for everything at once;
  when all HTTPS fails, suspect the console date/time first.

### 7.7 Host resolvers (Phase 6)

- Pure parsing lives in `resolver/*_parse.cpp` (no curl/fetcher deps) so
  host tests link it without libcurl headers; network orchestration is
  in `resolver/<host>.cpp`. Follow that split for new hosts, with a
  synthetic fixture in `tests/host/fixtures/`.
- **Direct-link-first policy (owner decision, Dec 2026):** only hosts
  proven live to yield direct links automatically get a dedicated
  handler (today: MediaFire and Rootz.so - the latter via its stable
  proxy-download endpoint, which redirects to a freshly signed R2 URL). Everything else goes through the
  generic direct resolver, which accepts any URL that already serves
  the file (HEAD/range + `.pkg`/octet-stream). Pixeldrain, Vikingfile,
  and Mocha handlers were removed (Pixeldrain never live-verified;
  Vikingfile/Mocha are Turnstile-gated and could only reply with
  browser instructions — verified live for Mocha: 403 "Verification
  required"); their code remains in git history. Re-add a handler only
  with a live proof it produces direct links, plus its fixture test.
  Signed `*.fetchio.cc/f/<token>?sig=...` links need no handler: the
  generic path handles them (range + Content-Disposition `.pkg` name),
  subject to signature expiry — the stored origin is the signed URL
  itself, so an expired link cannot be re-resolved.
- MediaFire extraction order: `data-scrambled-url` (base64) →
  `downloadButton` href → `aria-label="Download file"` href → direct
  `download*.mediafire.com` href. A www.mediafire.com intermediate is
  followed once. Passwords come from the `url::password` suffix, are
  POSTed as `downloadp`, and must never reach logs
  (`util::RedactUrlPassword` at every URL log site).
- Folder/list results expand in `download_manager` to one job per file;
  each job's DB origin is its own page URL so expiry re-resolve
  re-resolves that file only. JobView carries `createdEpoch`, which the
  Telegram poller uses to associate folder jobs with the queued link.
  Folder jobs download into a shared `subdir` (job_db field, optional
  for schema compatibility) sanitized per path segment, with duplicate
  names suffixed ` (2)`, ` (3)`…; multipart names (`.001`, `.partN`)
  are detected by `download/multipart.*` and sorted as one ordered set
  (joining parts is backlog, not implemented).
- Both Makefiles track header dependencies (`-MMD -MP`): incremental
  builds without them mixed stale objects after header layout changes
  and crashed (CE-34878-0, Phase 6). Never build incrementally across
  a header change without them. **Project headers must be on the
  include path with `-I`, never `-isystem`**: `-MMD` deliberately
  omits system headers, and `-isystem source` made every project
  header a "system header", so the generated `.d` files listed only
  the `.cpp` and dependent objects (e.g. `telegram_poller.o` vs a
  `JobView` layout change) silently stayed stale — same crash class,
  Dec 2026. After touching a header, spot-check that a dependent
  `.d` actually names it before trusting an incremental build.

### 7.8 Installer (Phase 7 / Spike S2)

- **Spike S2 result (FW 11.00 + GoldHEN, Dec 2026):**
  `sceAppInstUtilInitialize`, `GetTitleIdFromPkg`, and `AppExists` work,
  but `sceAppInstUtilAppInstallPkg` is **refused with `0x80020012`**
  from both the downloads path and a `/data/pkg/` copy. The service
  module must be loaded first (`ORBIS_SYSMODULE_INTERNAL_APP_INST_UTIL`);
  calling Initialize without it crashed (CE-34878-0).
- **Working automatic-install path: BGFT storage task.** After the
  AppInstallPkg attempt fails, the file is installed in place through
  `sceBgftServiceIntDownloadRegisterTaskByStorageEx` on the physical
  path of the original file (`/data/<rest>` -> `/user/data/<rest>`,
  mapping in `util::ToStoragePath`; after loading
  `ORBIS_SYSMODULE_INTERNAL_BGFT` and `sceBgftServiceIntInit` with a
  caller-provided 1 MiB heap). BGFT accepts any subdirectory under
  `/user/data/` (FPKGi installs from `/user/data/FPKGi/Downloads/`),
  so **no `/data/pkg/` copy is made** — the former stream copy
  doubled disk use on every install and gated BGFT behind a
  successful copy. Paths outside `/data` (USB downloads on
  `/mnt/usbN`) are passed to BGFT as-is and also verified working
  live (Dec 17, 2026). Start + poll progress (64-bit native progress
  ABI, `static_assert` size 64) until complete or 15 min. Unregister
  the task unless it timed out. This succeeded live on console
  (Dec 2026, then from a `/data/pkg/` copy; direct-from-downloads
  verified live Dec 17, 2026 on the Apollo debug pkg — see
  `docs/qa-matrix.md` for scope).
- The two-stage chain in `download_manager`'s `InstallLoop`:
  1) `AppInstallPkg(path)` (kept: cheap, and works if a firmware
  permits it); 2) BGFT storage install on the same file. If both
  fail, the file remains at its original path and the UI/Telegram
  explain retrying Install or using Move file... (a rename, zero
  copy) to `/data/pkg/` for Package Installer, with the rcs. A
  legacy `/data/pkg/` copy from an older build is used read-only
  only when the original file is gone.
- Installs run **only** on the download manager's install worker
  thread: installation can block for minutes and must never run on
  the UI, engine, or resolve threads. `Jobs()` (UI thread) only enqueues
  (`waiting_install`); the worker flips to `installing`.
- PKG header: content-id is 36 ASCII bytes at offset 0x40; title-id is
  chars 7..15 (between '-' and '_'). Verified against real packages
  (Apollo header dump). `pkg_verify` remains the gate: files failing
  magic/header never reach the installer (`failed_verify`).
- Our app leaves the sandbox via GoldHEN at startup; the install service
  expects the raised credentials from the jailbreak.
- **Never run the AppInstUtil/BGFT install path on the title that is
  executing** (self-update): `sceAppInstUtilAppPrepareOverwritePkg()` on
  our own title terminated the app mid-install (Dec 2026, CE-34878
  class), and BGFT `RegisterTaskByStorageEx` refuses it with
  `0x80990088` (content already installed; Itemzflow works around it by
  uninstalling first, unacceptable for the running app). Auto-install
  and the manual Install action skip our own title-id, and so does the
  startup `install_failed` + `AppExists` detection (`AppExists` is
  always true for ourselves, so it can never signal completion).
- **Background install (BGFT HTTP task)**: `sceBgftServiceIntDownloadRegisterTask`
  with `contentUrl` = http(s) link lets the system download+install while
  Litch closes. Requirements proven on console (Spike S7-B, Dec 2026):
  foreground `userId` (`sceUserServiceGetForegroundUser`), the pkg's real
  36-char content id (read remotely from the header at 0x40 via a range
  GET), `packageType`, a URL ending in `.pkg`, small response headers
  (GitHub releases fail with `0x80431073` TOO_LARGE_RESPONSE_HEADER), and
  no already-installed content id (`0x80990015`). The task survives app
  exit; completion is the title appearing (`AppExists`), since the service
  owns the install.
- **Updates cannot ride the BGFT URL path.** Patch packages share the base
  app's 36-char content id (measured: `/user/patch/CUSA00960/patch.pkg`
  and `/user/app/CUSA00960/app.pkg` both name
  `UT0016-CUSA00960_00-COBRAPCKGE000000`; the `-A0101-V0100` suffixes are
  file-name conventions only), so the service refuses them at register
  (`0x80990015`) or install (`0x80990079` UNSUPPORTED_PACKAGE). Do not
  build a "patch content id" workaround - there is no distinct id.
  Updates install through the normal queue: aria2 download, then the
  storage BGFT task (proven) or Package Installer.
- **Never unregister BGFT task records by content id to force a register.**
  Tried once (Dec 2026) to clear `0x80990015`: because game and update
  share one content id, the matching records included the base app's own
  install task; unregistering them left `/user/app/<title>` without
  `app.pkg` (console reports the game corrupted). Reboot clears stale
  records safely. Register refusals simply fall back to aria2.
- **The updater follows Apollo Save Tool's proven model**: check
  `releases/latest`, download the release `.pkg` into `/data/pkg`, then
  tell the user to install it from GoldHEN Package Installer. It never
  installs the update itself (see the self-update rule above).
- Startup detects a manual install finished through Package Installer:
  an `install_failed` record whose title-id now passes `AppExists` is
  marked `installed`. PKG identity/title-id is persisted in `job_db`
  so icons survive `delete_pkg_after_install` (icon sources:
  `/user/appmeta/<title-id>/icon0.png`, `/user/app/<title-id>/app.pkg`,
  `/data/pkg/<filename>`, then the downloaded file).

### 7.9 Web configuration server (Phase 8)

- The app serves a small HTTP form on port 8080 (first free of
  8080..8084) so the phone can configure it by scanning the QR code on
  the Settings screen. The URL path carries a per-launch 10-char config
  token (`/c/<token>/...`) that is only ever displayed on the TV —
  **never log URLs, paths, or form bodies** (they contain the token or
  user secrets). Local IP discovery: UDP-connect trick, then
  `getifaddrs` fallback.
- Threading: the server thread only reads snapshots and queues pending
  settings; the **UI thread owns all `Settings` mutations** (drain via
  `TakePendingSettings` each frame, then save + runtime update +
  poller restart when the token changed). Never let the web thread
  write `config.json` or touch the live `Settings` struct.
- The QR encoder (`platform/qr_code.*`) is byte-mode EC-M versions
  1–6, sized for our short URLs. It was verified with a real decoder
  (OpenCV on host decoded representative config URLs exactly);
  OpenCV's detector is flaky on tiny/crisp synthetic codes, so a
  detection failure there alone is not proof of a bad code — the
  format/RS/text self-check plus a real decode at version 3 is.

### 7.10 Speed test (Speed tab)

- Discard-mode throughput probe (`download/speed_test.*` +
  `HttpFetcher::StreamDiscard`): counted bytes are never written to
  disk, so the test isolates network + TLS + CPU from HDD write
  speed. Four profiles (HTTPS/HTTP × many/single) all download the
  same static file from Debian's mirror pool (`deb.debian.org`,
  `linux_5.10.209.orig.tar.xz`, ~122 MB; plain HTTP stays HTTP
  there, bulk mirrors tolerate refill traffic). Abandoned endpoints,
  in order: Cloudflare `__down` (100 MB+ draws 403; after ~230 MB
  of testing the whole home IP drew multi-hour HTTP 429, verified
  from a second device) and OVH's proof file (repeated TLS errors
  and ~4 Mbps aggregate from the console).
  `StreamDiscard` refills until the duration (10–15 s) ends and sets
  a 4 MiB socket receive buffer like aria2's default — curl's
  default buffer made the first live run window-limit every
  connection (~9 Mbps HTTP / ~6 Mbps HTTPS each, 72.6 vs 45.6 Mbps
  aggregate) far below real aria2 downloads, so buffer parity
  matters for honest comparisons. **Parallel first-touch TLS
  handshakes race on this curl/OpenSSL build** (transient
  rc=77/35/27/DNS failures, one intermittent CE-34878-0 crash):
  connection spawns are staggered 200 ms so handshakes stay
  effectively serial while transfers overlap.
- Reading results matters for the recurring "downloads cap at
  100–200 Mbps on a 500 Mbps link" reports: OpenSSL is built
  `no-asm` (`scripts/build-aria2.sh`), so AES/ChaCha run in software
  on the Jaguar CPU — HTTP ≈ HTTPS exonerates Litch's stack, a large
  HTTP≫HTTPS gap indicts it. If discard-mode is fast but real
  downloads are not, the next suspect is segmented HDD writes
  (`file-allocation=none`, `disk-cache=16M`), which discard mode
  deliberately bypasses.
- Results are logged (`speedtest: done ...`) for remote diagnosis.

## 8. Testing & verification discipline

- Host tests (`make -C tests/host run`) must pass before every build
  commit. New platform-independent logic ships with host tests.
- A PS4 build is not "verified" until `pkg_validate` passes **and**
  the extracted `eboot.bin` hash equals the stage copy.
- Console behaviour (input, IME, downloads, resume) can only be
  verified on the console. Use the maintainer's FTP access to pull
  `/data/Litch/logs/app.log` + `aria2.log` and the downloads dir
  listing after each console run; quote log lines as evidence.
- Spike findings that change architecture go into
  `docs/spike-checklist.md` **before** the code that depends on them.

## 9. Git & change discipline

- Commit directly on `master` in small, single-purpose commits:
  `Phase N: imperative summary` (e.g. `Phase 3: add http_fetcher`),
  fixes `Phase N fixes: …`; post-1.0 work uses a short topic prefix
  (`UI:`, `Release 1.0.1:`, `Telegram:`, …) as in the existing history.
- Never commit: real `config.json`, build outputs (`build/` is
  ignored), dependency caches (`~/litch-build` is outside the repo),
  downloaded test files, or local tool scripts under `build/`.
- `.gitattributes` keeps Makefile/shell/cmake/patch files LF — do not
  exempt new file types that are consumed by tools on Linux.
- Update `LITCH_PLAN.md` checkboxes and `README.md` status in the same
  commit that completes the corresponding work.
- Every release updates `CHANGELOG.md` (new version section) and
  `VERSION`/`param.sjson`. Pushing a `v*` tag triggers
  `.github/workflows/build-release.yml`, which builds/verifies the `.pkg`
  and publishes the GitHub Release with that version's `CHANGELOG.md`
  section as the body.

## 10. Debugging playbook

- **CE-30008-1 (ENOEXEC)**: packaging problem — check the staged
  `eboot.bin` magic is SELF (`4f 15 3d 1d`), not ELF.
- **CE-34878-0**: application crash — read the last `app.log` lines;
  the final logged step is where it died (IME init and curl cleanup
  were both found this way). If the log ends with a clean
  `shutdown complete`, the crash is in the runtime teardown (detached
  curl-cleanup threads): main exits with `_exit(0)` on PS4 after the
  shutdown is logged, which skips that teardown.
- **DNS/EAI_SYSTEM everywhere**: NetInit order or the resolver shim;
  check `diag:` member lines if present, then `sceNetGetDnsInfo` values.
- **TLS handshake hostname mismatch from aria2**: check
  `AI_NUMERICHOST` handling — SNI is skipped when the host is
  misdetected as numeric.
- **Downloads restart from 0 after a kill**: expected unless the job
  was paused (control flush) or cleanly shut down first — see §7.4.
- When in doubt, add targeted logging behind the existing logger,
  redeploy, and read the log — do not guess twice.
