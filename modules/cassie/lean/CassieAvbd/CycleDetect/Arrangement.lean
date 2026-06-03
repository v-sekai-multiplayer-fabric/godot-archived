import CassieAvbd.CycleDetect.Vec
import CassieAvbd.CycleDetect.Graph
import CassieAvbd.CycleDetect.NodeAugment

/-!
# `CassieAvbd.CycleDetect.Arrangement` — planar arrangement build

Offline one-shot build: feed all stroke polylines, get a planar curve
network with crossings registered as shared nodes. Mirrors C++
`CassieSketchGraph::build_from_polylines`.

Algorithm (matches the C++ implementation we ship):
  1. Per-polyline AABB inflated by `proximity` for the outer cull.
  2. Per-polyline cumulative arc-length array so a sub-segment can
     be turned into a polyline parameter for the split index.
  3. For each unordered polyline pair `(i, j)` whose AABBs overlap:
     for each segment pair `(a, b)` whose per-segment AABBs overlap
     (proximity-inflated), run segment-segment closest-pair. Within
     `proximity` → record a split position on both polylines, both at
     the midpoint of the closest pair.
  4. Sort each polyline's splits by arc-length, dedupe spatially
     within `mergeEps`.
  5. Walk each polyline, emitting one sub-edge per slice between
     consecutive splits. `findOrCreate` snaps slice endpoints to
     existing nodes within `mergeEps`.

For the cycle-finder's later angular sort to make sense, the split
positions are the EXACT same world-space point on both colliding
polylines — guaranteed because both polylines record the midpoint
position rather than each computing its own projection back.
-/
namespace CassieAvbd.CycleDetect

/-- Closest pair on two 3D segments. Returns the parameters `s`, `t`
    on `(a0, a1)` and `(b0, b1)` and the squared distance between the
    closest points. Standard clamped-projection formulation. -/
structure ClosestResult where
  s : Float
  t : Float
  dist2 : Float
deriving Repr, Inhabited

def segSegClosest (a0 a1 b0 b1 : Vec3) : ClosestResult :=
  let d1 := sub a1 a0
  let d2 := sub b1 b0
  let r  := sub a0 b0
  let a  := dot d1 d1
  let e  := dot d2 d2
  let f  := dot d2 r
  let eps : Float := 1e-20
  let (s, t) :=
    if a ≤ eps && e ≤ eps then (0.0, 0.0)
    else if a ≤ eps then (0.0, min (max (f / e) 0.0) 1.0)
    else
      let c := dot d1 r
      if e ≤ eps then (min (max ((-c) / a) 0.0) 1.0, 0.0)
      else
        let b := dot d1 d2
        let denom := a * e - b * b
        let s0 := if denom > eps then min (max ((b * f - c * e) / denom) 0.0) 1.0 else 0.0
        let t0 := (b * s0 + f) / e
        if t0 < 0 then (min (max ((-c) / a) 0.0) 1.0, 0.0)
        else if t0 > 1 then (min (max ((b - c) / a) 0.0) 1.0, 1.0)
        else (s0, t0)
  let cpA := add a0 (scl d1 s)
  let cpB := add b0 (scl d2 t)
  let d := sub cpA cpB
  { s, t, dist2 := dot d d }

structure Split where
  arcLen : Float
  pos    : Vec3
deriving Repr, Inhabited

private def aabbExpand (poly : Array Vec3) (prox : Float) : Vec3 × Vec3 :=
  Id.run do
    let mut mn := poly[0]!
    let mut mx := poly[0]!
    for p in poly do
      if p.x < mn.x then mn := (p.x, mn.y, mn.z)
      if p.y < mn.y then mn := (mn.x, p.y, mn.z)
      if p.z < mn.z then mn := (mn.x, mn.y, p.z)
      if p.x > mx.x then mx := (p.x, mx.y, mx.z)
      if p.y > mx.y then mx := (mx.x, p.y, mx.z)
      if p.z > mx.z then mx := (mx.x, mx.y, p.z)
    return (sub mn (prox, prox, prox), add mx (prox, prox, prox))

private def cumLen (poly : Array Vec3) : Array Float := Id.run do
  let mut cl : Array Float := #[0.0]
  for k in [1:poly.size] do
    cl := cl.push (cl.back! + vdist poly[k-1]! poly[k]!)
  return cl

