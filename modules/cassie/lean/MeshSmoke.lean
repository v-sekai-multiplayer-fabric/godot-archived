/-
MeshSmoke — load an OBJ via the CassieObj FFI, build a CassieInverse.Mesh,
and print edge / valence / dihedral-angle stats.

  lake exe mesh_smoke [path/to/mesh.obj]

Default: E:/TOOL_cloth_dynamics/src/assets/meshes/remeshed/agenthat2.obj
-/

import CassieObj
import CassieInverse.Mesh
import CassieInverse.EdgeFeature
import CassieInverse.AdaptiveK
import CassieInverse.ChainWalk

open CassieAvbd.CycleDetect (Vec3)
open CassieInverse

/-- Read the OBJ FFI handle into a pure `Mesh`. The intermediate
    ByteArray of faces (little-endian uint32) is decoded into `Face`
    triples here so the rest of the inversion pipeline never touches
    raw bytes. -/
def meshFromObj (path : String) : IO Mesh := do
  let h ← CassieObj.load path
  let nv ← CassieObj.nVertices h
  let nf ← CassieObj.nFaces h
  let posOut := FloatArray.mk (Array.replicate (nv.toNat * 3) 0.0)
  let pos ← CassieObj.getPositions h posOut
  let triOut := ByteArray.mk (Array.replicate (nf.toNat * 3 * 4) (0 : UInt8))
  let tris ← CassieObj.getFaces h triOut
  CassieObj.free h
  let mut positions : Array Vec3 := #[]
  for i in [:nv.toNat] do
    let x := pos[3*i]!
    let y := pos[3*i + 1]!
    let z := pos[3*i + 2]!
    positions := positions.push (x, y, z)
  let mut faces : Array Face := #[]
  for t in [:nf.toNat] do
    let a := tris[12*t + 0]!.toNat ||| (tris[12*t + 1]!.toNat <<< 8) |||
             (tris[12*t + 2]!.toNat <<< 16) ||| (tris[12*t + 3]!.toNat <<< 24)
    let b := tris[12*t + 4]!.toNat ||| (tris[12*t + 5]!.toNat <<< 8) |||
             (tris[12*t + 6]!.toNat <<< 16) ||| (tris[12*t + 7]!.toNat <<< 24)
    let c := tris[12*t + 8]!.toNat ||| (tris[12*t + 9]!.toNat <<< 8) |||
             (tris[12*t + 10]!.toNat <<< 16) ||| (tris[12*t + 11]!.toNat <<< 24)
    faces := faces.push { a, b, c }
  return { positions, faces }

def main (args : List String) : IO Unit := do
  let path := args.headD
    "E:/TOOL_cloth_dynamics/src/assets/meshes/remeshed/agenthat2.obj"
  IO.eprintln s!"[mesh_smoke] loading {path}"
  let m ← meshFromObj path
  IO.eprintln s!"[mesh_smoke]   verts: {m.nVertices}  faces: {m.nFaces}"
  let edges := Mesh.buildEdges m
  IO.eprintln s!"[mesh_smoke]   edges: {edges.size}"
  -- Euler characteristic sanity: V - E + F = 2 for a closed manifold.
  -- (For surfaces with boundary we expect V - E + F = 1 + #components.)
  let chi : Int := (m.nVertices : Int) - (edges.size : Int) + (m.nFaces : Int)
  IO.eprintln s!"[mesh_smoke]   Euler χ = V - E + F = {chi}"
  -- Boundary edge count.
  let mut nBoundary : Nat := 0
  for e in edges do
    if e.fB.isNone then nBoundary := nBoundary + 1
  IO.eprintln s!"[mesh_smoke]   boundary edges: {nBoundary}"
  -- Vertex valence histogram (just min/max/avg).
  let val := Mesh.vertexValence m edges
  let mut vMin : Nat := 1000000
  let mut vMax : Nat := 0
  let mut vSum : Nat := 0
  for v in val do
    if v < vMin then vMin := v
    if v > vMax then vMax := v
    vSum := vSum + v
  let avg : Float := vSum.toFloat / val.size.toFloat
  IO.eprintln s!"[mesh_smoke]   vertex valence: min={vMin} avg={avg} max={vMax}"
  -- Dihedral histogram in 6 bins over [0, π].
  let dih := Mesh.dihedralAngles m edges
  let mut bins : Array Nat := Array.replicate 6 0
  let bin := 3.141592653589793 / 6.0
  for d in dih do
    let mut b := (d / bin).toUInt64.toNat
    if b ≥ 6 then b := 5
    bins := bins.set! b (bins[b]! + 1)
  IO.eprintln "[mesh_smoke]   dihedral histogram (6 bins over 0..π):"
  for i in [:6] do
    let lo : Float := i.toFloat * bin
    let hi : Float := (i + 1).toFloat * bin
    IO.eprintln s!"     [{lo}..{hi}): {bins[i]!}"
  -- High-feature edge count (bend > 60° = π/3 rad).
  let threshold : Float := 3.141592653589793 / 3.0
  let mut nHigh : Nat := 0
  for d in dih do
    if d > threshold then nHigh := nHigh + 1
  IO.eprintln s!"[mesh_smoke]   high-feature edges (bend > π/3): {nHigh}"

  -- K-sweep against target curve count 80.
  let scores := edgeFeatureScores m edges
  let (k, count, mask) := AdaptiveK.sweep m edges scores 80
  IO.eprintln s!"[mesh_smoke] AdaptiveK target=80 → K={k} chains={count}"
  -- Sample the chosen chains: report the size distribution.
  let chains := ChainWalk.findChains m edges mask
  IO.eprintln s!"[mesh_smoke]   chains materialized: {chains.size}"
  let mut chainMin : Nat := 1000000
  let mut chainMax : Nat := 0
  let mut chainSum : Nat := 0
  for c in chains do
    if c.size < chainMin then chainMin := c.size
    if c.size > chainMax then chainMax := c.size
    chainSum := chainSum + c.size
  let avg : Float := if chains.size = 0 then 0.0 else chainSum.toFloat / chains.size.toFloat
  IO.eprintln s!"[mesh_smoke]   chain length: min={chainMin} avg={avg} max={chainMax}"
