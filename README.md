# Litch — PS4 PKG Downloader via Telegram

> Full development plan: [LITCH_PLAN.md](LITCH_PLAN.md) · Working agreements: [AGENTS.md](AGENTS.md)

A full PS4 application (fpkg/eboot.bin, **not a payload**) that receives
download links from Telegram, resolves hosting links into direct links,
downloads `.pkg` files to the internal hard drive with aria2 (segmented +
resume), verifies them, and installs them — all on the same console.

Configuration principle: **no hardcoded credentials.** Every user brings
their own Telegram bot; settings are entered on the PS4 via IME or from a
phone browser through the LAN web configuration page (QR code on the
Settings screen). The app only runs while open for downloading; the bot is
not meant to run 24/7.

**Target:** firmware **11.00** + the latest GoldHEN (GoldHEN now supports
up to 14.02; Litch testing is pinned to 11.00). **No cloud mirror/upload** —
files are only stored on the internal HDD and installed locally.

**Current release:** v1.0.1 (`release/Litch-v1.0.1.pkg` + `.sha256`),
title-ID `LTCH00001` / content-ID `IV0000-LTCH00001_00-LITCH00000000000`
(`toolchain/env.mk` is canonical, mirrored in `resources/sce_sys/param.sjson`).

## Phase status

**Phase 0 — hello-world (complete & verified on console):** stock OpenOrbis
on WSL2 builds the fpkg; verified installed and launched on 11 Dec 2026.
Prerequisites: `OO_PS4_TOOLCHAIN` exported (or the `~/Code/ps4-toolchain`
fallback when present), `clang`, `ld.lld`. The `pkg_build` step uses the
toolchain's `PkgTool.Core.dll` via Windows dotnet (`DOTNET_ROLL_FORWARD=LatestMajor`,
`auto` mode in `toolchain/env.mk`) because the Linux `PkgTool.Core` fails on
Ubuntu 24.04 ("No usable version of libssl"); pure-Linux hosts can use
`PKGTOOL_MODE=linux`.

```bash
# from WSL2, repo root
bash scripts/build-aria2.sh all   # one-time deps: OpenSSL/zlib/expat/curl/libaria2
make check-toolchain
make clean && make                # -> build/Litch.pkg
make -C tests/host run            # host unit tests (245 checks)
```

**Spike S1 (Phase 1) — libaria2 proven to build and run:** OpenSSL/zlib/expat
+ `libaria2.a` build into `~/litch-build/` (stock OpenOrbis; toolchain
decision in `docs/spike-checklist.md`). Console spike test: >100 MB download
at `split=8` ±27 MB/s with matching SHA-256, pause/resume and resume across
force-close proven. Aria2 session restore (`save-session`/`input-file`) was
rejected as unreliable; `job_db` is the authoritative resume state.

**Phase 2 — application skeleton:** root `make` builds `build/Litch.pkg`
(title-ID `LTCH00001`): three UI tabs (Queue/Settings/Log) with FreeType
text, masked `config.json` in Settings (default created automatically at
`/data/Litch/config.json`), `jobs.json` v1, redacted log at
`/data/Litch/logs/app.log`, aria2 engine on its own thread (clean shutdown
via Options).

**Phase 3 — first manual download:** Settings tab → Debug URL (IME; or
`"debug": {"debug_url": "..."}` in `config.json`). Queue tab → **Triangle**
opens the job action menu; the resolver inspects the link (HEAD/Range),
aria2 downloads to `/data/Litch/downloads`, progress shows in Queue. On
completion the `.pkg` magic is verified before status `complete`.

**Phase 4 — queue, persistence & re-resolve:** unfinished jobs in
`jobs.json` are restored on startup (re-resolved from their origin URLs
and resumed via `.aria2` control files), completed jobs are recognised
on disk and never re-downloaded, expired links are re-resolved up to 3
attempts, and a free-space check runs before each add. Queue rows show
final status with a brief reason on failure. The app leaves the sandbox
once at startup through GoldHEN syscall 500 so raw `statfs` works for free
space, and restores its credentials at shutdown.

