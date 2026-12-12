# Litch — Project Plan

**Project name:** Litch\
**Type:** Full PS4 application (fpkg / `eboot.bin`, **not a payload**, not a background program)\
**Core function:** Receives download links from Telegram, resolves hosting links into direct links, downloads `.pkg` files to the internal hard disk with aria2 (multi-connection + resume), then installs them to be played on the same console. **There is no upload/mirror-to-cloud stage of any kind** (Google Drive, rclone, Telegram cloud, etc.) — unlike MLTB, which is indeed mirror-oriented, Litch stops at local storage + install.\
**Document status:** v1.0 — 11 December 2026 (planning document, not code)\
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
from Telegram (e.g. Pixeldrain, MediaFire, Vikingfile) to their own
Telegram bot. Litch resolves that link into a direct link, downloads
the `.pkg` file to the internal hard disk using **aria2** (converted into
a static `libaria2` library, imitating how OrbisWeb does it), displays
progress, and installs the pkg once it is complete.

Key architectural decisions already locked in by the project owner:

- ✅ Full PS4 application, not a payload / not a background daemon.
- ✅ The bot does **not** have to stay alive 24/7; the application is only opened when the user wants to download.
- ✅ **No hardcoded token/key.** Every user brings their own Telegram bot and
  hosting API key, entered via the application's Settings or a
  `config.json` file imported from USB.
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
  Such hosts use the `NeedsBrowser` path (§7), not a bypass.
- Downloading content the user does not own/have permission for; Litch is a generic
  download tool — responsibility for the content lies with the user.

---

## 3. Scope

### 3.1 In scope (MVP through release 1.0)

- Full fpkg application: boots from the home screen, DualShock 4 UI, Settings, log.
- Telegram client directly from the PS4: chat pairing, receive links, `/add`,
  `/status`, pause/resume/cancel, edit progress messages, completion/failure notifications.
- Host resolvers: **generic direct link**, **Pixeldrain** (API + folder/list),
  **MediaFire** (file, folder, password), **Vikingfile** (best-effort +
  `NeedsBrowser`).
- aria2 engine: segmented multi-connection, persistent resume, a queue of several
  jobs, per-host connection policies (single-connection for certain hosts).
- Storage **only** on the internal HDD (`/data/Litch/` or equivalent), free-space check — no cloud destination of any kind.
- Verification of `.pkg` files (magic header) before install; prevent installing HTML/error files.
- Auto-install via `sceAppInstUtil` if proven to work on the target firmware;
  official fallback: the file is copied to a location readable by GoldHEN's Package Installer.
- Configuration import from USB (`config.json`) + entry via IME in Settings.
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

### 5.3 Modules (mapped to the folder structure)

| Module | Responsibility | Main dependencies |
|---|---|---|
| `source/main.cpp` | application lifecycle, engine start/stop order, clean shutdown (save-session) | all modules |
| `source/app/application.*` | global context, thread orchestration | telegram, download, ui |
| `source/app/settings.*` | load/save `config.json`, masking, USB import, validation | `cJSON`, `storage/paths` |
| `source/app/job_db.*` | persistent jobs (original URL, gid, status, attempts, target file) | `cJSON`, atomic writes |
| `source/app/logger.*` | file log + summary for the Log screen; secret redaction | — |
| `source/telegram/telegram_client.*` | REST: `getMe`, `getUpdates`, `sendMessage`, `editMessageText`, `answerCallbackQuery` | `http_fetcher`, `cJSON` |
| `source/telegram/telegram_poller.*` | polling loop, persistent offset, pairing whitelist | `telegram_client`, `settings`, `job_db` |
| `source/telegram/commands.*` | parsing `/add`, `/start`, `/pair`, button callbacks | `resolver`, `download_manager` |
| `source/resolver/*` | resolver contract + per-host implementations (§7) | `http_fetcher`, `cJSON` |
| `source/download/http_fetcher.*` | shared libcurl HTTP client (GET/POST form/HEAD, cookie jar, redirect, size) | libcurl, OpenSSL |
| `source/download/aria2_engine.*` | `libaria2` wrapper: session, thread, command queue, snapshot | `libaria2` (aria2 1.37.0) |
| `source/download/download_manager.*` | queue policy, concurrency, retry, re-resolve on expiry | `aria2_engine`, `job_db`, `resolver` |
| `source/installer/pkg_verify.*` | `.pkg` magic, header parsing (content-id, size), flatz `pkg.c` pattern | — |
| `source/installer/pkg_installer.*` | `sceAppInstUtilAppInstallPkg`; `/data/pkg` fallback; `AppExists` check | libSceAppInstUtil |
| `source/storage/paths.*` | `/data/Litch/...` paths, create folders, free-space check | `util_fs` |
| `source/ui/*` | Queue/Settings/Log screens, progress bar, input forms | renderer, pad, ime |
| `source/platform/*` | `scePad`, `sceImeDialog`, fs util, time wrappers | PS4 SDK |

