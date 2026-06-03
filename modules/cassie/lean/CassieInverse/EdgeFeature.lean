import CassieInverse.Mesh

/-!
# `CassieInverse.EdgeFeature` — per-edge feature scoring (EXPERIMENTAL / DEAD END)

**Status (2026-06-02)**: part of the retreated inversion pipeline. See
`CassieInverse/Mesh.lean` and the "Retreat from inversion" section of
the plan at `C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md`.
Documented dead-end; not on the forward build path.

Thin wrapper around `Mesh.dihedralAngles` that exposes the C++
extractor's scoring convention (boundary = π, otherwise
`acos(dot(nA, nB))`). The optional `curvatureWeight` blend in
`extract_graph_data` lifts performance on smoothly scanned meshes; it
isn't required for hat-class CASSIE-shaped surfaces and is left as a
follow-up.

The score is used by `CassieInverse.AdaptiveK` to threshold the
top-K edges and by `CassieInverse.ChainWalk` (transitively, via the
edge-kept mask) to delimit feature-chain boundaries.
-/
namespace CassieInverse

open CassieAvbd.CycleDetect

/-- Feature score per edge — currently identical to the dihedral angle
    (boundary = π, otherwise `acos(dot(nA, nB))`). Wrapped in its own
    function so `AdaptiveK` and `ChainWalk` import the scoring concept
    by name rather than reaching into `Mesh.dihedralAngles` directly. -/
def edgeFeatureScores (m : Mesh) (edges : Array Edge) : Array Float :=
  Mesh.dihedralAngles m edges

end CassieInverse
