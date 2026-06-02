# CASSIE JSON-LD contexts

Three `@context` documents that turn the CASSIE JSON files into valid
JSON-LD without changing their structure. They define the vocabulary
used by:

- **`cassie-raw.context.jsonld`** — the raw session export under
  `thirdparty/cassie-data/raw_data/*.json`. Covers `sketchSystem`,
  `sketchModel`, `interactionMode`, the `systemStates` event log,
  `allSketchedStrokes`, and `allCreatedPatches`, plus the nested
  `Vec3`/`Quat` and `PositionConstraint` records.

- **`cassie-strokes.context.jsonld`** — the standalone strokes export
  produced by the Blender overlay helpers and any downstream tool that
  emits tessellated polylines (post-mirror). Covers the wrapping
  `strokes` list plus per-stroke `pts`/`mirrored`/`sourceId`/
  `mirrorPlaneX`.

- **`cassie-patches.context.jsonld`** — the patch-mesh export produced
  by `lake exe cycle_patch` (driven through `CASSIE_DUMP_PATCHES_JSON`)
  and by `_dump_our_patches_json` on the C++ side. Covers the wrapping
  `label`/`patches` document plus per-patch `verts`/`faces`/`sids`.

## Vocabulary IRI

All terms resolve under `https://v-sekai.github.io/cassie/vocab#`. The
contexts also pull `xsd:` (`http://www.w3.org/2001/XMLSchema#`) for
scalar typing.

The vocabulary IRI is a placeholder — replace it with a hosted one
before publishing. Until then, contexts can be referenced inline or
served locally.

## Use

Attach the context to an existing payload without rewriting it. For the
raw export:

```json
{
  "@context": "modules/cassie/schemas/cassie-raw.context.jsonld",
  "sketchSystem": 2,
  "sketchModel": 0,
  "allSketchedStrokes": [...],
  "allCreatedPatches": [...],
  "systemStates": [...]
}
```

For the patch export:

```json
{
  "@context": "modules/cassie/schemas/cassie-patches.context.jsonld",
  "label": "lean-cycle_patch mode=8 prox=0.0017",
  "patches": [{ "verts": [[x,y,z], ...], "faces": [a,b,c, ...] }]
}
```

For the strokes export:

```json
{
  "@context": "modules/cassie/schemas/cassie-strokes.context.jsonld",
  "strokes": [
    { "pts": [[x,y,z], ...], "mirrored": false, "id": 4 },
    { "pts": [[x,y,z], ...], "mirrored": true,  "id": 4, "sourceId": 4, "mirrorPlaneX": 0.125 }
  ]
}
```

Validation:

```bash
pip install pyld
python -c "import json, pyld; print(pyld.jsonld.expand(json.load(open('hat.json'))))"
```

## Property renames

Some JSON property names are friendlier than the runtime field names
they map to. The `@id` field of each term records the rename:

- `appliedPositionConstraints` → `cassie:appliedConstraints`
- `rejectedPositionConstraints` → `cassie:rejectedConstraints`
- `strokesID` → `cassie:strokeRefs`
- `headPos`/`headRot` → `cassie:headPosition`/`cassie:headRotation`
- `canvasPos`/`canvasRot` → `cassie:canvasPosition`/`cassie:canvasRotation`
- `primaryHandPos` → `cassie:primaryHandPosition`
- `elementID` → `cassie:elementRef`

Expansion produces a single fully-qualified graph; field-name drift
across older datasets (e.g. `inputSamples` as `[x,y,z]` arrays vs
`{x,y,z}` dicts noted in `raw_data/README.md`) is normalized away.
