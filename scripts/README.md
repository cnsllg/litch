# scripts

| File | Fase | Fungsi |
|---|---|---|
| `gen-placeholder-art.py` | 0 | Generate `resources/sce_sys/icon0.png`/`pic0.png` (stdlib-only, deterministik) |
| `fetch-deps.sh` | 1 | Unduh tarball ter-pin SHA-256 (aria2, OpenSSL, zlib, expat) ke `~/litch-build/src` — lihat plan §13.5 (`fetch-deps.ps1` belum dibuat) |
| `build-aria2.sh` | 1 | Build deps + `libaria2` statis untuk PS4 (Spike S1, adaptasi OrbisWeb) ke `~/litch-build/{sysroot,aria2}` |
| `package.ps1` / `package.sh` | 10 | (belum dibuat) Packaging fpkg final + fake-sign |

Build Fase 0 tidak memakai script di atas: `make` di root repo melakukan
compile → `create-fself` → `create-gp4` → `pkg_build` (lihat `Makefile`
dan `toolchain/env.mk`).
