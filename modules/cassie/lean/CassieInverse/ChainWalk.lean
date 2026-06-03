import CassieInverse.Mesh

/-!
# `CassieInverse.ChainWalk` — feature-edge chains (EXPERIMENTAL / DEAD END)

**Status (2026-06-02)**: part of the retreated inversion pipeline. See
`CassieInverse/Mesh.lean` and the "Retreat from inversion" section of
the plan at `C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md`.
Documented dead-end; not on the forward build path.

Given a feature-edge mask (which edges are "kept" by the top-K
threshold), walks each maximal chain of feature-valence-2 vertices and
emits its vertex sequence. The walk terminates at:

  - vertices with feature-valence ≠ 2 (junctions / endpoints),
  - or closing back at the start (the chain is a closed loop).

Used by `CassieInverse.AdaptiveK` to count chains for the K-sweep, and
by `CassieInverse.Fit` to feed each chain into the RDP + Schneider
refit. Mirrors the C++ `cassie_curvenet_extractor`'s graph-walk pass.
-/
namespace CassieInverse

open CassieAvbd.CycleDetect

namespace ChainWalk

/-- Per-vertex list of incident KEPT edge IDs, derived from the
    `kept : Array Bool` mask. -/
def buildVertexKeptEdges (m : Mesh) (edges : Array Edge)
    (kept : Array Bool) : Array (Array EdgeId) := Id.run do
  let mut out : Array (Array EdgeId) :=
    Array.replicate m.positions.size #[]
  for eid in [:edges.size] do
    if !kept[eid]! then continue
    let e := edges[eid]!
    out := out.set! e.va (out[e.va]!.push eid)
    out := out.set! e.vb (out[e.vb]!.push eid)
  return out

/-- The "other" endpoint of `eid` given one endpoint `v`. -/
@[inline] def otherEnd (edges : Array Edge) (eid : EdgeId)
    (v : VertexId) : VertexId :=
  let e := edges[eid]!
  if e.va = v then e.vb else e.va

/-- Walk one chain starting from edge `seedEid` at vertex `startV`,
    stepping through degree-2 feature vertices until a junction or the
    start is reached. Marks visited edges in `visited`. Returns the
    vertex sequence (length ≥ 2 for any non-empty chain). -/
def walkChain (edges : Array Edge)
    (vertexKept : Array (Array EdgeId))
    (seedEid : EdgeId) (startV : VertexId)
    (visited : Array Bool) : Array VertexId × Array Bool := Id.run do
  let mut visited := visited
  let mut vs : Array VertexId := #[startV]
  let mut curEid := seedEid
  let mut curV := startV
  let maxSteps := edges.size + 2
  for _ in [:maxSteps] do
    if visited[curEid]! then break
    visited := visited.set! curEid true
    let nextV := otherEnd edges curEid curV
    vs := vs.push nextV
    -- Stop at junctions (feature-valence ≠ 2) or back at the start.
    if nextV = startV then break
    let nbrs := vertexKept[nextV]!
    if nbrs.size ≠ 2 then break
    -- Step to the OTHER kept edge at this degree-2 vertex.
    let nextEid := if nbrs[0]! = curEid then nbrs[1]! else nbrs[0]!
    curEid := nextEid
    curV := nextV
  return (vs, visited)

/-- All feature-edge chains in `edges` under the `kept` mask. Each
    chain is a sequence of vertex IDs (the polyline the Schneider
    refit will see). -/
def findChains (m : Mesh) (edges : Array Edge) (kept : Array Bool) :
    Array (Array VertexId) := Id.run do
  let vertexKept := buildVertexKeptEdges m edges kept
  let mut visited : Array Bool := Array.replicate edges.size false
  let mut chains : Array (Array VertexId) := #[]
  -- Pass 1: chains anchored at junctions (feature-valence ≠ 2).
  for v in [:m.positions.size] do
    let nbrs := vertexKept[v]!
    if nbrs.size = 2 then continue
    for seedEid in nbrs do
      if visited[seedEid]! then continue
      let (vs, v') := walkChain edges vertexKept seedEid v visited
      visited := v'
      if vs.size ≥ 2 then chains := chains.push vs
  -- Pass 2: closed loops that have no junction — pick any unvisited
  -- kept edge and walk it.
  for eid in [:edges.size] do
    if !kept[eid]! ∨ visited[eid]! then continue
    let e := edges[eid]!
    let (vs, v') := walkChain edges vertexKept eid e.va visited
    visited := v'
    if vs.size ≥ 2 then chains := chains.push vs
  return chains

/-- Just count the chains without materializing the vertex sequences —
    fast inner loop for `CassieInverse.AdaptiveK`'s K-sweep. -/
def countChains (m : Mesh) (edges : Array Edge) (kept : Array Bool) :
    Nat :=
  (findChains m edges kept).size

end ChainWalk

end CassieInverse
