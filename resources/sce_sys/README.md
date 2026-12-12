# resources/sce_sys — package identity & artwork

| Field | Value |
|---|---|
| Title | `Litch` |
| Title-ID | `PKGD00001` (retained for upgrade continuity with existing installs) |
| Content-ID | `IV0000-PKGD00001_00-LITCH00000000000` |
| Version | `1.00` |

- Canonical build values: `toolchain/env.mk` (used by the Makefile to
  generate `param.sfo` in `build/stage/sce_sys/`). `param.sjson` in this
  folder mirrors those values.
- `icon0.png` (512×512) & `pic0.png` (1920×1080) are the final release
  artwork (download-arrow motif) generated deterministically by
  `scripts/gen-placeholder-art.py`. Regenerate with
  `python3 scripts/gen-placeholder-art.py` after editing the motif.