**Phase 5 — Telegram:** set your own bot token in `config.json`
(`telegram.bot_token`, from BotFather) via the Settings tab or the web
config page, and restart the app if needed. The poller shows a 6-digit
pairing code in Settings (valid 5 minutes): send `/pair <code>` from your
chat to bind it as the only allowed chat. Then send download links
(multiple per message OK), `/status`, `/pause|/resume|/cancel [number]`,
or use the buttons on the job cards; progress edits and a final
notification arrive in the same chat. Unknown chats are ignored once
paired. Restarting mid-polling does not duplicate commands (persistent
offset in `telegram_offset.txt`).

**Phase 6 — host resolvers (direct-link-first):** a dedicated MediaFire
resolver (file pages including scrambled links, `url::password` protected
files, and recursive folders, verified live) plus the generic direct
resolver for everything that already serves the file — GitHub releases,
signed `fetchio.cc` links, and direct links copied from a browser after
any host's own verification step. Pixeldrain/Vikingfile/Mocha handlers
were removed (captcha-gated or never live-verified; code stays in git
history): send those hosts' direct links instead of their page links.
MediaFire folder links expand to one job per file, each re-resolvable on
its own if its CDN link expires.

**Phase 7 — install after download:** a verified `.pkg` (magic + header
content-id/title-id parsing) is installed automatically when `auto_install`
is on (the default), or on demand from the Triangle menu's Install item.
Installation runs on its own worker thread. On firmware 11.00 + GoldHEN,
`sceAppInstUtilAppInstallPkg` is refused (`0x80020012`); Litch retries
from a `/data/pkg/` copy and then installs via a **BGFT storage task**
(proven live on console), which is the automatic-install path. If every
path fails, the `/data/pkg/` copy remains and the UI / Telegram give
Package Installer instructions. `delete_pkg_after_install` removes the
file after a successful install; startup detects manual installs.

**Phase 8 — Settings UX / web configuration:** the Settings tab is a
selectable form (bot token via IME with format validation, bot-connection
test, split/concurrency, auto-install toggles, Delete pkg after install,
Debug URL), and the app also serves a small web form on the LAN — scan the
QR code shown in Settings with your phone to configure everything from the
browser. The web address carries a per-launch config token that only ever
appears on the TV screen; edits apply immediately (Telegram reconnects if
the token changed). USB config import was dropped in favour of the web
form.

**Phase 9 — folders & multipart:** MediaFire folder links expand into
one job per file inside a shared subfolder (`downloads/<folder>/...`),
with sanitized collision-free names, multipart parts (`.001`, `.partN`)
kept grouped in order, and a folder summary (count + total size) sent to
Telegram when the download starts. Joining multipart archives into a
single file is not implemented yet.

**Phase 10 — release:** `scripts/package.sh` does a clean build, verifies
the package (`pkg_validate` + extracted `eboot.bin` hash equals the stage
copy), and writes `release/Litch-v1.0.1.pkg` with its SHA-256 checksum.
Pushing a `v*` tag triggers the GitHub Actions workflow
`.github/workflows/build-release.yml` (manual dispatch builds an artifact
without publishing): it builds the PS4 dependencies and app, runs the host
tests, verifies the `.pkg`, publishes a GitHub Release with the `.pkg` and
`.sha256` assets, and uses the matching version section from
[CHANGELOG.md](CHANGELOG.md) as the release body.
The user guide is in `docs/user-guide.md`; QA results against the plan §15
matrix are recorded in `docs/qa-matrix.md`. Project code is MIT-licensed
(`LICENSE`); bundled aria2 remains under GPLv2 with sources available from
this repository's pinned build scripts.

**Post-1.0 (v1.0.1) — UI overhaul & queue actions:** Queue is now an icon
grid plus a detail overview with extracted PKG icons (from `appmeta`,
installed `app.pkg`, `/data/pkg`, or the downloaded file); the Triangle
action menu is status-aware (Pause/Resume, Install/Reinstall, Retry, Move
file…, Delete, Add from Debug URL); Move file relocates a settled job's
file and persists `moved_path`; per-job event logs appear in the detail
panel; IME uses UTF-16 buffers and waits for abort completion; the modal
action menu freezes the scene via a frame snapshot for smooth navigation.
Telegram progress cards use an English template with a system block
(disk, aggregate speed, uptime, total).

## Project structure

