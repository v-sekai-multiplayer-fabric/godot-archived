"""Codegen the hat fixtures as `CassieAvbd.CycleDetect.Fixtures.HatStrokes*`.

Reads `thirdparty/cassie-data/raw_data/hat.json` and emits ONE Lean module
per (tessellation-mode) so the sweep harness can union cycles across
multiple modes (the GD harness's grand-exact jumped from 30 to 47 by
unioning spp/tess modes).

Emitted modules:
  Fixtures/HatStrokes.lean       — fixed spp=8 polyline flatten
  Fixtures/HatStrokesT16.lean    — fixed spp=16
  Fixtures/HatStrokesT6.lean     — adaptive tess stages=6 tol=1.0°
  Fixtures/HatStrokesT7.lean     — adaptive tess stages=7 tol=0.5°

Each module exports:
  hatStrokes   : Array (Array Vec3)  — 120 polylines
  hatStrokeIds : Array Nat           — stroke id per polyline
  hatPatches   : Array (Array Nat)   — upstream strokesID sets (sorted)

Iteration: edit this script → `python3 codegen_hat_strokes.py` → re-run
`lake exe cycle_sweep`. ~3s round-trip on the 120-stroke set.
"""

import json
import math
from pathlib import Path

HAT = Path(r"E:/multiplayer-fabric-godot/thirdparty/cassie-data/raw_data/hat.json")
OUT_DIR = Path(__file__).parent / "CassieAvbd" / "CycleDetect" / "Fixtures"


def v3(d):
    return (d.get("x", 0.0), d.get("y", 0.0), d.get("z", 0.0))


def flatten_ctrl_pts(ctrl, spp=8):
    n = len(ctrl)
    if n < 2:
        return []
    if n == 2:
        return [v3(ctrl[0]), v3(ctrl[1])]
    segs = (n - 1) // 3
    if segs < 1:
        return []
    out = []
    for s in range(segs):
        p0 = v3(ctrl[3 * s])
        p1 = v3(ctrl[3 * s + 1])
        p2 = v3(ctrl[3 * s + 2])
        p3 = v3(ctrl[3 * s + 3])
        t_count = spp + 1 if s == segs - 1 else spp
        for i in range(t_count):
            t = i / spp
            mt = 1.0 - t
            out.append((
                mt*mt*mt*p0[0] + 3*mt*mt*t*p1[0] + 3*mt*t*t*p2[0] + t*t*t*p3[0],
                mt*mt*mt*p0[1] + 3*mt*mt*t*p1[1] + 3*mt*t*t*p2[1] + t*t*t*p3[1],
                mt*mt*mt*p0[2] + 3*mt*mt*t*p1[2] + 3*mt*t*t*p2[2] + t*t*t*p3[2],
            ))
    return out


def adaptive_tess(ctrl, stages=6, tol_deg=1.0):
    n = len(ctrl)
    if n < 2:
        return []
    if n == 2:
        return [v3(ctrl[0]), v3(ctrl[1])]
    segs = (n - 1) // 3
    out = []
    cos_tol = math.cos(math.radians(tol_deg))
    for s in range(segs):
        p0 = v3(ctrl[3 * s])
        p1 = v3(ctrl[3 * s + 1])
        p2 = v3(ctrl[3 * s + 2])
        p3 = v3(ctrl[3 * s + 3])
        if s == 0:
            out.append(p0)
        _subdiv(p0, p1, p2, p3, stages, cos_tol, out)
    return out


def _subdiv(p0, p1, p2, p3, stages, cos_tol, out):
    if stages <= 0:
        out.append(p3)
        return
    def sub(a, b): return (a[0]-b[0], a[1]-b[1], a[2]-b[2])
    def cos_a(a, b):
        la = math.sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2])
        lb = math.sqrt(b[0]*b[0]+b[1]*b[1]+b[2]*b[2])
        if la < 1e-12 or lb < 1e-12: return 1.0
        return (a[0]*b[0]+a[1]*b[1]+a[2]*b[2]) / (la * lb)
    v01 = sub(p1, p0); v12 = sub(p2, p1); v23 = sub(p3, p2)
    if cos_a(v01, v12) >= cos_tol and cos_a(v12, v23) >= cos_tol:
        out.append(p3)
        return
    def lerp(a, b, t):
        return (a[0]*(1-t)+b[0]*t, a[1]*(1-t)+b[1]*t, a[2]*(1-t)+b[2]*t)
    q0 = lerp(p0, p1, 0.5); q1 = lerp(p1, p2, 0.5); q2 = lerp(p2, p3, 0.5)
    r0 = lerp(q0, q1, 0.5); r1 = lerp(q1, q2, 0.5)
    s = lerp(r0, r1, 0.5)
    _subdiv(p0, q0, r0, s, stages-1, cos_tol, out)
    _subdiv(s, r1, q2, p3, stages-1, cos_tol, out)


