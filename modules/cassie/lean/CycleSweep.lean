/-
Cycle-finder sweep — runs `buildArrangement` + `findCycles` on the hat
fixture across a small (proximity, mergeEps) grid and reports the
exact-match count against `hatPatches`.

  lake exe cycle_sweep
-/

import CassieAvbd.CycleDetect
import CassieAvbd.CycleDetect.Fixtures.HatStrokes

open CassieAvbd.CycleDetect
open CassieAvbd.CycleDetect.Fixtures

/-- Map a cycle's edge ids back to the unique sorted set of source-
    polyline indices, then look those up in `hatStrokeIds` to get
    upstream stroke ids in sorted order. -/
def cycleToStrokeIds (g : Graph) (cycle : Array EdgeId) : Array Nat :=
  Id.run do
    let mut seen : Array Nat := #[]
    for eid in cycle do
      let pi := g.edges[eid]!.src
      if pi < hatStrokeIds.size then
        let sid := hatStrokeIds[pi]!
        if ¬ seen.contains sid then
          seen := seen.push sid
    return seen.qsort (· < ·)

/-- Count `hatPatches` whose strokesID set equals one of our cycles'
    stroke-id sets. -/
def countExact (g : Graph) (cycles : Array (Array EdgeId)) : Nat :=
  Id.run do
    let mut detected : Array (Array Nat) := #[]
    for cycle in cycles do
      let ids := cycleToStrokeIds g cycle
      if ¬ detected.contains ids then
        detected := detected.push ids
    let mut hits := 0
    for p in hatPatches do
      if detected.contains p then
        hits := hits + 1
    return hits

structure SweepRow where
  prox    : Float
  nodes   : Nat
  edges   : Nat
  cycles  : Nat          -- union of CCW + CW cycle sets, deduped by edge set
  exact   : Nat          -- exact matches against hatPatches
  exactSet : Array (Array Nat) := #[]  -- the per-config matched stroke-id sets
deriving Repr

/-- Union of all 4 walk variants (CCW/CW × exclude/no-exclude),
    deduped by edge-set signature so rotated duplicates don't
    double-count. -/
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

/-- For each cycle, the upstream stroke-id set. Deduped. -/
def cycleStrokeIdSets (g : Graph) (cs : Array (Array EdgeId)) : Array (Array Nat) :=
  Id.run do
    let mut out : Array (Array Nat) := #[]
    for c in cs do
      let ids := cycleToStrokeIds g c
      if ¬ out.contains ids then
        out := out.push ids
    return out

def runOne (prox : Float) : SweepRow :=
  let g := buildArrangement hatStrokes prox prox
  let cs := cyclesUnion g
  let sets := cycleStrokeIdSets g cs
  let exact := Id.run do
    let mut hits := 0
    for p in hatPatches do
      if sets.contains p then hits := hits + 1
    return hits
  { prox
  , nodes := g.nodes.size
  , edges := g.edges.size
  , cycles := cs.size
  , exact
  , exactSet := sets }

def main : IO Unit := do
  IO.println s!"hat strokes loaded: {hatStrokes.size} polylines, {hatPatches.size} upstream patches"
  let proxes : List Float := [0.0008, 0.0010, 0.0012, 0.0015, 0.0020, 0.0025]
  let mut grandSet : Array (Array Nat) := #[]
  for prox in proxes do
    let row := runOne prox
    IO.println s!"prox={row.prox}  n={row.nodes}  e={row.edges}  unique={row.cycles}  exact={row.exact}/{hatPatches.size}"
    for s in row.exactSet do
      if ¬ grandSet.contains s then grandSet := grandSet.push s
  -- Grand union across proximities, by stroke-id set.
  let mut grandExact := 0
  for p in hatPatches do
    if grandSet.contains p then grandExact := grandExact + 1
  IO.println s!"GRAND-by-sid  unique-sets={grandSet.size}  exact={grandExact}/{hatPatches.size}"
