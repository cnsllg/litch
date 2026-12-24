# Litch user guide

Litch is a homebrew PS4 application (firmware 11.00 with GoldHEN) that
downloads `.pkg` files to the internal HDD and installs them. You send
links from Telegram; Litch resolves them, downloads with aria2
(segmented and resumable), verifies the package, and installs it —
all while Litch stays open. Nothing is uploaded to any cloud service:
files live only on your console.

## Contents

- [Requirements](#requirements)
- [Installing Litch](#installing-litch)
- [First setup: create your bot](#first-setup-create-your-bot)
- [Configure from your phone (web page)](#configure-from-your-phone-web-page)
- [Pairing](#pairing)
- [Adding downloads](#adding-downloads)
- [Pad controls](#pad-controls)
- [Telegram commands](#telegram-commands)
- [Automatic error reports](#automatic-error-reports)
- [Updates](#updates)
- [Speed test](#speed-test)
- [How installation works](#how-installation-works)
- [Settings reference](#settings-reference)
- [Files on the console](#files-on-the-console)
- [Troubleshooting](#troubleshooting)
- [Security notes](#security-notes)
- [Third-party notices](#third-party-notices)

## Requirements

- A PS4 on firmware **11.00** with the latest GoldHEN.
- Your own Telegram bot (created with @BotFather, see below) — Litch
  ships with no credentials of any kind.
- A phone on the same Wi-Fi/LAN for Telegram and web configuration.
- Enough free disk space (the Queue tab header shows free space).

## Installing Litch

1. Copy `Litch-v1.1.0.pkg` to the console any way you like: FTP into
   `/data/pkg/`, USB drive, or a PKG sender tool.
2. On the PS4, open GoldHEN **Package Installer** and install it.
3. Launch **Litch** from the home screen.

Upgrading later works the same way: install the new `.pkg` over the
old one. Your configuration and job queue in `/data/Litch/` are kept.

## First setup: create your bot

1. In Telegram, open a chat with **@BotFather**.
2. Send `/newbot` and follow its questions (bot name and username).
3. BotFather replies with your **bot token** — a long string like
   `123456789:AA...`. Treat it like a password.

## Configure from your phone (web page)

1. Open Litch and go to the **Settings** tab.
2. On the right side you see a **QR code**, the web address, and a
   6-digit **web code** with a countdown. Scan the QR code with your
   phone camera.
3. Log in with the web code from the TV screen (it rotates every
   5 minutes). The main page is the **dashboard**: add links (one per
   line) and control downloads with the same actions as the TV Queue
   menu. Progress updates live without reloading the page. The
   **Settings** tab holds the configuration:
   - **Bot token** — paste the token from BotFather. Its format is
     validated before saving.
   - **Test bot connection** — checks the token against Telegram and
     shows your bot's @username.
   - **Max concurrent / Split** — download parallelism. Changes apply
     on the next app start.
   - **Speed limit** — caps the total download speed in Mbps so
     downloads do not use up your home bandwidth (`0` = unlimited).
     Applies immediately; background installs are not limited.
   - **Auto-install** — install automatically after each verified
     download.
   - **Delete pkg after install** — remove the downloaded file after a
     successful install.
   - **Debug URL** — the manual test link used by the Triangle menu
     on the Queue tab.
4. Press **Save settings** — the page stays put and a banner confirms
   the save (likewise on the TV). If the token changed, the Telegram
   connection restarts automatically.

You can make the same changes on the TV: select a Settings row with
Up/Down, press Cross to edit/toggle, Left/Right to adjust numbers.

## Pairing

1. Send any message (for example `/start`) to your bot from Telegram.
2. The bot replies that it is not paired yet. A **6-digit pairing
   code** with a 5-minute countdown is shown in Litch's Settings tab
   (and on the web page).
3. Reply to the bot with `/pair <code>`.
4. From then on, only that chat can control Litch. Messages from any
   other chat are ignored silently.

## Adding downloads

Send any of these to your paired chat (or use the Triangle menu on
the Queue tab for the Debug URL):

- **Direct links** to a `.pkg` file — GitHub releases, signed CDN
  links, and direct links copied from your browser after a host's own
  verification step all work as-is.
- **MediaFire file links** — resolved automatically. For
  password-protected files, append the password to the link:
  `https://www.mediafire.com/file/...::yourpassword`
- **MediaFire folder links** — every file becomes its own job inside
  `downloads/<folder name>/`, listed in order. The bot sends a folder
  summary (file count and total size) when the download starts.
- **Multipart files** (`.001`, `.part1.rar`, …) in a folder are
  recognized and queued in part order. Joining them into a single
  file is not implemented yet.

MediaFire and Rootz.so have dedicated resolvers. Share-page links from other
hosts (especially hosts that gate downloads behind a browser
verification or Turnstile) are not resolved by the bot: open the link
in a browser, pass the verification if needed, copy the direct
download link from the browser's Downloads tab, and send that direct
link to the bot instead — it downloads through the generic direct
path.

Downloads are resumable: pause a job, close Litch, and reopen it —
the job is restored and resumes from the last pause/flush point.
Multi-connection downloads continue with as many connections as your
`split` setting.

One deliberate safety gate: after a download finishes, Litch checks
the PKG magic/header. Files that are not valid PS4 packages (HTML
error pages, `.rar`/`.deb` archives, truncated files) are marked
`failed_verify` and are **never** sent to the installer.

## Pad controls

| Tab | Buttons |
|---|---|
| Queue | **D-pad** move selection, **Triangle** open the job action menu (Up/Down select, **Cross** confirm, **Circle** back — items depend on job status: Pause/Resume, Install/Reinstall, Retry, Move file... (opens a directory input prefilled with `/data/pkg`), Delete, Add from Debug URL), **L1/R1** switch tab, **Options** exit |
| Settings | **Up/Down** select field, **Cross** edit/confirm/toggle, **Left/Right** adjust numbers, **Options** exit |
| Log | **L1/R1** switch tab, **Options** exit |

## Telegram commands

- `/add <url>` — queue a download (several URLs in one message become
  several jobs).
- Send a bare link — same as `/add`.
- `/status` — list jobs with progress (numbers match the arguments
  below).
- `/pause [number|id]`, `/resume [number|id]`, `/cancel [number|id]` —
  without an argument they act on the sensible default job (the
  downloading one, the paused one, or the newest one).
- `/help` — command summary.
- Job cards have **Pause/Resume**, **Cancel**, and **Status** buttons.
  Progress edits arrive in the same chat, followed by a final
  notification (downloaded and installed, or the failure reason).

## Automatic error reports

When a download or install fails during a session, Litch sends the
application log to your paired Telegram chat as a document (a `.log`
file) with a caption naming the file and the failure status. If you
want a bug fixed, forward that document to **@d_fordlalatina** on
Telegram. Reports are
limited (one per job, at most three per session, about 30 seconds
apart) and are never sent for jobs that already failed before Litch
started.

## Updates

Litch checks GitHub for a newer release when it starts (turn this off with
**Check for Litch updates on start** in the web form). The result appears on
the Settings tab in the **Update** row:

- `Up to date (v1.0.1)` — nothing to do.
- `v1.0.2 available (X: download)` — press Cross to queue the update; it
  downloads like a normal job into `/data/pkg/` (visible in the Queue tab).
- `Update downloaded - install it from GoldHEN Package Installer` — done
  downloading. Close Litch, open Package Installer, and install the file.

Litch never installs its own update while running: the console's install
service refuses to update the app that is currently executing. Installing
from Package Installer is the one manual step.

## Speed test

The **Speed** tab (L1/R1 to cycle tabs) measures this console's download
throughput against a large static file on Debian's mirror network
(`deb.debian.org` — the same file over HTTPS and HTTP, refilled until
the time budget ends). Received data is **discarded** — nothing is
written to disk — and each run stops by time (about 15 seconds), so a
test transfers roughly 0.2–1 GB depending on your link speed.

- **HTTPS - many connections** (your Split setting): the same shape as a
  real Litch download over TLS.
- **HTTP - many connections**: same test without TLS, to expose TLS
  (encryption) cost on the console CPU.
- **HTTPS / HTTP - single connection**: the per-connection ceiling
  with and without TLS. (If a Cloudflare-backed profile reports
  HTTP 429, wait a minute and rerun it — that endpoint rate-limits
  rapid repeated runs.)

Select a test with Up/Down and press Cross to run or stop it. Live
speed, transferred amount, and elapsed time are shown while it runs;
each row keeps its last result for the session, and results are also
written to `app.log` (`speedtest: done ...`).

Reading the results: if HTTP is much faster than HTTPS, TLS encryption
on the console CPU is the bottleneck. If single-connection HTTPS is low
but many-connection HTTPS is high, per-connection limits dominate and
raising Split helps real downloads too. If even HTTP stays low, the
limit is your network path (cable vs Wi-Fi, router, ISP) or the test
endpoint — not Litch. Note the PS4's built-in Wi-Fi (especially on the
original model) cannot reach gigabit-class speeds; a wired connection
is needed to approach 500 Mbps and above.

## How installation works

1. Download completes → Litch verifies the PKG magic and header
   (content-id/title-id). Failures stop here as `failed_verify`.
2. With auto-install on (default), the verified package is installed
   automatically in the background while you keep using the app.
3. On firmware 11.00 + GoldHEN the direct `AppInstallPkg` call is
   refused, so Litch installs through a **BGFT storage task** on the
   downloaded file itself (no copy is made). If every path fails, the
   file stays in the download folder and Litch tells you (on screen
   and in Telegram): retry Install, or use **Move file...** (Triangle
   menu) to move it to `/data/pkg/` — a rename, no copy — then open
   GoldHEN **Package Installer** and install it manually. Afterwards,
   the next Litch start detects the installed title and marks the
   job `installed`.
4. Installing over an existing copy updates it. With
   `delete_pkg_after_install` on, the `.pkg` file is removed after a
   successful install to reclaim its space.

## Settings reference

| Setting | Where | Meaning |
|---|---|---|
| `telegram.bot_token` | `config.json` / web form / Settings IME | Your BotFather token. Validated on save. |
| `telegram.allowed_chat_id` | pairing | The only chat that can control the bot. `0` = not paired yet. |
| `download.max_concurrent` | Settings | Simultaneous downloads (applies on restart). |
| `download.split` | Settings | Connections per file (applies on restart). |
| `download.max_download_limit_bps` | Settings / web Settings | Total download speed cap in bytes/sec for the downloader queue (`0` = unlimited, the default). Shown as Mbps in Settings; applies immediately. Background installs are not limited. |
| `download.auto_install` | Settings | Install verified packages automatically. |
| `download.delete_pkg_after_install` | Settings | Delete the `.pkg` after a successful install. |
| `download.background_install` | Settings / web form | Hand resolved `.pkg` links to the console's system install service (BGFT) instead of downloading them in Litch, so the transfer keeps running after Litch closes (visible in Notifications > Downloads). Falls back to the normal queue when the system refuses. Works only for direct links to `.pkg` files whose host sends small HTTP headers and needs no custom headers (GitHub releases do not qualify; most CDNs do), and only for content that is not already installed - updates of an installed app reuse its content id and are refused by the service (`0x80990015`); use the normal download/install path for those. |
| `download.storage_target` | Settings (Left/Right) / web form | Which disk downloads are stored on: `internal` (default, `/data/Litch/downloads`) or an attached USB disk such as `/mnt/usb0` (`/mnt/usb0/Litch/downloads`). You pick the disk; Litch owns the folder layout. Changing it applies to new downloads only — existing jobs stay on their disk. `download.dir` in `config.json` is the resolved folder, kept in sync for compatibility; edit `storage_target` instead. |
| `ui.language` | Settings (Language row) | UI language: `en` (English) or `id` (Bahasa Indonesia). Applies immediately. |
| `debug.debug_url` | Settings (Debug URL row) | Manual test link for the Queue Triangle menu. |

## Files on the console

All runtime data lives in `/data/Litch/`:

| Path | Content |
|---|---|
| `config.json` | Your configuration, including the bot token. Never share this file. |
| `jobs.json` | Persistent job queue (origin URLs, status, attempts). |
| `downloads/` | Downloaded files (folder jobs go to `downloads/<folder>/`). With a USB storage target selected, downloads live on that disk under `<usb mount>/Litch/downloads/` instead; everything in this table stays internal. |
| `cacert.pem` | Copy of the bundled CA certificate used for TLS. |
| `logs/app.log` | Application log (secrets redacted). |
| `logs/aria2.log` | Download engine log. |
| `telegram_offset.txt` | Telegram update offset (prevents duplicate commands after restart). |

## Troubleshooting

**All HTTPS downloads fail at once.** Check the PS4 date/time: clock
skew breaks TLS certificate validation for every host simultaneously.

**"DNS failed" / resolution errors.** The app must initialize the
network stack before resolving; if every host fails to resolve, restart
the app. On a healthy start you will see successful resolutions in the
Log tab.

**"Invalid token" in Settings / bot does not respond.** Re-check the
token (copy it exactly from BotFather; no spaces). Use the web form's
**Test bot connection** or the Settings test row — it shows the exact
Telegram error. After fixing the token, save again; the poller
reconnects automatically.

**Bot does not reply at all.** Confirm the app is open (Telegram only
works while Litch runs), that you are paired (send `/start`), and that
the PS4 is online. Messages sent while Litch is closed are delivered by
Telegram when it next runs — each is processed exactly once.

**The bot rejects a host page link ("Not a .pkg file").** Litch only
resolves MediaFire pages; other hosts work only when you paste a
direct link to the `.pkg`. If the host gates downloads behind a
browser verification/captcha, open the page in a browser, complete
the verification, copy the direct download link from the browser's
Downloads tab, and send that link to the bot.

**Download expired / "the server refused the download".** Signed
links expire. Litch automatically re-resolves the original page link
up to 3 attempts when a host supports it (MediaFire); for one-time
signed links, send a fresh link.

**Not enough free space.** The free-space precheck rejects a download
before it starts when the known file size does not fit. Free up space
(folders live under `downloads/`), or enable
`delete_pkg_after_install`.

**Install finished manually but Litch still shows install_failed.**
Reopen Litch: on startup it checks whether the title is installed and
marks the job `installed` automatically.

**Where is the detailed log?** Settings → Log tab on screen, or
`/data/Litch/logs/app.log` via FTP. Bot tokens and URL passwords are
redacted in logs. If you share a log excerpt for debugging, remove
your chat id and any personal links first.

## Security notes

- Your bot token is a credential: it lives only in
  `/data/Litch/config.json` on your console (masked on screen and in
  logs). Never commit or share that file. If it leaks, revoke it in
  BotFather (`/revoke`) and save the new token.
- The web control pages require login with the 6-digit web code shown
  only on your TV screen (Settings tab, under the QR code; it rotates
  every 5 minutes and allows only a few attempts). Anyone who can see
  that code can log in and change settings, so don't photograph or
  share the screen while it is visible.
- Only the chat you pair with can control the bot; all other chats
  are ignored.
- TLS certificate verification is always on. If verification fails
  everywhere at once, suspect the console clock first.

## Third-party notices

Litch is released under the MIT License (see `LICENSE`). Bundled or
linked third-party components keep their own licenses:

- **aria2 1.37.0** — GNU General Public License v2. The complete
  corresponding source is available from this repository: tarballs are
  pinned by SHA-256 in `scripts/fetch-deps.sh` and built by
  `scripts/build-aria2.sh` (with the PS4 patches in `toolchain/patches/`).
- **libcurl / OpenSSL / zlib / expat** — their respective permissive
  licenses (see each project's license text in the pinned tarballs).
- **cJSON 1.7.18** — MIT License (vendored under `source/third_party/`).
- **FreeType** — the console system module is used at runtime; the
  bundled Gontserrat font is under the SIL Open Font License 1.1.

Homebrew software for a modified console: use at your own risk, and
only with files you have the right to download and install.
