"""Take a raw_data/*.json file from cassie-data and emit a full
Blender-importable bundle: tessellated strokes (with mirror twins),
patches (from the cycle_patch JSON dump, if present), session
trajectories (head / primary hand / canvas), mirror planes, and
applied-position-constraint markers.

  python3 blender_full_viz.py [path/to/raw.json] [-o out.json]

Default input: thirdparty/cassie-data/raw_data/hat.json
Default output: $TEMP/cassie_full_viz.json (load into Blender via the
companion snippet at the bottom of this file)
"""

import argparse
import json
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from codegen_hat_strokes import (
    flatten_ctrl_pts, reflect_across,
    per_stroke_mirror_plane, common_plane_x_values,
)


def build(raw_path):
    r = json.load(open(raw_path))

    drawn = {int(s["id"]) for s in r["allSketchedStrokes"]}
    ref = set()
    for p in r["allCreatedPatches"]:
        sid = p.get("strokesID", [])
        if not isinstance(sid, list): sid = [sid]
        for s in sid: ref.add(int(s))
    ghost = ref - drawn
    mirror_origins = {N for N in drawn if (N + 1) in ghost}
    plane_xs = common_plane_x_values(r["allSketchedStrokes"], mirror_origins)

    strokes_out = []
    for s in r["allSketchedStrokes"]:
        sid = int(s["id"])
        poly = flatten_ctrl_pts(s["ctrlPts"], spp=8)
        if len(poly) < 2: continue
        strokes_out.append({"id": sid, "pts": poly, "mirrored": False, "sourceId": None})
        if sid in mirror_origins:
            plane = per_stroke_mirror_plane(s, plane_xs)
            if plane:
                origin, normal = plane
                twin = [reflect_across(p, origin, normal) for p in poly]
                strokes_out.append({"id": sid + 1, "pts": twin,
                                    "mirrored": True, "sourceId": sid})

    patches_out = []
    for p in r["allCreatedPatches"]:
        sid = p.get("strokesID", [])
        if not isinstance(sid, list): sid = [sid]
        patches_out.append({"id": int(p["id"]),
                            "foundByAlgo": bool(p.get("foundByAlgo")),
                            "strokesID": [int(x) for x in sid]})

    events = [{
        "time": e["time"],
        "type": e["interactionType"],
        "mirror": bool(e.get("mirroring")),
        "head":   [e["headPos"]["x"], e["headPos"]["y"], e["headPos"]["z"]],
        "hand":   [e["primaryHandPos"]["x"], e["primaryHandPos"]["y"], e["primaryHandPos"]["z"]],
        "canvas": [e["canvasPos"]["x"], e["canvasPos"]["y"], e["canvasPos"]["z"]],
    } for e in r["systemStates"]]

    constraints = []
    for s in r["allSketchedStrokes"]:
        for c in s.get("appliedPositionConstraints", []):
            pos = c.get("position", {})
            constraints.append({
                "pos": [pos.get("x",0), pos.get("y",0), pos.get("z",0)],
                "isEndpoint":     bool(c.get("isAtNewEndpoint")),
                "isExistingNode": bool(c.get("isAtExistingNode")),
                "isIntersection": bool(c.get("isIntersection")),
            })

    return {
        "meta": {
            "source": os.path.basename(raw_path),
            "sketchSystem": r["sketchSystem"],
            "sketchModel": r["sketchModel"],
            "interactionMode": r["interactionMode"],
        },
        "mirror_planes_x": plane_xs,
        "strokes": strokes_out,
        "patches": patches_out,
        "events": events,
        "constraints": constraints,
    }


def main():
    repo = os.path.normpath(os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
    ap = argparse.ArgumentParser()
    ap.add_argument("raw", nargs="?",
        default=os.path.join(repo,
            "thirdparty/cassie-data/raw_data/hat.json"))
    ap.add_argument("-o", "--out",
        default=os.path.join(tempfile.gettempdir(), "cassie_full_viz.json"))
    args = ap.parse_args()
    d = build(args.raw)
    with open(args.out, "w") as f: json.dump(d, f)
    print(f"wrote {args.out}")
    print(f"  strokes:     {len(d['strokes'])} "
          f"(twins: {sum(1 for s in d['strokes'] if s['mirrored'])})")
    print(f"  patches:     {len(d['patches'])}")
    print(f"  events:      {len(d['events'])}")
    print(f"  constraints: {len(d['constraints'])}")
    print(f"  mirror_xs:   {d['mirror_planes_x']}")


if __name__ == "__main__":
    main()


# ----------------------------------------------------------------------
# Companion Blender snippet — paste into the Blender Scripting tab or
# pipe via the MCP plugin. Loads the JSON produced above and lays out
# every channel under named parent empties:
#   RawStrokes   (originals + mirror twins, with colored materials)
#   RawPatches   (loaded from $TEMP/lean_patches.json if cycle_patch ran)
#   MirrorPlanes (one quad per derived plane X, color-coded)
#   Trajectories (head / hand / canvas polylines across the session)
#   Constraints  (icosphere markers at applied-snap positions)
#
# Re-runnable: clears its own previous children, leaves the rest alone.
# ----------------------------------------------------------------------