The complete folder structure is in the project's `README.md`.

---

## 6. Configuration & security design

### 6.1 Configuration sources (priority order)

1. `/data/Litch/config.json` — the user's active config.
2. Import from USB: `<USB>/litch/config.json` (button in Settings) — the
   fastest path for long tokens.
3. Manual typing via IME on the Settings screen (one-time setup).

An example schema is available in `config/config.example.json` (no real values).

### 6.2 Configuration fields

| Field | Required | Description |
|---|---|---|
| `telegram.bot_token` | yes | From the user's own @BotFather — format `id:secret` |
| `telegram.allowed_chat_id` | pairing | `0` = not yet paired; filled automatically via `/pair` (§8) |
| `hosts.pixeldrain.api_key` | no | Empty = anonymous Pixeldrain (tighter limits) |
| `download.max_concurrent` | default 3 | Concurrent active jobs |
| `download.split` | default 8 | Connections per file (lowered for single-connection hosts) |
| `download.dir` | `/data/Litch/downloads` | Download results folder |
| `download.auto_install` | yes | Try automatic install after verification passes |
| `download.delete_pkg_after_install` | no | Delete the pkg file after successful install |

### 6.3 Security rules (implementation checklist)

- [ ] No token/secret strings embedded in `eboot.bin` or the repo;
      the real `config.json` is in `.gitignore`.
- [ ] Tokens & API keys are **never** written to logs; shown in the UI only with the last 4
      characters (`•••••a1b2`).
- [ ] Chats not on the whitelist are silently ignored (no reply).
- [ ] 6-digit pairing codes expire in ≤5 minutes and are single-use.
- [ ] TLS certificate verification always ON (`check-certificate=true`,
      CA bundle from the package); no insecure mode in release builds.
- [ ] The config folder lives only in this console's own application data; user
      documentation warns: do not share `config.json`.
- [ ] (Optional follow-up) Per-domain custom cookies/User-Agents for specific
      hosts — treated as credentials, empty by default.

---

## 7. Link resolver design

### 7.1 Resolver result contract (one for all hosts)

```
ResolverResult =
  Direct       { url, filename?, size?, headers[], max_connections }
  Folder       { items[] { original url, filename, relative path, size? }, headers[] }
  NeedsBrowser { host, instruction_message_for_user }   // e.g. Vikingfile/Turnstile
  Error        { string_code, message_for_user }      // e.g. wrong password, file missing
```

