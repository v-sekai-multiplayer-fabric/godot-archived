/-
CyclePatch — close the cycle-detect → triangulate → fair loop.

  lake exe cycle_patch
-/

import CassieAvbd.CycleDetect
import CassieAvbd.CycleDetect.Fixtures.HatStrokes
import CassiePmp.Mesh
import CassieGeogram.Delaunay

open CassieAvbd.CycleDetect
open CassiePmp
open CassieGeogram (delaunayFromBoundary delaunayFree)

/-- Union of all 4 walk variants, deduped by edge-set. -/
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

/-- IO-monadic boundary walker — produces the same flat xyz polyline as
    a pure version would, but as IO so we can trace + recover if a
    pathological input hits the underlying Lean codegen. -/
def cycleBoundary (g : Graph) (cycle : Array EdgeId) : IO FloatArray := do
  if cycle.size < 2 then return FloatArray.mk #[]
  let e0 := g.edges[cycle[0]!]!
  let e1 := g.edges[cycle[1]!]!
  let shared : NodeId :=
    if e0.nb == e1.na || e0.nb == e1.nb then e0.nb else e0.na
  let mut out : Array Float := #[]
  -- Edge 0: emit toward `shared`.
  let n0 := e0.pts.size
  if e0.nb == shared then
    for i in [:n0] do
      let p := e0.pts[i]!
      out := out.push p.1
      out := out.push p.2.1
      out := out.push p.2.2
  else
    for i in [:n0] do
      let p := e0.pts[n0 - 1 - i]!
      out := out.push p.1
      out := out.push p.2.1
      out := out.push p.2.2
  let mut prevEnd : NodeId := shared
  -- Continuation edges: skip the duplicated start vertex.
  for k in [1 : cycle.size] do
    let e := g.edges[cycle[k]!]!
    let n := e.pts.size
    if e.na == prevEnd then
      for i in [1 : n] do
        let p := e.pts[i]!
        out := out.push p.1
        out := out.push p.2.1
        out := out.push p.2.2
      prevEnd := e.nb
    else
      for i in [1 : n] do
        let p := e.pts[n - 1 - i]!
        out := out.push p.1
        out := out.push p.2.1
        out := out.push p.2.2
      prevEnd := e.na
  return FloatArray.mk out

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

/-- 2D orientation (cross product sign) on the XZ plane. -/
@[inline] def orient2D (ax az bx bz cx cz : Float) : Float :=
  (bx - ax) * (cz - az) - (bz - az) * (cx - ax)

/-- Strict 2D segment-segment crossing. Endpoints touching don't count
    (the closed-loop sample emission has adjacent segments share an
    endpoint by construction). -/
def segsCross (ax az bx bz cx cz dx dz : Float) : Bool :=
  let o1 := orient2D ax az bx bz cx cz
  let o2 := orient2D ax az bx bz dx dz
  let o3 := orient2D cx cz dx dz ax az
  let o4 := orient2D cx cz dx dz bx bz
  (o1 > 0 && o2 < 0 || o1 < 0 && o2 > 0)
    && (o3 > 0 && o4 < 0 || o3 < 0 && o4 > 0)

/-- True if the XZ-projected boundary polygon self-intersects — any two
    non-adjacent edges cross. CDT2d's exact predicates abort on these,
    so the cycle is unsuitable for triangulation regardless. -/
