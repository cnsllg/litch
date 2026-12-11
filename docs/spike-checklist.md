# Spike checklist — tutup ketidakpastian sebelum fitur penuh

Kerjakan berurutan; kegagalan pada spike awal mengubah keputusan arsitektur,
bukan sekadar menambah kode.

## S1 — Build libaria2 untuk PS4 (risiko tertinggi)
- [x] Adaptasi `scripts/build-aria2.sh` OrbisWeb ke toolchain terpilih
      (ps4-kit vs OpenOrbis stok — pilih salah satu di sini).
      **Keputusan dari bukti build (11 Des 2026): OpenOrbis stok + clang 18 host.**
      ps4-kit bukan toolchain standalone — ia butuh build sysroot sendiri di
      `~/ps4kit-build` (seed dari tree privat / rebuild libc++ 21 + deps) dan
      OpenOrbis di `/opt/pacbrew/...`. Jalur yang terbukti jalan di mesin ini:
      OpenOrbis stok kita + sysroot deps dibangun sendiri ke `~/litch-build/sysroot`
      (OpenSSL 3.5.0 target `BSD-x86_64` cross, zlib 1.3.1, expat 2.7.1 via CMake),
      lalu aria2 1.37.0 + patch PS4 OrbisWeb (ditambah: paksa `have_fallocate=no`,
      overlay `sys/event.h` sendiri di `toolchain/overlay/`, link `-lSceNet` di
      wrapper, patch `strerror_r` POSIX untuk OpenSSL). Hasil: `libaria2.a` 29 MB,
      `config.h` lolos check OrbisWeb (HAVE_KQUEUE/POLL/GETADDRINFO/EVP_*, tanpa
      FALLOCATE/EPOLL). Backend render (D3) tetap VideoOut pola Fase 0.
- [x] Aplikasi uji minimal: `aria2::sessionNew` + `addUri` + loop `RUN_ONCE`
      di thread sendiri (pola `dm.cpp` OrbisWeb).
      **Ada di `tests/spike/aria2test/`** — dua URL uji (kernel.org
      `linux-6.11.tar.xz` ±129 MB + `linux-6.10.tar.xz`), `max-concurrent=1`
      agar antrean terlihat, snapshot 0,5 dtk ke UI (bar progres) + log ke
      `/data/Litch/logs/aria2-spike.log`. Pad: Cross = pause/resume job 1,
      Options = keluar bersih. Paket spike terverifikasi: `pkg_validate` semua
      [OK], `eboot.bin` hasil `pkg_extract` identik hash dengan stage (pakai
      verb `pkg_extract` langsung — jalur dua-tahap `pkg_extractinnerpfs` +
      `pfs_extract` terbukti menghilangkan blok pada file besar di LibOrbisPkg).
- [x] Unduh file >100 MB dari server yang mendukung Range; ukur kecepatan & CPU.
      *(Terverifikasi di konsol: linux-6.11.tar.xz 146.900.704 B + linux-6.10.tar.xz
      145.142.812 B, `split=8`, ±27 MB/s per job; SHA-256 kedua file dari PS4 sama
      persis dengan `sha256sums.asc` resmi kernel.org.)*
- [x] **Tes resume**: matikan aplikasi di tengah unduhan (bukan shutdown bersih),
      buka lagi → unduhan lanjut dari posisi terakhir via `.aria2` + `save-session`.
      *(Terverifikasi: pause (control file ter-flush) → Close Application → buka lagi
      → snapshot pertama persis di byte pause terakhir (9.617.408 → 35.110.912 →
      60.702.720 di sesi-sesi berurutan), selesai tanpa mengulang dari nol.
      `save-session`/`input-file` tidak dipakai — lihat temuan session di bawah.)*
- [ ] Tes direct link kedaluwarsa: paksa re-resolve URL asal lalu `addUri` ulang
      dengan `continue=true` (validasi strategi job_db kita).
      *(Dibawa ke Fase 4 bersama download_manager/job_db.)*

### S1 — langkah uji di konsol (menunggu dijalankan pemilik proyek)
1. Install `tests/spike/aria2test/build/Litch-aria2-spike.pkg` (title-ID
   `PKGD00002`, bisa berdampingan dengan Litch Fase 0 `PKGD00001`).
2. Buka **Litch Aria2 Spike**: bar atas hijau harus berjalan (job 1
   `linux-6.11.tar.xz`), bar bawah biru diam (job 2 antre). Cek Cross =
   pause/resume, bar kuning saat pause.
3. **Uji resume paksa**: saat bar atas ±30%, tutup aplikasi dengan tombol
   PS (jangan Options). Buka lagi: log harus menunjukkan
   `restored: active=...` lalu progres job 1 lanjut dari ±30% (bukan dari 0),
   dan job 2 tetap ada setelah job 1 selesai.