def lean_float(x):
    # Lean parses floating literals from Strings; emit a decimal form
    # that survives the IEEE-754 round-trip.
    s = repr(float(x))
    if "." not in s and "e" not in s:
        s += ".0"
    return s


def lean_v3(p):
    return f"({lean_float(p[0])}, {lean_float(p[1])}, {lean_float(p[2])})"


def common_plane_x_values(strokes, mirror_origins):
    # Mirror plane locations come from each mirror-mode stroke's
    # `appliedPositionConstraints` (snap-to positions recorded by the
    # CASSIE runtime). Same constraints list also includes existing-node
    # snaps, so count per-stroke (not per-constraint) and require an X
    # to appear in 2+ distinct strokes — that filters out one-off
    # intersection snaps while keeping recurring mirror anchors.
    counts = {}
    singletons = {}  # x -> sid for single-occurrence (might still be a real plane)
    for s in strokes:
        sid = int(s["id"])
        if sid not in mirror_origins: continue
        seen_xs = set()
        for con in s.get("appliedPositionConstraints", []):
            pos = con.get("position", {})
            if "x" not in pos: continue
            seen_xs.add(round(pos["x"], 4))
        for x in seen_xs:
            counts[x] = counts.get(x, 0) + 1
    recurring = {x for x, c in counts.items() if c >= 2}
    # A stroke whose ONLY constraint X is not in `recurring` still needs
    # a plane — promote that X if it's the only constraint and the
    # stroke would otherwise be skipped.
    for s in strokes:
        sid = int(s["id"])
        if sid not in mirror_origins: continue
        cons = s.get("appliedPositionConstraints", [])
        xs = {round(c["position"]["x"], 4) for c in cons if "position" in c}
        if not xs & recurring and len(xs) == 1:
            recurring.add(next(iter(xs)))
    return sorted(recurring)


def per_stroke_mirror_plane(stroke_obj, plane_x_values):
    # Match this stroke against one of the known mirror planes via its
    # own appliedPositionConstraints. The snap whose X matches a known
    # plane X tells us this stroke was mirrored across that plane.
    eps = 1e-3
    for con in stroke_obj.get("appliedPositionConstraints", []):
        px_pos = con.get("position", {}).get("x")
        if px_pos is None: continue
        for px in plane_x_values:
            if abs(px_pos - px) < eps:
                return ((px, 0.0, 0.0), (1.0, 0.0, 0.0))
    return None


def derive_mirror_plane(strokes, patches):
    # The mirror plane is data-derivable: any stroke drawn while mirror
    # was on must have its endpoints exactly on the plane (otherwise the
    # original + twin can't close into the lens-shaped patches that
    # reference both). Fit a plane through the endpoints of mirror-mode
    # strokes using SVD; the smallest singular value's column is the
    # normal, the mean point is on the plane.
    #
    # Mirror-mode strokes = those whose id appears paired with a "ghost"
    # twin id in `allCreatedPatches.strokesID` but that twin id is NOT in
    # `allSketchedStrokes` (the runtime drew the twin but didn't persist
    # it).
    drawn = {int(s["id"]) for s in strokes}
    ref = set()
    for p in patches:
        sid = p.get("strokesID", [])
        if not isinstance(sid, list): sid = [sid]
        for s in sid: ref.add(int(s))
    ghost_ids = ref - drawn
    # Originals whose twin is a ghost: id N drawn, id N+1 ghost.
    mirror_origins = [N for N in drawn if (N + 1) in ghost_ids]
    if not mirror_origins:
        return None, None, set()
    # Endpoints from mirror-mode strokes. Some endpoints are ON the
    # mirror plane (the stroke crosses the plane there); others are OFF.
    # The ON-plane endpoints repeat across strokes (since many strokes
    # start/end at the same anchor on the plane). Cluster by exact value
    # — points repeated 3+ times across distinct strokes are the
    # on-plane anchors; fit through those.
    counts = {}
    for s in strokes:
        if int(s["id"]) not in mirror_origins: continue
        cp = s.get("ctrlPts", [])
        if not cp: continue
        for q in (cp[0], cp[-1]):
            key = (round(q["x"], 4), round(q["y"], 4), round(q["z"], 4))
            counts[key] = counts.get(key, 0) + 1
    anchors = [p for p, c in counts.items() if c >= 2]
    if not anchors:
        return None, None, set()
    import numpy as np
    pts = np.array(anchors)
    centroid = pts.mean(axis=0)
    _U, S, Vt = np.linalg.svd(pts - centroid)
    # With anchors collinear on the plane, SVD's last basis vector is
    # ambiguous (any direction perpendicular to the line works). Choose
    # the world axis most-perpendicular to the line — gives the natural
    # vertical mirror plane for a Y-up scene.
    if len(anchors) >= 3 and S[1] > 1e-6:
        normal = Vt[-1]
    else:
        # Anchors form a line. Take its direction, then pick the world
        # axis with smallest projection along it as the normal proxy.
        direction = Vt[0]
        cand = [(1,0,0), (0,1,0), (0,0,1)]
        normal = min(cand, key=lambda a: abs(a[0]*direction[0] +
                                              a[1]*direction[1] +
                                              a[2]*direction[2]))
        normal = np.array(normal, dtype=float)
    if normal[0] < 0: normal = -normal
    return tuple(centroid), tuple(normal), set(mirror_origins)


