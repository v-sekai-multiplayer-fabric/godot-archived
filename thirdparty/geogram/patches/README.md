# Geogram patchset for the multiplayer-fabric-godot fork

Geogram (BSD-3, upstream `BrunoLevy/geogram` at commit `c40b4653`,
release 1.9.9) was vendored via `git subtree add` to restore the
real-time 3D Delaunay path that upstream `cassie-triangulation` uses.
See ENG-88 in Linear for the full perf rationale.

Godot is built with `-fno-exceptions`. Geogram's source contains a few
hundred `throw` sites that block compilation under that flag, even
though in our usage **none of them fire** (they're guards against
invalid-dimension Delaunay calls, parse errors in code paths we don't
hit, etc.).

This directory holds the small patchset that resolves the constraint
without diverging from upstream's algorithm:

1. **Compilation-blocker patches** (headers + .cpp files we *must*
   compile): replace `throw X(args)` with `geo_runtime_abort_impl(...)`
   — a static function that logs the would-have-thrown class name and
   calls `std::abort()`. Behaviour-equivalent for non-error paths;
   crashes loudly instead of unwinding on actual bad input. Matches
   the "fail fast" philosophy of an in-engine triangulator.

2. **Excluded-from-build .cpp files** (paths we never reach): listed
   in `modules/cassie/SCsub`'s `_without(...)` calls. Not patched —
   simpler to drop than to maintain a patch against unused code. The
   exclude list is:

   - `basic/geofile.cpp` — GeoFile binary serialization (also has a
     zlib macro collision under MinGW, separate from the throw issue)
   - `basic/android_utils.cpp` — Android JNI
   - `basic/boolean_expression.cpp` — CSG expression parser
   - `basic/line_stream.cpp` — file-format line reader
   - `basic/progress.cpp` — progress UI callbacks
   - `delaunay/delaunay_2d.cpp` — we use 3D only
   - `delaunay/delaunay_tetgen.cpp` — TetGen creator (AGPL, excluded)
   - `delaunay/delaunay_triangle.cpp` — Triangle creator (excluded)
   - `delaunay/parallel_delaunay_3d.cpp` — PDEL needs OpenMP we don't
     enable; serial BDEL is sufficient for nB ≤ a few hundred
   - `voronoi/RVD.cpp` — Voronoi diagram, not needed for Delaunay
   - `mesh/mesh_CSG_compiler.cpp` — CSG
   - `mesh/mesh_io.cpp` — file-format readers/writers

## Applying the patches

Patches are pre-applied to the vendored source tree. The `.patch`
files here are kept as documentation of what changed relative to
upstream `c40b4653` so the diffs survive future `git subtree pull`
operations (which will reject conflicts on the patched lines).

To re-apply after a fresh subtree pull:

```
git apply --directory=thirdparty/geogram thirdparty/geogram/patches/*.patch
```

To regenerate after editing the patched files:

```
cd thirdparty/geogram
git diff <upstream-sha> -- src/lib/geogram > patches/0001-...-NAME.patch
```

## Status

* `0001-no-exceptions-string-h.patch` — string.h `to_int`/`to_double`/`to_bool`
  ConversionError sites. Replaced with `geo_runtime_abort_impl`. **Pending — written but not yet applied.**

Next-session inventory of remaining throws to convert:

| File | throws |
| -- | -- |
| `basic/assert.h` | 1 |
| `basic/assert.cpp` | 3 |
| `basic/common.h` | 1 (in `GEO_NOEXCEPT` ladder) |
| `basic/memory.h` | a few |
| `basic/progress.h` | 1 |
| `delaunay/delaunay.h` | 1 (InvalidInput) |
| `delaunay/delaunay_3d.cpp` | 1 (InvalidDimension — never fires for us) |
| `delaunay/delaunay_3d.h` | 1 |

Total compile-blocker patch size: ~50 lines across ~8 files.

## Future re-enables

### Frame field for Blender quad export

`mesh/mesh_frame_field.cpp` — Geogram's 4-symmetric direction field that
underpins tri→quad conversion. **No-exceptions patches are already
applied** (the two `try/catch` sites at the `LineInput` file load and the
`ProgressTask`-wrapped smoothing loop both flattened to direct code per
the no-exceptions convention). The file is *patched but not built* —
flipping it on is one SCsub line:

1. Remove `"mesh_frame_field.cpp"` from `mesh_skip` in `modules/cassie/SCsub`.
2. Likely also re-add `parameterization/mesh_PGP_2d.cpp`,
   `parameterization/mesh_global_param.cpp`, and possibly
   `parameterization/mesh_atlas_maker.cpp` — frame field depends on the
   PGP (Periodic Global Parameterization) solver. Each of those has
   its own throw inventory to convert.
3. Build → iterate on the throw sites the parameterization pull-in
   surfaces — same pattern as ENG-88.

The architectural shape is: triangulate (Geogram BDEL) → `refine_patch`
remeshes tris (current pipeline) → **optional `frame_field` quad
conversion at Blender export time**. Refine itself stays tri-only.
* `delaunay/delaunay_2d.cpp` — excluded today. Re-enable if a 2D
  Delaunay user appears.

PDEL (parallel_delaunay_3d.cpp) is **permanently excluded** — we do
not wire in OpenMP. Single-thread BDEL is fast enough at our nB scale.