```
litch/
├── README.md                  <- this file: project map
├── CHANGELOG.md               <- release notes per version (used as GitHub Release body)
├── LITCH_PLAN.md              <- full plan: goals, architecture, phases & checklists
├── AGENTS.md                  <- working agreements, build rules, platform lessons
├── LICENSE                    <- MIT (project code; aria2 is GPLv2)
├── .github/workflows/
│   └── build-release.yml      <- CI: build .pkg on tag/dispatch, publish release on tags
├── Makefile                   <- build entry point (stock OpenOrbis)
├── config/
│   └── config.example.json    <- example user config (no real values)
├── docs/
│   ├── references.md          <- research reference list (MLTB, OrbisWeb, ...)
│   ├── spike-checklist.md     <- verification of risky mechanisms before full features
│   ├── qa-matrix.md           <- QA results against plan §15
│   ├── user-guide.md          <- end-user guide
│   ├── ui-mockup.html         <- approved UI mockup (Queue grid + detail)
│   └── Litch.png              <- master artwork (source for icon0/pic0)
├── release/
│   ├── Litch-v1.0.1.pkg
│   └── Litch-v1.0.1.pkg.sha256
├── toolchain/
│   ├── env.mk                 <- toolchain variables + title/content/version
│   ├── ps4-cross.cmake        <- cross-build helpers for deps
│   ├── overlay/sys/event.h    <- PS4-compatible kqueue header overlay
│   └── patches/
│       ├── aria2/             <- PS4 patches for aria2 1.37.0
│       └── openssl/           <- POSIX strerror_r patch
├── scripts/
│   ├── fetch-deps.sh          <- checksum-verified dependency downloads
│   ├── build-aria2.sh         <- build static deps + libaria2 + libcurl for PS4
│   ├── package.sh             <- clean build + validation + release artifact
│   ├── gen-artwork.py         <- generate icon0/pic0 from docs/Litch.png
│   └── gen-placeholder-art.py <- superseded placeholder art generator
├── resources/
│   ├── sce_sys/               <- param.sjson, icon0.png, pic0.png
│   └── fonts/                 <- Gontserrat-Regular.ttf (+ OFL.txt)
├── source/
│   ├── main.cpp               <- app lifecycle, UI loop, clean shutdown order
│   ├── app/
│   │   ├── logger.*           <- file log + secret redaction
│   │   ├── settings.*         <- load/save config, masking, token validation
│   │   ├── job_db.*           <- persistent jobs (origin URL, gid, status, attempts)
│   │   └── web_config_server.*<- LAN HTML config form + per-launch token
│   ├── telegram/
│   │   ├── telegram_client.*  <- REST via libcurl: getMe, getUpdates, send/editMessage, callback
│   │   ├── telegram_parse.cpp <- pure JSON update parsing (host-tested)
│   │   ├── telegram_poller.*  <- long-polling thread, persistent offset, chat-id pairing
│   │   └── commands.*         <- /add, /start, /pair, /help, /status, pause/resume/cancel, formatting
│   ├── resolver/
│   │   ├── resolver.h/.cpp    <- result contract + per-domain dispatch
│   │   ├── mediafire.*        <- page scrape + folder API 1.5 + password form
│   │   ├── mediafire_parse.*  <- pure HTML/API parsers (host-tested)
│   │   └── direct_link.cpp    <- generic direct-link preflight
│   ├── download/
│   │   ├── aria2_engine.*     <- libaria2 wrapper: session, RUN_ONCE thread, command queue
│   │   ├── download_manager.* <- queue policy, resolve worker, re-resolve, install worker, move file
│   │   ├── http_fetcher.*     <- shared libcurl HTTP client: cookies, redirect, POST, HEAD/range
│   │   └── multipart.*        <- multipart filename detection/sort key (host-tested)
│   ├── installer/
│   │   ├── pkg_verify.*       <- PKG magic header, content-id & title-id parsing
│   │   └── pkg_installer.*    <- AppInstallPkg, /data/pkg fallback, BGFT storage install
│   ├── storage/
│   │   └── paths.*            <- /data/Litch paths
│   ├── ui/
│   │   ├── ui_main.*          <- main screen: Queue / Settings / Log tabs
│   │   ├── job_menu.*         <- status -> action menu mapping (host-tested)
│   │   └── renderer.*         <- VideoOut + FreeType renderer, frame snapshot, glyph cache
│   ├── platform/
│   │   ├── pad.*              <- scePad input + 5 ms sampling thread
│   │   ├── ime.*              <- sceImeDialog wrapper (UTF-16 buffers)
│   │   ├── net_compat.*       <- getaddrinfo DNS shim + getentropy
│   │   ├── sandbox.*          <- GoldHEN syscall 500 leave/restore sandbox
│   │   ├── qr_code.*          <- QR encoder for the web config URL
│   │   ├── util_fs.*          <- file size/exists, raw statfs free space, atomic write, sanitize
│   │   └── ps4_syscall.h      <- raw syscall helpers
│   └── third_party/cJSON      <- vendored 1.7.18 (see third_party/README.md)
└── tests/
    ├── host/                  <- PC unit tests (245 checks) + MediaFire fixtures
    └── spike/aria2test/       <- Spike S1 PS4 download/resume harness (reference, not shipped)
```