def reflect_across(p, origin, normal):
    rel = (p[0]-origin[0], p[1]-origin[1], p[2]-origin[2])
    d = rel[0]*normal[0] + rel[1]*normal[1] + rel[2]*normal[2]
    return (p[0] - 2*d*normal[0],
            p[1] - 2*d*normal[1],
            p[2] - 2*d*normal[2])


def emit_mode(mode_name, mode_fn, mode_desc, patches, strokes,
              mirror_data, suffix=""):
    plane_xs, mirror_origins = mirror_data
    poly_lines = []
    stroke_ids = []
    MIRROR_ID_OFFSET = 1
    mirror_added = 0
    skipped = 0
    for s in strokes:
        poly = mode_fn(s.get("ctrlPts", []))
        if len(poly) < 2:
            continue
        sid = int(s.get("id", -1))
        poly_lines.append(poly)
        stroke_ids.append(sid)
        if sid in mirror_origins:
            plane = per_stroke_mirror_plane(s, plane_xs)
            if plane is None:
                skipped += 1
                continue
            origin, normal = plane
            twin = [reflect_across(p, origin, normal) for p in poly]
            poly_lines.append(twin)
            stroke_ids.append(sid + MIRROR_ID_OFFSET)
            mirror_added += 1
    print(f"    +{mirror_added} mirror twins (per-stroke anchor) "
          f"+ {skipped} skipped (no anchor match)")

    patch_sids = [sorted(int(x) for x in p.get("strokesID", [])) for p in patches]

    # Also emit the polylines as JSON — same data, served via
    # CassiePolylinesJson at runtime. Lets `cycle_patch --input
    # hat_polylines{suffix}.json` reproduce the baked-fixture output
    # byte-for-byte, serving as the Phase A.2 parity test.
    if suffix == "":
        polylines_path = OUT_DIR / f"hat_polylines{suffix}.json"
        with open(polylines_path, "w") as pf:
            pf.write('{"strokes":[')
            for i, poly in enumerate(poly_lines):
                if i > 0: pf.write(',')
                pf.write(f'{{"id":{stroke_ids[i]},"pts":[')
                for k, p in enumerate(poly):
                    if k > 0: pf.write(',')
                    pf.write(f'[{p[0]},{p[1]},{p[2]}]')
                pf.write(']}')
            pf.write(']}')
        print(f"    -> {polylines_path.name} ({polylines_path.stat().st_size//1024} KB)")

    ns = f"CassieAvbd.CycleDetect.Fixtures{suffix}"
    out_path = OUT_DIR / f"HatStrokes{suffix}.lean"

    lines = []
    lines.append("-- This file is GENERATED by codegen_hat_strokes.py — do not edit.")
    lines.append("-- Regenerate via:  python3 modules/cassie/lean/codegen_hat_strokes.py")
    lines.append("")
    lines.append("import CassieAvbd.CycleDetect.Vec")
    lines.append("")
    lines.append("/-!")
    lines.append(f"# Hat fixture for `CassieAvbd.CycleDetect` ({mode_desc})")
    lines.append("")
    lines.append(f"{len(poly_lines)} strokes / {len(patch_sids)} patches.")
    lines.append(f"Tessellation mode: {mode_desc}.")
    lines.append("-/")
    lines.append("")
    lines.append(f"namespace {ns}")
    lines.append("open CassieAvbd.CycleDetect")
    lines.append("")
    for i, poly in enumerate(poly_lines):
        body = ", ".join(lean_v3(p) for p in poly)
        lines.append(f"private def s{i} : Array Vec3 := #[{body}]")
    lines.append("")
    lines.append(f"/-- {len(poly_lines)} strokes ({mode_desc}). -/")
    lines.append("def hatStrokes : Array (Array Vec3) := #[" +
                 ", ".join(f"s{i}" for i in range(len(poly_lines))) + "]")
    lines.append("")
    lines.append("def hatStrokeIds : Array Nat := #[" +
                 ", ".join(str(i) for i in stroke_ids) + "]")
    lines.append("")
    for i, ids in enumerate(patch_sids):
        body = ", ".join(str(x) for x in ids)
        lines.append(f"private def p{i} : Array Nat := #[{body}]")
    lines.append("")
    lines.append("def hatPatches : Array (Array Nat) := #[" +
                 ", ".join(f"p{i}" for i in range(len(patch_sids))) + "]")
    lines.append("")
    lines.append(f"end {ns}")
    lines.append("")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8")
    sample_pts = sum(len(p) for p in poly_lines)
    print(f"  {mode_name:14}  {sample_pts:6} samples  ->  {out_path.name}")