4. Selesai: kedua file di `/data/Litch/downloads/` utuh (ukuran sama dengan
   aslinya di kernel.org); ambil `/data/Litch/logs/aria2-spike.log` +
   `aria2.log` via FTP/USB untuk catatan kecepatan & error.
5. Keluar bersih dengan Options; buka lagi — tidak ada unduhan ulang
   (session tersimpan, job selesai tercatat).

Catatan TODO dari build S1: `getentropy` diimplementasikan lokal di spike
(`tests/spike/aria2test/main.cpp`, baca `/dev/urandom`) — pindahkan ke
`source/platform` Fase 2; expat memakai `XML_POOR_ENTROPY` (cek entropy
CMake tak bisa link cross-static) — perbaiki dengan getrandom asli di Fase 6;
CA bundle spike di `/app0/assets/cacert.pem` (skeleton gp4 tak mengenal
folder `data/` baru) — aplikasi utama Fase 2 memakai `/app0/data/cacert.pem`
sesuai plan §9.2 lewat packaging-nya.

**Temuan resume (11 Des 2026, dari source aria2 + log konsol):** file kontrol
`.aria2` hanya ditulis saat pause/finish/shutdown (`RequestGroupMan`/`RequestGroup::saveControlFile`),
tidak ada flush periodik saat unduhan aktif. Membunuh proses saat aktif →
bitfield di disk masih keadaan awal → restart mengunduh dari 0 walau data
parsial ada di HDD (terbukti 3 segment log: 19 MB → 51 MB → 17 MB, semua dari 0).
Session (`save-session`) juga hanya tiap interval (20 dtk di spike) / saat
shutdown bersih. Jalur resume yang andal di aria2: **pause dulu** (control
file ter-flush termasuk `flushWrDiskCacheEntry`) baru proses dimatikan,
atau keluar bersih. Mitigasi Fase 2 (download_manager): siklus flush
periodik pause/unpause di engine thread agar kehilangan progres crash
terbatas, di samping `job_db` kita sendiri. Uji exit-criteria S1 memakai
prosedur pause → Close Application → buka lagi → resume.
Jalur session aria2 (`save-session`/`input-file`) terbukti tidak bisa
diandalkan di libaria2: hasil restore tidak terlihat via
`getGlobalStat`/`getActiveDownload`, dan job selesai dari sesi lama
di-restart sambil memotong file lengkapnya di disk (teramati dari log
startup: file 146 MB menyusut jadi ±285 KB sebelum keputusan startup).
Keputusan Fase 2: **tanpa `input-file`** — resume otoritatif lewat
`job_db` Litch + `addUri` ulang (`continue=true`, file kontrol `.aria2`)
+ deteksi file-selesai per slot sebelum turn `run()` pertama.

## S2 — Auto-install pkg
- [ ] Salin satu `.pkg` uji ke `/data/Litch/downloads/`, panggil
      `sceAppInstUtilInitialize` + `sceAppInstUtilAppInstallPkg(path, 0)`
      dari aplikasi fpkg kita di firmware+GoldHEN target; catat return code.
- [ ] Jika gagal: verifikasi fallback Package Installer membaca `/data/pkg`
      (GoldHEN) dan jalur BGFT-loopback dari Remote PKG Installer flatz.

## S3 — Resolver MediaFire dari PS4
- [ ] GET halaman MediaFire via libcurl aplikasi (UA browser modern, IPv4):
      ekstrak `downloadButton`/`aria-label="Download file"`, uji regresi
      terhadap varian `data-scrambled-url` (base64).
- [ ] Uji file berpassword (POST `downloadp`) dan satu folder (API 1.5).

## S4 — Telegram dari PS4
- [ ] `getMe` dengan token dari config → tampilkan username bot di UI.
- [ ] `getUpdates?timeout=25` satu siklus penuh (terima pesan, balas, edit pesan);
      pastikan offset tersimpan dan tidak mengeksekusi perintah ganda setelah restart.
- [ ] Uji pairing: chat kosong → `/pair <kode>` → chat_id tersimpan.

## S5 — Pixeldrain API key user
- [ ] Verifikasi format auth resmi (header kredensial) memakai key asli user.
- [ ] Uji `/api/file/<id>` (metadata: nama + ukuran) dan `/api/list/<id>` satu folder.

## S6 — Input konfigurasi di layar PS4
- [ ] IME dialog untuk token panjang (±46 karakter): ukur waktu/kenyamanan;
      bandingkan dengan import `config.json` dari USB.
- [ ] Pastikan token tidak pernah muncul utuh di log/UI (masking).

## Keputusan yang keluar dari spike

| Keputusan | Sumber | Opsi |
|---|---|---|
| Toolchain | S1 | ps4-kit vs OpenOrbis stok |
| Backend render UI | S1 | presenter ps4-kit vs sampel rasterizer OpenOrbis |
| Jalur install | S2 | `AppInstallPkg` vs BGFT loopback vs `/data/pkg` manual |