## Data & thread flow

```
Telegram ──long poll──► telegram_poller ──► download_manager ──► resolver worker (http_fetcher)
                                                                    │ Direct / Folder / Error
Phone ──QR + LAN form──► web_config_server ──pending settings──► UI thread
                                                                    │
UI thread (pad + renderer) ◄── snapshot 0.5 s ── aria2_engine (RUN_ONCE thread + command queue)
                                                                    │ writes file
                                                                    ▼
                                              downloads/*.pkg ──► pkg_verify ──► install worker
                                                                                     │
                                                   AppInstallPkg → /data/pkg retry → BGFT
                                                                                     │
Telegram ◄── periodic editMessage (8s max) ◄── download_manager (job_db) ◄──────────┘
```

Worker threads never block the UI:
- **Pad input thread** — samples the DualShock every 5 ms and latches edges.
- **Resolve worker thread** — blocking HTTP for resolvers; results become jobs.
- **aria2 engine thread** — the only thread that calls libaria2 (`RUN_ONCE`
  loop, command queue, snapshots every 0.5 s, periodic 60 s control-file
  flush cycle).
- **Install worker thread** — single thread for AppInstallPkg / BGFT, which
  can block for minutes.
- **Telegram poller thread** — long-polling + progress edits.
- **Web config server thread** — accepts LAN connections; settings edits are
  handed to the UI thread through a pending slot.

## Runtime data layout (on console)

```
/data/Litch/                   <- app data (unsandboxed, /data/Wisp OrbisWeb pattern)
├── config.json                  <- bot token, user settings (never share)
├── jobs.json                    <- persistent jobs: origin url, gid, status, attempts,
│                                   subdir, content_id, title_id, moved_path
├── cacert.pem                   <- copy of the bundled CA bundle (made before sandbox escape)
├── telegram_offset.txt          <- last getUpdates offset
├── downloads/                   <- downloaded .pkg files (+ .aria2 control files)
│   └── <folder>/...             <- shared subfolder for folder jobs
├── aria2/                       <- runtime dir created at startup
└── logs/
    ├── app.log                  <- redacted app log
    └── aria2.log                <- aria2 engine log
```

The package ships assets under `/app0/assets/` (`cacert.pem`,
`fonts/Gontserrat-Regular.ttf`) because the `create-gp4` rootdir skeleton
has no new `data/` folder; the CA bundle is copied into `/data/Litch/`
before the sandbox is left.

## Decisions (closed via spikes)

1. **Toolchain:** stock OpenOrbis on WSL2 (clang/lld 18) + self-built static
   deps sysroot in `~/litch-build/sysroot`. ps4-kit rejected (not standalone).
2. **UI render backend:** OpenOrbis-sample VideoOut rasterizer + system
   FreeType. Dear ImGui was not used.
3. **Automatic install path:** `sceAppInstUtilAppInstallPkg` is refused on
   the target firmware (`0x80020012`); **BGFT storage task** is the working
   automatic path, with the `/data/pkg` copy + Package Installer
   instructions as the final fallback.
4. **Resolvers:** direct-link-first; MediaFire + generic direct only.
5. **License:** project MIT; aria2 GPLv2 obligations fulfilled through the
   pinned tarball and build scripts in this repository.

See `docs/spike-checklist.md`.
