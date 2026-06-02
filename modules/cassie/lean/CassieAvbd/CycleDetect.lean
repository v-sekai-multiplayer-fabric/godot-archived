/-!
# `CassieAvbd.CycleDetect` — planar arrangement face traversal

Pure-Lean cycle finder, iterated via `#eval` (sub-second type-check loop).
Once the algorithm stabilizes the kernel ports to a `SlangShaderModule`
for the runtime path (see CurveRdp.lean for the pattern).

This first commit focuses on the kernel shape: a triangle fixture is
built by hand to bypass the planar-arrangement build (which is the
heavy part and will land in a follow-up). The cycle walk runs the same
angular CCW pick we ship in C++, against a `Graph` value built up here.

For rotation interpolation in the walking-normal parallel transport
(future work):
 - Slerp-style interp: Godot's `Quaternion.spherical_cubic_interpolate`
   (NOT plain slerp — cubic through four control quaternions).
 - Translation interp: `Vector3.cubic_interpolate` (Catmull-Rom cubic).
 - For computing the actual rotation that takes "frame at node A" to
   "frame at node B", reuse the 7-point star encoding from
   `many_bone_ik` (E:\many_bone_ik/src/ik_effector_3d.cpp
   IKEffector3D::update_effector_tip_headings): 1 origin offset +
   ±X/±Y/±Z = 6 axis tips with optional per-axis priority weights —
   then solve via this project's polar decomposition
   (`CassieAvbd.PolarDecomp` / `cassie_polar.cpp`), NOT QCP. The polar
   path computes R = H · (HᵀH)^(-1/2) directly in 3×3 matrix-land, no
   quaternion intermediate, no SO(3) double-cover ambiguity. Pinned in
   Lean via `native_decide` against the C++ implementation.
-/

namespace CassieAvbd.CycleDetect

abbrev Vec3 := Float × Float × Float
abbrev NodeId := Nat
abbrev EdgeId := Nat

structure Edge where
  /-- Polyline samples; first vertex sits at node `na`, last at `nb`. -/
  pts : Array Vec3
  na  : NodeId
  nb  : NodeId
  /-- Source polyline / stroke index this edge belongs to. -/
  src : Nat
deriving Repr, Inhabited

structure Graph where
  nodes : Array Vec3
  edges : Array Edge
deriving Repr, Inhabited

-- ── Vec3 ops ────────────────────────────────────────────────────────────────

@[inline] def sub  (a b : Vec3) : Vec3 := (a.1 - b.1, a.2.1 - b.2.1, a.2.2 - b.2.2)
@[inline] def add  (a b : Vec3) : Vec3 := (a.1 + b.1, a.2.1 + b.2.1, a.2.2 + b.2.2)
@[inline] def scl  (a : Vec3) (s : Float) : Vec3 := (a.1 * s, a.2.1 * s, a.2.2 * s)
@[inline] def dot  (a b : Vec3) : Float := a.1 * b.1 + a.2.1 * b.2.1 + a.2.2 * b.2.2
@[inline] def cross (a b : Vec3) : Vec3 :=
  (a.2.1 * b.2.2 - a.2.2 * b.2.1,
   a.2.2 * b.1   - a.1   * b.2.2,
   a.1   * b.2.1 - a.2.1 * b.1)
@[inline] def vlen (a : Vec3) : Float := (dot a a).sqrt
@[inline] def normalize (a : Vec3) : Vec3 :=
  let l := vlen a
  if l < 1e-12 then (0.0, 0.0, 0.0) else scl a (1.0 / l)

-- ── Tangent along an edge, away from a given endpoint node ─────────────────

def tangentAwayFrom (e : Edge) (n : NodeId) : Vec3 :=
  let pts := e.pts
  if h : pts.size ≥ 2 then
    if n = e.na then normalize (sub pts[1]! pts[0]!)
    else normalize (sub pts[pts.size - 2]! pts.back!)
  else (0.0, 0.0, 0.0)

