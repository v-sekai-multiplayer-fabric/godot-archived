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
    # Mirror plane is "X = constant" in world; find which X-coords recur
    # across mirror-mode stroke endpoints. Those repeats are the X
    # positions where the user parked the mirror at different points in
    # the session.
    counts = {}
    for s in strokes:
        if int(s["id"]) not in mirror_origins: continue
        cp = s.get("ctrlPts", [])
        if not cp: continue
        for q in (cp[0], cp[-1]):
            x = round(q["x"], 4)
            counts[x] = counts.get(x, 0) + 1
    return [x for x, c in counts.items() if c >= 2]


def per_stroke_mirror_plane(stroke_ctrl_pts, plane_x_values):
    # CASSIE's hat session used vertical mirror planes (normal = world
    # X axis) parked at one of a few X-coordinates the user picked. A
    # stroke drawn under mirror mode has at least one endpoint on the
    # active plane. Pick the X value from the recurring set that matches
    # one of this stroke's endpoint X coords.
    cp = stroke_ctrl_pts
    if not cp: return None
    eps = 1e-3
    a_x = cp[0]["x"]; b_x = cp[-1]["x"]
    for px in plane_x_values:
        if abs(a_x - px) < eps or abs(b_x - px) < eps:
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
            plane = per_stroke_mirror_plane(s.get("ctrlPts", []), plane_xs)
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


if __name__ == "__main__":
    main()