def boundarySelfIntersects (bd : FloatArray) (n : Nat) : Bool := Id.run do
  for i in [:n] do
    let i' := (i + 1) % n
    let ax := bd[3*i]!
    let az := bd[3*i + 2]!
    let bx := bd[3*i']!
    let bz := bd[3*i' + 2]!
    for j in [i + 2 : n] do
      -- Skip the closing pair (last edge wraps to share endpoint with first).
      if i = 0 && j = n - 1 then continue
      let j' := (j + 1) % n
      let cx := bd[3*j]!
      let cz := bd[3*j + 2]!
      let dx := bd[3*j']!
      let dz := bd[3*j' + 2]!
      if segsCross ax az bx bz cx cz dx dz then
        return true
  return false

/-- Shoelace area of the XZ projection. If ~0 the polygon is degenerate
    (collinear / collapsed-vertical) and CDT2d will abort on it. -/
def xzShoelaceArea (bd : FloatArray) (n : Nat) : Float := Id.run do
  if n < 3 then return 0.0
  let mut s : Float := 0.0
  for i in [:n] do
    let j := (i + 1) % n
    let xi := bd[3*i]!
    let zi := bd[3*i + 2]!
    let xj := bd[3*j]!
    let zj := bd[3*j + 2]!
    s := s + xi * zj - xj * zi
  return s.abs * 0.5

structure Patch where
  boundary : Nat
  verts    : Nat
  tris     : Nat
deriving Repr

/-- Triangulate one cycle. `none` when no patch comes out — too-small
    boundary, XZ-degenerate projection, or CDT2d produced no interior
    triangles. These are expected outcomes, not errors. -/
def patchOne (g : Graph) (cycle : Array EdgeId) :
    IO (Option Patch) := do
  let bd ← cycleBoundary g cycle
  let n := bd.size / 3
  if n < 4 then return none
  if xzShoelaceArea bd n < 1.0e-8 then return none
  if boundarySelfIntersects bd n then return none
  let dh ← delaunayFromBoundary n.toUSize bd 0.0
  let nv ← CassieGeogram.nVertices dh
  let nt ← CassieGeogram.nTriangles dh
  if nt = 0 then
    delaunayFree dh
    return none
  let posOut := FloatArray.mk (Array.replicate (nv.toNat * 3) 0.0)
  let _pos ← CassieGeogram.getPositions dh posOut
  let triOut := ByteArray.mk (Array.replicate (nt.toNat * 3 * 4) (0 : UInt8))
  let _tris ← CassieGeogram.getTriangles dh triOut
  delaunayFree dh
  return some { boundary := n, verts := nv.toNat, tris := nt.toNat }

/-- Worker mode: process a single cycle, print result on stdout, exit.
    Driver mode invokes this via subprocess so a CDT2d abort on one bad
    cycle doesn't crash the whole run. -/
def runOneCycle (idx : Nat) : IO Unit := do
  let strokes := CassieAvbd.CycleDetect.Fixtures.hatStrokes
  let g := buildArrangement strokes 0.0017 0.0017
  let cs := cyclesUnion g
  if idx >= cs.size then
    IO.println "missing"
    return
  match (← patchOne g cs[idx]!) with
  | none => IO.println "none"
  | some p => IO.println s!"ok {p.boundary} {p.verts} {p.tris}"

def driverMain : IO Unit := do
  IO.eprintln "[cycle_patch] building hat arrangement (spp=8, prox=0.0017)..."
  let strokes := CassieAvbd.CycleDetect.Fixtures.hatStrokes
  let g := buildArrangement strokes 0.0017 0.0017
  IO.eprintln s!"[cycle_patch]   nodes={g.nodes.size}  edges={g.edges.size}"
  let cs := cyclesUnion g
  IO.eprintln s!"[cycle_patch]   cycles found: {cs.size}"
  let mut ok := 0
  let mut tooSmall := 0
  let mut skipped := 0
  let mut totalTris := 0
  for i in [:cs.size] do
    let c := cs[i]!
    -- Skip cycles that traverse the same edge more than once — degenerate
    -- "lollipop" walks from the cycle-finder that self-intersect and
    -- crash CDT2d's exact predicates.
    -- Collect the visited node sequence; skip cycles that revisit a
    -- node (figure-8 / lollipop topology). Reconstruct nodes by walking
    -- the edge list and pivoting through shared endpoints.
    let mut hasDup := false
    if c.size >= 2 then
      let e0 := g.edges[c[0]!]!
      let e1 := g.edges[c[1]!]!
      let mut prev : NodeId :=
        if e0.nb == e1.na || e0.nb == e1.nb then e0.nb else e0.na
      let start : NodeId := if prev == e0.nb then e0.na else e0.nb
      let mut visited : Array NodeId := #[start, prev]
      for k in [1 : c.size] do
        let e := g.edges[c[k]!]!
        let nxt : NodeId := if e.na == prev then e.nb else e.na
        -- The last node of the cycle wraps to start — that's expected
        -- and shouldn't count as a revisit.
        if k + 1 < c.size && visited.any (· == nxt) then hasDup := true
        visited := visited.push nxt
        prev := nxt
    if hasDup then
      skipped := skipped + 1
      continue
    -- Spawn ourselves with --cycle=i so a CDT2d abort in CDT2d's exact
    -- predicates doesn't kill the driver. Pattern: validate upstream by
    -- isolating each call; the abort then surfaces as a non-zero exit
    -- code that the driver treats as "skip this cycle, keep going."
    let exe := (← IO.appPath).toString
    let out ← IO.Process.output {
      cmd := exe, args := #[s!"--cycle={i}"], stdin := .null }
    if out.exitCode ≠ 0 then
      skipped := skipped + 1
      IO.eprintln s!"  [{i}] {c.size}e -> aborted (exit={out.exitCode})"
      continue
    let line := out.stdout.trim
    if line == "none" then
      tooSmall := tooSmall + 1
    else if line.startsWith "ok " then
      let parts := ((line.drop 3).toString).splitOn " "
      match parts with
      | [n, v, t] =>
        let nN := n.toNat!
        let vN := v.toNat!
        let tN := t.toNat!
        ok := ok + 1
        totalTris := totalTris + tN
        IO.eprintln s!"  [{i}] {c.size}e {nN}s -> {vN}v {tN}t"
      | _ =>
        skipped := skipped + 1
    else
      skipped := skipped + 1
  IO.eprintln ""
  IO.eprintln s!"[cycle_patch] patches    {ok}/{cs.size}"
  IO.eprintln s!"[cycle_patch] no patch   {tooSmall}/{cs.size}  (too-small / XZ-degenerate / empty Delaunay)"
  IO.eprintln s!"[cycle_patch] skipped    {skipped}/{cs.size}  (lollipop topology)"
  IO.eprintln s!"[cycle_patch] total Delaunay triangles: {totalTris}"
  IO.eprintln "[cycle_patch] done"

/-- Dispatch: `lake exe cycle_patch` → driver; `lake exe cycle_patch
    --cycle=N` → worker on cycle N. -/
def main (args : List String) : IO Unit := do
  match args with
  | [arg] =>
    if arg.startsWith "--cycle=" then
      runOneCycle ((arg.drop 8).toString).toNat!
    else
      driverMain
  | _ => driverMain
