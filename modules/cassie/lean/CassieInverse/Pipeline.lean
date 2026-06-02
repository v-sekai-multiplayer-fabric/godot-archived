import CassieInverse.Mesh
import CassieInverse.EdgeFeature
import CassieInverse.AdaptiveK
import CassieInverse.ChainWalk
import CassieInverse.Fit

/-!
# `CassieInverse.Pipeline` — top-level mesh → curvenet extraction

End-to-end wire: mesh → edges + dihedrals → top-K mask (AdaptiveK) →
chains (ChainWalk) → cubic Bezier per chain (Fit). The output mirrors
the shape `CassieCurvenetExtractor::extract_graph_data` returns on the
C++ side: a list of cubic poly-Bezier control-point arrays + the
endpoint node positions of each curve. JsonEmit consumes the result.

For Phase B's first cut every chain becomes a SINGLE cubic Bezier
segment; multi-segment per chain (sharp-corner subdivision) is a Phase
C refinement once the critic + Diagnose identify the chains where one
segment doesn't fit.
-/
namespace CassieInverse

open CassieAvbd.CycleDetect

structure Curvenet where
  /-- One cubic Bezier per stroke (4 control points). -/
  strokes : Array (Array Vec3)
  /-- The end-point world positions for each stroke (start, end). -/
  endpoints : Array (Vec3 × Vec3)
deriving Repr

namespace Pipeline

structure Params where
  /-- Target number of feature chains for AdaptiveK. -/
  targetCurveCount : Nat := 80

/-- Run the full extraction pipeline on a `Mesh`. Returns the
    Curvenet (strokes + endpoints) plus the picked K and chain count
    for logging. -/
def extractCurvenet (m : Mesh) (p : Params := {}) :
    Curvenet × Nat × Nat := Id.run do
  let edges := Mesh.buildEdges m
  let scores := edgeFeatureScores m edges
  let (k, count, mask) := AdaptiveK.sweep m edges scores p.targetCurveCount
  let chains := ChainWalk.findChains m edges mask
  let strokes := Fit.fitAllChains m chains
  -- Endpoint pairs for each stroke = first + last vertex position of
  -- the corresponding chain. Index alignment: chains[i] → strokes[i]
  -- as long as Fit.fitAllChains drops only zero-cubic chains (it
  -- doesn't, since we always emit at least the degenerate cubic for
  -- length ≥ 2). Keep them in sync via a parallel filter.
  let mut endpoints : Array (Vec3 × Vec3) := #[]
  for c in chains do
    if c.size ≥ 2 then
      let s := m.positions[c[0]!]!
      let e := m.positions[c[c.size - 1]!]!
      endpoints := endpoints.push (s, e)
  return ({ strokes, endpoints }, k, count)

end Pipeline

end CassieInverse
