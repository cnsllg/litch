# Litch — Project Plan

**Project name:** Litch\
**Type:** Full PS4 application (fpkg / `eboot.bin`, **not a payload**, not a background program)\
**Core function:** Receives download links from Telegram, resolves hosting links into direct links, downloads `.pkg` files to the internal hard disk with aria2 (multi-connection + resume), then installs them to be played on the same console. **There is no upload/mirror-to-cloud stage of any kind** (Google Drive, rclone, Telegram cloud, etc.) — unlike MLTB, which is indeed mirror-oriented, Litch stops at local storage + install.\
**Document status:** v1.0 planning baseline (11 December 2026) with a post-implementation
addendum for release v1.0.1 (December 2026). Sections below remain the planning record;
where they differ from the shipped code, the "Final (v1.0.1)" notes and phase status
blocks override them:\
- Resolver policy is **direct-link-first**: MediaFire (file/folder/password) +
  generic direct resolver only. Pixeldrain/Vikingfile/Mocha handlers were removed.\
- Configuration is entered via Settings (IME) or the LAN web configuration page
  (QR code + per-launch token); USB config import was dropped.\
- Resume uses `job_db` + `.aria2` control files (no aria2 `save-session`/`input-file`).\
- Automatic install uses a BGFT storage task after `AppInstallPkg` is refused
  (`0x80020012`), directly on the downloaded file (no `/data/pkg` copy);\ manual fallback via Move file... + Package Installer.\
- UI text is English (repository language policy in `AGENTS.md`).\
- Package identity: `LTCH00001` / `IV0000-LTCH00001_00-LITCH00000000000`, version `1.01`
  (`toolchain/env.mk` is canonical; release artifacts under `release/`).\
