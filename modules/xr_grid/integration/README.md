# xr-grid integration kit for CassieSketcher

This directory wires the CassieSketcher native node (built by the
`modules/cassie/` engine module) into V-Sekai's
[xr-grid](https://github.com/v-sekai-multiplayer-fabric/xr-grid)
multiplayer VR canvas. The xr-grid project is checked out as a git
submodule at `modules/cassie/test_server/xr_grid/`; this kit sits
*alongside* that submodule so it doesn't fork the upstream tree.

## What lives here

| File | Role |
|---|---|
| `cassie_sketch_tool.gd`   | Drop-in replacement for xr-grid's `addons/procedural_3d_grid/core/simple_sketcher/sketch_tool.gd`. Pumps samples into the shared `CassieSketcher` with a per-stroke monotonic `creation_time` (no wall-clock reads → bit-deterministic Beautify). |
| `cassie_stroke_relay.gd`  | Project autoload. Owns the per-session `CassieSketcher` node, listens to FabricManager's `entity_received` signal, sniffs the `'CSP1'` magic and routes those packets through `CassieSketcher.apply_remote_samples`. Broadcasts locally-committed strokes via FabricManager. |
| `cassie_patch_canvas.gd`  | Attach to a sibling `MeshInstance3D` under `canvas/` in xr-grid's main scene. Mirrors `patch_added` / `patch_removed` signals onto a Mesh that renders the beautified arrangement. |
| `main_with_cassie.tscn`   | Overlay scene: instances xr-grid's `main.tscn`, swaps the SketchTool scripts, and adds `CassiePatchCanvas` under `canvas`. Boot this instead of xr-grid's bare scene. |

## Determinism contract

xr-grid syncs **raw stroke samples** per peer; each peer reruns Beautify
locally on the broadcast samples and is expected to land on a
byte-identical FinalStroke + SketchGraph + patch mesh. Anything that
breaks reproducibility in the Beautify chain breaks the shared canvas
state. This kit enforces:

1. `creation_time` is `sample_index * sample_dt`, never wall-clock.
2. `CassieSketcher.set_async_triangulation(false)` so patches
   materialize on the same call on every peer.
3. The encoded packet's f32 quantization (in `CassieStrokePacket`) is
   bit-stable across encode → decode → encode cycles.

The corresponding C++ guarantees (strict-FP SCons flags, canonical
cycle order in `CassieSketchGraph::find_cycles`) live in the engine
module's `SCsub` and `cassie_sketch_graph.cpp`.

## Wiring it up

Two paths; pick the lower-friction one for your situation.

### Path A — overlay scene (no upstream xr-grid edits)

1. Build the engine fork with `modules/cassie/` enabled.
2. Open the xr-grid submodule's `project.godot` (located at
   `modules/cassie/test_server/xr_grid/project.godot`).
3. Add the autoload:

   ```ini
   [autoload]

   CassieStrokeRelay="res://../../xr_grid_integration/cassie_stroke_relay.gd"
   ```

   (Adjust the relative path if you copy this kit into the xr-grid
   `addons/` folder.)
4. Open `procedural_3d_grid_sample/scenes/main.tscn` and either:
   - Replace each `SketchTool`'s script with
     `cassie_sketch_tool.gd`, OR
   - Boot via the overlay scene at
     `modules/cassie/test_server/xr_grid_integration/main_with_cassie.tscn`.
5. Add a `MeshInstance3D` named `cassie_patches` under `canvas/`,
   script = `cassie_patch_canvas.gd`.

### Path B — committed patch against upstream xr-grid

The four edits are mechanical and `git apply`-able. Run from the
xr-grid checkout root:

```
git apply ../../xr_grid_integration/patches/0001-cassie-integration.patch
```

(Patch file lives next to this README. Mirror its diff into a PR to
upstream xr-grid when ready.)

## Determinism golden test

The engine module ships
`modules/cassie/tests/test_cassie_beautify_determinism.h` which:

- Runs Beautify twice on the same hand-coded samples and bit-compares.
- Round-trips `CassieStrokePacket` encode → decode → encode and asserts
  byte equality.
- Builds the same triangle in two stroke-insertion orders and asserts
  `CassieSketchGraph.find_cycles()` returns the same canonical order.
- Replays a packet through `CassieSketcher.apply_remote_samples` and
  bit-compares the resulting FinalStroke against the locally committed
  one.

Run with: `bin/godot.linuxbsd.editor.x86_64 --headless --test
--test-case="*BeautifyDeterminism*"`.

## Out of scope (this kit)

- Reliable WebTransport channel split — current xr-grid `FabricManager`
  only exposes `send_entity` (unreliable). A `send_reliable` extension
  is documented in the relay's `broadcast_stroke_packet`; add it to
  `FabricManager` upstream or wait for the channel-split landing.
- Quest 3 ARM bit-determinism: x64 desktop first.
- Voice chat, undo/redo, brush picker, persistence.