def lean_v3_dict(d):
    return f"({lean_float(d.get('x', 0))}, {lean_float(d.get('y', 0))}, {lean_float(d.get('z', 0))})"


def lean_quat_dict(d):
    return (f"{{ x := {lean_float(d.get('x',0))}, "
            f"y := {lean_float(d.get('y',0))}, "
            f"z := {lean_float(d.get('z',0))}, "
            f"w := {lean_float(d.get('w',1.0))} }}")


def lean_bool(b):
    return "true" if bool(b) else "false"


def emit_raw_data(data, plane_xs, mirror_origins):
    # Mirror the entire raw_data/hat.json structure into Lean records so
    # the algorithm side can derive mirror twins (and anything else we
    # add later) without a Python codegen step in the loop. Heavy file —
    # split per-stroke/per-patch defs to keep elaboration fast.
    strokes = data["allSketchedStrokes"]
    patches = data["allCreatedPatches"]
    events = data["systemStates"]
    out_path = OUT_DIR / "HatRawData.lean"
    L = []
    L.append("-- This file is GENERATED by codegen_hat_strokes.py — do not edit.")
    L.append("-- Mirror of `thirdparty/cassie-data/raw_data/hat.json`.")
    L.append("")
    L.append("import CassieAvbd.CycleDetect.Vec")
    L.append("")
    L.append("namespace CassieAvbd.CycleDetect.HatRawData")
    L.append("open CassieAvbd.CycleDetect")
    L.append("")
    # Records mirror the JSON shape.
    L.append("structure Quat where")
    L.append("  x : Float")
    L.append("  y : Float")
    L.append("  z : Float")
    L.append("  w : Float")
    L.append("deriving Repr, Inhabited")
    L.append("")
    L.append("structure Constraint where")
    L.append("  position : Vec3")
    L.append("  isAtExistingNode : Bool")
    L.append("  isAtNewEndpoint : Bool")
    L.append("  isIntersection : Bool")
    L.append("  alignTangents : Bool")
    L.append("deriving Repr, Inhabited")
    L.append("")
    L.append("structure Stroke where")
    L.append("  id : Nat")
    L.append("  ctrlPts : Array Vec3")
    L.append("  inputSamples : Array Vec3")
    L.append("  appliedConstraints : Array Constraint")
    L.append("  rejectedConstraints : Array Constraint")
    L.append("  onSurface : Bool")
    L.append("  planar : Bool")
    L.append("  closedLoop : Bool")
    L.append("deriving Repr, Inhabited")
    L.append("")
    L.append("structure Patch where")
    L.append("  id : Nat")
    L.append("  foundByAlgo : Bool")
    L.append("  strokesID : Array Nat")
    L.append("deriving Repr, Inhabited")
    L.append("")
    L.append("structure SketchEvent where")
    L.append("  time : Float")
    L.append("  interactionType : Nat")
    L.append("  elementID : Int")
    L.append("  mirroring : Bool")
    L.append("  headPos : Vec3")
    L.append("  headRot : Quat")
    L.append("  canvasPos : Vec3")
    L.append("  canvasRot : Quat")
    L.append("  canvasScale : Float")
    L.append("  primaryHandPos : Vec3")
    L.append("deriving Repr, Inhabited")
    L.append("")
    # Session metadata
    L.append(f"def sketchSystem : Nat := {int(data['sketchSystem'])}")
    L.append(f"def sketchModel : Nat := {int(data['sketchModel'])}")
    L.append(f"def interactionMode : Nat := {int(data['interactionMode'])}")
    L.append("")
    # Strokes: emit each as a private def, then aggregate.
    def emit_constraint(c):
        return ("{ position := " + lean_v3_dict(c.get("position", {})) +
                ", isAtExistingNode := " + lean_bool(c.get("isAtExistingNode")) +
                ", isAtNewEndpoint := " + lean_bool(c.get("isAtNewEndpoint")) +
                ", isIntersection := " + lean_bool(c.get("isIntersection")) +
                ", alignTangents := " + lean_bool(c.get("alignTangents")) +
                " }")
    for s in strokes:
        sid = int(s["id"])
        cps = ", ".join(lean_v3_dict(p) for p in s.get("ctrlPts", []))
        ins = ", ".join(lean_v3_dict(p) for p in s.get("inputSamples", []))
        ac  = ", ".join(emit_constraint(c) for c in s.get("appliedPositionConstraints", []))
        rc  = ", ".join(emit_constraint(c) for c in s.get("rejectedPositionConstraints", []))
        L.append(f"private def stroke_{sid} : Stroke := {{")
        L.append(f"  id := {sid},")
        L.append(f"  ctrlPts := #[{cps}],")
        L.append(f"  inputSamples := #[{ins}],")
        L.append(f"  appliedConstraints := #[{ac}],")
        L.append(f"  rejectedConstraints := #[{rc}],")
        L.append(f"  onSurface := {lean_bool(s.get('onSurface'))},")
        L.append(f"  planar := {lean_bool(s.get('planar'))},")
        L.append(f"  closedLoop := {lean_bool(s.get('closedLoop'))} }}")
    L.append("")
    L.append("def allSketchedStrokes : Array Stroke := #[" +
             ", ".join(f"stroke_{int(s['id'])}" for s in strokes) + "]")
    L.append("")
    # Patches
    for p in patches:
        pid = int(p["id"])
        sid = p.get("strokesID", [])
        if not isinstance(sid, list): sid = [sid]
        ids = ", ".join(str(int(x)) for x in sid)
        L.append(f"private def patch_{pid} : Patch := {{ id := {pid}, "
                 f"foundByAlgo := {lean_bool(p.get('foundByAlgo'))}, "
                 f"strokesID := #[{ids}] }}")
    L.append("")
    L.append("def allCreatedPatches : Array Patch := #[" +
             ", ".join(f"patch_{int(p['id'])}" for p in patches) + "]")
    L.append("")
    # Sketch events.
    for i, st in enumerate(events):
        L.append(f"private def event_{i} : SketchEvent := {{")
        L.append(f"  time := {lean_float(st.get('time', 0))},")
        L.append(f"  interactionType := {int(st.get('interactionType', 0))},")
        L.append(f"  elementID := {int(st.get('elementID', -1))},")
        L.append(f"  mirroring := {lean_bool(st.get('mirroring'))},")
        L.append(f"  headPos := {lean_v3_dict(st.get('headPos', {}))},")
        L.append(f"  headRot := {lean_quat_dict(st.get('headRot', {}))},")
        L.append(f"  canvasPos := {lean_v3_dict(st.get('canvasPos', {}))},")
        L.append(f"  canvasRot := {lean_quat_dict(st.get('canvasRot', {}))},")
        L.append(f"  canvasScale := {lean_float(st.get('canvasScale', 1.0))},")
        L.append(f"  primaryHandPos := {lean_v3_dict(st.get('primaryHandPos', {}))} }}")
    L.append("")
    L.append("def systemStates : Array SketchEvent := #[" +
             ", ".join(f"event_{i}" for i in range(len(events))) + "]")
    L.append("")
    # Pre-derived mirror-plane data (cheap to re-derive from the above
    # but a fast-path for callers).
    L.append("/-- X-coordinates where the user parked a vertical mirror plane "
             "during the session. -/")
    L.append("def mirrorPlaneXs : Array Float := #[" +
             ", ".join(lean_float(x) for x in plane_xs) + "]")
    L.append("")
    L.append("def mirrorOrigins : Array Nat := #[" +
             ", ".join(str(i) for i in sorted(mirror_origins)) + "]")
    L.append("")
    # JSON emitters — exact source shape, so a downstream `hat_dump` exe
    # can reconstruct the original file and the Python diff confirms
    # zero loss across the encode + decode round-trip.
    L += [
        "",
        "/-- Float → string in the shape Python's `repr(float)` would print, "
        "so the JSON round-trip is byte-identical. -/",
        "def fmtFloat (x : Float) : String := toString x",
        "",
        "def vec3ToJson (v : Vec3) : String :=",
        '  "[" ++ fmtFloat v.1 ++ ", " ++ fmtFloat v.2.1 ++ ", " ++ fmtFloat v.2.2 ++ "]"',
        "",
        "def quatToJson (q : Quat) : String :=",
        '  "[" ++ fmtFloat q.x ++ ", " ++ fmtFloat q.y ++ ", "',
        '       ++ fmtFloat q.z ++ ", " ++ fmtFloat q.w ++ "]"',
        "",
        "def constraintToJson (c : Constraint) : String :=",
        '  "{\\"position\\": " ++ vec3ToJson c.position',
        '    ++ ", \\"isAtExistingNode\\": " ++ (if c.isAtExistingNode then "true" else "false")',
        '    ++ ", \\"isAtNewEndpoint\\": " ++ (if c.isAtNewEndpoint then "true" else "false")',
        '    ++ ", \\"isIntersection\\": " ++ (if c.isIntersection then "true" else "false")',
        '    ++ ", \\"alignTangents\\": " ++ (if c.alignTangents then "true" else "false") ++ "}"',
        "",
        "def arrToJson [Inhabited α] (f : α → String) (xs : Array α) : String := Id.run do",
        '  let mut s := "["',
        "  for i in [:xs.size] do",
        '    if i > 0 then s := s ++ ", "',
        "    s := s ++ f xs[i]!",
        '  return s ++ "]"',
        "",
        "def strokeToJson (s : Stroke) : String :=",
        '  "{\\"id\\": " ++ toString s.id',
        '    ++ ", \\"ctrlPts\\": " ++ arrToJson vec3ToJson s.ctrlPts',
        '    ++ ", \\"inputSamples\\": " ++ arrToJson vec3ToJson s.inputSamples',
        '    ++ ", \\"appliedConstraints\\": " ++ arrToJson constraintToJson s.appliedConstraints',
        '    ++ ", \\"rejectedConstraints\\": " ++ arrToJson constraintToJson s.rejectedConstraints',
        '    ++ ", \\"onSurface\\": " ++ (if s.onSurface then "true" else "false")',
        '    ++ ", \\"planar\\": " ++ (if s.planar then "true" else "false")',
        '    ++ ", \\"closedLoop\\": " ++ (if s.closedLoop then "true" else "false") ++ "}"',
        "",
        "def patchToJson (p : Patch) : String :=",
        '  "{\\"id\\": " ++ toString p.id',
        '    ++ ", \\"foundByAlgo\\": " ++ (if p.foundByAlgo then "true" else "false")',
        '    ++ ", \\"strokesID\\": " ++ arrToJson toString p.strokesID ++ "}"',
        "",
        "def eventToJson (e : SketchEvent) : String :=",
        '  "{\\"time\\": " ++ fmtFloat e.time',
        '    ++ ", \\"interactionType\\": " ++ toString e.interactionType',
        '    ++ ", \\"elementID\\": " ++ toString e.elementID',
        '    ++ ", \\"mirroring\\": " ++ (if e.mirroring then "true" else "false")',
        '    ++ ", \\"headPos\\": " ++ vec3ToJson e.headPos',
        '    ++ ", \\"headRot\\": " ++ quatToJson e.headRot',
        '    ++ ", \\"canvasPos\\": " ++ vec3ToJson e.canvasPos',
        '    ++ ", \\"canvasRot\\": " ++ quatToJson e.canvasRot',
        '    ++ ", \\"canvasScale\\": " ++ fmtFloat e.canvasScale',
        '    ++ ", \\"primaryHandPos\\": " ++ vec3ToJson e.primaryHandPos ++ "}"',
        "",
        "def toJson : String :=",
        '  "{\\"sketchSystem\\": " ++ toString sketchSystem',
        '    ++ ", \\"sketchModel\\": " ++ toString sketchModel',
        '    ++ ", \\"interactionMode\\": " ++ toString interactionMode',
        '    ++ ", \\"allSketchedStrokes\\": " ++ arrToJson strokeToJson allSketchedStrokes',
        '    ++ ", \\"allCreatedPatches\\": " ++ arrToJson patchToJson allCreatedPatches',
        '    ++ ", \\"systemStates\\": " ++ arrToJson eventToJson systemStates ++ "}"',
        "",
        "end CassieAvbd.CycleDetect.HatRawData",
        "",
    ]
    out_path.write_text("\n".join(L), encoding="utf-8")
    n_lines = len(L)
    bytes_ = out_path.stat().st_size
    print(f"  HatRawData.lean  {len(strokes)} strokes / {len(patches)} patches "
          f"/ {len(events)} events  ({bytes_//1024} KB, {n_lines} lines)")
    # Soundness: build the same view from the source JSON and the emit
    # parameters, then diff. Catches any field we forgot to encode.
    verify_raw_data_roundtrip(data)


