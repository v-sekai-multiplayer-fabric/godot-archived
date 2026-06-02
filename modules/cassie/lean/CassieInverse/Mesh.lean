import CassieAvbd.CycleDetect.Vec

/-!
# `CassieInverse.Mesh` — mesh data + adjacency (EXPERIMENTAL / DEAD END)

**Status (2026-06-02)**: the inversion direction (mesh → CASSIE-shaped
strokes → patches) was retreated from. Smooth meshes have no
extractable boundary-stroke set, so CASSIE patches can't cover the
interior. Kept here as a documented dead-end; not on the forward
build path. See the plan file at
`C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md` (the
"Retreat from inversion" section) for the reasoning. Do not extend
without revisiting that decision.

First leaf of the Phase B student pipeline. Holds the mesh in
struct-of-arrays form (positions / faces as flat indices) and computes
the derived adjacency tables every downstream stage needs:

  - undirected edge list `(va, vb, fA, fB)` — boundary edges carry
    `fB = none` and feed the `acos(π)` boundary-edge feature score
    directly.
  - per-vertex valence — feature-edge chain walking terminates at
    vertices whose feature-degree ≠ 2.
  - per-face normal — needed for the dihedral angle on shared edges.
  - per-edge dihedral angle in radians — feeds `CassieInverse.EdgeFeature`
    (the next leaf).

Loaded from disk via `CassieObj.load` (see `CassieObj.lean`); this file
stays pure so the build doesn't need the OBJ FFI archive at type-check
time. The `Mesh.fromObj` smoke entry-point lives in
`MeshSmoke.lean`.
-/
namespace CassieAvbd.CycleDetect

end CassieAvbd.CycleDetect

namespace CassieInverse

open CassieAvbd.CycleDetect

abbrev VertexId := Nat
abbrev FaceId := Nat
abbrev EdgeId := Nat

/-- Triangle face: three vertex indices in winding order. -/
structure Face where
  a : VertexId
  b : VertexId
  c : VertexId
deriving Repr, Inhabited

/-- Undirected edge linking two vertices with up to two incident faces.
    Boundary edges carry `fB = none` and conventionally score as π
    radians in the feature-extraction stage. -/
structure Edge where
  va : VertexId
  vb : VertexId
  fA : FaceId
  fB : Option FaceId
deriving Repr, Inhabited

/-- A triangle mesh in struct-of-arrays form. The inversion student's
    leaf modules build their adjacency tables from this. -/
structure Mesh where
  positions : Array Vec3
  faces     : Array Face
deriving Repr, Inhabited

namespace Mesh

/-- Face normal computed from vertex positions (no smoothing). -/
def faceNormal (m : Mesh) (fid : FaceId) : Vec3 :=
  let f := m.faces[fid]!
  let pa := m.positions[f.a]!
  let pb := m.positions[f.b]!
  let pc := m.positions[f.c]!
  let n := cross (sub pb pa) (sub pc pa)
  let l := vlen n
  if l > 1.0e-12 then scl n (1.0 / l) else (0.0, 1.0, 0.0)

/-- Number of triangles. -/
@[inline] def nFaces (m : Mesh) : Nat := m.faces.size

/-- Number of vertices. -/
@[inline] def nVertices (m : Mesh) : Nat := m.positions.size

/-- Pack an undirected (va, vb) pair into a single Nat key so we can
    dedupe via a hash-equivalent linear scan. Smaller-vertex first. -/
@[inline] def edgeKey (va vb : VertexId) (nv : Nat) : Nat :=
  if va < vb then va * nv + vb else vb * nv + va

/-- Build the undirected edge list with up to 2 incident faces per
    edge. A boundary edge ends with `fB = none`. Non-manifold edges
    (≥3 incident faces) keep their first two faces and drop the rest
    — manifold input is the contract; non-manifold meshes pass
    through but may give bogus dihedral angles. -/
def buildEdges (m : Mesh) : Array Edge := Id.run do
  let nv := m.positions.size
  -- The third entry is the edge index in `edges`, used to update fB
  -- when the second incident face arrives.
  let mut seen : Array (Nat × EdgeId) := #[]
  let mut edges : Array Edge := #[]
  for fid in [:m.faces.size] do
    let f := m.faces[fid]!
    let pairs : Array (VertexId × VertexId) := #[(f.a, f.b), (f.b, f.c), (f.c, f.a)]
    for ab in pairs do
      let key := edgeKey ab.1 ab.2 nv
      let mut found : Option EdgeId := none
      for sk in seen do
        if sk.1 = key then
          found := some sk.2
          break
      match found with
      | none =>
        let eid := edges.size
        edges := edges.push { va := ab.1, vb := ab.2, fA := fid, fB := none }
        seen := seen.push (key, eid)
      | some eid =>
        let e := edges[eid]!
        match e.fB with
        | none => edges := edges.set! eid { e with fB := some fid }
        | some _ => pure ()  -- non-manifold; drop the third+
  return edges

/-- Per-vertex valence (number of incident edges). Built from the
    edge list rather than re-scanning faces. -/
def vertexValence (m : Mesh) (edges : Array Edge) : Array Nat := Id.run do
  let mut val : Array Nat := Array.replicate m.positions.size 0
  for e in edges do
    val := val.set! e.va (val[e.va]! + 1)
    val := val.set! e.vb (val[e.vb]! + 1)
  return val

/-- Per-edge dihedral angle in radians = `acos(dot(nA, nB))`. Flat
    edges score 0, a 90° crease scores π/2, anti-aligned normals
    (back-facing) score π. Boundary edges return π by convention —
    the C++ extractor's `extract_graph_data` uses the same encoding:
    boundary = π so boundary edges always rank highest in the
    feature-score top-K. -/
def dihedralAngles (m : Mesh) (edges : Array Edge) : Array Float :=
  edges.map fun e =>
    match e.fB with
    | none => 3.141592653589793
    | some fB =>
      let nA := faceNormal m e.fA
      let nB := faceNormal m fB
      let d := dot nA nB
      let dC := if d > 1.0 then 1.0 else if d < -1.0 then -1.0 else d
      Float.acos dC

end Mesh

end CassieInverse
