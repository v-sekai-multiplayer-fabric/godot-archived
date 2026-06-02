# CASSIE sketch dataset (test fixtures)

Vendored from https://gitlab.inria.fr/D3/cassie-data — VR sketch dataset
from the CASSIE paper (Yu et al., CHI 2021). Used as realistic input
fixtures for the CASSIE editing pipeline perf benches.

## What's here

* `LICENSE` — upstream MIT (copyright 2021 Yu, Arora, Stanko, Bærentzen,
  Singh, Bousseau).
* `UPSTREAM_README.md` — full project description from the upstream repo.
* `curves/` — 89 `.curves` files. Plain-text polyline format:
  ```
  v <N>
  x y z   (× N)
  v <M>
  x y z   (× M)
  ...
  ```
  Each `v` block is one input stroke (raw user samples, not beautified).
  Files named `<participant>-<system>-<model>.curves` are user-study
  sketches; others (`hat.curves`, `vintage_car.curves`, …) are
  demo sketches.

## Why only `curves/`

Upstream also ships `sketch_history/` (6.8 MB), `sketch_graph/` (2.6 MB),
and `raw_data/` (27 MB). We import `curves/` only (1.6 MB) — the
simplest format and the only one our benches consume. Pull more from
upstream if needed.

## Common-vs-wow case

The dataset shows two regimes our perf work has to respect:

* **Common case** — most strokes are 4–17 samples (median 6–11);
  CASSIE's published sparse-sketching style produces ~10–40 boundary
  points per cycle. Optimize this aggressively.
* **Wow case** — outliers like `vintage_car.curves` have single strokes
  with 130+ samples and dense intersecting networks. Don't silently
  degrade quality here; let users dial decimation/iterations.

## License

MIT. Recorded in the engine's top-level `COPYRIGHT.txt` as an Expat
(MIT) entry under `Files: thirdparty/cassie-data/*`.
