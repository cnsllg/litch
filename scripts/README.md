# scripts

| File | Fase | Fungsi |
|---|---|---|
| `gen-placeholder-art.py` | 0 | Generate `resources/sce_sys/icon0.png`/`pic0.png` (stdlib-only, deterministik) |
| `fetch-deps.ps1` / `fetch-deps.sh` | 1 | (belum dibuat) Unduh aria2/cJSON/ImGui terverifikasi SHA-256 — lihat plan §13.5 |
| `build-aria2.sh` | 1 | (belum dibuat) Build `libaria2` statis untuk PS4 — Spike S1 |
| `package.ps1` / `package.sh` | 10 | (belum dibuat) Packaging fpkg final + fake-sign |

Build Fase 0 tidak memakai script di atas: `make` di root repo melakukan
compile → `create-fself` → `create-gp4` → `pkg_build` (lihat `Makefile`
dan `toolchain/env.mk`).
