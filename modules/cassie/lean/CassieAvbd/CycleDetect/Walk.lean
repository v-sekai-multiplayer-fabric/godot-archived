import CassieAvbd.CycleDetect.Vec
import CassieAvbd.CycleDetect.Graph

/-!
# `CassieAvbd.CycleDetect.Walk` — face cycle traversal

Walks the planar arrangement built by `Arrangement.lean`. At each node
along the walk the next edge is picked by angular CCW ordering in the
plane perpendicular to a supplied normal — the paper §4.4 procedure
(with the 0.7 in-plane-magnitude threshold and the best-projected
fallback for sharp nodes).

For now the plane normal is the graph's PCA plane normal. Later, when
the parallel-transport step lands, this becomes a per-step transported
normal — see the project's `CassieAvbd.PolarDecomp` for the rotation
solver (NOT QCP — we use closed-form polar decomp here).
-/
namespace CassieAvbd.CycleDetect

/-- Angular CCW (or CW) pick of the next edge at node `n` in the plane
    perpendicular to `planeN`, after entering on `incoming`. Returns
    `none` when no candidate exists; falls back to the best-projected
    (least out-of-plane) edge if all in-plane candidates fail the
    0.7 magnitude threshold. -/
def nextEdgeAt (g : Graph) (n : NodeId) (incoming : EdgeId)
    (planeN : Vec3) (wantCcw : Bool) (excludeOop : Bool := true)
    : Option EdgeId :=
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
    let mut bestAng : Float :=
      if wantCcw then 2.0 * 3.141592653589793 + 1.0 else -1.0
    let mut fb : Option EdgeId := none
    let mut fbMag : Float := 0.0
    for eid in eids do
      if eid = incoming then continue
      let e := g.edges[eid]!
      let t := tangentAwayFrom e n
      let pUn := sub t (scl planeN (dot t planeN))
      let pMag := vlen pUn
      if excludeOop ∧ pMag < 0.7 then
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

/-- Per-graph PCA plane normal. PCA on node positions; returns the
    eigenvector of the smallest eigenvalue of the covariance matrix
    via inverse power iteration. Falls back to Y-up if the cloud is
    degenerate. -/
def graphPlaneNormal (g : Graph) : Vec3 := Id.run do
  if g.nodes.isEmpty then return (0.0, 1.0, 0.0)
  let mut cx := 0.0; let mut cy := 0.0; let mut cz := 0.0
  for p in g.nodes do
    cx := cx + p.x; cy := cy + p.y; cz := cz + p.z
  let inv := 1.0 / g.nodes.size.toFloat
  cx := cx * inv; cy := cy * inv; cz := cz * inv
  let mut cxx := 0.0; let mut cyy := 0.0; let mut czz := 0.0
  let mut cxy := 0.0; let mut cxz := 0.0; let mut cyz := 0.0
  for p in g.nodes do
    let dx := p.x - cx; let dy := p.y - cy; let dz := p.z - cz
    cxx := cxx + dx*dx; cyy := cyy + dy*dy; czz := czz + dz*dz
    cxy := cxy + dx*dy; cxz := cxz + dx*dz; cyz := cyz + dy*dz
  let trace := cxx + cyy + czz
  let mut n : Vec3 := (0.0, 1.0, 0.0)
  for _ in [:8] do
    let cn : Vec3 :=
      (cxx*n.x + cxy*n.y + cxz*n.z,
       cxy*n.x + cyy*n.y + cyz*n.z,
       cxz*n.x + cyz*n.y + czz*n.z)
    let r : Vec3 :=
      (n.x*trace - cn.x, n.y*trace - cn.y, n.z*trace - cn.z)
    let r2 := dot r r
    if r2 < 1e-20 then break
    let l := r2.sqrt
    n := (r.x/l, r.y/l, r.z/l)
  return n

/-- Walk every half-edge once. Returns the list of cycles found,
    each as an `Array EdgeId` in traversal order. Duplicates across
    starting half-edges are removed by edge-set signature. -/
def findCycles (g : Graph) (wantCcw : Bool := true)
    (excludeOop : Bool := true) : Array (Array EdgeId) :=
  Id.run do
    let planeN := graphPlaneNormal g
    let mut cycles : Array (Array EdgeId) := #[]
    -- Dedupe by sorted edge-id signature. Linear-scan over `seen` is OK
    -- at the cycle counts we deal with (low hundreds); skip hash sets to
    -- stay on Init-only without `import Std.*`.
    let mut seen : Array (Array EdgeId) := #[]
    for seedEid in [:g.edges.size] do
      for startNid in [g.edges[seedEid]!.na, g.edges[seedEid]!.nb] do
        let mut path : Array EdgeId := #[]
        let mut pathArr : Array EdgeId := #[]  -- contains-check view of path
        let mut curEid := seedEid
        let mut curNid := startNid
        let mut closed := false
        let maxSteps := g.edges.size + 2
        for _ in [:maxSteps] do
          path := path.push curEid
          pathArr := pathArr.push curEid
          let nextNid := opposite g.edges[curEid]! curNid
          match nextEdgeAt g nextNid curEid planeN wantCcw excludeOop with
          | none => closed := false; break
          | some nextEid =>
            if nextEid = seedEid ∧ nextNid = startNid then
              if path.size ≥ 3 then
                closed := true
              break
            if pathArr.contains nextEid then
              break
            curEid := nextEid
            curNid := nextNid
        if closed then
          let sorted := path.qsort (· < ·)
          if ¬ seen.contains sorted then
            seen := seen.push sorted
            cycles := cycles.push path
    return cycles

end CassieAvbd.CycleDetect
