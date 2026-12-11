# resources/sce_sys — placeholder package identity (Phase 0)

| Field | Value |
|---|---|
| Title | `Litch` |
| Title-ID (placeholder, D4) | `PKGD00001` |
| Content-ID | `IV0000-PKGD00001_00-LITCH00000000000` |
| Version | `0.02` |

- Canonical build values: `toolchain/env.mk` (used by the Makefile to
  generate `param.sfo` in `build/stage/sce_sys/`). `param.sjson` in this
  folder mirrors those placeholder values.
- `icon0.png` (512×512) & `pic0.png` (1920×1080) are placeholder art from
  `scripts/gen-placeholder-art.py` — replace with final art before the
  Phase 10 release.
- The final unique ID (replacing `PKGD00001`) is set before Phase 10
  packaging per decision D4 in `LITCH_PLAN.md`.
