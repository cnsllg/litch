# resources/sce_sys — identitas paket placeholder (Fase 0)

| Field | Nilai |
|---|---|
| Title | `Litch` |
| Title-ID (placeholder, D4) | `PKGD00001` |
| Content-ID | `IV0000-PKGD00001_00-LITCH00000000000` |
| Version | `0.01` |

- Nilai kanonis untuk build: `toolchain/env.mk` (dipakai Makefile untuk
  men-generate `param.sfo` di `build/stage/sce_sys/`). `param.sjson` di
  folder ini adalah cerminan placeholder-nya.
- `icon0.png` (512×512) & `pic0.png` (1920×1080) adalah art placeholder
  hasil `scripts/gen-placeholder-art.py` — ganti dengan art final sebelum
  rilis Fase 10.
- ID unik final (pengganti `PKGD00001`) ditetapkan sebelum packaging
  Fase 10 sesuai keputusan D4 di `LITCH_PLAN.md`.
