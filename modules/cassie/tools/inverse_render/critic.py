"""Critic — scores how well a reconstructed mesh matches the original.

STATUS (2026-06-02): EXPERIMENTAL / DEAD END.
Originally built as the GAN-loop grader for the retreated inversion
direction. After the retreat, kept only for ad-hoc round-trip sanity
checks on the FORWARD pipeline (strokes -> patches -> mesh). It is no
longer wired into any automated loop. See
`CassieInverse/Mesh.lean` and the "Retreat from inversion" section of
`C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md`.

  python critic.py --orig orig.obj --recon recon.obj --out score.json
  python critic.py --orig orig.obj --patches patches.json --out score.json

Metrics:
  chamfer = mean( min-dist(orig→recon) ) + mean( min-dist(recon→orig) )
            normalized by the original's bbox diagonal.
  iou     = mean silhouette IOU from 3 fixed viewpoints, computed via
            Blender headless. Lazy: defaults to None when Blender call
            is not available; chamfer alone gates pass/fail in that case.

A threshold dictionary (e.g. {"chamfer": 0.05, "iou": 0.5}) decides PASS.
Exit code 0 = file written (regardless of pass/fail); 1 = bad inputs.
"""

import argparse
import json
import math
import os
import subprocess
import sys
from pathlib import Path

try:
    import numpy as np
    from scipy.spatial import cKDTree
except ImportError:
    print("critic: requires numpy + scipy.", file=sys.stderr)
    sys.exit(1)


def load_obj(path):
    verts = []
    faces = []
    with open(path) as f:
        for line in f:
            t = line.split()
            if not t: continue
            if t[0] == "v":
                verts.append([float(t[1]), float(t[2]), float(t[3])])
            elif t[0] == "f":
                ids = [int(s.split("/")[0]) - 1 for s in t[1:]]
                for i in range(1, len(ids) - 1):
                    faces.append((ids[0], ids[i], ids[i + 1]))
    return np.array(verts, dtype=np.float64), np.array(faces, dtype=np.int32)


def load_patches_as_mesh(path):
    # cycle_patch's patches.json: { label, patches: [{verts:[[x,y,z],...], faces:[a,b,c,...]}] }
    d = json.load(open(path))
    all_v = []
    all_f = []
    for p in d["patches"]:
        offset = len(all_v)
        all_v.extend(p["verts"])
        ff = p["faces"]
        for i in range(0, len(ff), 3):
            all_f.append((ff[i] + offset, ff[i+1] + offset, ff[i+2] + offset))
    return np.array(all_v, dtype=np.float64), np.array(all_f, dtype=np.int32)


def sample_points(verts, faces, n=5000, seed=0):
    if len(faces) == 0:
        return verts.copy()
    rng = np.random.default_rng(seed)
    tri = verts[faces]
    e1 = tri[:, 1] - tri[:, 0]
    e2 = tri[:, 2] - tri[:, 0]
    areas = 0.5 * np.linalg.norm(np.cross(e1, e2), axis=1)
    total = areas.sum()
    if total <= 0:
        return verts.copy()
    probs = areas / total
    idx = rng.choice(len(faces), size=n, p=probs)
    u = rng.random(n)
    v = rng.random(n)
    mask = u + v > 1
    u[mask], v[mask] = 1 - u[mask], 1 - v[mask]
    w = 1 - u - v
    return (w[:, None] * tri[idx, 0]
            + u[:, None] * tri[idx, 1]
            + v[:, None] * tri[idx, 2])


def chamfer(a_pts, b_pts):
    if len(a_pts) == 0 or len(b_pts) == 0:
        return float("inf")
    ta, tb = cKDTree(a_pts), cKDTree(b_pts)
    d_ab, _ = tb.query(a_pts, k=1)
    d_ba, _ = ta.query(b_pts, k=1)
    return float(d_ab.mean() + d_ba.mean())


def silhouette_iou_via_blender(orig_path, recon_path, n_views=3):
    # Render binary masks for orig and recon from `n_views` fixed angles;
    # IOU per view, return mean. Returns None if Blender is unreachable.
    blender = os.environ.get("BLENDER_EXE", "blender")
    script = Path(__file__).with_name("critic_blender_silhouette.py")
    if not script.exists():
        return None
    try:
        r = subprocess.run([blender, "--background", "--python", str(script),
                            "--", orig_path, recon_path, str(n_views)],
                           capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            return None
        for ln in r.stdout.splitlines()[::-1]:
            if ln.startswith("SILHOUETTE_IOU="):
                return float(ln.split("=", 1)[1])
        return None
    except (FileNotFoundError, subprocess.TimeoutExpired):
        return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--orig", required=True)
    ap.add_argument("--recon", help="reconstructed mesh as OBJ")
    ap.add_argument("--patches", help="reconstructed as cycle_patch JSON")
    ap.add_argument("--out", required=True)
    ap.add_argument("--threshold", default="5pct_0p5",
                    help="<X>pct_<Y>p<Z> like 5pct_0p5 == chamfer below 5pct bbox + IOU above 0.5")
    ap.add_argument("--seed", type=int, default=0)
    args = ap.parse_args()
    if not args.recon and not args.patches:
        sys.exit("critic: --recon or --patches required")

    ov, of = load_obj(args.orig)
    if args.patches:
        rv, rf = load_patches_as_mesh(args.patches)
    else:
        rv, rf = load_obj(args.recon)

    bbox_diag = float(np.linalg.norm(ov.max(0) - ov.min(0)))
    o_pts = sample_points(ov, of, 5000, args.seed)
    r_pts = sample_points(rv, rf, 5000, args.seed)
    ch_abs = chamfer(o_pts, r_pts)
    ch_rel = ch_abs / bbox_diag if bbox_diag > 0 else float("inf")

    iou = silhouette_iou_via_blender(args.orig, args.recon or args.patches)

    # Parse threshold "5pct_0p5" → chamfer 0.05, iou 0.5
    th = args.threshold
    try:
        ch_part, iou_part = th.split("_")
        ch_th = int(ch_part.replace("pct", "")) / 100.0
        iou_th = float(iou_part.replace("p", "."))
    except Exception:
        ch_th, iou_th = 0.05, 0.5

    passed = (ch_rel < ch_th) and (iou is None or iou > iou_th)

    out = {
        "orig": args.orig,
        "recon": args.recon or args.patches,
        "bbox_diag": bbox_diag,
        "chamfer_abs": ch_abs,
        "chamfer_rel": ch_rel,
        "silhouette_iou": iou,
        "threshold": {"chamfer_rel": ch_th, "iou": iou_th},
        "pass": bool(passed),
    }
    with open(args.out, "w") as f: json.dump(out, f, indent=2)
    status = "PASS" if passed else "FAIL"
    print(f"{status}  chamfer={ch_rel:.4f} ({ch_abs:.4f}/{bbox_diag:.3f}) "
          f"iou={iou if iou is not None else 'n/a'}")


if __name__ == "__main__":
    main()
