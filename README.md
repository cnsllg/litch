# Litch

Litch downloads PS4 `.pkg` files from links you send to a Telegram bot and installs them on your console. It runs on the PS4 itself, and downloaded files stay on the console.

Built for firmware 11.00 with GoldHEN.

## What it does

- Downloads `.pkg` files with aria2 using multiple connections and resume support.
- Accepts direct `.pkg` links, MediaFire files (including password-protected ones), and MediaFire folders.
- Installs verified packages automatically through BGFT directly on the downloaded file (no extra copy). If that fails, the file remains in the download folder; move it to `/data/pkg/` from the Triangle menu for GoldHEN Package Installer.
- Stores downloads on internal storage or an attached USB disk (your choice in Settings); packages install in place from either disk.
- Checks GitHub for updates when it starts and offers to download them into `/data/pkg/` (then install from GoldHEN Package Installer).
- Sends the log as a Telegram document when a download or install fails, with instructions to forward it to the maintainer.
- Shows a QR code in Settings to open the web control pages on your phone (log in with the code shown on the TV): a live dashboard for adding links and controlling jobs, plus Settings and Log pages that update without reloads.
- Can cap total download speed in Settings so downloads do not use up your home bandwidth (applies immediately; background installs are not limited).
- Includes Queue, Settings, Speed, and Log tabs on the PS4 (Speed measures your console's throughput with nothing written to disk).
- Uses your own Telegram bot token. No credentials are built into the app.

## Requirements

- PS4 on firmware 11.00 with GoldHEN
- A Telegram bot you create with [@BotFather](https://t.me/BotFather)
- A phone on the same Wi-Fi network as the PS4

## Install

1. Download `Litch-v1.1.0.pkg` from the [Releases](../../releases) page.
2. Copy it to the PS4 using FTP (`/data/pkg/`), a USB drive, or a PKG sender.
3. Open GoldHEN Package Installer, install the `.pkg`, then launch Litch.

To update, install the new `.pkg` over the old version. Settings and the queue in `/data/Litch/` stay in place.

## Usage

### Create a Telegram bot

Open @BotFather in Telegram, send `/newbot`, and copy the bot token it returns. Keep the token private.

### Configure Litch

1. Open Litch and go to the Settings tab.
2. Scan the QR code with your phone to open the settings page, or select the bot token row with the controller and type it on the TV.
3. On the phone page, paste the token, press Test bot connection, then press Save settings.

### Pair your chat

1. Send `/start` to your bot on Telegram.
2. Settings in Litch shows a 6-digit pairing code. It stays valid for 5 minutes.
3. Send `/pair <code>` to the bot.

After pairing, Litch ignores messages from every other chat.

### Send links

Send any of these to your bot:

- A direct `.pkg` link, such as a GitHub release asset, a signed CDN link, or a direct download link copied from your browser.
- A MediaFire file link. Add a password at the end as `::password` if the file needs one.
- A MediaFire folder link. Each file becomes a separate job in its own subfolder.

MediaFire is the only host with a dedicated resolver. For other sites that hide downloads behind browser verification, open the page in a browser, complete the check, copy the direct download link, and send that link to the bot.

### Manage downloads

On the Queue tab, use the D-pad to move the selection and press Triangle to open the action menu for the selected job: Pause or Resume, Install or Reinstall, Retry, Move file..., Delete, or Add from Debug URL. L1 and R1 switch tabs, and Options exits the app.

From Telegram, send `/status`, `/pause`, `/resume`, `/cancel`, `/add <url>`, or `/help`. You can also send a bare link or use the buttons on job cards.

After a download finishes, Litch checks the PKG header before installing. With Auto-install enabled (the default), valid packages install automatically. Turn it off in Settings if you prefer to install jobs yourself from the Triangle menu.

## Documentation

- [User guide](docs/user-guide.md): full setup, controls, settings, and troubleshooting
- [Changelog](CHANGELOG.md): changes in each release
- [QA matrix](docs/qa-matrix.md): console test results
- [References](docs/references.md): research and credits
- [Development plan](LITCH_PLAN.md) and [Working agreements](AGENTS.md): for contributors

## Build from source

You need WSL2 or Linux, clang, lld, and the stock OpenOrbis toolchain.

```bash
bash scripts/build-aria2.sh all   # one-time PS4 dependencies (cached in ~/litch-build)
make check-toolchain
make clean && make                # -> build/Litch.pkg
make -C tests/host run            # host unit tests
bash scripts/package.sh v1.1.0    # verified release pkg + sha256 in release/
```

Pushing a `v*` tag runs the GitHub Actions workflow. It builds and verifies the `.pkg`, then publishes a GitHub Release using the matching section of [CHANGELOG.md](CHANGELOG.md) as the release notes.

## Credits and license

Litch's code is MIT-licensed; see [LICENSE](LICENSE). It bundles [aria2](https://aria2.github.io/) (GPLv2), with its source and build scripts in this repository. Font: Gontserrat (SIL OFL).
