# Spike checklist — tutup ketidakpastian sebelum fitur penuh

Kerjakan berurutan; kegagalan pada spike awal mengubah keputusan arsitektur,
bukan sekadar menambah kode.

## S1 — Build libaria2 untuk PS4 (risiko tertinggi)
- [ ] Adaptasi `scripts/build-aria2.sh` OrbisWeb ke toolchain terpilih
      (ps4-kit vs OpenOrbis stok — pilih salah satu di sini).
- [ ] Aplikasi uji minimal: `aria2::sessionNew` + `addUri` + loop `RUN_ONCE`
      di thread sendiri (pola `dm.cpp` OrbisWeb).
- [ ] Unduh file >100 MB dari server yang mendukung Range; ukur kecepatan & CPU.
- [ ] **Tes resume**: matikan aplikasi di tengah unduhan (bukan shutdown bersih),
      buka lagi → unduhan lanjut dari posisi terakhir via `.aria2` + `save-session`.
- [ ] Tes direct link kedaluwarsa: paksa re-resolve URL asal lalu `addUri` ulang
      dengan `continue=true` (validasi strategi job_db kita).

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
