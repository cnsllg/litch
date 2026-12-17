# QA matrix results (plan §15)

Recorded during development on the target console (firmware 11.00,
GoldHEN) unless noted. "Live" means exercised end-to-end on the
console; "host" means covered by `make -C tests/host run`.

## 15.1 Host unit tests

| Area | Status | Evidence |
|---|---|---|
| MediaFire extraction fixtures (normal/scrambled/password/folder) | Pass (host) | `tests/host/fixtures/mediafire_*.html`, 295 checks total |
| `job_db` save/load, corruption fallback, remove | Pass (host) | tests for round-trip, `.corrupt` backup, `Remove` |
| `settings` parsing, masking, token/config validation | Pass (host) | Phase 8 validation tests |
| File-name sanitization (`../`, illegal chars) | Pass (host) | `util::SanitizeFilename` tests since Phase 2 |
| Telegram reply parser (message + callback_query batch) | Pass (host) | `telegram_parse` tests |
| QR encoder structure | Pass (host + decoder) | OpenCV decoded representative config URLs exactly |

## 15.2 Console integration matrix

| Scenario | Status | Evidence / notes |
|---|---|---|
| Direct `.pkg` 1–5 GB, split=8 | Partially live | 660 MB OrbisWeb pkg completed + magic-verified live; 3.5 GB fetchio link sized/accepted by preflight but not downloaded in full. Apollo pkg hash matched the official file byte-for-byte (Phase 3). |
| Force-close at ~30% → reopen resumes | Pass (live) | Paused job restored across restarts and resumed to completion (Phase 4); periodic control-file flush bounds loss after a kill. |
| Wi-Fi disconnected 2 minutes mid-download | Not tested live | aria2 max-tries + manager re-resolve implemented; risk accepted pending a live test. |
| Direct link expires mid-download | Code-verified, not live-triggered | Re-resolve from origin URL implemented (max 3 attempts, job_db); restore-time re-resolve verified live repeatedly. |
| Telegram link sent before Litch opens (<24 h) | Code-verified | Persistent offset (`telegram_offset.txt`) advanced per update; Telegram queues updates ~24 h. Not explicitly tested by sending while closed. |
| Wrong bot token / replaced in Settings | Code-verified | 401 stops the poller and marks "invalid token"; token edits restart the poller. Live wrong-token run not recorded. |
| Foreign chat messages the bot | Pass (live + code) | Unpaired first-contact guidance and paired-chat whitelist exercised live during pairing tests. |
| Pixeldrain with/without API key | Removed | Handler removed in the direct-link-first cleanup (never live-verified). Pasted direct links still work via the generic resolver. |
| Password-protected MediaFire (`url::password`) | Host only | Password form parsing + POST implemented and fixture-tested; no live password-protected file tested yet. |
| Plain Vikingfile / pasted direct link | superseded | Handler removed; the documented flow (browser → direct link → generic download) was exercised live via a Mocha-issued browser direct link (stor11) to completion. |
| HTML file disguised as `.pkg` | Pass (live) | `.rar` and `.deb` downloads completed the transfer, then failed the PKG magic gate as `failed_verify` and never reached the installer. |
| Disk almost full | Code-verified | Free-space precheck per job/folder + live free-space read (265 GiB shown correctly). Full-disk live run not performed. |
| Pkg already installed | Pass (live) | BGFT/AppInstallPkg attempts on an installed title return the already-installed response path; no corruption observed. Overwrite preparation is called when the title exists. |
| No-copy install (BGFT from original path, no `/data/pkg` copy) | Pass (live, scoped) | Host checks (295 total, 0 failures) + validated test pkgs; live on console Dec 17, 2026 with the Apollo debug pkg (22,806,528 B): internal run (overwrite) — BGFT Register/Start rc=0 on `/user/data/Litch/downloads/...` (task 448, completed=1); USB run (fresh install) — aria2 downloaded to `/mnt/usb0/Litch/downloads/` on exFAT, BGFT Register/Start rc=0 on the direct `/mnt/usb0/...` path (task 452, completed=1). Zero copy lines in both sessions, no new file in `/data/pkg/`, sources deleted per `delete_pkg_after_install`. Not yet live-tested: multi-GB package, folder-subdir job, forced install failure (code path: file remains in downloads, no copy created). |
| Speed test tab (discard-mode throughput, 3 profiles) | Host + build pass; console pending | Host checks for profile data + Mbps conversion (295 total); PS4 test pkg validated. Console run still must confirm the three profiles complete against the endpoint and the logged `speedtest: done` lines match the on-screen readings. |
| Download storage target picker (internal / USB disk) | Pass (live, scoped) | Host checks (295 total) + live Dec 17, 2026: legacy `download.dir=/mnt/usb0/...` migrated to `storage=USB 0` at startup; Settings picker cycled Internal/USB 0 with each change persisted (`Download storage saved to config` x8 in `app.log`); the QA download created job-11 with persisted `storage_root=/mnt/usb0/Litch/downloads`, downloaded to USB exFAT and installed via BGFT direct path (task 456, completed=1); final config `storage_target=/mnt/usb0` with `dir` synced. Not yet live-tested: an internal-target download under the new build (internal was verified under the previous build, task 448), restore of an unfinished job after a target switch, and the unplugged-target fallback. |
| Upgrade to a new fpkg version | Pass (live, repeatedly) | Every phase deployed over the previous install via FTP + Package Installer; `config.json` (incl. pairing) and `jobs.json` survived all upgrades. |

## 15.3 Performance & stability

| Criterion | Status |
|---|---|
| UI responsive with 3 jobs @ split 8 | Pass (observed; engine snapshots are non-blocking, installs run on their own worker thread) |
| Memory stable during large downloads | Pass by observation (660 MB and multi-hundred-MB downloads, long polling sessions; no visible leak or crash) |
| Telegram edits ≤ 1 per 5 s per job | Pass by design (8 s throttle) and log observation during live downloads |

## Open items accepted as risk through v1.0.1

- Wi-Fi dropout and live link-expiry re-resolve have not been driven on
  console yet; both paths are implemented with bounded retries and
  friendly errors, and will be exercised opportunistically.
- MediaFire password-protected files and 10+-file folders are
  fixture/host-tested but not yet live-tested (suitable links are
  scarce); folder expansion code is the same path proven for single
  files.
- Signed direct links (fetchio/CDN tokens) cannot be re-resolved
  after their signature expires; the job fails with a clear message
  instead of corrupting state.
