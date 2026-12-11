# scripts

| File | Phase | Purpose |
|---|---|---|
| `gen-placeholder-art.py` | 0 | Generate `resources/sce_sys/icon0.png`/`pic0.png` (stdlib-only, deterministic) |
| `fetch-deps.sh` | 1 | Download SHA-256-pinned tarballs (aria2, OpenSSL, zlib, expat, curl) into `~/litch-build/src` — see plan §13.5 (`fetch-deps.ps1` not yet created) |
| `build-aria2.sh` | 1 | Build deps + static `libaria2` and `libcurl` for PS4 (Spike S1, OrbisWeb adaptation) into `~/litch-build/{sysroot,aria2}` |
| `package.ps1` / `package.sh` | 10 | (not yet created) Final fpkg packaging + fake-sign |

The Phase 0 build does not use the scripts above: the root `make` performs
compile → `create-fself` → `create-gp4` → `pkg_build` (see `Makefile`
and `toolchain/env.mk`).