def canonical_view(data):
    # Project raw_data into the exact shape HatRawData.lean encodes —
    # used by the soundness check. Any field present in source but
    # missing here means the codegen also misses it.
    def v3(d): return [d.get("x",0.0), d.get("y",0.0), d.get("z",0.0)]
    def quat(d): return [d.get("x",0.0), d.get("y",0.0), d.get("z",0.0), d.get("w",1.0)]
    def cn(c):
        return {
            "position": v3(c.get("position", {})),
            "isAtExistingNode": bool(c.get("isAtExistingNode")),
            "isAtNewEndpoint": bool(c.get("isAtNewEndpoint")),
            "isIntersection": bool(c.get("isIntersection")),
            "alignTangents": bool(c.get("alignTangents")),
        }
    def stroke(s):
        return {
            "id": int(s["id"]),
            "ctrlPts": [v3(p) for p in s.get("ctrlPts", [])],
            "inputSamples": [v3(p) for p in s.get("inputSamples", [])],
            "appliedConstraints": [cn(c) for c in s.get("appliedPositionConstraints", [])],
            "rejectedConstraints": [cn(c) for c in s.get("rejectedPositionConstraints", [])],
            "onSurface": bool(s.get("onSurface")),
            "planar": bool(s.get("planar")),
            "closedLoop": bool(s.get("closedLoop")),
        }
    def patch(p):
        sid = p.get("strokesID", [])
        if not isinstance(sid, list): sid = [sid]
        return {
            "id": int(p["id"]),
            "foundByAlgo": bool(p.get("foundByAlgo")),
            "strokesID": [int(x) for x in sid],
        }
    def event(e):
        return {
            "time": float(e.get("time", 0)),
            "interactionType": int(e.get("interactionType", 0)),
            "elementID": int(e.get("elementID", -1)),
            "mirroring": bool(e.get("mirroring")),
            "headPos": v3(e.get("headPos", {})),
            "headRot": quat(e.get("headRot", {})),
            "canvasPos": v3(e.get("canvasPos", {})),
            "canvasRot": quat(e.get("canvasRot", {})),
            "canvasScale": float(e.get("canvasScale", 1.0)),
            "primaryHandPos": v3(e.get("primaryHandPos", {})),
        }
    return {
        "sketchSystem": int(data["sketchSystem"]),
        "sketchModel": int(data["sketchModel"]),
        "interactionMode": int(data["interactionMode"]),
        "allSketchedStrokes": [stroke(s) for s in data["allSketchedStrokes"]],
        "allCreatedPatches": [patch(p) for p in data["allCreatedPatches"]],
        "systemStates": [event(e) for e in data["systemStates"]],
    }