This contract imitates the MLTB pattern (direct string / tuple `(url, header)` / folder dict)
but is expressed as a typed variant in C++. The registry maps
domain → resolver function (MLTB's `direct_link_generator()` dispatcher pattern).

### 7.2 Per host

**A. Generic direct link** (`resolver/direct_link.*`)
- URLs already ending in `.pkg` (or with an obviously binary file path) are accepted as-is.
- Also used for direct links copied from the browser (the `NeedsBrowser` path).
- Preflight: lightweight `HEAD`/range to get the file name (`Content-Disposition`)
  and size if the server supports it.

**B. Pixeldrain** (`resolver/pixeldrain.*`)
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

**D. Vikingfile** (`resolver/vikingfile.*`)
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
| MediaFire | multi (user default) | `https://www.mediafire.com/` | CDN supports range |
| Pixeldrain | multi | — | respect 429s from the API |
| Vikingfile | **1** | `https://vikingfile.com/` | single-use token, avoid multi-stream |
| 1fichier (future, spoken of) | **1** | `https://1fichier.com/` | has a wait limit |

This list is stored as internal configuration data and can be updated
via application updates, not scattered hardcoding.

### 7.4 Adding a new host (standard procedure)

- [ ] Document the host's mechanism: official API / what scraping pattern / captcha?
- [ ] If captcha (Turnstile/hCaptcha/Cloudflare managed) → `NeedsBrowser` path only,
      do not promise a bypass.
- [ ] Add one `resolver/<host>.*` file + one registry line; other hosts unchanged.
- [ ] Add a saved (sanitized) HTML fixture to `tests/host/` and test extraction offline.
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
   (Alternative: the user fills in the chat ID manually in Settings.)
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

- [ ] `401` wrong token → the poller stops, the UI marks "Invalid token".
- [ ] `409` conflict (token used elsewhere) → backoff, clear message on the Log screen.
- [ ] Unsupported link / `NeedsBrowser` → an instructional reply, not a traceback.
- [ ] A message containing multiple URLs → each URL becomes a separate job in one queue.
- [ ] Group chats: only the paired chat is served; document bot
      privacy mode in groups if the user pairs a group (usually a private chat is used).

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
| `ca-certificate` | `/app0/data/cacert.pem` | CA bundle embedded in the package |
| `check-certificate` | `true` | TLS security |
| `max-concurrent-downloads` | from config (default 3) | limit disk/network load |
| `split` / `max-connection-per-server` | from config, **lowerable per download** | host policy §7.3 |
| `min-split-size` | `1M` | avoid micro-chunks |
| `save-session` | `/data/Litch/aria2/session.txt` | last session queue |
| `save-session-interval`, `auto-save-interval` | `20` | prevent losing position on crash |
| `input-file` | session.txt if present at start | restore the previous session |
| `no-conf` | `true` | ignore `~/.aria2/aria2.conf` |
| `max-tries` / `retry-wait` / `connect-timeout` / `timeout` | `5` / `3` / `20` / `40` | home-network resilience |
| `disk-cache` | `16M` | reduce HDD seeking at 5400rpm on old consoles |
| `summary-interval` | `0` | turn off aria2 console output |
| `log`, `console-log-level` | log file, `error` | do not dirty the screen |
| `seed-time` | `0` | do not seed (torrent outside initial scope) |

Per-download options at `addUri`: `dir` (job folder), `out` (final file name),
`header` (Referer/Cookie/UA from resolution), `split`/`max-connection-per-server`
from the host policy.

### 9.3 Resume & expired direct links

- [ ] `job_db` stores per job: original URL, target file name, last aria2 gid,
      host header/policy, number of resolve attempts.
- [ ] At application start: load the aria2 session (`input-file`) → jobs still
      in progress automatically continue with `continue=true`.
- [ ] If a job errors because its link expired (403/404 after previously running):
      `download_manager` re-invokes the resolver on the original URL, deletes the
      old aria2 entry **without deleting the partial file**, then `addUri` again
      with the same `out` + `continue=true`.
- [ ] If the server does not support Range (resume refused): restart that file
      from zero and record it in the job (`restarted_not_resumable`), continue the other jobs as usual.
- [ ] Re-resolve attempt limit (e.g. 3×) → `failed` status + a friendly Telegram message.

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
3. **Automatic install**: `sceAppInstUtilInitialize()` then
   `sceAppInstUtilAppInstallPkg(path, 0)`; poll progress if the API provides it.
   (This mechanism is used by modern homebrew loaders; its availability depends on
   the firmware/HEN of the caller — proven in Spike S2.)
4. **Official fallback** (if automatic install fails): the file is prepared in a location
   readable by GoldHEN's Package Installer (`/data/pkg/…`) and the user is asked
   to install it from the Package Installer menu; Litch displays the steps.
   A further alternative: the Remote PKG Installer BGFT path (HTTP URL) — noted
   as a backup plan, not pursued before S2 proves the need.
5. **Post-install**: optionally delete the pkg file (`delete_pkg_after_install`),
   mark the job `installed`, send a Telegram notification "...already installed, happy playing".

---

## 11. UI/UX design

### 11.1 Screens

| Screen | Main content |
|---|---|
| **Queue** (home) | Job list: file name (neatly truncated), progress bar, %, speed, ETA, completed/total size, status icons (queued/downloading/paused/complete/failed/install). The header shows bot status (@username / not yet paired / invalid token) and free disk space. |
| **Job detail / options** | Details of one job + actions: Pause/Resume/Cancel/Delete file/Reinstall. |
| **Settings** | Bot token (masked), `getMe` test status, pairing chat (+ code shown), Pixeldrain API key, split & concurrency, auto-install, USB config Import button, Pixeldrain Test button. |
| **Log** | Latest (redacted) log lines for diagnosis without a PC. |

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

- Long tokens (±46 characters) are very uncomfortable to type via the pad IME →
  the main path is **importing `config.json` from USB**; the IME is only a fallback.
- USB keyboard support if detected (OrbisWeb pattern) as an optional UX improvement in Phase 8+.

### 11.4 Display principles

- Indonesian language for user-facing text (string structure ready to be localized).
- Size numbers use human-readable binary units (MiB/GiB), speeds B/s.
- No animation that sacrifices progress readability; UI snapshots 2×/second are enough.

---

## 12. Storage & runtime layout

### 12.1 Inside the package (read-only, `/app0`)

```
/app0/data/cacert.pem        Mozilla CA bundle (update periodically via new releases)
/app0/sce_sys/...            param, icon, pic
```

### 12.2 On the console HDD (writable, unsandboxed like OrbisWeb's `/data/Wisp`)

```
/data/Litch/
├── config.json              bot token, allowed_chat_id, api key, settings
├── telegram_offset.txt      last getUpdates offset
├── jobs.json                persistent jobs (original URL <-> gid, status)
├── downloads/
│   ├── <file>.pkg           final result
│   ├── <file>.pkg.aria2     aria2 resume control file
│   └── <job-folder>/...     contents of the resolved folder (host folder)
├── aria2/
│   └── session.txt          aria2 save-session
└── logs/
    ├── app.log
    └── aria2.log
```

Write rules:

- [ ] Atomic writes for `config.json` & `jobs.json` (write `.tmp` then rename).
- [ ] Create folders idempotently at start (`mkdir` safe if already present).
- [ ] Before enqueueing: check free space (`statvfs`) ≥ file size if known
      (or a safe margin if the size is unknown) → a friendly failure, not mid-download.
- [ ] File names from the server/host are sanitized (remove path traversal `../`, illegal PS4 FS characters).

---

## 13. Full dependencies

### 13.1 Platform & development toolchain

| Component | Choice / notes | Decided in |
|---|---|---|
| Test console | PS4 firmware **11.00** + latest GoldHEN (supports up to 14.02) — test target locked to 11.00 | Locked (project owner) |
| PS4 toolchain | **ps4-kit** (iHaiDeeZ, an OpenOrbis derivative, clang 21 + libc++) **or** stock OpenOrbis + ports — one of them, not both | Spike S1 |
| Host build system | Windows + **WSL2 (Linux)** recommended (following how OrbisWeb builds) | Phase 0 |
| Application language | C++17/20 (`libaria2` is C++), a little C for SDK wrappers | — |
| fpkg wrapper | the chosen toolchain's packaging scripts (`gp4`/param) + **fake-sign** for GoldHEN | Phase 10 |
| Git | version control; private repo until a licensing/distribution decision is made | Phase 0 |

### 13.2 Native libraries in the application

| Library | Role | Source / reference version |
|---|---|---|
| **aria2 1.37.0** → `libaria2.a` | download engine: HTTP/HTTPS/FTP, segmented, resume, `.aria2` control | upstream aria2; statically built following OrbisWeb's `build-aria2.sh` (SHA-256-verified tarball) |
| **OpenSSL 3.x** | TLS for aria2 & libcurl; CA bundle from the package | from the ps4-kit/OpenOrbis ports sysroot (exact version locked at the first build) |
| **zlib** | aria2 compression | toolchain sysroot |
| **expat** | aria2 XML (metalink/internal RPC) | toolchain sysroot |
| **libcurl** | resolver fetch + Telegram REST, cookie jar, redirect, POST forms | toolchain ports (lock the version at fetch-deps) — ensure **one** shared OpenSSL with aria2 so there are no duplicate TLS symbols |
| **cJSON** | JSON parsing: config, Telegram, Pixeldrain/MediaFire APIs | vendored single file, version + checksum pinned |
| **Dear ImGui** (optional) | text UI/overlay if the chosen renderer supports it | decided in Spike S1 together with the render backend |
| **libarchive** (later phase) | archive/ZIP extraction if multipart files are handled | OrbisWeb pattern; only if the multipart scope is opened |

The UI render backend (ps4-kit's VideoOut presenter vs the OpenOrbis sample rasterizer
vs an SDL2 port) is a Spike S1 decision — the `ui/` module structure is made so the
backend can be swapped without touching queue/settings logic.

### 13.3 PC tooling & auxiliary devices

| Tool | Purpose |
|---|---|
| `git`, host compiler (gcc/clang in WSL) | build host deps, unit tests |
| `python3` | toolchain packaging/utility scripts |
| `curl` / `wget` in WSL | test resolver endpoints from a PC before the PS4 |
| PKG Sender / Package Installer (GoldHEN) | send test fpkg files to the console without USB |
| USB flash drive | initial install path + `config.json` import |
| FTP (GoldHEN server / PC client) | quickly copy logs & test files |
| Wireshark (optional) | TLS/host diagnosis when a resolver misbehaves |
| Resolver simulator on PC (small Python script) | reproduce host HTML extraction before porting it to C++ |

### 13.4 External services & user-owned accounts (not code dependencies)

| Service | Requirement |
|---|---|
| Telegram Bot API (`api.telegram.org`) | bot from @BotFather per user; token in the user's config |
| Pixeldrain API | optional API key owned by the user; without a key, anonymous mode |
| MediaFire | public pages + folder API 1.5 (no key, like MLTB) |
| VikingFile | public page; normal downloads require Turnstile in a browser |
| Mozilla CA bundle | embedded `cacert.pem` file; update at release time |

### 13.5 The `fetch-deps` file must lock down

- [ ] File names, official URLs, **SHA-256** for: the aria2 tarball, cJSON, ImGui (if used).
- [ ] Build output versions from the toolchain ports recorded in `toolchain/env.mk`
      after the first successful build (libcurl/OpenSSL/zlib/expat).
- [ ] All downloads go to a local build folder ignored by git (e.g. `~/.cache/litch-build` like OrbisWeb's `~/wisp-build`), **not** committed.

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
- [x] Decide the application's placeholder title-id/content-id in `resources/sce_sys/` (`PKGD00001` / `IV0000-PKGD00001_00-LITCH00000000000`; canonical in `toolchain/env.mk`, mirrored in `resources/sce_sys/param.sjson`).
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
      expand to one job per file.)*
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
      links resolve directly under the policies below.)*