**Target firmware:** **11.00** (locked in) with the latest GoldHEN — testing and
API behavior (especially `sceAppInstUtil`) are pinned to 11.00.\
**Predecessor context:** research on MLTB (Anas), OrbisWeb, direct-stream-ps5, Remote PKG Installer — see [§17 Complete references](#17-complete-references)

---

## Table of contents

1. [Executive summary](#1-executive-summary)
2. [Goals & non-goals](#2-goals--non-goals)
3. [Scope](#3-scope)
4. [Constraints, assumptions & platform limitations](#4-constraints-assumptions--platform-limitations)
5. [System architecture](#5-system-architecture)
6. [Configuration & security design](#6-configuration--security-design)
7. [Link resolver design](#7-link-resolver-design)
8. [Telegram bot design](#8-telegram-bot-design)
9. [Download engine design (aria2)](#9-download-engine-design-aria2)
10. [PKG installer design](#10-pkg-installer-design)
11. [UI/UX design](#11-uiux-design)
12. [Storage & runtime layout](#12-storage--runtime-layout)
13. [Full dependencies](#13-full-dependencies)
14. [Roadmap step-by-step (phases, tasks, checklist, exit criteria)](#14-roadmap-step-by-step-phases-tasks-checklist-exit-criteria)
15. [Testing & QA strategy](#15-testing--qa-strategy)
16. [Risks & mitigation](#16-risks--mitigation)
17. [Complete references](#17-complete-references)
18. [Open decisions](#18-open-decisions)
19. [Definition of Done](#19-definition-of-done)
20. [Appendix](#20-appendix)

---

## 1. Executive summary

Litch is a PS4 homebrew application that runs as a **full application**
on GoldHEN-exploited firmware. The user opens Litch, then sends a link
from Telegram (e.g. a MediaFire link or any direct `.pkg` link) to their own
Telegram bot. Litch resolves that link into a direct link, downloads
the `.pkg` file to the internal hard disk using **aria2** (converted into
a static `libaria2` library, imitating how OrbisWeb does it), displays
progress, and installs the pkg once it is complete.

Key architectural decisions already locked in by the project owner:

- ✅ Full PS4 application, not a payload / not a background daemon.
- ✅ The bot does **not** have to stay alive 24/7; the application is only opened when the user wants to download.
- ✅ **No hardcoded token/key.** Every user brings their own Telegram bot; the
  token is entered via the application's Settings (IME) or from a phone through
  the LAN web configuration page (QR code shown on the Settings screen), then
  stored in `/data/Litch/config.json` (USB import was dropped in Phase 8).
- ✅ No intermediary server (relay/VPS). The Telegram bot is accessed directly by the
  application from the PS4 via HTTPS long-polling.
- ✅ The download engine uses **the real aria2 ported to PS4** (not a
  hand-written engine), like OrbisWeb's download manager.

---

## 2. Goals & non-goals

### 2.1 Goals (main objectives)

- [ ] The user can send any hosting link from Telegram and the `.pkg` file
      is downloaded to the PS4's internal HDD with no manual intermediary PC needed.
- [ ] Download progress is clearly visible on the PS4 screen (percentage, speed, ETA,
      size), aria2 download-manager style, and is monitored from Telegram.
- [ ] Downloads can be **paused/resumed**, including after the application is force-closed
      mid-download (resume across restarts).
- [ ] Links whose direct link has expired can be re-resolved from the original URL
      and the download continued, not restarted from zero.
- [ ] Once the file is verified complete, the pkg is **automatically installed** from within
      the application (documented manual fallback if the install API is closed off).
- [ ] All credentials (bot token, API key) belong to the user themselves and are not
      distributed inside the fpkg.

### 2.2 Non-goals (intentionally outside the initial scope)

- Downloads running in the background while another game is played (impossible for a
  regular fpkg application on the PS4 — see §4).
- The Telegram bot running 24/7 or accepting links while the application is closed for longer than
  Telegram's server queue window (±24 hours).
- Mirror/leech/upload to the cloud **not done at all** — no
  upload to Google Drive, rclone cloud, Telegram cloud, or similar services
  as in MLTB. The file's only destination is this console's internal HDD,
  to be installed and played locally.
- Automatically bypassing CAPTCHA/Turnstile/Cloudflare managed challenges.
  Such host pages are not resolved; the user opens the page in a browser and
  pastes the resulting direct link (generic direct resolver).
- Downloading content the user does not own/have permission for; Litch is a generic
  download tool — responsibility for the content lies with the user.

---

## 3. Scope

### 3.1 In scope (MVP through release 1.0)

- Full fpkg application: boots from the home screen, DualShock 4 UI, Settings, log.
- Telegram client directly from the PS4: chat pairing, receive links, `/add`,
  `/status`, pause/resume/cancel, edit progress messages, completion/failure notifications.
- Host resolvers (final policy): **generic direct link** + **MediaFire**
  (file, folder, password). Pixeldrain and Vikingfile handlers were planned
  here but removed before release under the direct-link-first decision.
- aria2 engine: segmented multi-connection, persistent resume, a queue of several
  jobs, per-host connection policies (single-connection for certain hosts).
- Storage **only** on the internal HDD (`/data/Litch/` or equivalent), free-space check — no cloud destination of any kind.
- Verification of `.pkg` files (magic header) before install; prevent installing HTML/error files.
- Auto-install: a **BGFT storage task** is the working automatic path on
  FW 11.00 + GoldHEN (`AppInstallPkg` is attempted first and refused with
  `0x80020012`), registered directly on the downloaded file — no copy is
  made. Manual fallback: the user moves the file to `/data/pkg/` (rename
  via Move file...) for GoldHEN's Package Installer.
- Configuration entry via IME in Settings or the LAN web configuration page
  (QR code + per-launch token); USB config import was dropped.
- User documentation: how to create a bot (BotFather), pairing, adding hosts.

### 3.2 Initially out of scope (post-1.0 backlog)

- Torrent/magnet (aria2 supports it, but the product focuses on `.pkg` files).
- Automatic extraction/joining of multipart archives (`.001`, `.part1.rar`, …).
- Web UI / control from a phone/PC other than Telegram.
- Full USB keyboard/mouse (basic support may follow).
- Many UI languages (start with one language; text made easy to localize).

---

## 4. Constraints, assumptions & platform limitations

| # | Constraint / assumption | Design implication |
|---|---|---|
| C1 | One foreground application at a time on the PS4 | Downloads only run while Litch is open; the UI must make this status clear to the user |
| C2 | Target firmware **locked to 11.00** with the latest GoldHEN (GoldHEN now supports up to 14.02, but Litch is only tested on 11.00 so toolchain & `sceAppInstUtil` behavior stays consistent; portability to other firmware is separate work if needed) | Toolchain, SDK headers, and `sceAppInstUtil` behavior are tested on 11.00 only first |
| C3 | Fake-signed fpkg applications only run on exploited consoles | Packaging uses the homebrew fake-sign path; not the official retail path |
| C4 | PS4 networking is practically IPv4 (the kit resolver answers IPv4) | aria2 `disable-ipv6=true` like OrbisWeb; TLS requires an up-to-date CA bundle |
| C5 | The PS4 system clock must be correct for TLS to be valid | When `getMe`/fetch fails due to a cert, the error message directs the user to check the date/time |
| C6 | Many hosts' direct links are temporary / IP-bound | The job DB stores the **original URL**; resume = re-resolve then `continue=true` |
| C7 | Credentials belong to the individual user | No secrets in the repo/fpkg; the real config is in `.gitignore`; logs must be redacted |
| C8 | aria2 is GPLv2-licensed; MLTB is MIT-licensed | If the fpkg is shared publicly, the Litch source must be released under GPLv2; the resolver logic is rewritten in C++ following MLTB's patterns |
| C9 | Some anti-bot hosts change without notice | Modular per-host resolvers; one host failing does not take down the others |

---

## 5. System architecture

### 5.1 Component diagram

```
                         ┌──────────────────────────────────────────────┐
                         │                 PS4 (Litch)                │
                         │                                              │
   User's phone          │  ┌─────────────┐   command queue           │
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
                         │         │ snapshot 0.5 s                  │
                         │  ┌──────▼────────┐      ┌──────────────┐   │
                         │  │ aria2_engine  │─────►│  /data/Litch │   │
                         │  │ (libaria2,    │ file │  downloads/  │   │
                         │  │  thread       │      └──────┬───────┘   │
                         │  │  RUN_ONCE)    │             ▼            │
                         │  └───────────────┘      ┌──────────────┐   │
                         │         ▲               │ pkg_installer│   │
                         │         │               └──────────────┘   │
                         │  UI thread (pad + renderer, reads snapshot)  │
                         │  job_db (original URL <-> gid, status)          │
                         └──────────────────────────────────────────────┘
```

### 5.2 Thread model

Following the OrbisWeb download manager pattern (`app/src/ui/dm/dm.cpp`):

1. **Main/UI thread** — renders VideoOut, reads `scePad` input, reads job
   snapshots, sends commands. Never performs blocking HTTP.
2. **aria2 engine thread** — loops `aria2::run(session, RUN_ONCE)`; between
   turns it processes the command queue (Add/Pause/Resume/Remove), every ±0.5 seconds
   takes a snapshot (`getDownloadHandle`) for the UI & Telegram.
3. **Telegram poller thread** — `getUpdates` long-polling (timeout ±25 s),
   translates messages into commands; posting a command does not block polling.
4. **Resolver invocation** — run on the poller thread or a small separate
   worker (blocking HTTP fetch); its result is enqueued as an `Add` to the engine.
   Fetching a host page must **not** be done on the engine thread or the UI thread.

**Final (v1.0.1) thread model:** additionally a **pad input thread** (5 ms
sampling with latched button edges), a dedicated **resolve worker thread**, a
single **install worker thread** (the only thread that calls the installer),
and a **web config server thread** (reads snapshots, queues pending settings
for the UI thread). The UI thread owns the live `Settings` struct and all
`job_db` writes. Post-1.0.1 additions: an **updater thread** (blocking
GitHub version check + BGFT registration for self-updates, own status
under a mutex) and a **speed-test worker** (discard-mode throughput
threads, nothing written to disk). `AGENTS.md` §5 is authoritative for
the shipped model.

### 5.3 Modules (mapped to the folder structure)

| Module | Responsibility | Main dependencies |
|---|---|---|
| `source/main.cpp` | lifecycle: dirs → logger → settings → job_db → CA copy + renderer/font before sandbox escape → pad thread → `LeaveSandbox` → `NetInit` → downloads/telegram/web config → UI loop → clean stop (restore sandbox) | all modules |
| `source/app/settings.*` | load/save `config.json`, masking, token validation | `cJSON`, `storage/paths` |
| `source/app/job_db.*` | persistent jobs (original URL, gid, status, attempts, target file, subdir, content-id/title-id, moved_path) | `cJSON`, atomic writes |
| `source/app/logger.*` | file log + summary for the Log screen; secret redaction | — |
| `source/app/web_config_server.*` | LAN HTML config form, per-launch URL token, pending settings handed to the UI thread | `settings`, `platform` |
| `source/telegram/telegram_client.*` | REST: `getMe`, `getUpdates`, `sendMessage`, `editMessageText`, `answerCallbackQuery` | `http_fetcher`, `cJSON` |
| `source/telegram/telegram_parse.*` | pure JSON update parsing (host-tested) | `cJSON` |
| `source/telegram/telegram_poller.*` | long-polling, persistent offset, pairing whitelist, per-job progress cards | `telegram_client`, `settings`, `download_manager` |
| `source/telegram/commands.*` | parsing `/add`, `/start`, `/pair`, `/status`, pause/resume/cancel, button callbacks, formatting | — (pure, host-tested) |
| `source/resolver/*` | resolver contract + dispatch, MediaFire (page/folder/password) + `mediafire_parse`, generic direct-link preflight | `http_fetcher` |
| `source/download/http_fetcher.*` | shared libcurl HTTP client (GET/POST form/JSON/HEAD/range, cookie jar, redirect, size) | libcurl, OpenSSL |
| `source/download/aria2_engine.*` | `libaria2` wrapper: session, engine thread, command queue, 0.5 s snapshots, 60 s flush cycle | `libaria2` (aria2 1.37.0) |
| `source/download/download_manager.*` | queue policy, resolve worker, install worker, re-resolve on expiry, move file, job_db sync | `aria2_engine`, `job_db`, `resolver`, `installer` |
| `source/download/multipart.*` | multipart filename detection/sort key (host-tested) | — |
| `source/installer/pkg_verify.*` | `.pkg` magic/header parsing (content-id, title-id, size) | `util_fs` |
| `source/installer/pkg_installer.*` | `AppInstallPkg`, BGFT storage task on the original file (no copy), `AppExists` check | libSceAppInstUtil, libSceBgft |
| `source/storage/paths.*` | `/data/Litch/...` paths, create folders | `util_fs` |
| `source/ui/*` | `ui_main` Queue/Settings/Log screens, `job_menu` status-aware action items, renderer (VideoOut + FreeType + frame snapshot) | renderer, pad, ime |
| `source/app/updater.*`, `updater_parse.*` | update check (GitHub release manifest, semver compare), update download state, Telegram notifications | `http_fetcher`, `cJSON`, `pkg_verify` |
| `source/download/speed_test.*` | discard-mode throughput test (HTTPS/HTTP × many/single profiles), live Mbps snapshot | `http_fetcher` |
| `source/platform/*` | `pad` (5 ms sampling thread), `ime` (UTF-16), `util_fs`, `net_compat` (NetInit + DNS shim + getentropy), `sandbox` (GoldHEN syscall 500), `qr_code`, `system_info` (firmware version), `ps4_syscall.h` | PS4 SDK |

The complete folder structure is in the project's `README.md`.

---

## 6. Configuration & security design

### 6.1 Configuration sources (priority order)

1. `/data/Litch/config.json` — the user's active config.
2. LAN web configuration page (QR code on the Settings screen; the URL path
   carries a per-launch config token shown only on the TV) — the main path
   for entering long tokens from a phone.
3. Manual typing via IME on the Settings screen (on-console editing).

USB config import was dropped in Phase 8 in favour of the web form.

An example schema is available in `config/config.example.json` (no real values).

### 6.2 Configuration fields

| Field | Required | Description |
|---|---|---|
| `telegram.bot_token` | yes | From the user's own @BotFather — format `id:secret` |
| `telegram.allowed_chat_id` | pairing | `0` = not yet paired; filled automatically via `/pair` (§8) |
| `hosts.pixeldrain.api_key` | no | Legacy field kept for schema compatibility; the Pixeldrain handler was removed, so it is unused |
| `download.max_concurrent` | default 3 | Concurrent active jobs |
| `download.split` | default 8 | Connections per file (MediaFire uses the user split) |
| `download.storage_target` | `internal` | Download disk choice: `internal` (`/data/Litch/downloads`) or `/mnt/usbN` (`/mnt/usbN/Litch/downloads`). Disk picker only — no free-form path. `download.dir` is written alongside as the resolved folder (legacy configs migrate from it). |
| `download.auto_install` | yes | Install automatically after verification passes |
| `download.delete_pkg_after_install` | no | Delete the pkg file after successful install |
| `update.check_on_start` | yes | Check GitHub for a newer Litch release at startup (dialog offers the download; install stays manual via Package Installer) |
| `debug.debug_url` | default Apollo test package | Manual test link used by the Queue Triangle menu |

### 6.3 Security rules (implementation checklist)

- [x] No token/secret strings embedded in `eboot.bin` or the repo;
      the real `config.json` is in `.gitignore`.
- [x] Tokens & API keys are **never** written to logs; shown in the UI only with the last 4
      characters (`*****a1b2`, or `****` for short values).
- [x] Chats not on the whitelist are silently ignored (no reply once paired).
- [x] 6-digit pairing codes expire in ≤5 minutes and are single-use.
- [x] TLS certificate verification always ON (`check-certificate=true`,
      CA bundle copied from `/app0/assets/cacert.pem` to `/data/Litch/cacert.pem`);
      no insecure mode in release builds.
- [x] The config folder lives only in this console's own application data; user
      documentation warns: do not share `config.json`.
- [ ] (Optional follow-up) Per-domain custom cookies/User-Agents for specific
      hosts — not implemented; direct links paste as-is.

---

## 7. Link resolver design

**Final policy (v1.0.1): direct-link-first** (owner decision, Dec 2026). Only
MediaFire has a dedicated handler (proven live to yield direct links); every
other host must already serve the file and goes through the generic direct
resolver. `NeedsBrowser` remains in the planning contract below but is not part
of the shipped `ResolverResult` (shipped: `Direct`, `Folder`, `Error`); host
pages behind Turnstile/captcha are not resolved.

### 7.1 Resolver result contract (one for all hosts)

```
ResolverResult =
  Direct       { url, filename?, size?, headers[], max_connections }
  Folder       { items[] { original url, filename, relative path, size? }, headers[] }
  NeedsBrowser { host, instruction_message_for_user }   // planning only; not shipped
  Error        { string_code, message_for_user }      // e.g. wrong password, file missing
```

This contract imitates the MLTB pattern (direct string / tuple `(url, header)` / folder dict)
but is expressed as a typed variant in C++. The registry maps
domain → resolver function (MLTB's `direct_link_generator()` dispatcher pattern).

### 7.2 Per host

**A. Generic direct link** (`resolver/direct_link.*`)
- **Shipped:** preflight `HEAD` (fallback `GET Range 0-0`); accepts a URL only
  when it serves a file whose name ends in `.pkg` or whose `Content-Type` is
  `application/octet-stream`; filename from `Content-Disposition`/basename.
- Also used for direct links copied from the browser after any host's own
  verification step.
- Anything else fails with a clear "Not a .pkg file" message.

**B. Pixeldrain** (`resolver/pixeldrain.*`) — **removed before v1.0
(direct-link-first; never live-verified).** Planned design kept for history:
- File: `GET https://pixeldrain.com/api/file/<id>` with the user's API key if filled in
  (auth format verified in Spike S5; no key = anonymous).
- Folder/list: expand `/api/list/<id>` into a list of `Folder` items.
- MLTB-style fallback: follow the redirect `https://cdn.pixeldrain.eu.cc/<id>` if
  the API endpoint fails — the redirect's CDN URL is used as the direct link.
- Anonymous rate-limit note: 403/429 failures are translated into a message
  "try again later / fill in an API key" on Telegram, not a raw error.

**C. MediaFire** (`resolver/mediafire.*`) — porting MLTB's `mediafire()` pattern:
- [ ] URL already `download<N>.mediafire.com/...` → use directly.
- [ ] GET the file page (modern browser UA, cookie jar, follow redirects);
      extract `href` from `a[@aria-label="Download file"]` **or**
      `a[@id="downloadButton"]`.
- [ ] If there is `data-scrambled-url`: base64-decode → direct link.
- [ ] Protocol-relative `href` (`//...`) → GET once more (bounded recursion).
- [ ] Error/password page: password-protected files are POSTed with the field
      `downloadp` (password from the `url::password` convention from the Telegram message).
- [ ] `retry`/`continue-btn` (repair) links are followed one layer deep like MLTB.
- [ ] Folder: MediaFire API 1.5 `folder/get_info.php` + `folder/get_content.php`
      (recursive); each file is still resolved per file.
- Supporting regex reference: `ChillQuant/direct-stream-ps5/resolver.py`
  proves the same extraction pattern works with plain HTTP fetch.

**D. Vikingfile** (`resolver/vikingfile.*`) — **removed before v1.0
(direct-link-first; Turnstile-gated, verified live for Mocha as 403
"Verification required").** Planned design kept for history:
- Vikingfile's official documentation only provides an upload/metadata API; there is
  **no download endpoint**; direct links are issued after Turnstile in the browser.
- [ ] Best-effort: if the page already contains `"link":"https://..."` or a
      `download-link` button containing a real URL, extract and use it.
- [ ] Default: return `NeedsBrowser` with clearly-worded instructions:
      "Open the link in a browser, click Download, copy the direct link from the browser's
      Downloads tab, then send that direct link to the bot."
- [ ] If a direct link is eventually received: force the single-connection
      policy (§7.3) and the `Referer: https://vikingfile.com/` header.

### 7.3 Per-host policy (direct-stream-ps5 research results)

| Host | split | Required Referer | Notes |
|---|---|---|---|
| MediaFire | multi (user default) | `https://www.mediafire.com/` | shipped; CDN supports range |
| Pixeldrain | multi | — | handler removed before v1.0 |
| Vikingfile | **1** | `https://vikingfile.com/` | handler removed before v1.0 |
| 1fichier (future, spoken of) | **1** | `https://1fichier.com/` | has a wait limit |

### 7.4 Adding a new host (standard procedure)

Per `AGENTS.md` §7.7, a host gets a dedicated handler **only** with a live proof
that it yields direct links automatically, plus a fixture test.

- [ ] Document the host's mechanism: official API / what scraping pattern / captcha?
- [ ] Prove live on console that it produces direct links automatically;
      anti-bot gates are not bypassed (users paste browser-copied direct links).
- [ ] Add one `resolver/<host>.*` file + one dispatch line; other hosts unchanged.
- [ ] Split pure parsing into `resolver/<host>_parse.*` (host-testable) and add a
      synthetic fixture under `tests/host/fixtures/`.
- [ ] Set the split + Referer policy for that host.

---

## 8. Telegram bot design

### 8.1 Lifecycle

1. The user fills in `bot_token` in Settings → the **Test** button calls `getMe`;
   the UI shows the bot's `@username` on success.
2. The poller thread starts: `getUpdates?timeout=25&allowed_updates=["message","callback_query"]`.
3. **Pairing**: the first message from an unknown chat is answered by the application
   with a 6-digit code shown on the TV screen; the user sends
   `/pair <code>` within ≤5 minutes → `allowed_chat_id` is stored permanently.
   (Pairing is the only way to set the chat id; the Settings screen shows the
   current chat id as read-only status.)
4. The update offset is saved to disk after each batch is processed → no
   command is executed twice after a restart (Telegram queues
   updates for ±24 hours, so links sent before the application is opened are still received).

### 8.2 Commands & messages

| Command / action | Behavior |
|---|---|
| `/start` | Reply with pairing status + brief help |
| `/pair <code>` | Bind this chat as the only allowed chat |
| `/add <url>` (or send a URL directly) | Resolve → enqueue → reply with a job card with Pause/Resume/Cancel buttons |
| `/status` | List of active jobs + progress |
| `/pause`, `/resume`, `/cancel` (+ gid/job parameter) | Control the relevant job |
| Job button callbacks | Same as the commands above, without typing |
| Progress message edits | Every 5–10 seconds per job (respect Telegram's rate limit; handle `retry_after` 429) |
| Final notification | Complete (file name + install action) / failed (human-readable message per §7) |

### 8.3 Telegram error handling

- [x] `401` wrong token → the poller stops, the UI marks "Invalid token".
- [x] `409` conflict (token used elsewhere) → backoff 30 s, clear message on the Log screen.
- [x] Unsupported page link / resolver error → an instructional reply, not a traceback.
- [x] A message containing multiple URLs → each URL becomes a separate job in one queue.
- [x] Group chats: only the paired chat is served; strangers are ignored after pairing.

---

## 9. Download engine design (aria2)

### 9.1 `libaria2` integration

Imitating OrbisWeb (`scripts/build-aria2.sh` + `app/src/ui/dm/dm.cpp`):

- Build **aria2 1.37.0** as a static library (`--enable-libaria2`), with the
  OpenSSL 3 + zlib + expat backend; without GnuTLS/nettle/gmp/libgcrypt/libssh2/c-ares/
  sqlite/WebSocket/NLS. Apply OrbisWeb's PS4 patches in
  `toolchain/patches/aria2/` (FreeBSD socket option, random seed from OpenSSL,
  `fork()` hook disabled, DHT fixes).
- The app only links the build output (`libaria2.a` + `aria2/aria2.h` headers +
  its static dependencies) — the aria2 source is **not** vendored into the repo; it is downloaded
  by `scripts/fetch-deps.*` with SHA-256 verification.
- API usage: `aria2::libraryInit` → `sessionNew(options, config)` →
  `addUri(session, &gid, {uri}, perDownloadOptions)` →
  `aria2::run(session, RUN_ONCE)` loop on the engine thread →
  `getDownloadHandle` for snapshots → `pauseDownload`/`unpauseDownload`/
  `removeDownload` → `shutdown(session, force)` + `sessionFinal` on exit.

### 9.2 Global session options (adapted from OrbisWeb, adjust Litch path names)

| Option | Value | Reason |
|---|---|---|
| `dir` | `/data/Litch/downloads` | download results folder |
| `continue` | `true` | resume via `.aria2` control files |
| `file-allocation` | `none` | PS4 libc has no fallocate |
| `disable-ipv6` | `true` | PS4 network resolver is IPv4 |
| `ca-certificate` | `/data/Litch/cacert.pem` | CA bundle copied from `/app0/assets/cacert.pem` before the sandbox escape |
| `check-certificate` | `true` | TLS security |
| `max-concurrent-downloads` | from config (default 3) | limit disk/network load |
| `split` / `max-connection-per-server` | from config, **lowerable per download** | host policy §7.3 |
| `min-split-size` | `1M` | avoid micro-chunks |
| `save-session`, `save-session-interval`, `auto-save-interval`, `input-file` | **not used** | rejected in Spike S1: libaria2 session restore proved unreliable; `job_db` is authoritative |
| periodic flush cycle | engine pauses/unpauses active jobs every 60 s | bound crash progress loss (`.aria2` is only flushed on pause/finish/shutdown) |
| `no-conf` | `true` | ignore `~/.aria2/aria2.conf` |
| `max-tries` / `retry-wait` / `connect-timeout` / `timeout` | `5` / `3` / `20` / `40` | home-network resilience |
| `disk-cache` | `16M` | reduce HDD seeking at 5400rpm on old consoles |
| `summary-interval` | `0` | turn off aria2 console output |
| `log`, `console-log-level` | log file, `error` | do not dirty the screen |
| `seed-time` | `0` | do not seed (torrent outside initial scope) |
| `disable-ipv6`, `file-allocation` | `true` / `none` | resolver is IPv4; PS4 libc has no fallocate |

Per-download options at `addUri`: `dir` (job folder), `out` (final file name),
`header` (Referer/Cookie/UA from resolution), `split`/`max-connection-per-server`
from the host policy.

### 9.3 Resume & expired direct links

- [x] `job_db` stores per job: original URL, target file name, last aria2 gid,
      status, number of resolve attempts (plus optional subdir, content-id/title-id,
      moved_path).
- [x] At application start: load `job_db` (not an aria2 session) → completed-on-disk
      jobs are recognised and not re-downloaded; unfinished jobs are re-resolved
      from their origin URLs and re-added with `continue=true` + `.aria2` control
      files.
- [x] If a job errors because its link expired/transient (aria2 error codes
      3/22/6/2/29): `download_manager` re-invokes the resolver on the original URL,
      removes the old aria2 entry **without deleting the partial file**, then
      `addUri` again with the same `out` + `continue=true`.
- [ ] If the server does not support Range (resume refused): aria2 restarts that
      file from zero; no dedicated `restarted_not_resumable` flag is recorded yet.
- [x] Re-resolve attempt limit (3×) → `failed` status + a friendly Telegram message.

### 9.4 Engine interface (internal contract)

```
class Aria2Engine {
  start(sessionOptions) / stop(forceSave)          // thread lifecycle
  add(command) -> gid / error                       // from download_manager
  pause(gid) / resume(gid) / remove(gid, deleteFiles)
  snapshot() -> { gid: {status, completed, total, speed, connections, files[]} }
  onEvent callback (start/pause/complete/error) -> download_manager
}
```

---

## 10. PKG installer design

Stage order after a `complete` download from aria2:

1. **Verification** (`pkg_verify.*`): file >= minimum header, PKG magic header
   matches; if a header parser is available (flatz `pkg.c` pattern), take the content-id,
   title, package size to display in the UI & Telegram.
   Files that fail verification (e.g. a disguised HTML page) are **not** installed,
   the job status becomes `failed_verify` + a clear message.
2. **Already-installed check**: `sceAppInstUtilAppExists(titleId)` — if it already exists,
   offer/mark "already installed" (overwrite behavior follows the API; record the spike result).
3. **Automatic install (final, Spike S2):** load
   `ORBIS_SYSMODULE_INTERNAL_APP_INST_UTIL` before `sceAppInstUtilInitialize()`
   (calling Initialize without it crashed with CE-34878-0), then
   `GetTitleIdFromPkg` / `AppExists` / `AppPrepareOverwritePkg` and
   `AppInstallPkg(path, 0)`. On FW 11.00 + GoldHEN that call is **refused with
   `0x80020012`** for this caller, so the chain continues:
   a) `AppInstallPkg(downloads path)`; b) **BGFT storage task directly on the
   same file**: load `ORBIS_SYSMODULE_INTERNAL_BGFT`,
   `sceBgftServiceIntInit` with a caller-provided 1 MiB heap,
   `RegisterTaskByStorageEx` on the physical path of the original file
   (`/data/<rest>` -> `/user/data/<rest>`; BGFT accepts any subdirectory
   under `/user/data/`), start + poll 64-bit native progress (64-byte
   struct, `static_assert` verified) until complete or 15 min; unregister
   unless timed out. This BGFT path **succeeded live on console** and is the
   working automatic-install path. (Supersedes the original three-stage
   chain that stream-copied to `/data/pkg/` first: the copy doubled disk
   use on every install and gated BGFT behind a successful copy; direct
   registration from the downloads path verified live Dec 17, 2026 —
   see `docs/qa-matrix.md` for scope.)
4. **Official fallback** (if all automatic paths fail): the file remains at
   its original path and Litch shows instructions (retry Install, or Move
   file... — a rename — to `/data/pkg/` for Package Installer) with the
   return codes (UI and Telegram). Startup detects a manual install via
   `AppExists` for a title-id and marks the record `installed`.
5. **Post-install**: optionally delete the pkg file (`delete_pkg_after_install`),
   mark the job `installed`, send a Telegram notification. Installs run only on
   the single install worker thread; `Jobs()` (UI thread) only enqueues
   `waiting_install` and the worker flips it to `installing`.

---

## 11. UI/UX design

### 11.1 Screens

| Screen | Main content |
|---|---|
| **Queue** (home) | **Final (v1.0.1):** icon grid + detail overview (extracted PKG icon, file name, progress, %, speed, completed/total size, status, per-job event log). The header shows bot status (@username / not yet paired / invalid token) and free disk space. |
| **Job detail / options** | Details of one job + Triangle action menu (status-aware): Pause/Resume, Install/Reinstall, Retry, Move file… (directory input prefilled with `/data/pkg`; persists `moved_path`), Delete, Add from Debug URL. Delete is omitted while an install is in flight. |
| **Settings** | Bot token (masked), `getMe` test status, pairing chat + 6-digit code with countdown, split & concurrency, auto-install, delete-pkg-after-install, download storage target (disk picker), Debug URL, web configuration QR code + address. Pixeldrain/USB items were dropped. |
| **Speed** | Discard-mode throughput test (nothing written to disk): HTTPS-many (Split connections), HTTP-many (TLS cost isolated), HTTPS-single (per-connection ceiling) against a generated-payload endpoint; live Mbps + per-profile session results, also logged. Added post-1.0.1 to diagnose "capped at 100–200 Mbps" reports from the code side. |
| **Log** | Latest (redacted) log lines (last 22 lines) for diagnosis without a PC. |

### 11.2 Pad controls (proposed, final at implementation)

| Button | Action |
|---|---|
| D-pad / left stick | Navigate lists & menus |
| Cross (✕) | Select / open detail / confirm |
| Circle (O) | Back |
| Triangle (△) | Job action menu / contextual options |
| L1/R1 | Switch tabs (Queue · Settings · Log) |
| Options | Application menu (about, quit) |
| R3/L3 | (spare) show quick log |

### 11.3 Text input

- Long tokens (±46 characters) are uncomfortable to type via the pad IME →
  the main path is the **LAN web configuration page** opened from the Settings
  QR code (per-launch config token in the URL, shown only on the TV); the IME
  remains for on-console edits. USB import was dropped (Phase 8).
- IME buffers are UTF-16 on the console (`platform/ime.cpp` converts explicitly);
  after abort it waits for status to leave RUNNING before `sceImeDialogTerm()`.
- Full USB keyboard/mouse support remains post-1.0 backlog.

### 11.4 Display principles

- **English** for all user-facing text (repository language policy,
  `AGENTS.md` §2; the earlier Indonesian plan note was superseded).
- Size numbers use human-readable binary units (MiB/GiB), speeds B/s.
- No animation that sacrifices progress readability; UI snapshots 2×/second are enough.
- The modal action menu freezes the scene with a renderer snapshot
  (`CaptureFrame`/`RestoreFrame`) and redraws only its panel.

---

## 12. Storage & runtime layout

### 12.1 Inside the package (read-only, `/app0`)

```
/app0/assets/cacert.pem      Mozilla CA bundle (update periodically via new releases)
/app0/assets/fonts/          Gontserrat-Regular.ttf (+ OFL.txt)
/app0/sce_sys/...            param, icon, pic
```

The `create-gp4` rootdir skeleton has no new top-level `data/` folder, so
extra payload ships under `/app0/assets/`. `main.cpp` copies the CA bundle to
`/data/Litch/cacert.pem` and initializes the renderer/font **before**
`LeaveSandbox()`, because `/app0` stops resolving after the sandbox escape.

### 12.2 On the console HDD (writable, unsandboxed like OrbisWeb's `/data/Wisp`)

```
/data/Litch/
├── config.json              bot token, allowed_chat_id, settings (never share)
├── telegram_offset.txt      last getUpdates offset
├── jobs.json                persistent jobs (origin URL <-> gid, status, attempts,
│                            subdir, content_id, title_id, moved_path)
├── cacert.pem               copy of /app0/assets/cacert.pem (made before sandbox escape)
├── downloads/
│   ├── <file>.pkg           final result
│   ├── <file>.pkg.aria2     aria2 resume control file (flushed on pause/finish/shutdown)
│   └── <job-folder>/...     shared subfolder for resolved folder jobs
├── aria2/                   runtime directory created at startup
└── logs/
    ├── app.log
    └── aria2.log
```

There is **no `session.txt`**: aria2 `save-session`/`input-file` are not used
(rejected in Spike S1); `jobs.json` is the authoritative resume state.

With a USB download target selected, payload files live under
`/mnt/usbN/Litch/downloads/` instead; each job persists its own
`storage_root` in `jobs.json` so restore/install always use the job's
disk. App state (config, jobs, logs, CA bundle) always stays in
`/data/Litch/`.

Write rules:

- [x] Atomic writes for `config.json` & `jobs.json` (write `.tmp` then rename).
- [x] Create folders idempotently at start (`mkdir` safe if already present).
- [x] Before enqueueing: check free space via `util::FreeSpaceBytes` (raw FreeBSD
      `statfs` syscalls 396/397/395 after `LeaveSandbox()`; libc `statvfs` is a
      broken stub) ≥ file size if known → a friendly failure, not mid-download.
      Unparseable results fall back to unknown (-1) and skip the precheck.
- [x] File names from the server/host are sanitized per path segment (remove
      path traversal `../`, illegal PS4 FS characters); duplicate names get ` (2)`, ` (3)`…

---

## 13. Full dependencies

### 13.1 Platform & development toolchain

| Component | Choice / notes | Decided in |
|---|---|---|
| Test console | PS4 firmware **11.00** + latest GoldHEN (supports up to 14.02) — test target locked to 11.00 | Locked (project owner) |
| PS4 toolchain | **Stock OpenOrbis** (chosen in Spike S1; host clang/lld 18) + self-built static deps sysroot in `~/litch-build/sysroot`; ps4-kit rejected (not standalone) | Done — Spike S1 |
| Host build system | Windows + **WSL2 (Linux)** recommended (following how OrbisWeb builds) | Phase 0 |
| Application language | C++17 (`libaria2` is C++), a little C for SDK wrappers | — |
| fpkg wrapper | stock OpenOrbis `create-fself`/`create-gp4`/`pkg_build` + fake-sign for GoldHEN; `.pkg` built via `PkgTool.Core.dll` on Windows dotnet (roll-forward) | Phase 10 |
| Git | version control; project code MIT, aria2 GPLv2 obligations fulfilled via pinned tarball + build scripts | Phase 10 |

### 13.2 Native libraries in the application

| Library | Role | Source / reference version |
|---|---|---|
| **aria2 1.37.0** → `libaria2.a` | download engine: HTTP/HTTPS/FTP, segmented, resume, `.aria2` control | upstream aria2; statically built by `scripts/build-aria2.sh` (SHA-256-pinned tarball) |
| **OpenSSL 3.5.x** | TLS for aria2 & libcurl; CA bundle from the package | cross `BSD-x86_64`, built into `~/litch-build/sysroot` |
| **zlib** | aria2 compression | toolchain sysroot |
| **expat** | aria2 XML (metalink/internal RPC) | toolchain sysroot |
| **libcurl 8.12.1** | resolver fetch + Telegram REST, cookie jar, redirect, POST forms | built statically for PS4 (`ENABLE_THREADED_RESOLVER=OFF`, sync resolver via `net_compat` shim); shares the same OpenSSL as aria2 |
| **cJSON** | JSON parsing: config, jobs, Telegram, MediaFire API | vendored 1.7.18, checksums in `source/third_party/README.md` |
| **Dear ImGui** | not used | VideoOut rasterizer sample + system FreeType chosen in Spike S1 |
| **libarchive** | post-1.0 backlog for joining/extracting multipart archives | not linked today |

The UI render backend (OpenOrbis-sample VideoOut rasterizer + system FreeType)
was chosen in Spike S1; Dear ImGui and ps4-kit's presenter are not used.

### 13.3 PC tooling & auxiliary devices

| Tool | Purpose |
|---|---|
| `git`, host compiler (gcc/clang in WSL) | build host deps, unit tests |
| `python3` | toolchain packaging/utility scripts |
| `curl` / `wget` in WSL | test resolver endpoints from a PC before the PS4 |
| PKG Sender / Package Installer (GoldHEN) | send test fpkg files to the console without USB |
| USB flash drive | optional way to copy the `.pkg` to the console (config import was dropped) |
| FTP (GoldHEN server / PC client) | quickly copy logs & test files |
| Wireshark (optional) | TLS/host diagnosis when a resolver misbehaves |
| Resolver simulator on PC (small Python script) | reproduce host HTML extraction before porting it to C++ |

### 13.4 External services & user-owned accounts (not code dependencies)

| Service | Requirement |
|---|---|
| Telegram Bot API (`api.telegram.org`) | bot from @BotFather per user; token in the user's config |
| Pixeldrain API | **not used** — handler removed in the direct-link-first cleanup |
| MediaFire | public pages + folder API 1.5 (no key, like MLTB) |
| VikingFile | **not used** — handler removed (Turnstile-gated); paste a browser-copied direct link instead |
| Mozilla CA bundle | embedded `/app0/assets/cacert.pem`; update at release time |

### 13.5 The dependency fetch must lock down (final)

- [x] File names, official URLs, **SHA-256** for the aria2/OpenSSL/zlib/expat/curl
      tarballs in `scripts/fetch-deps.sh`; cJSON vendored with checksums in
      `source/third_party/README.md` (ImGui is not used).
- [x] Built dependency versions recorded in `scripts/build-aria2.sh` / `toolchain/env.mk`.
- [x] All downloads/extractions/builds go to `~/litch-build/` outside the repo, **not** committed.

---

## 14. Roadmap step-by-step

> The phase order is sequential for spikes; feature phases may jump slightly
> once the main risks (S1/S2) are closed. Every phase has
> **Exit criteria** — do not proceed until they are met or recorded as an accepted risk.

### Phase 0 — Project setup & target lock-in

**Goal:** a reproducible build environment for anyone; a locked test target.

- [x] Target firmware **locked: 11.00 + latest GoldHEN** (GoldHEN supports up to 14.02; testing is pinned to 11.00) — written in the README & this document.
- [x] Set up WSL2/Linux and the chosen toolchain (ps4-kit/OpenOrbis), verify the "hello world" sample can become an fpkg & install. *(Verified 11 Dec 2026: WSL2 + stock OpenOrbis, the Litch hello-world fpkg built via `make`, installed & opened from the home screen on the target console — a moving green bar was rendered. The final ps4-kit vs OpenOrbis decision remains in Spike S1.)*
- [x] `.gitignore`: the real `config.json`, deps build folders, fpkg artifacts.
- [x] Decide the application's placeholder title-id/content-id in `resources/sce_sys/` (`PKGD00001` / `IV0000-PKGD00001_00-LITCH00000000000`; canonical in `toolchain/env.mk`, mirrored in `resources/sce_sys/param.sjson`). *(Superseded in Phase 10/Release 1.0.1: final identity is title-ID `LTCH00001`, content-ID `IV0000-LTCH00001_00-LITCH00000000000`, version `1.01`.)*
- [x] Copy the project folder structure (already created) + `config.example.json` (dir aligned to `/data/Litch/downloads`).

**Deliverable:** an installable "hello world" fpkg shown on the home screen.
**Exit criteria:** a build from a clean machine following the toolchain README succeeds in ≤30 minutes.

**Phase 0 status:** complete & verified end-to-end on 11 Dec 2026 — a hello-world fpkg built from the repo (`build/Litch-fase0-hello-world.pkg`, PKG magic `CNT`), installed on an 11.00 + GoldHEN console, and opened from the home screen (a moving green bar rendered on screen).

### Phase 1 — Spike S1: build `libaria2` + test engine

**Goal:** prove the download foundation before building features on top of it.

- [x] Adapt OrbisWeb's `scripts/build-aria2.sh` to the project environment
      (`toolchain/env.mk`): configure flags §9.2, PS4 patches §9.1.
      *(Proven 11 Dec 2026 with stock OpenOrbis + clang 18: the OpenSSL/zlib/expat deps
      built by hand into `~/litch-build/sysroot`, then a 29 MB `libaria2.a`. The
      S1 toolchain decision is recorded in `docs/spike-checklist.md`.)*
- [x] Minimal PS4 test application: `sessionNew` → `addUri` one file → `RUN_ONCE` loop
      on a thread → snapshot printed to screen/log.
      *(It lives in `tests/spike/aria2test/`, and the spike package passes `pkg_validate`.)*
- [x] Test downloading a file >100 MB (Range-capable server): record speed, CPU, `split=8` stability.
      *(Verified on the console: 2 files ±145 MB, ±27 MB/s, identical SHA-256 hashes
      to the official kernel.org checksums.)*
- [x] **Force-resume test**: kill the application mid-download (stop the process,
      not a clean exit) → reopen → the file completes without restarting from zero.
      *(Pause → Close Application → reopen: the first snapshot is exactly at the last pause byte,
      sequentially across several sessions.)*
- [x] Session test: `save-session`/`input-file` restores a queue of 2 jobs.
      *(Replaced by a proven mechanism: a 2-job queue is restored via `.aria2` control files
      + per-slot decisions; the libaria2 session path proved unreliable —
      see `docs/spike-checklist.md`. Phase 2's job_db becomes the authoritative source.)*

**Deliverable:** a separate PS4 test program (allowed in `tests/spike/`) + result notes.
**Exit criteria:** forced resume passes; if it fails completely, evaluate an alternative engine
before continuing (the decision recorded in `docs/spike-checklist.md`).

**Phase 1 status: complete & verified on the target console (11 Dec 2026).**
Libaria2 + deps built for the PS4 (stock OpenOrbis), a >100 MB download at
`split=8` ±27 MB/s with matching official hashes, pause/resume and resume
across force-closes proven from logs, and per-slot file-completion detection
working. Key findings for Phase 2: aria2 control files are only flushed
on pause/shutdown (needs a periodic flush cycle) and aria2 session restore
is unreliable (do not use `input-file`; `job_db` is authoritative).

### Phase 2 — Litch application skeleton

**Goal:** an empty application in Litch form: screens, pad, paths, log, basic settings.

- [x] `main.cpp`: initialization, main loop, ordered shutdown that calls
      `aria2 shutdown(force)` so the session is saved.
      *(Shutdown flushes the `.aria2` control files — an S1 finding: aria2 sessions
      are not used at all; resume goes via `job_db` + control files.)*
- [x] `storage/paths` + `platform/util_fs`: create `/data/Litch/...`, atomic writes, free-space check.
- [x] `app/logger` (redact), `app/settings` reading `config.json` (or an empty default) + show a masked summary in Settings.
- [x] `platform/pad` + a static three-tab `ui/` skeleton (Queue/Settings/Log).
      *(UI text via the system FreeType module + the Gontserrat font in `resources/fonts/`.)*
- [x] `app/job_db` format v1 (read/write `jobs.json`) + host unit tests.
      *(45 host checks pass: settings/job_db/logger-redact/util_fs/paths.)*

**Deliverable:** Litch opens, pad navigation works, log & config are readable.
**Exit criteria:** an application restart does not lose config/empty jobs; no secrets in logs.

**Phase 2 status: complete & verified on the target console (11 Dec 2026).**
The application opens with three working tabs (pad navigation), a default config
created at `/data/Litch/config.json`, `jobs.json` v1 saved, the aria2 engine
ready, a clean log with no secrets, and a clean shutdown via Options
recorded in `app.log`. Persistence across restarts is proven by files on
disk after the process dies + host unit tests (save/load).

### Phase 3 — `http_fetcher` + generic resolver + first manual download

**Goal:** the first end-to-end path: URL → file on the HDD with progress on screen.

- [x] `download/http_fetcher`: GET/POST form/HEAD, per-resolver-session cookie jars,
      redirect, modern browser UA, sane timeouts, errors translated into human-readable strings.
      *(A static Libcurl 8.12.1 was built into the sysroot; cookies via a shared handle.)*
- [x] `resolver/direct_link`: direct `.pkg` URLs + name/size preflight.
      *(HEAD first, GET Range 0-0 fallback; name from Content-Disposition.)*
- [x] Production `aria2_engine` (from the spike code, cleaned up) + basic `download_manager` (1 job):
      Add from the UI (a temporary debug URL field in Settings) → snapshot into Queue.
      *(Resolving happens on a worker thread; the real IME for the Debug URL; the job is recorded in job_db.)*
- [x] Verify the resulting file name (sanitization) & the `.aria2` file's presence while running.
      *(Sanitization in util_fs + host tests; `.aria2` present during active downloads.)*

**Deliverable:** download one direct `.pkg` file from the Litch screen to completion.
**Exit criteria:** the resulting file is identical (size check + magic header via a rough `pkg_verify`).

**Phase 3 status: complete & verified on the target console (Dec 12, 2026).**
The debug-URL IME works (centered panel), resolve + the first on-screen
download completed (`complete`, PKG magic verified, and the file's SHA-256
on the PS4 is identical to the official Apollo v2.4.0 release file). Two key
console fixes landed here: IME requires loading its modules plus a valid
extended struct anchored mid-screen, and curl cleanup is detached (it can
hang on PS4). Pause/resume through the manager shares the engine path proven
in Spike S1; a dedicated pause/resume pass in the main app is part of Phase 4.

### Phase 4 — Queue, pause/resume, job persistence & re-resolve

**Goal:** trustworthy download-manager behavior across restarts.

- [x] Full `download_manager`: concurrency from config, Pause/Resume/Cancel from the UI.
- [x] `job_db` stores the original URL + gid; at start, sync with the aria2 session.
      *(Sync is job_db-driven instead of aria2 `input-file` — the session path
      proved unreliable in Spike S1; unfinished jobs are re-resolved from their
      origin URL and re-added with `continue=true`, completed-on-disk jobs are
      recognised per slot and not re-downloaded. See AGENTS.md §7.4.)*
- [x] aria2 retry policy; a network failure does not kill other queued jobs.
- [x] Re-resolve when a link expires (§9.3) + an attempt limit.
      *(Expiry-shaped errors after progress: remove (keep files) → re-resolve
      origin URL → re-add, max 3 attempts recorded in job_db.)*
- [x] The Queue UI shows a job's final complete/failed status with a brief reason.
      *(Error codes mapped to human text; free-space precheck before add.)*

**Deliverable:** a queue of 3 varied jobs (success, long pause, dropped network).
**Exit criteria:** the forced-pause + artificial-expiry scenarios pass per §9.3.

**Phase 4 status: complete & verified on the target console (Dec 12, 2026)**
(host tests grew to 73 checks during the fixes below). Verified end-to-end:
restore of a paused job from `job_db` across restarts (re-resolve +
`continue=true` resume, attempts incremented, pause/resume within the
session), duplicate-record selection per origin URL, cancel removing the
record, clean shutdown restoring sandbox credentials, free-space display
via direct `statfs` syscalls after leaving the sandbox through GoldHEN
(syscall 500), font/CA assets resolved before the sandbox escape, and pad
input via a 5 ms sampling thread with latched edges. Remaining caveat: the
error-triggered link-expiry re-resolve path is code-complete but has not
been exercised live against a genuinely expiring link yet; it will be
covered naturally once host resolvers (Phase 6) feed it short-lived URLs.

### Phase 5 — Telegram: client, pairing, commands, status

**Goal:** full control from Telegram while Litch is open.

- [x] `telegram_client` based on `http_fetcher` + `cJSON`:
      `getMe`, `getUpdates`, `sendMessage`, `editMessageText`, `answerCallbackQuery`.
      *(JSON body via `HttpFetcher::PostJson`; response parsing split into
      `telegram_parse.cpp` for host tests; URLs/bodies are never logged.)*
- [x] `telegram_poller`: persistent offset (`telegram_offset.txt`), 401/409 backoff (§8.3).
      *(Offset saved atomically after each processed update; 401 stops the
      poller and marks the UI "invalid token", 409 backs off 30 s, 429
      honours `retry_after`, transport errors back off exponentially.)*
- [x] `/pair <code>` pairing + an `allowed_chat_id` whitelist.
      *(6-digit code generated on the poller, shown in Settings with a
      5-minute expiry countdown, single-use; strangers are ignored silently
      once paired.)*
- [x] `commands`: `/add <url>`, bare URLs in messages, `/status`,
      `/pause|/resume|/cancel`, button callbacks on job cards.
      *(Multiple URLs per message each become a job; job refs accept the
      `/status` number or job id; callbacks carry `pause:|resume:|cancel:|status:`.)*
- [x] Scheduled per-job progress messages (throttled) + final notification.
      *(Cards created when a Telegram-queued job appears; edits at most
      every 8 s and on status/percent changes; final message on
      complete/error/cancelled.)*
- [x] `URL::password` forwarded intact to the resolver (MediaFire), never stored in logs.
      *(Forwarded unchanged through the manager; `util::RedactUrlPassword`
      masks it (and userinfo passwords) in every log line that prints a URL.)*

**Deliverable:** send a link from the phone → the file downloads, progress monitored via Telegram.
**Exit criteria:** restarting the application mid-polling does not duplicate commands;
an unknown chat gets no response.

**Phase 5 status: complete & verified on the target console (Dec 12, 2026)**
(host tests at 112 checks). Verified live with the owner's bot
(`@litchps4_bot`): `getMe` connected, pairing persisted
(`allowed_chat_id` saved and synced to Settings), a link sent from
Telegram downloaded end-to-end (OrbisWeb `.pkg`, 660 MB, status
`complete` after PKG magic verification), pause/resume driven from the
job-card inline buttons (multiple `answerCallbackQuery` + aria2
pause/start cycles), progress edits and the final notification delivered,
transient TLS/DNS failures recovered through backoff, update offset
persisted (`telegram_offset.txt`), and zero bot-token leakage into
`app.log`. Note: polling success logging was quieted after this test
(PostJson without curl verbose; per-poll `getUpdates` successes not
logged) because verbose polling flooded the log. A non-PKG file sent for
testing downloads fully but ends as `failed_verify` at the PKG magic
gate, by design until the install phase.

### Phase 6 — Full host resolvers

**Goal:** the main hosts work with no intermediary PC.

- [x] **Pixeldrain** (§7.2B): file API + folder list using the user's API key;
      CDN redirect fallback; human-readable 429 messages.
      *(Auth `Basic base64(":<key>")` per official API docs; file info via
      `/api/file/<id>/info` with availability/captcha mapping; download
      preflighted to the CDN URL and the key is never forwarded to a
      non-pixeldrain host; `/u/` + `/l/` + `/api/file|list/` forms; lists
      expand to one job per file.)* **Removed before v1.0** in the
      direct-link-first cleanup (never live-verified).
- [x] **MediaFire** (§7.2C): files (including scrambled + password + repair link)
      and the recursive folder API 1.5.
      *(Extraction order: `data-scrambled-url` base64 → `downloadButton` →
      `aria-label="Download file"` → direct `download*.mediafire.com` href;
      www intermediate layer followed once; password POST `downloadp` from
      the `url::password` suffix; folders via API 1.5 `get_info`/`get_content`
      chunks, recursive to depth 3 / 200 files, each file resolved per file.)*
- [x] **Vikingfile** (§7.2D): best-effort extraction + the `NeedsBrowser`
      path with clear instructions; a pasted direct link accepted by the generic resolver.
      *(Page JSON `"link"` / `download-link` anchor extraction, otherwise
      `NeedsBrowser` with the browser instructions; pasted `/download/`
      links resolve directly under the policies below.)* **Removed before
      v1.0** in the direct-link-first cleanup (Turnstile-gated).
- [x] Per-host policies (§7.3) applied as per-download aria2 options.
      *(Final: MediaFire gets `Referer: https://www.mediafire.com/` + user
      split. Pixeldrain/Vikingfile policies were removed with their handlers.)*
- [x] Saved (sanitized) host HTML fixtures for `tests/host/`; extractors tested offline.
      *(Synthetic fixtures under `tests/host/fixtures/`; pure parsers in
      `*_parse.cpp` host-tested — 168 checks total.)*

**Deliverable:** one successful example per host from Telegram (Vikingfile = the pasted-direct-link path).
**Exit criteria:** no host crashes the application; every failure takes the form of a reasonable message.

**Phase 6 status:** code + PS4 build + host tests (185 checks). MediaFire
verified live on console (Dec 12, 2026): page → CDN link resolved, file
downloaded completely via Telegram (the test file was a `.rar`, so it ends
as `failed_verify` at the PKG magic gate, by design). **Owner decision
(Dec 12, 2026): direct-link-first.** The Pixeldrain, Vikingfile, and Mocha
handlers were removed again the same day — Mocha/Vikingfile are
Turnstile-gated (verified live for Mocha: 403 "Verification required"), so
they could only ever reply with browser instructions, and Pixeldrain was
never live-verified. Only the generic direct resolver plus MediaFire
(live-verified) remain; signed `*.fetchio.cc` links and browser-copied
direct links from any host work through the generic path (HEAD/range +
Content-Disposition `.pkg` filename, verified live). Removed handler code
stays in git history (commits `e73a055`, `bc42bcd`) if a host is ever
proven to yield direct links automatically again. The package is deployed
to `/data/pkg/Litch.pkg` via FTP.

### Phase 7 — PKG installer & verification

**Goal:** from a complete file on the HDD to an installed game.

- [x] Spike S2 fully executed on the target firmware (automatic install pass/fail recorded).
      *(AppInstallPkg refused with 0x80020012 from both paths; BGFT storage
      install succeeded — full record in `docs/spike-checklist.md` S2.)*
- [x] `pkg_verify`: magic + header (flatz parser pattern) → content-id & label.
      *(Content-id at header offset 0x40, title-id segment derived;
      verified against the real Apollo package header on console.)*
- [x] `pkg_installer`: the `AppInstallPkg` path if S2 passes; otherwise the `/data/pkg`
      fallback + Package Installer instructions in the UI & Telegram (§10).
      *(AppInstUtil init/title/exists/prepare-overwrite/install on a
      dedicated worker thread; any failure streams a copy to `/data/pkg/`
      and reports Package Installer instructions with the return code.)*
- [x] Already-installed check; option to delete the file after success.
      *(AppExists by title-id; overwrite preparation when present;
      `delete_pkg_after_install` honored after a successful install.)*
- [x] Separate Telegram notifications for the verification/install stage vs the download stage.
      *(With auto-install on, `complete` is intermediate: cards progress
      through installing to a final installed/install-failed message.)*

**Phase 7 status:** implementation complete (host tests 160 checks, PS4
build verified, deployed via FTP). Spike S2 executed on console
(Dec 12, 2026): `AppInstallPkg` is refused with `0x80020012` from both the
downloads path and a `/data/pkg/` copy, so the automatic-install primary
path is the **BGFT storage task** (register/start/poll from the
physical `/user/data/...` path), which **succeeded live on console**
(Dec 12, 2026: House pkg `installed` after both AppInstallPkg attempts
returned 0x80020012). The `/data/pkg/` +
Package Installer fallback copy works today, and startup detects a manual
install finished that way (`AppExists` by title-id → `installed`).
**Phase 7 complete & verified on console (Dec 12, 2026)**, including the
Queue bar/size display for installed jobs after reinstall. (Post-1.0.1:
the `/data/pkg/` copy stage was removed — BGFT now registers directly on
the original file, §10; verified live Dec 17, 2026 on the Apollo debug pkg.)

**Deliverable:** download from Telegram → installed (or a documented one-tap fallback).
**Exit criteria:** a corrupt/HTML file never enters the install stage.

### Phase 8 — Complete Settings UX

**Goal:** a layperson can set up the bot & keys with no PC.

- [x] Complete Settings form: token (masked), `getMe` test showing @username,
      split/concurrency, auto-install on/off.
      *(On TV via selectable fields + IME, and on the phone via the web
      configuration server below. Pixeldrain key items dropped: its handler
      was removed in the direct-link-first cleanup.)*
- [x] Web configuration server instead of USB import (owner decision,
      Dec 2026): the app serves a small HTML form on the LAN; the Settings
      screen shows its address as a QR code plus a per-launch config token
      in the URL path. USB import was dropped in favour of this.
- [x] IME for manually typed fields; token format validation before saving.
      *(BotFather format `<digits>:<35 chars>` validated on IME/web edits
      and config imports; invalid values are rejected with a reason.)*
- [x] The pairing screen shows the code + a clear expiry countdown.
      *(Shipped in Phase 5 Settings; Phase 8 keeps it and polishes.)*
- [x] Brief in-app guide: steps to create a bot via @BotFather (3–4 lines per step).

**Deliverable:** setup from scratch to a connected bot using only the PS4 + phone.
**Exit criteria:** a wrong token is rejected with actionable instructions.

**Phase 8 status: complete & verified on console (Dec 12, 2026)** (host
tests 182 checks; QR encoder verified with a real decoder — OpenCV decoded
representative config URLs exactly; PS4 build verified and deployed via
FTP). Verified live: phone scans the Settings QR code, opens the web form,
bot-connection test and settings save both work (a relative-link routing
bug found in this pass was fixed with absolute token links + masked
per-request web logging).

### Phase 9 — Folders, multiple files, and robustness (optional but planned)

**Goal:** folder links become tidy multi-file downloads.

- [x] `Folder` results are split into child jobs with a shared target folder.
      *(Per-job `subdir` in job_db (schema-compatible optional field);
      engine downloads via per-job `dir` option into
      `downloads/<folder>/<subpath>/`; restore/re-resolve/install paths
      all resolve through the same subdir.)*
- [x] Basic detection of multipart files (`.001`, `.partN`) — download all parts;
      automatic joining is **not** included yet (recorded in the backlog).
      *(Pure parser in `download/multipart.*`: `.partN.<ext>` and trailing
      `.NNN` schemes, host-tested; folder items are stable-sorted so parts
      stay grouped in part order.)*
- [x] Expanded folder/file names are sanitized & do not collide between jobs.
      *(Per-segment sanitization; in-folder duplicates get ` (2)`, ` (3)`…;
      re-submitted folders skip items already queued/downloading.)*
- [x] A folder summary on Telegram (file count, total size) before downloading.
      *(Sent when the first folder card is created: file count, total
      size, target subfolder.)*

**Deliverable:** MediaFire folders downloaded as one set. (Pixeldrain
folders dropped with its handler in the direct-link-first cleanup;
pasted direct links from any folder host still download individually.)
**Exit criteria:** a 10+-file folder completes from Telegram with no UI intervention.

**Phase 9 status:** implementation complete (host tests 199 checks at the
time; final suite at v1.0.1 is 245 checks; PS4 build verified and deployed via
FTP). Console verification with a real 10+-file MediaFire folder from Telegram
is pending.

### Phase 10 — Packaging, thorough QA, release

**Goal:** an fpkg that can be shared/installed cleanly on the target console.

- [x] `scripts/package.*`: final gp4/param (application name "Litch", icon, pic),
      fake-sign, install smoke tests from USB & PKG Sender.
      *(Final artwork in `resources/sce_sys/` is generated from `docs/Litch.png`
      by `scripts/gen-artwork.py`; `scripts/package.sh` does a clean build,
      `pkg_validate` + extracted-eboot hash check, and writes
      `release/Litch-vX.pkg` + `.sha256`.)*
- [x] Run the §15 QA matrix; fix critical findings.
      *(Results recorded in `docs/qa-matrix.md`; open items are explicitly
      risk-accepted there.)*
- [x] **Upgrade test**: install the new version over the old — `/data/Litch` (config, jobs) intact.
      *(Exercised on every phase deploy; pairing, token and queue survived.)*
- [x] Write the user guide (`docs/user-guide.md`): BotFather, pairing,
      adding links, the manual install fallback, a common-errors FAQ.
- [x] Decide the distribution license & fulfill aria2's GPLv2 obligations if the fpkg is shared.
      *(Project code MIT (`LICENSE`); aria2 GPLv2 corresponding source is
      available from this repository via the pinned tarball + build
      scripts; third-party notices in the user guide.)*
- [x] Tag release v1.0 + the fpkg checksum; archive the artifacts & exact toolchain notes.
      *(Annotated tag `v1.0`; checksum in `release/Litch-v1.0.pkg.sha256`;
      toolchain/build steps are canonical in `AGENTS.md` §3.)*

**Deliverable:** a tested `Litch-v1.0.pkg` + user guide.
**Exit criteria:** every §15 checklist item is ticked or its risk is accepted in writing.

**Phase 10 status:** complete — `Litch-v1.0.pkg` built, verified
(`pkg_validate` + eboot hash equals stage) and checksummed by
`scripts/package.sh`; reproducible from git tag `v1.0`.

**Release 1.0.1 status:** complete — tag `v1.0.1`, artifact
`release/Litch-v1.0.1.pkg` + `.sha256`, `VERSION` bumped to `1.01` in
`toolchain/env.mk` (canonical; mirrored in `resources/sce_sys/param.sjson`).
Post-1.0 changes: Queue icon grid + detail overview with extracted PKG icons,
status-aware Triangle action menu (Pause/Resume, Install/Reinstall, Retry,
Move file… with persisted `moved_path`, Delete, Add from Debug URL), per-job
event logs, UTF-16 IME buffers + abort completion wait, frame-snapshot modal
menu, Telegram progress cards with English template and system block (disk,
aggregate speed, uptime, total). Host suite: 245 checks, 0 failures.

### Post-1.0 backlog

- Torrent/magnet via aria2 (DHT is already supported by the build; just UI & seeding policy remain).
- Joining/extracting multipart archives (`libarchive`).
- Additional host resolvers following the §7.4 procedure.
- Full USB keyboard/mouse support.
- Icon themes & UI animations.

---

## 15. Testing & QA strategy

### 15.1 Host unit tests (PC)

- [x] Resolver extraction against saved HTML fixtures per host & per variant
      (MediaFire normal/scrambled/password/folder; Pixeldrain/Vikingfile fixtures
      dropped with their handlers in the direct-link-first cleanup).
- [x] `job_db`: save/load, file corruption (safe fallback with `.corrupt` backup),
      schema round-trip.
- [x] `settings`: example config parsing, token masking, token/config validation.
- [x] File-name sanitization (`../`, illegal characters), URL password redaction
      & stream copy.
- [x] Telegram reply parser (`getUpdates` batch containing message + callback_query)
      and command parsing.
- [x] QR encoder structure, multipart ordering, PKG header verification, UI
      job-menu mapping, BGFT storage-path mapping, updater manifest/version
      compare, error-report composition - 327 checks total via
      `make -C tests/host run`.

### 15.2 Console integration tests (required matrix)

| Scenario | Expectation |
|---|---|
| Download a direct `.pkg` of 1–5 GB, `split=8` | completes, hash/size match, reasonable speed |
| Application force-closed at 30% | reopen → resume from the last position |
| Wi-Fi disconnected for 2 minutes mid-download | automatic retry, the job is not lost |
| Direct link made to expire | re-resolve from the original URL, continue the download |
| Telegram: link sent before Litch is opened (<24 hours) | processed once the poller runs, exactly once |
| Wrong bot token / replaced in Settings | a clear error, no crash-loop |
| A foreign chat messages the bot | ignored |
| Pixeldrain link page | Handler removed (direct-link-first) — a pasted direct link downloads via the generic resolver |
| Password-protected MediaFire (`url::password`) | resolves; a wrong password → the right message (fixture/host-tested; live pending) |
| Plain Vikingfile / anti-bot host page | Not resolved; a pasted browser-copied direct link succeeds via the generic resolver |
| An HTML file disguised as `.pkg` | fails verification, not installed |
| Disk almost full | enqueueing rejected early with a free-space message |
| Pkg already installed | behavior per the S2 result, no corruption |
| Upgrade to a new fpkg version | the old config & queue remain readable |

### 15.3 Performance & stability criteria

- The UI stays responsive (the engine snapshot does not block rendering) with 3 jobs @ split 8.
- Memory consumption stays stable during large downloads (no visible leak within 1 hour).
- Telegram message edits ≤1 per 5 seconds per job; no flood/control warnings in the log.

---

## 16. Risks & mitigation

| Risk | Impact | Mitigation |
|---|---|---|
| The `libaria2` build does not adapt to the chosen toolchain | the download foundation is delayed | Spike S1 **first**; OrbisWeb's patch pattern is already documented; a custom curl-engine fallback only if S1 fails completely |
| `AppInstallPkg` is refused for fpkg callers on the target firmware | automatic install fails | **Resolved in Spike S2:** BGFT storage task is the working automatic path, registered directly on the downloaded file (no copy); Move file... rename + Package Installer fallback remains if all paths fail |
| A host changes its page/API structure | a resolver breaks suddenly | Isolated per-host parsers (`*_parse.cpp`); fixtures + tolerant multi-pattern extraction; clear per-host error messages |
| Anti-bot hosts strengthen their challenges | links cannot be resolved natively | Direct-link-first: no bypass promised; users paste browser-copied direct links (generic resolver accepts any URL serving a `.pkg`/octet-stream) |
| Short-lived / IP-bound direct links | resume fails | Re-resolve from the original URL (§9.3), an attempt limit (3), then a friendly failure |
| The PS4 clock drifts → all TLS fails | looks like "broken internet" | TLS errors surface clearly; user guide / Log screen advise checking the console date/time first |
| Token/cookie leaks via logs | the user's account is threatened | Centralized redaction in `logger` (token pattern + `SetSecret`), URL password redaction, UI masking; no URLs/paths/bodies logged by the web config server |
| GPL-licensed code questioned when shared | legal obligations | **Resolved:** project code MIT (`LICENSE`); aria2 GPLv2 obligations fulfilled via pinned tarball + build scripts in this repo; MLTB's pattern studied (MIT), code rewritten in C++ |
| Internal disk fills up mid-way through a large folder | the download fails at the end | Free-space preflight per job & per folder via raw `statfs` syscalls after sandbox escape |

---

## 17. Complete references

All of the following links were traced/read during the context research (Dec 2026).

### 17.1 Main references (directly become implementation patterns)

1. **MLTB — Mirror Leech Telegram Bot (Anas / anasty17)**
   https://github.com/anasty17/mirror-leech-telegram-bot
   - Key files: `bot/helper/mirror_leech_utils/download_utils/direct_link_generator.py`
     — `mediafire()` (line ±560), `mediafireFolder()` (±1601, MediaFire API 1.5:
     `folder/get_info.php`, `folder/get_content.php`), `pixeldrain()` (±726,
     CDN redirect), per-domain dispatcher, the `url::password` convention.
   - `bot/helper/mirror_leech_utils/download_utils/aria2_download.py` — the
     `addUri` pattern with `dir/out/header` options and `tellStatus` reading.
   - License: MIT.

2. **OrbisWeb (iHaiDeeZ)** — a WPE WebKit browser for jailbroken PS4s
   https://github.com/iHaiDeeZ/OrbisWeb
   - `scripts/build-aria2.sh` — how to build aria2 1.37.0 as a static `libaria2`
     for the PS4 (OpenSSL 3, zlib, expat; full PS4 patch list;
     SHA-256-verified tarball `60a420ad7085eb…66b`).
   - `app/src/ui/dm/dm.cpp` — download manager: the `aria2::run(RUN_ONCE)` loop,
     command queue, `getDownloadHandle` snapshots every 0.5 s, session options §9.2,
     `save-session`/`input-file` for resume, the `/app0/wisp/cacert.pem` CA bundle.
   - Project README — the `/data/Wisp/` data pattern, a full fpkg application on GoldHEN.
   - License: GPLv2.

3. **ps4-kit (iHaiDeeZ)**
   https://github.com/iHaiDeeZ/ps4-kit
   - A shared base toolchain with iHaiDeeZ's ports (OpenOrbis clang 21 + libc++,
     heap/file runtime layer, VideoOut presenter, packaging scripts) — a Litch toolchain
     candidate alongside OrbisWeb.

### 17.2 Supporting references

4. **direct-stream-ps5 (ChillQuant)** — a modern PS5 resolver
   https://github.com/ChillQuant/direct-stream-ps5
   - `resolver.py`: regex extraction for MediaFire/Pixeldrain/Google Drive/etc.,
     per-domain Referer headers, a single-connection host list, `NeedsBrowser`
     hints (Vikingfile = Turnstile), multipart file detection.
     Proof that the MediaFire pattern works with plain HTTP fetch.

5. **Remote PKG Installer (flatz)**
   https://github.com/flatz/ps4_remote_pkg_installer
   - `installer.c`: `sceAppInstUtilInitialize`, BGFT task registration
     (`sceBgftDownloadRegisterTask` + an HTTP `contentUrl`), the `AppExists` check.
   - `pkg.c`/`sfo.c`: pkg header parsing (content-id, title, icon).

6. **OpenOrbis PS4 Toolchain** (alternative stock toolchain)
   https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain
   - The `libSceAppInstUtil` headers (`sceAppInstUtilAppInstallPkg`), network/pad/render
     samples, ports (curl, openssl, zlib, expat).

7. **GoldHEN**
   https://github.com/GoldHEN/GoldHEN — the enabler that lets homebrew fpkg files be installed.

### 17.3 Upstream & external APIs

8. **aria2 upstream** — https://github.com/aria2/aria2 (release 1.37.0 as used by OrbisWeb) · option & RPC documentation: https://aria2.github.io/manual/en/html/
9. **Telegram Bot API** — https://core.telegram.org/bots/api (`getMe`, `getUpdates` long-polling, `sendMessage`, `editMessageText`, `answerCallbackQuery`)
10. **Pixeldrain API** — the `https://pixeldrain.com/api/file/<id>` and `/api/list/<id>` endpoints
11. **MediaFire API 1.5** — `https://www.mediafire.com/api/1.5/folder/get_info.php`, `.../folder/get_content.php` (as used by MLTB)
12. **VikingFile API** — https://vikingfile.com/api (upload & file metadata only; no download endpoint — the basis for the `NeedsBrowser` decision)
13. **cJSON** — https://github.com/DaveGamble/cJSON (single-file JSON parser)
14. **Dear ImGui** — https://github.com/ocornut/imgui (optional, renderer decision)
15. **libarchive** — https://www.libarchive.org (optional, archive/multipart backlog)

---

## 18. Open decisions

| # | Decision | Options | Deadline |
|---|---|---|---|
| D1 | Target firmware + GoldHEN | **LOCKED: 11.00 + latest GoldHEN (support up to 14.02)** | Done — project owner, 11 Dec 2026 |
| D2 | Toolchain | **Stock OpenOrbis** (proven end-to-end in S1, 11 Dec 2026) | Done — Spike S1 |
| D3 | UI render backend | **OpenOrbis-sample VideoOut pattern** (proven to render in Phases 0/S1) | Done — Spike S1 |
| D4 | Final title-ID & application name | **LOCKED: app name `Litch`, title-ID `LTCH00001`, content-ID `IV0000-LTCH00001_00-LITCH00000000000`, version `1.01`** (replaces `PKGD00001` placeholder) | Done — Phase 10 / Release 1.0.1 |
| D5 | License & distribution form | **Project code MIT (`LICENSE`); aria2 GPLv2 obligations fulfilled via pinned tarball + build scripts; third-party notices in user guide** | Done — Phase 10 |
| D6 | Torrent/magnet | **Post-1.0 backlog; not included in 1.0** | Done |

---

## 19. Definition of Done

**The MVP is met when all of the following hold on the target test console:**

- [x] Litch is installed as an fpkg, opens from the home screen, and its three UI tabs can be navigated with the pad.
- [x] Initial setup with only a phone + PS4: the bot created via BotFather, token entered via the web configuration page or IME, `/pair` successful, connection test green.
- [x] From Telegram, send example **direct `.pkg`** and **MediaFire** links — both resolve & download to `/data/Litch/downloads` with correct progress in the UI and on Telegram. *(Pixeldrain/Vikingfile handlers were removed under direct-link-first; their direct links still work via the generic resolver.)*
- [x] A pasted direct link from the browser downloads successfully via the generic resolver; anti-bot host pages are not resolved.
- [x] Pause/resume from the UI and Telegram works; the application is force-closed mid-download → reopened → the download continues to completion.
- [x] Completed files are verified against the `.pkg` header; automatic install works via the BGFT storage task on the original file (no copy), with the Move file... + Package Installer fallback documented.
- [x] No token/secret appears in logs, on screen, or inside the fpkg contents.
- [x] The §15.2 QA matrix is ticked (or its risk acceptance is written down in `docs/qa-matrix.md`).
- [x] The user guide + `docs/spike-checklist.md` are final and available in the repo.

---

## 20. Appendix

### 20.1 Phase dependency tree

```
Phase 0 ─► Phase 1 (S1 aria2) ─► Phase 2 (skeleton) ─► Phase 3 (manual download)
                                               │
                        Phase 4 (persistence) ─┴─► Phase 5 (Telegram)
                                               │
                        Phase 6 (resolver) ────┘
                        Phase 7 (installer)  [S2 parallel since Phase 4]
                        Phase 8 (Settings UX)
                        Phase 9 (folder/multi-file)
                        Phase 10 (packaging & release)
```

### 20.2 Example `config.json` (brief; full file: `config/config.example.json`)

```json
{
  "telegram": { "bot_token": "<from BotFather>", "allowed_chat_id": 0 },
  "download": {
    "max_concurrent": 3,
    "split": 8,
    "dir": "/data/Litch/downloads",
    "auto_install": true,
    "delete_pkg_after_install": false
  },
  "debug": {
    "debug_url": "https://github.com/bucanero/apollo-ps4/releases/download/v2.4.0/IV0000-APOL00004_00-APOLLO0000000PS4.pkg"
  }
}
```

The legacy `hosts.pixeldrain.api_key` field may still be written by the app
for schema compatibility, but it is unused since the Pixeldrain handler was
removed.

### 20.3 Glossary

| Term | Meaning |
|---|---|
| fpkg | a fake-signed homebrew PS4 package that only installs on exploited consoles |
| direct link | a ready-to-download binary-file URL (the *resolve* result from a hosting page) |
| gid | aria2's internal download ID per job |
| NeedsBrowser | planning-only resolver status: the host needs human browser interaction (e.g. Turnstile) — not shipped; users paste a direct link |
| re-resolve | resolving the original URL into a new direct link again when the old one has expired |
| save-session | aria2's queue file (`input-file`); evaluated and rejected in Spike S1 — Litch uses `job_db` + `.aria2` control files instead |
| BGFT | PS4 background file transfer service; its storage task (`RegisterTaskByStorageEx`) is Litch's working automatic-install path |
| job_db | Litch's persistent `jobs.json`, the authoritative job/resume state |
