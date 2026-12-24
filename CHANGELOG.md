# Changelog

All notable changes to Litch are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.1.0] - 2026-12-24

### Added
- Web control: the phone pages are now a real control surface behind a
  login. Scan the QR code in Settings and log in with the 6-digit web
  code shown on the TV (rotates every 5 minutes). The dashboard adds
  links and controls jobs (pause/resume/install/retry/move/delete)
  with live progress; Settings and Log pages follow. All pages update
  in place - saving settings, testing the bot, and job actions no
  longer reload the page, and external changes (TV, Telegram) appear
  via adaptive polling.
- Speed limit in Settings (TV and web): caps the total download speed
  of the aria2 queue in Mbps so downloads do not use up the home
  bandwidth. Presets plus custom values; applies immediately to
  running downloads. Background install (system service) and the
  Speed test are deliberately not limited.
- Rootz.so handler via its stable proxy-download endpoint.

### Changed
- The old token-in-URL web addresses (`/c/<token>/`) no longer work:
  open the address from the QR code and log in with the web code.
- Resolver retries a refused preflight with a site Referer, rejects
  bare host links early with a clear message, and the app log tails in
  automatic error reports filter out Telegram poll noise.

### Fixed
- Background install reads the .pkg header with the resolved per-host
  headers (Referer guaranteed).
- Telegram deliveries rejoin .pkg links broken by spaces before
  queueing them.

### Security
- Web login codes are never logged; sessions are HttpOnly cookies with
  CSRF protection on every action, and login attempts are rate-limited
  per code.

## [1.0.4] - 2026-12-19

### Added
- Background install: an optional mode that hands resolved `.pkg` links to the
  console's system install service (BGFT HTTP task) instead of the aria2
  queue, so the transfer keeps running after Litch closes (Notifications >
  Downloads) - and keeps running in Rest Mode. The task id is stored in
  `jobs.json`; progress shows in the Queue while Litch is open and the job can
  be cancelled or re-attached after a restart. Falls back to the normal
  download when the system refuses. Proven end-to-end on console (26 MB
  package downloaded and installed by the service; a signed URL downloaded
  and installed a game while Litch was closed).
- A disclaimer dialog (English/Indonesian) when enabling Background install:
  closing Litch from the home screen during a transfer can crash the PS4
  (exit via Options instead), not every host is supported (unsupported links
  fall back to aria2), and speed may drop in Rest Mode.
- Animated closing screen: the exit progress bar advances with each real
  shutdown stage.

### Changed
- Update packages are detected (`isApp=0`) and left for GoldHEN Package
  Installer (message points at `/data/pkg`); Litch's own install chain no
  longer touches them, because AppInstUtil/BGFT corrupt an installed title
  when fed a patch.
