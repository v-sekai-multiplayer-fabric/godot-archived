/-
CyclePatch — close the cycle-detect → triangulate → fair loop.

Builds the hat arrangement, picks the longest detected cycle, extracts
its boundary polyline as a flat FloatArray, runs geogram constrained
Delaunay over it, then PMP implicit smoothing with the boundary held.

  lake exe cycle_patch
-/

import CassieAvbd.CycleDetect
import CassieAvbd.CycleDetect.Fixtures.HatStrokes
import CassiePmp.Mesh
import CassieGeogram.Delaunay

open CassieAvbd.CycleDetect
open CassiePmp
open CassieGeogram (delaunayFromBoundary delaunayFree)

/-- Union of all 4 walk variants, deduped by edge-set. Inlined from
    CycleSweep so CyclePatch doesn't drag that exe's `main` in. -/
def cyclesUnion (g : Graph) : Array (Array EdgeId) := Id.run do
  let mut seenSig : Array (Array EdgeId) := #[]
  let mut out : Array (Array EdgeId) := #[]
  for ccw in [true, false] do
    for excl in [true, false] do
      for c in findCycles g ccw excl do
        let sig := c.qsort (· < ·)
        if ¬ seenSig.contains sig then
          seenSig := seenSig.push sig
          out := out.push c
  return out

/-- Walk a cycle's edge list and emit the boundary polyline as a flat
    xyz xyz FloatArray. Drops the duplicate join vertex between adjacent
    edges by skipping each edge's first sample (it equals the previous
    edge's last sample at the shared node). -/
def cycleBoundary (g : Graph) (cycle : Array EdgeId) : FloatArray := Id.run do
  let mut out : Array Float := #[]
  if cycle.size = 0 then return FloatArray.mk out
  -- Establish orientation: figure out which endpoint of edge[0] connects
  -- to edge[1] — that's our "outgoing" side. We then emit edge[0] from
  -- the other end forward, and for each subsequent edge emit its samples
  -- in the direction that starts at the current node.
  let e0 := g.edges[cycle[0]!]!
  let e1 := g.edges[cycle[1]! % cycle.size]!
  -- shared node between e0 and e1
  let shared : NodeId :=
    if e0.nb = e1.na ∨ e0.nb = e1.nb then e0.nb else e0.na
  let mut prevEnd : NodeId := shared
  -- Emit edge[0] heading toward `shared`.
  let pts0 := e0.pts
  let n0 := pts0.size
  if e0.nb = shared then
    for i in [:n0] do
      let p := pts0[i]!
      out := out.push p.1; out := out.push p.2.1; out := out.push p.2.2
  else
    for i in [:n0] do
      let p := pts0[n0 - 1 - i]!
      out := out.push p.1; out := out.push p.2.1; out := out.push p.2.2
  -- Remaining edges: orient so first sample = prevEnd, skip that sample.
  for k in [1 : cycle.size] do
    let e := g.edges[cycle[k]!]!
    let pts := e.pts
    let n := pts.size
    let forward := (e.na = prevEnd)
    let startIdx := 1  -- skip the shared join vertex
    if forward then
      for i in [startIdx : n] do
        let p := pts[i]!
        out := out.push p.1; out := out.push p.2.1; out := out.push p.2.2
      prevEnd := e.nb
    else
      for i in [startIdx : n] do
        let p := pts[n - 1 - i]!
        out := out.push p.1; out := out.push p.2.1; out := out.push p.2.2
      prevEnd := e.na
  return FloatArray.mk out

/-- Find the cycle with the most boundary samples — likely the most
    stable to round-trip through Delaunay since it's the densest. -/
def pickLongestCycle (g : Graph) (cs : Array (Array EdgeId)) :
    Option (Array EdgeId) := Id.run do
  let mut bestIdx : Option Nat := none
  let mut bestLen : Nat := 0
  for i in [:cs.size] do
    let c := cs[i]!
    let mut len := 0
    for eid in c do
      len := len + g.edges[eid]!.pts.size
    if len > bestLen then
      bestLen := len
      bestIdx := some i
  match bestIdx with
  | some i => return some cs[i]!
  | none => return none

def main : IO Unit := do
  IO.println "[cycle_patch] building hat arrangement (spp=8, prox=0.0017)..."
  let strokes := CassieAvbd.CycleDetect.Fixtures.hatStrokes
  let g := buildArrangement strokes 0.0017 0.0017
  IO.println s!"[cycle_patch]   nodes={g.nodes.size}  edges={g.edges.size}"
  let cs := cyclesUnion g
  IO.println s!"[cycle_patch]   cycles found: {cs.size}"
  match pickLongestCycle g cs with
  | none => IO.println "[cycle_patch] no cycles — bail"
  | some cycle =>
    IO.println s!"[cycle_patch] longest cycle: {cycle.size} edges"
    let bd := cycleBoundary g cycle
    let n := bd.size / 3
    IO.println s!"[cycle_patch] boundary polyline: {n} samples"
    if n < 3 then
      IO.println "[cycle_patch] boundary too small — bail"
      return
    IO.println "[cycle_patch] geogram CDT2d..."
    let dh ← delaunayFromBoundary n.toUSize bd 0.0
    let nv ← CassieGeogram.nVertices dh
    let nt ← CassieGeogram.nTriangles dh
    IO.println s!"[cycle_patch]   Delaunay: {nv} verts, {nt} tris"
    let posOut := FloatArray.mk (Array.replicate (nv.toNat * 3) 0.0)
    let pos ← CassieGeogram.getPositions dh posOut
    let triOut := ByteArray.mk (Array.replicate (nt.toNat * 3 * 4) (0 : UInt8))
    let tris ← CassieGeogram.getTriangles dh triOut
    delaunayFree dh
    if nt = 0 then
      IO.println "[cycle_patch] no triangles — skip PMP"
      return
    IO.println "[cycle_patch] PMP implicit smoothing × 4..."
    let m ← meshNew nv pos nt tris
    markBoundaryFeature m
    implicitSmoothing m 0.0005 true
    implicitSmoothing m 0.0005 true
    implicitSmoothing m 0.0005 true
    implicitSmoothing m 0.0005 true
    let v1 ← CassiePmp.nVertices m
    let f1 ← CassiePmp.nFaces m
    IO.println s!"[cycle_patch] after smooth: {v1} verts, {f1} tris"
    let pOut := FloatArray.mk (Array.replicate (v1.toNat * 3) 0.0)
    let pSm ← CassiePmp.getPositions m pOut
    IO.println s!"[cycle_patch]   first vert: ({pSm[0]!}, {pSm[1]!}, {pSm[2]!})"
    meshFree m
  IO.println "[cycle_patch] done"
