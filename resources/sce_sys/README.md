# resources/sce_sys — package identity & artwork

| Field | Value |
|---|---|
| Title | `Litch` |
| Title-ID | `LTCH00001` (owner-chosen Dec 2026; replaces the `PKGD00001` placeholder) |
| Content-ID | `IV0000-LTCH00001_00-LITCH00000000000` |
| Version | `1.00` |

- Canonical build values: `toolchain/env.mk` (used by the Makefile to
  generate `param.sfo` in `build/stage/sce_sys/`). `param.sjson` in this
  folder mirrors those values.
- `icon0.png` (512×512) & `pic0.png` (1920×1080) are generated from the
  master artwork `docs/Litch.png` by `scripts/gen-artwork.py` (icon =
  full square scaled; pic0 = center 16:9 crop scaled). Regenerate with
  `python3 scripts/gen-artwork.py` after editing `docs/Litch.png`.
  (The earlier arrow-motif placeholder from
  `scripts/gen-placeholder-art.py` is superseded.)