- Exit now uses `sceSystemServiceLoadExec("exit")` (Apollo's pattern) instead
  of returning from `main`, fixing the CE-34878-0 error on exit.
- Telegram update notification no longer points at a Settings row that was
  removed.

### Fixed
- Background install jobs stayed in "Installing" after the download finished;
  completion is `AppExists` again, valid because background install is now
  limited to not-yet-installed titles.
- Background install wrongly reported "installed" for updates before the
  system finished installing them (`AppExists` is always true for an update).
- Background install falls back to the normal aria2 download when the system
  installer rejects the package as unsupported (`0x80990079`, typically an
  update of an installed app) instead of leaving the job in an error state.
- Removed the content-id BGFT task cleanup: it could unregister the base
  app's live install task (game and update share one content id) and left a
  title corrupted.

### Security
- Signed-URL query strings are stripped from logs, and curl verbose logging
  records response headers only (never the outgoing request).
- Host test enforces that every translation keeps the English printf
  placeholders (format-string mismatches are undefined behaviour).

## [1.0.3] - 2026-12-18

### Added
- UI localization (i18n) with English and Bahasa Indonesia: the Language row
  in Settings switches immediately and covers the TV interface, the Telegram
  bot messages and the web configuration page. English source strings are
  the lookup keys with safe fallback; log lines, persisted job statuses and
  technical identifiers stay English for stable diagnostics.

### Changed
- Settings page redesigned: grouped sections (Telegram, Downloads,
  Interface, Tools), labels in a left column with values aligned at a fixed
  tab stop, and a single action hint for the selected row instead of inline
  hints on every row.
- Speed tab results and Log page tidied to the same row system: aligned
  two-column results, truncated log lines, and warnings/errors color-coded.

### Fixed
- Settings navigation skipped the Download storage row (the field order
  differed from the display order).
- Web configuration: bot tokens pasted together with BotFather text,
  backticks or invisible characters are recovered before validation; a
  rejected save keeps the typed values; 400 responses carry clearer
  messages.
- Web configuration pairing help stayed English in Indonesian mode
  (catalog key did not match the HTML-escaped source string).

## [1.0.2] - 2026-12-17

### Added
- Auto updater: on start (toggle in the web form, on by default) Litch asks
  GitHub for the latest release and, when a newer one exists, shows a
  startup dialog ("New version available. Download it now?", Apollo Save
  Tool's model). Downloading goes through the normal queue into
  `/data/pkg/` and the package is verified as a Litch package; a second
  dialog then tells you to install it from GoldHEN Package Installer.
  Litch never installs its own update while running (the console refuses:
  the AppInstUtil path terminates the app and BGFT answers
  `0x80990088`). Update notifications also reach the paired Telegram chat.
- Automatic error reports: when a download, resolve, or install fails,
  Litch sends the application log to the paired Telegram chat as a
  `.log` document with a caption (file name, status, and instructions to
  forward it to `@d_fordlalatina`). The report includes the Litch
  version, console firmware version, storage target, job details, and
  the tails of `aria2.log` and `app.log`. At most three per session.
- Speed test tab: measures console download throughput in discard mode
  (nothing written to disk) with four profiles - HTTPS and HTTP, each
  many-connection (your Split setting) and single-connection - downloading
  the same large file from Debian's mirror pool, with live readings and
  per-profile session results logged to `app.log`.
- Download storage target: pick the disk downloads are stored on (internal
  storage or an attached USB disk) in Settings or the web form. The user
  chooses the disk only; Litch fixes the directory layout
  (`/data/Litch/downloads` or `/mnt/usbN/Litch/downloads`) and each job
  remembers its own disk, so switching targets never misdirects existing
  jobs. Automatic install works in place from either disk (verified live
  from USB exFAT on Dec 17, 2026).

### Changed
- Automatic install no longer copies the package to `/data/pkg/`: after the
  refused `AppInstallPkg` attempt, the BGFT storage task registers directly
  on the downloaded file's physical path. This removes a full extra copy of
  every package (disk space and write time) and ungates BGFT from copy
  success. On failure the file remains in the download folder; the manual
  fallback is Move file... (rename) to `/data/pkg/` + Package Installer.
  Verified live on the Apollo debug package (Dec 17, 2026): BGFT registered
  directly on `/user/data/Litch/downloads/...` and completed, with no file
  created in `/data/pkg/`.

## [1.0.1] - 2026-12-15

### Added
- Queue overhaul: icon grid plus detail overview with the extracted PKG icon,
  file name, progress, speed, size, status, and a per-job event log.
- Status-aware Triangle action menu on the Queue tab: Pause/Resume,
  Install/Reinstall, Retry, Move file… (directory IME prefilled with
  `/data/pkg`), Delete, and Add from Debug URL.
- Moving a settled job's file with rename or stream-copy fallback, persisted
  as `moved_path` in `job_db`.
- Real PKG icons resolved from `appmeta`, installed `app.pkg`, `/data/pkg`,
  or the downloaded file, persisted via content-id/title-id in `job_db`.
- Telegram progress cards with an English owner template and a system block
  (disk, aggregate speed, uptime, total); sender username parsed from updates.
- Install queue statuses: `waiting_install` while queued and `installing` only
  when the single install worker runs the job.

### Changed
- Release identity set to title-ID `LTCH00001` / content-ID
  `IV0000-LTCH00001_00-LITCH00000000000`, version `1.01`, with artwork from
  `docs/Litch.png` generated into `icon0.png` / `pic0.png` by
  `scripts/gen-artwork.py`.
- Modal action menu freezes the scene through a renderer frame snapshot and
  redraws only its panel for smooth navigation; glyph cache added for smooth
  menu navigation.
- IME text buffers use UTF-16 with the caller's title; after abort the dialog
  waits for status to leave RUNNING before `sceImeDialogTerm()`, and Init
  retries once after a stale Term.
- Cancel from the action menu also dequeues pending installs.

### Fixed
- Skip the PNG signature before the chunk walk when extracting in-package
  icons (every icon previously failed to load).
- Use `-I` (not `-isystem`) for project headers so `-MMD` tracks them and
  incremental builds do not mix stale objects after header layout changes
  (could crash with CE-34878-0).

## [1.0] - 2026-12-12

### Added
- Full PS4 homebrew application (fpkg / `eboot.bin`) for firmware 11.00 with
  GoldHEN, built with the stock OpenOrbis toolchain and WSL2.
- Download engine based on static `libaria2` 1.37.0 with segmented downloads,
  pause/resume, `.aria2` control files, and a periodic pause/unpause flush
  cycle; `job_db` (`jobs.json`) is the authoritative resume state.
- Queue, Settings, and Log screens rendered with VideoOut and FreeType,
  a 5 ms pad sampling thread with latched button edges, and a selectable
  Settings form with IME text input.
- Settings persistence at `/data/Litch/config.json` with secret masking and
  log redaction; Debug URL for manual test downloads.
- Free-space precheck through raw FreeBSD `statfs` syscalls after leaving the
  app sandbox via GoldHEN syscall 500; CA bundle copied before the sandbox
  escape.
- Direct-link-first resolvers: MediaFire (normal, scrambled, password-protected
  via `url::password`, recursive folders through folder API 1.5) and a generic
  direct resolver (HEAD/Range preflight accepting `.pkg` or
  `application/octet-stream`).
- MediaFire folder expansion into one job per file in a shared subfolder with
  sanitized collision-free names; multipart parts (`.001`, `.partN`) detected
  and ordered; folder summary sent to Telegram.
- Telegram integration with a per-user bot token, 6-digit pairing code
  (5-minute expiry, single use), whitelisted chat only, persistent offset,
  multi-link messages, `/status`, `/pause|/resume|/cancel`, inline buttons,
  progress edits, and final notifications.
- Automatic installation after PKG magic/header verification (`pkg_verify`):
  `AppInstallPkg` attempt, `/data/pkg/` copy retry, and BGFT storage task
  (`RegisterTaskByStorageEx`) as the working automatic path; `/data/pkg` copy
  and Package Installer instructions as fallback; startup detection of manual
  installs via `AppExists`.
- LAN web configuration server on port 8080–8084 with a per-launch URL token,
  QR code shown on the Settings screen, phone form for all settings, and
  immediate apply (Telegram reconnects when the token changes); USB config
  import dropped.
- Release packaging: `scripts/package.sh` validates the `.pkg` and extracted
  `eboot.bin` hash, writes `Litch-v1.0.pkg` plus `.sha256`, MIT license, user
  guide, QA matrix, and reference/spike documentation.
- Host unit test suite covering settings, job DB, resolvers, MediaFire
  parsers, Telegram commands/parsing, multipart ordering, and utility helpers.

### Changed
- Direct-link-first policy: Pixeldrain, Vikingfile, and Mocha host handlers
  removed; unsupported host pages are not resolved and users paste a
  browser-copied direct link instead.
- Project and all documentation are in English; build artifacts and
  dependency caches stay outside the repository.
- Host unit test suite expanded to 245 checks, including PKG verification,
  QR encoding, and job menu mapping.

### Security
- No hardcoded credentials; TLS certificate verification always on; tokens
  and API keys masked in UI and never written to logs; URL passwords redacted
  at every log site.