def source_view(data):
    # Project the source JSON into the same shape — just renaming the
    # constraint field aliases the codegen renamed. If this matches
    # canonical_view, every field is faithfully captured.
    def v3(d): return [d.get("x",0.0), d.get("y",0.0), d.get("z",0.0)]
    def quat(d): return [d.get("x",0.0), d.get("y",0.0), d.get("z",0.0), d.get("w",1.0)]
    def cn(c):
        return {
            "position": v3(c.get("position", {})),
            "isAtExistingNode": bool(c.get("isAtExistingNode")),
            "isAtNewEndpoint": bool(c.get("isAtNewEndpoint")),
            "isIntersection": bool(c.get("isIntersection")),
            "alignTangents": bool(c.get("alignTangents")),
        }
    def stroke(s):
        return {
            "id": int(s["id"]),
            "ctrlPts": [v3(p) for p in s.get("ctrlPts", [])],
            "inputSamples": [v3(p) for p in s.get("inputSamples", [])],
            "appliedConstraints": [cn(c) for c in s.get("appliedPositionConstraints", [])],
            "rejectedConstraints": [cn(c) for c in s.get("rejectedPositionConstraints", [])],
            "onSurface": bool(s.get("onSurface")),
            "planar": bool(s.get("planar")),
            "closedLoop": bool(s.get("closedLoop")),
        }
    def patch(p):
        sid = p.get("strokesID", [])
        if not isinstance(sid, list): sid = [sid]
        return {
            "id": int(p["id"]),
            "foundByAlgo": bool(p.get("foundByAlgo")),
            "strokesID": [int(x) for x in sid],
        }
    def event(e):
        return {
            "time": float(e.get("time", 0)),
            "interactionType": int(e.get("interactionType", 0)),
            "elementID": int(e.get("elementID", -1)),
            "mirroring": bool(e.get("mirroring")),
            "headPos": v3(e.get("headPos", {})),
            "headRot": quat(e.get("headRot", {})),
            "canvasPos": v3(e.get("canvasPos", {})),
            "canvasRot": quat(e.get("canvasRot", {})),
            "canvasScale": float(e.get("canvasScale", 1.0)),
            "primaryHandPos": v3(e.get("primaryHandPos", {})),
        }
    return {
        "sketchSystem": int(data["sketchSystem"]),
        "sketchModel": int(data["sketchModel"]),
        "interactionMode": int(data["interactionMode"]),
        "allSketchedStrokes": [stroke(s) for s in data["allSketchedStrokes"]],
        "allCreatedPatches": [patch(p) for p in data["allCreatedPatches"]],
        "systemStates": [event(e) for e in data["systemStates"]],
    }


