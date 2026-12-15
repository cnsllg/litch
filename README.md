# Litch — PS4 PKG Downloader via Telegram

> Full development plan: [LITCH_PLAN.md](LITCH_PLAN.md)

A full PS4 application (fpkg/eboot.bin, **not a payload**) that receives
download links from Telegram, resolves hosting links into direct links,
downloads `.pkg` files to the internal hard drive with aria2 (segmented +
resume), and installs them — all on the same console.

Configuration principle: **no hardcoded credentials.** Every user brings
their own Telegram bot and hosting API keys, entered via the app's
Settings screen or imported from `config.json`. The app only runs while
open for downloading; the bot is not meant to run 24/7.

**Target:** firmware **11.00** + the latest GoldHEN (GoldHEN now supports
up to 14.02; Litch testing is pinned to 11.00). **No cloud mirror/upload** —
files are only stored on the internal HDD and installed locally.

## Phase 0 status — hello-world (complete & verified on console)

Phase 0 is complete end-to-end (build + install + launch verified on the
target console, Dec 11 2026): `.gitignore` + git, placeholder title-ID
`PKGD00001` / content-ID `IV0000-PKGD00001_00-LITCH00000000000`
(superseded Dec 2026 by the owner-chosen `LTCH00001` /
`IV0000-LTCH00001_00-LITCH00000000000`)
(`toolchain/env.mk` as the canonical source, mirrored in
`resources/sce_sys/param.sjson`), placeholder art, and a hello-world fpkg
proven to build with `make`. Phase 0 toolchain = **stock OpenOrbis** on
WSL2; the final ps4-kit vs OpenOrbis decision (D2/D3) was made in Spike S1.

**Build (from WSL2, this repo):**

```bash
make check-toolchain   # verify OO_PS4_TOOLCHAIN/clang/ld.lld
make clean && make     # result: build/Litch.pkg
```