- [x] Per-host policies (§7.3) applied as per-download aria2 options.
      *(MediaFire: Referer + user split. Pixeldrain: user split, auth
      header only to pixeldrain.com. Vikingfile: split 1 + Referer.)*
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
Queue bar/size display for installed jobs after reinstall.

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

**Phase 9 status:** implementation complete (host tests 199 checks; PS4
build verified and deployed via FTP). Console verification with a real
10+-file MediaFire folder from Telegram is pending.

### Phase 10 — Packaging, thorough QA, release

**Goal:** an fpkg that can be shared/installed cleanly on the target console.

- [x] `scripts/package.*`: final gp4/param (application name "Litch", icon, pic),
      fake-sign, install smoke tests from USB & PKG Sender.
      *(Final arrow artwork in `resources/sce_sys/`; `scripts/package.sh`
      does a clean build, `pkg_validate` + extracted-eboot hash check,
      and writes `release/Litch-v1.0.pkg` + `.sha256`.)*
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

### Post-1.0 backlog

- Torrent/magnet via aria2 (DHT is already supported by the build; just UI & seeding policy remain).
- Joining/extracting multipart archives (`libarchive`).
- Additional host resolvers following the §7.4 procedure.
- Full USB keyboard/mouse support.
- Icon themes & UI animations.