private def aabbOverlap (a b : Vec3 × Vec3) : Bool :=
  ¬ (a.2.x < b.1.x ∨ a.1.x > b.2.x ∨
     a.2.y < b.1.y ∨ a.1.y > b.2.y ∨
     a.2.z < b.1.z ∨ a.1.z > b.2.z)

/-- Pairwise crossing finder. Returns, for each polyline, the list of
    (arcLen, world-space crossing position).

    For each ordered pair `(i, j)` with `i < j`, sweep the cartesian
    sample-pair grid `(a, b)` and collect every pair within `prox`.
    Then cluster adjacent hits in the grid (8-connectivity in row-major
    emission order is correct because `(a-1, b-1)`, `(a-1, b)`,
    `(a-1, b+1)`, and `(a, b-1)` are all processed before `(a, b)`).
    Emit ONE split per cluster — the hit with the smallest squared
    distance.

    This mirrors Unity's `GetClosestProjection` semantics, which
    detects each true intersection between two polylines once rather
    than once per sample-pair within prox. Without the clustering,
    two parallel-running strokes produce O(samples) spurious splits
    per pair; the post-split spatial dedupe in `buildArrangement` only
    catches the world-space overlap, not the arc-length spread.
    -/
def findAllSplits (polys : Array (Array Vec3)) (prox : Float)
    : Array (Array Split) := Id.run do
  let P := polys.size
  let prox2 := prox * prox
  let aabbs := polys.map (aabbExpand · prox)
  let cls   := polys.map cumLen
  let mut splits : Array (Array Split) := (List.replicate P #[]).toArray
  for i in [:P] do
    let pi := polys[i]!
    let ai := aabbs[i]!
    for j in [i+1:P] do
      let aj := aabbs[j]!
      if ¬ aabbOverlap ai aj then continue
      let pj := polys[j]!
      -- Phase 1: collect raw hits in row-major (a, b) order.
      let mut hitA : Array Nat := #[]
      let mut hitB : Array Nat := #[]
      let mut hitD2 : Array Float := #[]
      let mut hitMid : Array Vec3 := #[]
      let mut hitS : Array Float := #[]
      let mut hitT : Array Float := #[]
      for a in [:pi.size-1] do
        let a0 := pi[a]!
        let a1 := pi[a+1]!
        for b in [:pj.size-1] do
          let b0 := pj[b]!
          let b1 := pj[b+1]!
          let r := segSegClosest a0 a1 b0 b1
          if r.dist2 > prox2 then continue
          let cpA := add a0 (scl (sub a1 a0) r.s)
          let cpB := add b0 (scl (sub b1 b0) r.t)
          let mid := scl (add cpA cpB) 0.5
          hitA := hitA.push a
          hitB := hitB.push b
          hitD2 := hitD2.push r.dist2
          hitMid := hitMid.push mid
          hitS := hitS.push r.s
          hitT := hitT.push r.t
      if hitA.isEmpty then continue
      -- Phase 2: assign each hit to a cluster id by looking backward
      -- through already-classified hits for an 8-connected neighbor.
      let nHits := hitA.size
      let mut cluster : Array Nat := Array.replicate nHits 0
      let mut nClusters : Nat := 0
      for k in [:nHits] do
        let ak := hitA[k]!
        let bk := hitB[k]!
        let mut assigned := false
        for k' in [:k] do
          let ak' := hitA[k']!
          let bk' := hitB[k']!
          -- |Δa| ≤ 1 ∧ |Δb| ≤ 1 (8-connectivity)
          let daOK := ak' + 1 ≥ ak ∧ ak + 1 ≥ ak'
          let dbOK := bk' + 1 ≥ bk ∧ bk + 1 ≥ bk'
          if daOK ∧ dbOK then
            cluster := cluster.set! k cluster[k']!
            assigned := true
            break
        if ¬ assigned then
          cluster := cluster.set! k nClusters
          nClusters := nClusters + 1
      -- Phase 3: per cluster, pick the closest hit (min dist²) and
      -- emit one split on each polyline AT THAT HIT — but skip
      -- clusters whose minimum lies at a segment-endpoint pair
      -- (s∈{0,1} and t∈{0,1}). Endpoint-pair minima happen when two
      -- polylines are parallel and merely come close; the closest pair
      -- pins to the corner sample. Real crossings have an interior
      -- minimum on at least one of the two segments. Threshold 0.05
      -- (5 % of segment length) — looser than the typical sub-sample
      -- jitter but tight enough that an actual crossing's minimum
      -- registers as interior on one side.
      let endpointEps : Float := 0.05
      for cid in [:nClusters] do
        let mut bestIx : Option Nat := none
        let mut bestD2 : Float := prox2 + 1.0
        for k in [:nHits] do
          if cluster[k]! = cid ∧ hitD2[k]! < bestD2 then
            bestD2 := hitD2[k]!
            bestIx := some k
        match bestIx with
        | none => pure ()
        | some k =>
          let sV := hitS[k]!
          let tV := hitT[k]!
          let sInterior := sV > endpointEps ∧ sV < 1.0 - endpointEps
          let tInterior := tV > endpointEps ∧ tV < 1.0 - endpointEps
          if ¬ (sInterior ∨ tInterior) then
            -- Endpoint-only minimum: skip. The two polylines come
            -- close at their corners but don't cross.
            pure ()
          else
            let a := hitA[k]!
            let b := hitB[k]!
            let segLenA := cls[i]![a+1]! - cls[i]![a]!
            let segLenB := cls[j]![b+1]! - cls[j]![b]!
            let mid := hitMid[k]!
            splits := splits.modify i (·.push
              { arcLen := cls[i]![a]! + sV * segLenA, pos := mid })
            splits := splits.modify j (·.push
              { arcLen := cls[j]![b]! + tV * segLenB, pos := mid })
  return splits

/-- Build the planar arrangement from a list of polylines.
    `proximity`: crossings within this distance get a shared node.
    `mergeEps`: spatial tolerance for snapping slice endpoints to
    existing nodes. -/
def buildArrangement (polys : Array (Array Vec3))
    (proximity mergeEps : Float) : Graph := Id.run do
  let splits := findAllSplits polys proximity
  let mut nodes : Array Vec3 := #[]
  let mut edges : Array Edge := #[]
  let findOrCreate (nodes : Array Vec3) (pos : Vec3) : Array Vec3 × NodeId :=
    Id.run do
      for k in [:nodes.size] do
        if vdist pos nodes[k]! ≤ mergeEps then return (nodes, k)
      return (nodes.push pos, nodes.size)
  for i in [:polys.size] do
    let poly := polys[i]!
    let cl   := cumLen poly
    let sps  := (splits[i]!.toList.mergeSort
                  (fun a b => a.arcLen < b.arcLen)).toArray
    let mut uniq : Array Split := #[]
    for sp in sps do
      if uniq.isEmpty ∨ vdist sp.pos uniq.back!.pos > mergeEps then
        uniq := uniq.push sp
    let mut current : Array Vec3 := #[poly[0]!]
    let mut sIx := 0
    for k in [:poly.size-1] do
      let segEndT := cl[k+1]!
      while sIx < uniq.size ∧ uniq[sIx]!.arcLen ≤ segEndT do
        let cut := uniq[sIx]!.pos
        if current.size > 0 ∧ vdist cut current.back! > mergeEps then
          current := current.push cut
        if current.size ≥ 2 then
          let (n1, na) := findOrCreate nodes current[0]!
          nodes := n1
          let (n2, nb) := findOrCreate nodes current.back!
          nodes := n2
          edges := edges.push { pts := current, na, nb, src := i }
        current := #[cut]
        sIx := sIx + 1
      if k + 1 < poly.size then
        let nxt := poly[k+1]!
        if current.isEmpty ∨ vdist nxt current.back! > mergeEps then
          current := current.push nxt
    if current.size ≥ 2 then
      let (n1, na) := findOrCreate nodes current[0]!
      nodes := n1
      let (n2, nb) := findOrCreate nodes current.back!
      nodes := n2
      edges := edges.push { pts := current, na, nb, src := i }
  return { nodes, edges }

/-- Build the planar arrangement and populate `nodeMeta` (per-node
    fitted normal, isSharp flag, CCW-sorted neighbors) in one call.
    The Unity-parity walk (Phase B.0) uses this; the legacy path keeps
    calling `buildArrangement` directly and ignores `nodeMeta`. -/
def buildArrangementAugmented (polys : Array (Array Vec3))
    (prox mergeEps : Float) : Graph :=
  NodeAugment.augment (buildArrangement polys prox mergeEps)

end CassieAvbd.CycleDetect
