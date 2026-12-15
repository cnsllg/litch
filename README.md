# Litch

Litch is a PS4 homebrew app that downloads `.pkg` files from links you send
through Telegram and installs them on your console. It runs entirely on the
PS4 — no PC, no cloud storage, no uploads.

Target: **firmware 11.00** with **GoldHEN**.

## Features

- Download `.pkg` files with aria2 (multi-connection, resumable)
- Send links from Telegram — direct `.pkg` links or MediaFire files/folders
- Automatic installation via BGFT, with Package Installer fallback
- Configure from your phone by scanning a QR code on the TV
- Built-in Queue, Settings, and Log screens on the PS4
- No hardcoded credentials — use your own Telegram bot

## Requirements

- PS4 on firmware 11.00 with GoldHEN
- A Telegram bot of your own (created with [@BotFather](https://t.me/BotFather))
- A phone on the same Wi-Fi/LAN as the PS4

## Install

1. Download `Litch-v1.0.1.pkg` from the [Releases](../../releases) page
   (or use the file in `release/`).
2. Copy it to your PS4 via FTP (`/data/pkg/`), USB drive, or a PKG sender.
3. Open **GoldHEN → Package Installer**, install the `.pkg`, then launch
   **Litch** from the home screen.

To upgrade, install the newer `.pkg` over the old one. Your settings and
queue in `/data/Litch/` are kept.

## Usage

### 1. Create a Telegram bot

Open **@BotFather** on Telegram, send `/newbot`, and copy the **bot token**
it gives you. Keep it private.

### 2. Configure Litch

1. Open Litch and go to **Settings**.
2. Scan the **QR code** with your phone (or select the bot-token row with
   the controller to type it on the TV).
3. Paste your bot token, press **Test bot connection**, then **Save settings**.

### 3. Pair your chat

1. Send `/start` to your bot on Telegram.
2. Litch shows a **6-digit code** in Settings (valid for 5 minutes).
3. Send `/pair <code>` to the bot. Only this chat can control Litch now.

### 4. Send links

Send any of these to your bot:

- Direct `.pkg` links (GitHub releases, CDN links, or a direct download
  link copied from your browser)
- MediaFire file links — add a password with `::password` at the end if needed
- MediaFire folder links — each file becomes a job in its own subfolder

Links from other hosts (for example, pages behind browser verification) are
not resolved directly: open the page in a browser, copy the direct download
link, and send that to the bot.

### 5. Manage downloads

Use the **Queue** tab on the PS4 or the Telegram buttons/cards:

- **Triangle** on the Queue tab opens the job menu: Pause/Resume,
  Install/Reinstall, Retry, Move file…, Delete
- **L1/R1** switches tabs, **Options** exits
- Telegram commands: `/status`, `/pause`, `/resume`, `/cancel`,
  plus `/add <url>`

When a download finishes, Litch checks the `.pkg` header. Valid packages are
installed automatically if **Auto-install** is on; otherwise use **Install**
from the Triangle menu.

## Full documentation

- [User guide](docs/user-guide.md) — detailed setup, controls, settings, and troubleshooting
- [Changelog](CHANGELOG.md) — changes in every release
- [QA matrix](docs/qa-matrix.md) — console test results
- [References](docs/references.md) — research and credits
- [Development plan](LITCH_PLAN.md) · [Working agreements](AGENTS.md)

## Build from source

Requires WSL2/Linux, clang, lld, and the stock OpenOrbis toolchain.

```bash
bash scripts/build-aria2.sh all   # one-time PS4 dependencies (cached in ~/litch-build)
make check-toolchain
make clean && make                # -> build/Litch.pkg
make -C tests/host run            # host unit tests
bash scripts/package.sh v1.0.1    # verified release pkg + sha256 in release/
```

Pushing a `v*` tag runs the GitHub Actions workflow, builds and verifies the
`.pkg`, and publishes a GitHub Release using the matching section from
[CHANGELOG.md](CHANGELOG.md) as its release notes.

## Credits and license

Litch's own code is MIT-licensed — see [LICENSE](LICENSE). It bundles
[aria2](https://aria2.github.io/) (GPLv2); its source and build scripts are
included in this repository. Font: Gontserrat (SIL OFL).