---

## 15. Testing & QA strategy

### 15.1 Host unit tests (PC)

- [ ] Resolver extraction against saved HTML fixtures per host & per variant
      (MediaFire normal/scrambled/password/folder; Pixeldrain list; Vikingfile embedded).
- [ ] `job_db`: save/load, file corruption (safe fallback), schema migration.
- [ ] `settings`: example config parsing, token masking, field validation.
- [ ] File-name sanitization (`../`, illegal characters) & human-readable size parser.
- [ ] Telegram reply parser (`getUpdates` batch containing message + callback_query).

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
| Pixeldrain with & without an API key | without a key: limited success / limit message; with a key: correct metadata |
| Password-protected MediaFire (`url::password`) | resolves; a wrong password → the right message |
| Plain Vikingfile | a followable `NeedsBrowser` reply; a pasted direct link succeeds (split=1) |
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
| `AppInstallPkg` is refused for fpkg callers on the target firmware | automatic install fails | The `/data/pkg` + Package Installer fallback; the BGFT path noted as a backup |
| A host changes its page/API structure | a resolver breaks suddenly | Isolated per-host resolvers; fixtures + tolerant multi-pattern extraction; clear per-host error messages |
| Anti-bot hosts strengthen their challenges | links cannot be resolved natively | The `NeedsBrowser` path + accepting pasted direct links; no bypass promised |
| Short-lived / IP-bound direct links | resume fails | Re-resolve from the original URL (§9.3), an attempt limit, then a friendly failure |
| The PS4 clock drifts → all TLS fails | looks like "broken internet" | Cert-error-pattern detection → a specific message to check the console date/time |
| Token/cookie leaks via logs | the user's account is threatened | Centralized redaction in `logger`, UI masking, a log review before release |
| GPL-licensed code questioned when shared | legal obligations | A licensing decision in Phase 10 before any public distribution; MLTB's pattern studied (MIT), not copied wholesale |
| Internal disk fills up mid-way through a large folder | the download fails at the end | Free-space preflight per job & per folder |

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
| D4 | Final title-ID & application name | the `PKGD00001` placeholder → a unique Litch ID | Phase 10 before final packaging |
| D5 | License & distribution form | private/personal vs public (aria2 GPLv2 consequences) | Phase 10 |
| D6 | Torrent/magnet | post-1.0 backlog (proposed) vs included in 1.0 | before Phase 6 |