-- ── Per-node incident edge list ────────────────────────────────────────────

def nodeEdges (g : Graph) (n : NodeId) : Array EdgeId := Id.run do
  let mut out : Array EdgeId := #[]
  for i in [:g.edges.size] do
    let e := g.edges[i]!
    if e.na = n ∨ e.nb = n then out := out.push i
  return out

-- ── Next-CCW edge at a node in the plane perpendicular to `planeN` ─────────
-- Implements §4.4 of Yu 2021: project tangents into the plane, exclude
-- those whose in-plane projected magnitude < 0.7 (within ~30° of the
-- normal), pick smallest CCW angle from the incoming-edge-reversed
-- reference. Fallback to the best-projected one when nothing in-plane.

def nextEdgeAt (g : Graph) (n : NodeId) (incoming : EdgeId)
    (planeN : Vec3) (wantCcw : Bool) : Option EdgeId :=
  let eids := nodeEdges g n
  if eids.size < 2 then none
  else if eids.size = 2 then
    some (if eids[0]! = incoming then eids[1]! else eids[0]!)
  else Id.run do
    let inc := g.edges[incoming]!
    let tIn := tangentAwayFrom inc n
    let refP := sub tIn (scl planeN (dot tIn planeN))
    if vlen refP < 1e-10 then return none
    let ref := normalize refP
    let mut best : Option EdgeId := none
    let mut bestAng := if wantCcw then 2.0 * 3.141592653589793 + 1.0 else (-1.0)
    let mut fb : Option EdgeId := none
    let mut fbMag : Float := 0.0
    for eid in eids do
      if eid = incoming then continue
      let e := g.edges[eid]!
      let t := tangentAwayFrom e n
      let pUn := sub t (scl planeN (dot t planeN))
      let pMag := vlen pUn
      if pMag < 0.7 then
        if pMag > fbMag then fbMag := pMag; fb := some eid
        continue
      if pMag < 1e-10 then continue
      let p := scl pUn (1.0 / pMag)
      let cr := cross ref p
      let sinA := vlen cr * (if dot cr planeN ≥ 0 then 1.0 else -1.0)
      let cosA := min (max (dot ref p) (-1.0)) 1.0
      let mut ang := Float.atan2 sinA cosA
      if ang < 0 then ang := ang + 2.0 * 3.141592653589793
      if wantCcw then
        if ang < bestAng then bestAng := ang; best := some eid
      else
        if ang > bestAng then bestAng := ang; best := some eid
    return best.orElse (fun _ => fb)

-- ── Triangle fixture ───────────────────────────────────────────────────────
-- 3 nodes (A, B, C), 3 edges (AB, BC, CA). Expect find_cycles to find one
-- 3-edge cycle.

def triangleGraph : Graph :=
  { nodes := #[(0.0, 0.0, 0.0),   -- A = 0
                (1.0, 0.0, 0.0),  -- B = 1
                (0.5, 0.0, 1.0)]  -- C = 2
  , edges := #[
      { pts := #[(0.0, 0.0, 0.0), (1.0, 0.0, 0.0)], na := 0, nb := 1, src := 0 },  -- AB
      { pts := #[(1.0, 0.0, 0.0), (0.5, 0.0, 1.0)], na := 1, nb := 2, src := 1 },  -- BC
      { pts := #[(0.5, 0.0, 1.0), (0.0, 0.0, 0.0)], na := 2, nb := 0, src := 2 }   -- CA
    ] }

-- Triangle: 3 nodes, 3 edges. Smoke test.
#eval triangleGraph.nodes.size  -- expect 3
#eval triangleGraph.edges.size  -- expect 3

-- Pick the next edge at B (= node 1) walking in from AB (= edge 0) in
-- the Y-up plane, CCW direction. Expect BC (= edge 1).
#eval nextEdgeAt triangleGraph 1 0 (0.0, 1.0, 0.0) true  -- expect some 1

end CassieAvbd.CycleDetect
