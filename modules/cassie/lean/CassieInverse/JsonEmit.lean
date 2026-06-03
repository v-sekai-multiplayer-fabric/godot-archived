import CassieInverse.Pipeline

/-!
# `CassieInverse.JsonEmit` — `cassie-raw`-shaped JSON output (EXPERIMENTAL / DEAD END)

**Status (2026-06-02)**: part of the retreated inversion pipeline. See
`CassieInverse/Mesh.lean` and the "Retreat from inversion" section of
the plan at `C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md`.
Documented dead-end; not on the forward build path.

Writes the Pipeline output in the JSON shape `cassie-raw.context.jsonld`
defines: top-level `allSketchedStrokes` array, each stroke object with
`ctrlPts` (cubic poly-Bezier control points), plus the per-stroke
flags CASSIE records (`onSurface` / `planar` / `closedLoop` all false
for now — the inversion side has no notion of these), and an empty
`allCreatedPatches` / minimal `systemStates` to keep the schema
shape valid for downstream consumers that load via the JSON-LD
context.
-/
namespace CassieInverse

open CassieAvbd.CycleDetect

namespace JsonEmit

private def fmtFloat (x : Float) : String := toString x

private def vec3ToJson (v : Vec3) : String :=
  "{\"x\": " ++ fmtFloat v.1 ++ ", \"y\": " ++ fmtFloat v.2.1 ++
    ", \"z\": " ++ fmtFloat v.2.2 ++ "}"

private def ctrlPtsToJson (cp : Array Vec3) : String := Id.run do
  let mut s := "["
  for i in [:cp.size] do
    if i > 0 then s := s ++ ", "
    s := s ++ vec3ToJson cp[i]!
  return s ++ "]"

private def strokeToJson (id : Nat) (cp : Array Vec3) : String :=
  "{\"id\": " ++ toString id ++
    ", \"ctrlPts\": " ++ ctrlPtsToJson cp ++
    ", \"inputSamples\": []" ++
    ", \"appliedPositionConstraints\": []" ++
    ", \"rejectedPositionConstraints\": []" ++
    ", \"onSurface\": false" ++
    ", \"planar\": false" ++
    ", \"closedLoop\": false}"

/-- Emit the Curvenet as `cassie-raw`-shaped JSON. -/
def emit (cv : Curvenet) : String := Id.run do
  let mut strokes : Array String := #[]
  for i in [:cv.strokes.size] do
    strokes := strokes.push (strokeToJson i cv.strokes[i]!)
  let strokesStr := ",".intercalate strokes.toList
  return "{\"sketchSystem\": 0, \"sketchModel\": 0, \"interactionMode\": 2"
    ++ ", \"systemStates\": []"
    ++ ", \"allSketchedStrokes\": [" ++ strokesStr ++ "]"
    ++ ", \"allCreatedPatches\": []}"

/-- Emit the Curvenet's chain polylines directly as the simplified
    polylines shape that `cycle_patch --input` consumes. Bypasses the
    cubic-Bezier approximation entirely so the cycle_patch arrangement
    build sees the actual chain geometry. -/
def emitPolylines (cv : Curvenet) : String := Id.run do
  let mut entries : Array String := #[]
  for i in [:cv.chainPolylines.size] do
    let poly := cv.chainPolylines[i]!
    if poly.size < 2 then continue
    let mut ptStrs : Array String := #[]
    for j in [:poly.size] do
      let p := poly[j]!
      ptStrs := ptStrs.push s!"[{p.1}, {p.2.1}, {p.2.2}]"
    let pts := ",".intercalate ptStrs.toList
    entries := entries.push s!"\{\"id\": {i}, \"pts\": [{pts}]}"
  let body := ",".intercalate entries.toList
  return "{\"strokes\": [" ++ body ++ "]}"

end JsonEmit

end CassieInverse