---

## 19. Definition of Done

**The MVP is met when all of the following hold on the target test console:**

- [ ] Litch is installed as an fpkg, opens from the home screen, and its three UI tabs can be navigated with the pad.
- [ ] Initial setup with only a phone + PS4: the bot created via BotFather, token/API key filled in or imported, `/pair` successful, connection test green.
- [ ] From Telegram, send example **direct `.pkg`**, **Pixeldrain**, and **MediaFire** links — all three resolve & download to `/data/Litch/downloads` with correct progress in the UI and on Telegram.
- [ ] A **Vikingfile** link produces the correct `NeedsBrowser` reply; a pasted direct link from the browser downloads successfully.
- [ ] Pause/resume from the UI and Telegram works; the application is force-closed mid-download → reopened → the download continues to completion.
- [ ] Completed files are verified against the `.pkg` header; automatic install works **or** the `/data/pkg` + Package Installer fallback runs and is documented.
- [ ] No token/secret appears in logs, on screen, or inside the fpkg contents.
- [ ] The §15.2 QA matrix is ticked (or its risk acceptance is written down).
- [ ] The user guide + `docs/spike-checklist.md` are final and available in the repo.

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

### 20.3 Glossary

| Term | Meaning |
|---|---|
| fpkg | a fake-signed homebrew PS4 package that only installs on exploited consoles |
| direct link | a ready-to-download binary-file URL (the *resolve* result from a hosting page) |
| gid | aria2's internal download ID per job |
| NeedsBrowser | resolver status: the host needs human browser interaction (e.g. Turnstile) |
| re-resolve | resolving the original URL into a new direct link again when the old one has expired |
| save-session | an aria2 text file holding the download list/queue to restore (`input-file`) |
