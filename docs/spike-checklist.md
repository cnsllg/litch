# Spike checklist — close uncertainties before full features

Work through these in order; a failed early spike changes architecture
decisions, not just adds code.

## S1 — Build libaria2 for PS4 (highest risk)
- [x] Adapt OrbisWeb's `scripts/build-aria2.sh` to the chosen toolchain
      (ps4-kit vs stock OpenOrbis — pick one here).
      **Decision from build evidence (Dec 11 2026): stock OpenOrbis + host clang 18.**
      ps4-kit is not a standalone toolchain — it needs its own sysroot build in
      `~/ps4kit-build` (seeded from a private tree / rebuild of libc++ 21 + deps) and
      OpenOrbis at `/opt/pacbrew/...`. What works on this machine:
      our stock OpenOrbis + self-built deps sysroot in `~/litch-build/sysroot`
      (OpenSSL 3.5.0 cross target `BSD-x86_64`, zlib 1.3.1, expat 2.7.1 via CMake),
      then aria2 1.37.0 + the OrbisWeb PS4 patch (plus: force `have_fallocate=no`,
      own `sys/event.h` overlay in `toolchain/overlay/`, `-lSceNet` link in the
      wrapper, POSIX `strerror_r` patch for OpenSSL). Result: `libaria2.a` 29 MB,
      `config.h` passes the OrbisWeb checks (HAVE_KQUEUE/POLL/GETADDRINFO/EVP_*, no
      FALLOCATE/EPOLL). Render backend (D3) stays the Phase 0 VideoOut pattern.
- [x] Minimal test app: `aria2::sessionNew` + `addUri` + `RUN_ONCE` loop
      on its own thread (OrbisWeb `dm.cpp` pattern).
      **At `tests/spike/aria2test/`** — two test URLs (kernel.org
      `linux-6.11.tar.xz` ±129 MB + `linux-6.10.tar.xz`), `max-concurrent=1`
      so queueing is visible, 0.5s snapshots to the UI (progress bars) + log to
      `/data/Litch/logs/aria2-spike.log`. Pad: Cross = pause/resume job 1,
      Options = clean exit. Spike package verified: `pkg_validate` all
      [OK], extracted `eboot.bin` hash-identical to the stage copy (use the
      `pkg_extract` verb directly — the two-step `pkg_extractinnerpfs` +
      `pfs_extract` path drops blocks on large files in LibOrbisPkg).
