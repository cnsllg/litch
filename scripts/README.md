# scripts

| File | Phase | Purpose |
|---|---|---|
| `gen-placeholder-art.py` | 0 | Superseded placeholder artwork generator (kept for reference) |
| `gen-artwork.py` | post-1.0 | Generate `resources/sce_sys/icon0.png` and `pic0.png` from `docs/Litch.png` |
| `fetch-deps.sh` | 1 | Download SHA-256-pinned tarballs (aria2, OpenSSL, zlib, expat, curl) into `~/litch-build/src` |
| `build-aria2.sh` | 1 | Build deps + static `libaria2` and `libcurl` for PS4 (Spike S1, OrbisWeb adaptation) into `~/litch-build/{sysroot,aria2}` |
| `package.sh` | 10 | Clean build, `pkg_validate` + extracted-eboot hash check, and release artifact `release/Litch-<tag>.pkg` + `.sha256` (tag via arg/env, default `v1.0.1`; uses Windows dotnet PkgTool on WSL or Linux PkgTool.Core) |

The root `make` performs compile → `create-fself` → `create-gp4` → `pkg_build`
(see `Makefile` and `toolchain/env.mk`); `scripts/package.sh` wraps the full
release flow.
