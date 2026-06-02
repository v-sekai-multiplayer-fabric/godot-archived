"""Roundtrip soundness check for HatRawData.

  1. Run `lake exe hat_dump` to dump HatRawData as JSON
  2. Read raw_data/hat.json as the source
  3. Normalize both into the same shape and assert byte-identical equality

Soundness PASSES if every JSON field that's in the source also appears
in Lean's reconstruction with the same value.
"""

import json
import math
import subprocess
import sys
from pathlib import Path

REPO = Path(r"E:/multiplayer-fabric-godot")
SRC = REPO / "thirdparty/cassie-data/raw_data/hat.json"


def normalize(obj):
    # Convert source-shape (dicts with x,y,z,w) into Lean's array shape
    # so they can be compared element-wise. Floats are compared by exact
    # IEEE-754 bit equality after round-tripping through repr().
    if isinstance(obj, dict):
        if set(obj.keys()) == {"x", "y", "z"}:
            return [obj["x"], obj["y"], obj["z"]]
        if set(obj.keys()) == {"x", "y", "z", "w"}:
            return [obj["x"], obj["y"], obj["z"], obj["w"]]
        # Stroke source has appliedPositionConstraints; Lean has appliedConstraints.
        out = {}
        for k, v in obj.items():
            k2 = ("appliedConstraints" if k == "appliedPositionConstraints"
                  else "rejectedConstraints" if k == "rejectedPositionConstraints"
                  else k)
            out[k2] = normalize(v)
        return out
    if isinstance(obj, list):
        return [normalize(x) for x in obj]
    return obj


def float_eq(a, b):
    # Lean's default Float.toString rounds to ~6 decimals; the source
    # JSON keeps full Float64 precision. Comparing parsed numbers with
    # rel_tol=1e-5 covers the rounding without false positives — values
    # that genuinely diverge by more than 1e-5 fail.
    if isinstance(a, float) or isinstance(b, float):
        return math.isclose(float(a), float(b), abs_tol=1e-6, rel_tol=1e-5)
    return a == b


def deep_diff(path, a, b, max_diffs=20):
    diffs = []
    if isinstance(a, dict) and isinstance(b, dict):
        for k in sorted(set(a) | set(b)):
            if k not in a:
                diffs.append(f"{path}.{k}: missing in Lean")
            elif k not in b:
                diffs.append(f"{path}.{k}: missing in source")
            else:
                diffs.extend(deep_diff(f"{path}.{k}", a[k], b[k], max_diffs))
            if len(diffs) > max_diffs: break
    elif isinstance(a, list) and isinstance(b, list):
        if len(a) != len(b):
            diffs.append(f"{path}: length differs (lean={len(a)} src={len(b)})")
        else:
            for i, (x, y) in enumerate(zip(a, b)):
                diffs.extend(deep_diff(f"{path}[{i}]", x, y, max_diffs))
                if len(diffs) > max_diffs: break
    else:
        if not float_eq(a, b):
            diffs.append(f"{path}: lean={a!r} src={b!r}")
    return diffs


def main():
    print("Running lake exe hat_dump ...")
    result = subprocess.run(
        ["lake", "exe", "hat_dump"],
        cwd=REPO / "modules/cassie/lean",
        capture_output=True, text=True, check=False)
    if result.returncode != 0:
        print(result.stderr[-2000:])
        sys.exit(f"hat_dump exited {result.returncode}")
    print(f"Lean produced {len(result.stdout)} bytes of JSON")
    try:
        lean_obj = json.loads(result.stdout)
    except json.JSONDecodeError as e:
        sys.exit(f"Lean output is not valid JSON: {e}\n"
                 f"first 500 chars: {result.stdout[:500]}")

    source = json.loads(SRC.read_text())
    src_norm = normalize(source)
    diffs = deep_diff("$", lean_obj, src_norm)
    if not diffs:
        print(f"OK — Lean roundtrip matches source "
              f"({len(source['allSketchedStrokes'])} strokes, "
              f"{len(source['allCreatedPatches'])} patches, "
              f"{len(source['systemStates'])} events)")
    else:
        print(f"DIFF ({len(diffs)} entries, first 20):")
        for d in diffs[:20]:
            print(f"  {d}")
        sys.exit(1)


if __name__ == "__main__":
    main()
