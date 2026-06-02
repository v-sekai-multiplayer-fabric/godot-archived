/-
CassieCritic — lake exe wrapper that shells out to
modules/cassie/tools/inverse_render/critic.py.

  lake exe critic --orig X.obj --recon Y.obj --out score.json
  lake exe critic --orig X.obj --patches P.json --out score.json [--threshold 5pct_0p5]

Returns Python's exit code; the critic.py script writes a JSON report
{chamfer_abs, chamfer_rel, silhouette_iou, threshold, pass}.
-/

def main (args : List String) : IO Unit := do
  let repo := "E:/multiplayer-fabric-godot"
  let script := s!"{repo}/modules/cassie/tools/inverse_render/critic.py"
  let argsArr := ("python3" :: script :: args).toArray
  let cmd := argsArr[0]!
  let rest := argsArr.toList.drop 1 |>.toArray
  let r ← IO.Process.spawn { cmd, args := rest, stdin := .null }
  let ec ← r.wait
  if ec ≠ 0 then
    IO.eprintln s!"critic: subprocess exited {ec}"
    IO.Process.exit ec.toUInt8