- [x] Download a >100 MB file from a Range-capable server; measure speed & CPU.
      *(Verified on console: linux-6.11.tar.xz 146,900,704 B + linux-6.10.tar.xz
      145,142,812 B, `split=8`, ±27 MB/s per job; SHA-256 of both files from the
      PS4 exactly matches kernel.org's official `sha256sums.asc`.)*
- [x] **Resume test**: kill the app mid-download (not a clean shutdown),
      reopen → download continues from the last position via `.aria2` + `save-session`.
      *(Verified: pause (control file flushed) → Close Application → reopen
      → first snapshot exactly at the last paused byte (9,617,408 → 35,110,912 →
      60,702,720 across consecutive sessions), completes without restarting from
      zero. `save-session`/`input-file` are not used — see the session finding below.)*
- [ ] Expired direct-link test: force re-resolve of the origin URL then `addUri`
      again with `continue=true` (validates our job_db strategy).
      *(Carried to Phase 4 with download_manager/job_db. Implemented:
      restore-time re-resolve verified live; the error-triggered expiry path
      is code-verified but not live-triggered — see `docs/qa-matrix.md`.)*

### S1 — console test steps (run by the project owner)
1. Install `tests/spike/aria2test/build/Litch-aria2-spike.pkg` (title-ID
   `PKGD00002`, can coexist with Phase 0 Litch `PKGD00001`).
2. Open **Litch Aria2 Spike**: the top green bar should move (job 1
   `linux-6.11.tar.xz`), the bottom blue bar stays still (job 2 queued). Check
   Cross = pause/resume, yellow bar while paused.
3. **Forced-resume test**: at top bar ±30%, close the app with the PS button
   (not Options). Reopen: the log must show `restored: active=...` and job 1
   progress continuing from ±30% (not from 0), with job 2 still there after
   job 1 finishes.
4. Done: both files intact in `/data/Litch/downloads/` (same sizes as the
   kernel.org originals); grab `/data/Litch/logs/aria2-spike.log` +
   `aria2.log` via FTP/USB for speed & error records.
5. Clean exit with Options; reopen — no re-download (session saved, finished
   jobs recorded).

Notes from the S1 build: `getentropy` lives in `source/platform/net_compat.cpp`
(reading `/dev/urandom`); expat uses `XML_POOR_ENTROPY` (the CMake entropy
check cannot link cross-static); the CA bundle ships at
`/app0/assets/cacert.pem` (the gp4 skeleton has no new `data/` folder) and
`main.cpp` copies it to `/data/Litch/cacert.pem` before leaving the sandbox.
The same applies to the UI font under `/app0/assets/fonts/`.

**Resume finding (Dec 11 2026, from aria2 source + console logs):** the `.aria2`
control file is only written on pause/finish/shutdown
(`RequestGroupMan`/`RequestGroup::saveControlFile`) — there is no periodic
flush during an active download. Killing the process while active →
the on-disk bitfield is still in its initial state → restart re-downloads
from 0 even though partial data is on the HDD (proven by 3 log segments:
19 MB → 51 MB → 17 MB, all from 0). The session (`save-session`) is also
only written every interval (20s in the spike) / on clean shutdown. The
reliable resume path in aria2: **pause first** (control file flushed
including `flushWrDiskCacheEntry`), then kill the process, or exit cleanly.
Phase 2 mitigation (download_manager): a periodic pause/unpause flush
cycle on the engine thread to bound crash progress loss, alongside our
own `job_db`. The S1 exit-criteria test uses the procedure
pause → Close Application → reopen → resume.
The aria2 session path (`save-session`/`input-file`) proved unreliable in
libaria2: restore results are invisible via
`getGlobalStat`/`getActiveDownload`, and finished jobs from an old session
are restarted while truncating their complete files on disk (observed in
the startup log: a 146 MB file shrank to ±285 KB before the startup
decision). Phase 2 decision: **no `input-file`** — authoritative resume via
Litch `job_db` + re-`addUri` (`continue=true`, `.aria2` control file)
+ per-slot completed-file detection before the first `run()` turn.

## S2 — Auto-install pkg
- [x] Executed on target firmware (11.00 + GoldHEN) from the Litch fpkg
      (Dec 12, 2026): `sceAppInstUtilInitialize` rc=0,
      `GetTitleIdFromPkg` rc=0, `AppExists` rc=0 — but
      `sceAppInstUtilAppInstallPkg` returns **0x80020012 after ~1 s from
      both the downloads path and a `/data/pkg/` copy**. Direct install via
      AppInstUtil is refused for this caller; do not rely on it.
- [x] Fallback verified end-to-end (Dec 12, 2026): the app stream-copies
      the package to `/data/pkg/` and the job lands in `install_failed`
      with both return codes + Package Installer instructions.
- [x] BGFT storage-task path (`RegisterTaskByStorageEx` on the physical
      `/user/data/...` path, start + progress poll): **succeeded on
      console** (Dec 12, 2026) — House pkg installed via BGFT after both
      AppInstallPkg attempts returned 0x80020012; job status `installed`.
      This is the automatic-install path going forward.
- [x] No-copy BGFT addendum (Dec 2026): BGFT storage accepts any
      subdirectory under `/user/data/` (evidenced by FPKGi installing
      from `/user/data/FPKGi/Downloads/`), so Litch now registers the
      BGFT task directly on the original file's physical path
      (`/data/...` -> `/user/data/...`) and the former `/data/pkg/`
      stream copy is removed. The copy doubled disk use on every
      install and gated BGFT behind a successful copy.
      *(Verified live on console Dec 17, 2026: Apollo debug pkg
      22,806,528 B, overwrite of installed APOL00004 —
      `AppInstallPkg` refused `0x80020012` from the downloads path,
      BGFT Register/Start rc=0 on
      `/user/data/Litch/downloads/...` (task 448, completed=1), no
      file created in `/data/pkg/`, source deleted per
      `delete_pkg_after_install`. Large/multi-GB, folder-subdir and
      forced-failure paths remain untested live — see
      `docs/qa-matrix.md`.)
      *USB direct path also verified live Dec 17, 2026: with
      `download.dir` on the exFAT drive, aria2 downloaded to
      `/mnt/usb0/Litch/downloads/` (engine dir log proves it),
      `AppInstallPkg` refused `0x80020012`, then BGFT
      `RegisterTaskByStorageEx` rc=0 with the `/mnt/usb0/...` path
      passed through directly (task 452, completed=1), zero copy
      lines. So BGFT accepts local paths outside `/user/data/` too —
      the download-storage target feature keeps zero-copy install on
      every disk.*

## S3 — MediaFire resolver from the PS4
- [x] GET a MediaFire page via the app's libcurl (modern browser UA, IPv4):
      extract `downloadButton`/`aria-label="Download file"`, regression-test
      against the `data-scrambled-url` variant (base64).
      *(Verified live on console Dec 12, 2026: page → CDN link resolved and
      downloaded end-to-end via Telegram; normal + scrambled + direct forms
      are fixture-tested in `tests/host/`.)*
- [ ] Test a password file (POST `downloadp`) and one folder (API 1.5).
      *(Implemented in Phase 6/9 and fixture/host-tested; password-protected
      files and 10+-file folders are not yet live-tested — see
      `docs/qa-matrix.md`.)*

## S4 — Telegram from the PS4
- [x] `getMe` with the config token → show the bot username in the UI.
- [x] One full `getUpdates?timeout=25` cycle (receive message, reply, edit message);
      make sure the offset is persisted and no command executes twice after a restart.
- [x] Pairing test: unknown chat → `/pair <code>` → chat_id stored.
      *(All verified live Dec 12, 2026 in Phase 5: `@litchps4_bot` connected,
      pairing persisted, link downloaded from Telegram with progress edits and
      inline pause/resume buttons, offset persisted in `telegram_offset.txt`.)*

## S5 — User Pixeldrain API key
- [x] Closed as dropped: the Pixeldrain handler (and its API-key field) was
      removed in the direct-link-first cleanup (Dec 2026) — it was never
      live-verified. Pasted direct links still work via the generic resolver.

## S6 — Configuration input on the PS4 screen
- [x] IME dialog for long tokens (±46 characters): measure time/comfort;
      compare with importing `config.json` from USB.
      *(IME input verified live with UTF-16 buffers and safe abort handling;
      USB import was dropped in favour of the LAN web configuration page +
      QR code shown on the Settings screen (Phase 8).)*
- [x] Ensure tokens never appear in full in logs/UI (masking).
      *(Masked in UI/web form and redacted in `app.log`; verified in Phase 5/8.)*

## Decisions coming out of the spikes

| Decision | Source | Result |
|---|---|---|
| Toolchain | S1 | Stock OpenOrbis (ps4-kit rejected: not standalone) |
| UI render backend | S1 | OpenOrbis-sample VideoOut rasterizer + system FreeType |
| Install path | S2 | BGFT storage task directly on the original file (`AppInstallPkg` refused `0x80020012`); no `/data/pkg` copy (manual fallback: Move file... + Package Installer) |
| Host resolvers | Phase 6 | Direct-link-first: MediaFire handler + generic direct resolver |
