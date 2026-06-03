/-
InverseExtract — Phase B exe (EXPERIMENTAL / DEAD END).

**Status (2026-06-02)**: this entry point drives the retreated inversion
pipeline. See `CassieInverse/Mesh.lean` and the "Retreat from inversion"
section of `C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md`
for the reasoning. Kept for traceability; not on the forward build path.

Original usage:
  lake exe inverse_extract --input mesh.obj --raw out.raw.json --polylines out.polylines.json
                           [--target-curves N]

Either output is optional. The polylines path is what
`cycle_patch --input` consumes.
-/

import CassieObj
import CassieInverse.Mesh
import CassieInverse.Pipeline
import CassieInverse.JsonEmit

open CassieAvbd.CycleDetect (Vec3)
open CassieInverse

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
  IO.eprintln "[EXPERIMENTAL] inverse_extract is a documented dead-end; see CassieInverse/Mesh.lean retreat note."
  let mut inputPath : Option String := none
  let mut rawPath : Option String := none
  let mut polylinesPath : Option String := none
  let mut targetCurves : Nat := 80
  for a in args do
    if a.startsWith "--input=" then
      inputPath := some (a.drop 8).toString
    else if a.startsWith "--raw=" then
      rawPath := some (a.drop 6).toString
    else if a.startsWith "--polylines=" then
      polylinesPath := some (a.drop 12).toString
    else if a.startsWith "--target-curves=" then
      targetCurves := ((a.drop 16).toString).toNat!
  let some path := inputPath | throw (IO.userError "missing --input=mesh.obj")
  IO.eprintln s!"[inverse_extract] loading {path}"
  let m ← meshFromObj path
  IO.eprintln s!"[inverse_extract]   verts: {m.nVertices}  faces: {m.nFaces}"
  let diag := Pipeline.bboxDiag m
  -- Hat session prox = 0.0017 on a ~0.5-unit bbox = 0.34 %.
  let recommendedProx := diag * 0.0017 / 0.5
  IO.eprintln s!"[inverse_extract]   bbox diag = {diag}, recommended prox = {recommendedProx}"
  let (cv, k, count) := Pipeline.extractCurvenet m { targetCurveCount := targetCurves }
  IO.eprintln s!"[inverse_extract]   AdaptiveK: K={k} chains={count}"
  IO.eprintln s!"[inverse_extract]   strokes: {cv.strokes.size}"
  if let some p := rawPath then
    IO.FS.writeFile p (JsonEmit.emit cv)
    IO.eprintln s!"[inverse_extract]   wrote raw → {p}"
  if let some p := polylinesPath then
    IO.FS.writeFile p (JsonEmit.emitPolylines cv)
    IO.eprintln s!"[inverse_extract]   wrote polylines → {p}"
