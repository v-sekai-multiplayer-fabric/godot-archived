import CassieInverse.Mesh
import CassieInverse.EdgeFeature
import CassieInverse.AdaptiveK
import CassieInverse.ChainWalk
import CassieInverse.Fit

/-!
# `CassieInverse.Pipeline` — top-level mesh → curvenet (EXPERIMENTAL)

See `CassieInverse/Mesh.lean` header for the retreat note. The
extraction itself works; CASSIE's downstream forward pipeline just
can't cover the regions a smooth mesh has no strokes for. Kept as a
documented dead-end.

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
  /-- One cubic Bezier per stroke (4 control points). Approximation of
      the underlying chain, used by the `cassie-raw` JSON output. -/
  strokes : Array (Array Vec3)
  /-- The end-point world positions for each stroke (start, end). -/
  endpoints : Array (Vec3 × Vec3)
  /-- The raw chain polylines (vertex positions in order). Carried
      alongside the cubic approximation so the polylines JSON output
      (consumed by `cycle_patch --input`) doesn't have to round-trip
      through the single-cubic Bezier sampling that loses geometry. -/
  chainPolylines : Array (Array Vec3)
deriving Repr

namespace Pipeline

structure Params where
  /-- Target number of feature chains for AdaptiveK. -/
  targetCurveCount : Nat := 80

/-- Bbox diagonal of the mesh in input space. Callers use this to
    pick a scale-aware prox for `cycle_patch` so the endpoint-merge
    tolerance lands at the same fraction of bbox the CASSIE hat used
    (≈0.0017 / 0.5 bbox-diag ≈ 0.34 % of the diagonal). -/
def bboxDiag (m : Mesh) : Float := Id.run do
  if m.positions.isEmpty then return 1.0
  let mut mn := m.positions[0]!
  let mut mx := m.positions[0]!
  for p in m.positions do
    if p.1 < mn.1 then mn := (p.1, mn.2.1, mn.2.2)
    if p.2.1 < mn.2.1 then mn := (mn.1, p.2.1, mn.2.2)
    if p.2.2 < mn.2.2 then mn := (mn.1, mn.2.1, p.2.2)
    if p.1 > mx.1 then mx := (p.1, mx.2.1, mx.2.2)
    if p.2.1 > mx.2.1 then mx := (mx.1, p.2.1, mx.2.2)
    if p.2.2 > mx.2.2 then mx := (mx.1, mx.2.1, p.2.2)
  return vlen (sub mx mn)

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
  let mut endpoints : Array (Vec3 × Vec3) := #[]
  let mut polylines : Array (Array Vec3) := #[]
  for c in chains do
    if c.size ≥ 2 then
      let s := m.positions[c[0]!]!
      let e := m.positions[c[c.size - 1]!]!
      endpoints := endpoints.push (s, e)
      polylines := polylines.push (c.map (fun v => m.positions[v]!))
  return ({ strokes, endpoints, chainPolylines := polylines }, k, count)

end Pipeline

end CassieInverse