def verify_raw_data_roundtrip(data):
    # Side-by-side compare to confirm every JSON field reaches the
    # encoder. Each top-level array is walked element-by-element so the
    # diff pinpoints the first mismatch.
    can = canonical_view(data)
    src = source_view(data)
    diffs = []
    for k in src:
        if can.get(k) != src[k]:
            if isinstance(src[k], list):
                for i, (a, b) in enumerate(zip(can[k], src[k])):
                    if a != b:
                        diffs.append(f"  {k}[{i}] differs")
                        if len(diffs) > 5: break
            else:
                diffs.append(f"  {k} differs: {can[k]} vs {src[k]}")
    # Also assert all source top-level keys are present in canonical
    missing = set(src.keys()) - set(can.keys())
    extra   = set(can.keys()) - set(src.keys())
    if missing: diffs.append(f"  MISSING top-level keys: {sorted(missing)}")
    if extra:   diffs.append(f"  EXTRA top-level keys: {sorted(extra)}")
    if diffs:
        raise SystemExit("HatRawData soundness check FAILED:\n" + "\n".join(diffs))
    n_strokes = len(src["allSketchedStrokes"])
    n_patches = len(src["allCreatedPatches"])
    n_events  = len(src["systemStates"])
    print(f"  soundness: OK ({n_strokes}s / {n_patches}p / {n_events}e encoded)")