Prerequisites: `OO_PS4_TOOLCHAIN` exported (or the `~/Code/ps4-toolchain`
fallback when present), `clang`, `ld.lld`. The `pkg_build` step uses the
toolchain's `PkgTool.Core.dll` via Windows dotnet
(`DOTNET_ROLL_FORWARD=LatestMajor`, `auto` mode in `toolchain/env.mk`)
because the Linux `PkgTool.Core` fails on Ubuntu 24.04 ("No usable version
of libssl"); pure-Linux hosts can use `PKGTOOL_MODE=linux`.

**Install on console (verified Dec 11 2026):** copy `build/Litch.pkg` to
USB or send it via GoldHEN's PKG Sender → install from Package Installer →
open **Litch** from the home screen. It shows a dark screen, title bar,
and a horizontally moving green bar; `Options` exits, the PS button
force-closes.

**Spike S1 (Phase 1) — libaria2 proven to build:** `bash
scripts/build-aria2.sh all` builds OpenSSL/zlib/expat + `libaria2.a`
into `~/litch-build/` (stock OpenOrbis; toolchain decision in
`docs/spike-checklist.md`), then `make` in `tests/spike/aria2test/`
produces `build/Litch-aria2-spike.pkg` for the console download/resume
test (full steps in `docs/spike-checklist.md` §S1).

**Phase 2 — application skeleton:** root `make` builds the main app
(`build/Litch.pkg`, title-ID `LTCH00001`): three UI tabs (Queue/Settings/
Log) with FreeType text, masked `config.json` in Settings (default created
automatically at `/data/Litch/config.json` — editable via FTP), `jobs.json`
v1, redacted log at `/data/Litch/logs/app.log`, aria2 engine on its own
thread (clean shutdown via Options). Host unit tests: `make -C tests/host
run`. Navigation: **L1/R1** switch tabs, **Options** exits.

**Phase 3 — first manual download:** Settings tab → **Cross** opens the
keyboard for the Debug URL (pre-filled with a hardcoded test URL; or set
`"debug": {"debug_url": "..."}` in `config.json` via FTP). Queue tab →
**Triangle** adds it as a job: the resolver inspects the link
(HEAD/Range), aria2 downloads to `/data/Litch/downloads`, progress shows
in Queue, **Cross** = pause/resume the selected job, **Square** = cancel.
On completion the `.pkg` magic is verified before status `complete`.

**Phase 4 — queue, persistence & re-resolve:** unfinished jobs in
`jobs.json` are restored on startup (re-resolved from their origin URLs
and resumed via `.aria2` control files), completed jobs are recognised
on disk and never re-downloaded, expired links are re-resolved up to 3
attempts, and a free-space check runs before each add. Queue rows show
final status with a brief reason on failure.

**Phase 5 — Telegram:** set your own bot token in `config.json`
(`telegram.bot_token`, from BotFather) and restart the app. The poller
shows a 6-digit pairing code in Settings (valid 5 minutes): send
`/pair <code>` from your chat to bind it as the only allowed chat. Then
send download links (multiple per message OK), `/status`,
`/pause|/resume|/cancel [number]`, or use the buttons on the job cards;
progress edits and a final notification arrive in the same chat. Unknown
chats are ignored once paired. Restarting mid-polling does not duplicate
commands (persistent offset in `telegram_offset.txt`).

**Phase 6 — host resolvers (direct-link-first):** a dedicated MediaFire
resolver (file pages including scrambled links, `url::password` protected
files, and recursive folders; verified live) plus the generic direct
resolver for everything that already serves the file — GitHub releases,
signed `fetchio.cc` links, and direct links copied from a browser after
any host's own verification step. Pixeldrain/Vikingfile/Mocha handlers
were removed again (captcha-gated or never live-verified; code stays in
git history): send those hosts' direct links instead of their page links.
MediaFire folder links expand to one job per file, each re-resolvable on
its own if its CDN link expires.

**Phase 7 — install after download:** a verified `.pkg` (magic + header
content-id parsing) is installed automatically when `auto_install` is on
(the default), or on demand by selecting a completed job in Queue and
pressing Cross. Installation runs on its own worker thread; if the system
install call is refused, the file is copied to `/data/pkg/` and the UI /
Telegram tell you to finish from GoldHEN Package Installer. The
`delete_pkg_after_install` option removes the file after a successful
install. (Spike S2 console verdict pending first run.)

**Phase 8 — Settings UX / web configuration:** the Settings tab is now a
selectable form (bot token via IME with format validation, bot-connection
test, split/concurrency, auto-install toggles, Debug URL), and the app
also serves a small web form on your LAN — scan the QR code shown in
Settings with your phone to configure everything from the browser
(including the bot token, with the same validation). The web address
carries a per-launch config token that only ever appears on the TV
screen; edits apply immediately (Telegram reconnects if the token
changed).

**Phase 9 — folders & multipart:** MediaFire folder links expand into
one job per file inside a shared subfolder (`downloads/<folder>/...`),
with sanitized collision-free names, multipart parts (`.001`, `.partN`)
kept grouped in order, and a folder summary (count + total size) sent to
Telegram when the download starts. Joining multipart archives into a
single file is not implemented yet.

**Phase 10 — release:** `scripts/package.sh` does a clean build,
verifies the package (`pkg_validate` + extracted `eboot.bin` hash equals
the stage copy), and writes `release/Litch-v1.0.1.pkg` with its SHA-256
checksum. The user guide is in `docs/user-guide.md`; QA results against
the plan §15 matrix are recorded in `docs/qa-matrix.md`. Project code is
MIT-licensed (`LICENSE`); bundled aria2 remains under GPLv2 with sources
available from this repository's pinned build scripts.

## Project structure

```
litch/
├── README.md                  <- this file: project map
├── LITCH_PLAN.md              <- full plan: goals, architecture, phases & checklists
├── Makefile                   <- build entry point (stock OpenOrbis)
├── config/
│   └── config.example.json    <- example user config (no real values)
├── docs/
│   ├── references.md          <- research reference list (MLTB, OrbisWeb, ...)
│   └── spike-checklist.md     <- verification of risky mechanisms before full features
├── toolchain/
│   ├── env.mk                 <- toolchain variables (ps4-kit/OpenOrbis adaptation)
│   └── patches/aria2/         <- PS4 patches for aria2 1.37.0 (from OrbisWeb's build-aria2.sh)
├── scripts/
│   ├── fetch-deps.ps1/.sh     <- checksum-verified dependency downloads (aria2, cJSON, ImGui)
│   ├── build-aria2.sh         <- build static libaria2 for PS4 (OrbisWeb adaptation)
│   └── package.ps1/.sh        <- wrap eboot.bin into an fpkg + fake-sign
├── resources/
│   ├── sce_sys/               <- param.sjson, icon0.png, pic0.png (placeholder title-id)
│   └── data/cacert.pem        <- Mozilla CA bundle for TLS (accessed via /app0)
├── source/
│   ├── main.cpp               <- app lifecycle, main loop, clean shutdown order
│   ├── app/
│   │   ├── application.*      <- thread orchestration & global context
│   │   ├── settings.*         <- load/save user config, token masking in UI/log
│   │   ├── job_db.*           <- persistent jobs: origin URL -> aria2 gid, status, retry
│   │   └── logger.*           <- file log + overlay; must redact tokens/keys
│   ├── telegram/
│   │   ├── telegram_client.*  <- REST via libcurl: getMe, getUpdates, send/editMessage, callback
│   │   ├── telegram_poller.*  <- long-polling thread, persistent offset, chat-id pairing
│   │   └── commands.*         <- /add, /start, /pair, pause/resume/cancel buttons
│   ├── resolver/
│   │   ├── resolver.h         <- result contract: Direct | Folder | NeedsBrowser | Error
│   │   ├── resolver_registry.*<- per-domain dispatch (MLTB pattern)
│   │   ├── mediafire.*        <- download-button scrape + folder API 1.5 + password form
│   │   ├── pixeldrain.*       <- official API (user key) + CDN redirect fallback
│   │   ├── vikingfile.*       <- embedded-link pattern check; default NeedsBrowser (Turnstile)
│   │   └── direct_link.*      <- direct .pkg URLs / direct links pasted from a browser
│   ├── download/
│   │   ├── aria2_engine.*     <- libaria2 wrapper: session, RUN_ONCE thread, command queue
│   │   ├── download_manager.* <- queueing, concurrency, retry & re-resolve expired links
│   │   └── http_fetcher.*     <- shared libcurl HTTP client: cookies, redirect, POST form, HEAD/range
│   ├── installer/
│   │   ├── pkg_verify.*       <- PKG magic header, content-id & size from the pkg header
│   │   └── pkg_installer.*    <- sceAppInstUtilAppInstallPkg; fallback copy to /data/pkg
│   ├── storage/
│   │   └── paths.*            <- /data/<app> paths (config, jobs, downloads, aria2 session)
│   ├── ui/
│   │   ├── ui_main.*          <- main screen: Queue / Settings / Log tabs
│   │   ├── ui_queue.*         <- job list + progress bar, speed, ETA (engine snapshot)
│   │   ├── ui_settings.*      <- token/key form, connection test, USB config import
│   │   └── renderer.*         <- drawing backend (Spike-S1 decision: OpenOrbis sample path)
│   └── platform/
│       ├── pad.*              <- scePad wrapper (+USB keyboard when available)
│       ├── ime.*              <- sceImeDialog wrapper for long text input
│       └── util_fs.*          <- mkdir, statvfs (free space), atomic write (tmp+rename)
└── tests/
    └── host/                  <- PC-side unit tests: resolver parsing, job_db, config schema
```

## Data & thread flow

```
User ──Telegram──► telegram_poller ──command──► resolver (http_fetcher)
                                                       │ Direct/Folder/NeedsBrowser
                                                       ▼
UI thread ◄──snapshot 0.5s── aria2_engine (RUN_ONCE thread + command queue)
                                                       │ writes file
                                                       ▼
                              downloads/*.pkg ──► pkg_verify ──► pkg_installer
                                                       │
Telegram ◄── periodic editMessage (5–10s) ◄── download_manager (job_db)
```

Three worker threads that never block each other: the **Telegram
poller**, the **resolver** (blocking HTTP), and the **aria2 engine**. The
UI only reads snapshots and sends commands through the queue — the same
pattern as OrbisWeb's download manager (`app/src/ui/dm/dm.cpp`).

## Runtime data layout (on console)

```
/data/Litch/                   <- app data (unsandboxed, /data/Wisp OrbisWeb pattern)
├── config.json                  <- bot token, api key, user settings (never share)
├── jobs.json                    <- persistent jobs: origin url, gid, status, attempts
├── downloads/                   <- downloaded .pkg files (+ .aria2 control files)
├── aria2/
│   ├── session.txt              <- aria2 save-session (20s interval)
│   └── dht.dat                  <- (optional, only if torrent is enabled later)
└── logs/                        <- aria2.log, app.log (tokens always redacted)
```

## Open decisions (closed via spikes)

1. Toolchain: adopt **ps4-kit** (OrbisWeb style) vs adapt to **stock OpenOrbis**.
2. UI render backend: ps4-kit presenter vs the OpenOrbis sample path.
3. Automatic install path: `sceAppInstUtilAppInstallPkg` vs the `/data/pkg` fallback.

See `docs/spike-checklist.md`. License note: aria2 = GPLv2 (a distributed
fpkg is pulled along), resolver logic rewritten from the MLTB pattern (MIT).
