import CassieInverse.Pipeline

/-!
# `CassieInverse.JsonEmit` — `cassie-raw`-shaped JSON output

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

/-- Emit the Curvenet as the simplified polylines shape that
    `cycle_patch --input` consumes. Each stroke renders the cubic at
    `samples` evenly-spaced parameter values along [0,1]. -/
def emitPolylines (cv : Curvenet) (samples : Nat := 8) : String := Id.run do
  let bezier (cp : Array Vec3) (t : Float) : Vec3 :=
    let p0 := cp[0]!; let p1 := cp[1]!; let p2 := cp[2]!; let p3 := cp[3]!
    let mt := 1.0 - t
    let mt2 := mt * mt; let t2 := t * t
    add (add (scl p0 (mt2 * mt)) (scl p1 (3.0 * mt2 * t)))
        (add (scl p2 (3.0 * mt * t2)) (scl p3 (t2 * t)))
  let mut entries : Array String := #[]
  for i in [:cv.strokes.size] do
    let cp := cv.strokes[i]!
    if cp.size < 4 then continue
    let mut ptStrs : Array String := #[]
    for s in [:samples + 1] do
      let t : Float := s.toFloat / samples.toFloat
      let p := bezier cp t
      ptStrs := ptStrs.push s!"[{p.1}, {p.2.1}, {p.2.2}]"
    let pts := ",".intercalate ptStrs.toList
    entries := entries.push s!"\{\"id\": {i}, \"pts\": [{pts}]}"
  let body := ",".intercalate entries.toList
  return "{\"strokes\": [" ++ body ++ "]}"

end JsonEmit

end CassieInverse