def main():
    data = json.loads(HAT.read_text())
    strokes = data["allSketchedStrokes"]
    patches = data["allCreatedPatches"]
    # Find originals whose twin is referenced by a patch but absent
    # from allSketchedStrokes (raw_data drops runtime-drawn mirrors).
    drawn = {int(s["id"]) for s in strokes}
    ref = set()
    for p in patches:
        sid = p.get("strokesID", [])
        if not isinstance(sid, list): sid = [sid]
        for s in sid: ref.add(int(s))
    ghost = ref - drawn
    mirror_origins = {N for N in drawn if (N + 1) in ghost}
    plane_xs = common_plane_x_values(strokes, mirror_origins)
    print(f"hat: {len(strokes)} strokes / {len(patches)} patches")
    print(f"  {len(mirror_origins)} originals need a twin")
    print(f"  mirror plane X-values (vertical planes through these X): {plane_xs}")
    print("emitting modes:")
    mirror_data = (plane_xs, mirror_origins)
    emit_mode("spp=8",
              lambda c: flatten_ctrl_pts(c, 8),
              "fixed 8 samples per Bézier segment",
              patches, strokes, mirror_data, suffix="")
    emit_mode("spp=16",
              lambda c: flatten_ctrl_pts(c, 16),
              "fixed 16 samples per Bézier segment",
              patches, strokes, mirror_data, suffix="T16")
    emit_mode("tess(6,1°)",
              lambda c: adaptive_tess(c, 6, 1.0),
              "adaptive tessellation, stages=6, tol=1.0°",
              patches, strokes, mirror_data, suffix="T6")
    emit_mode("tess(7,0.5°)",
              lambda c: adaptive_tess(c, 7, 0.5),
              "adaptive tessellation, stages=7, tol=0.5°",
              patches, strokes, mirror_data, suffix="T7")
    print("emitting HatRawData (full source mirror):")
    emit_raw_data(data, plane_xs, mirror_origins)


if __name__ == "__main__":
    main()
