# CASSIE Lean tree

Composes the DiffCloth AVBD kernel library + LeanSlang codegen into the CASSIE-specific Slang kernels the C++ solver and Profile Mover consume.

## Vendored layout

- **`Cloth.lean`, `Cloth/`, `EmitShaders.lean`** — vendored verbatim from `V-Sekai/TOOL_cloth_dynamics/lean` (upstream). Updates flow back via re-copy when needed; the headers inside each `Cloth/SlangCodegen/*.lean` already reference `V-Sekai-fire/Curvenet.SlangCodegen.*` as the upstream they mirror, so this is a third-tier vendor.
- **`CassieAvbd/`** — CASSIE-specific composition layer.
- **`lakefile.lean`** declares `Cloth` and `CassieAvbd` as two local `lean_lib`s plus the `emit_shaders` (DiffCloth's original entry-point, kept available as the reference codegen invocation) and `avbd-codegen` exes.

Vendoring instead of requiring DiffCloth from git — Lake didn't accept the `/ "lean"` subpath required to point at the upstream's nested package; vendoring keeps proofs + kernels co-located with the C++ consumer.

## Provided by the vendored tree

- `Cloth.Avbd.{AdjacencySpring, AdjacencyKwise, Coloring}` — host-side AVBD precomputes.
- `Cloth.SlangCodegen.*` (~40 kernels): `Spmv`, `SpmvDf32`, `Saxpby`, `SaxpbyIndirect`, `SaxpbyIndirectDf32`, `CGAlpha`, `CGBeta`, `DotReduce`, `DotReduceSerial`, `AssembleB`, `AttachmentDualUpdate`, `AttachmentForce{,Al,AlBackward}`, `AttachmentProject`, `SpringForce{,Backward}`, `SpringProject`, `TriangleBending`, `TriangleBendingDualUpdate`, `TriangleBendingForce{,Al,AlBackward}`, `TriangleMembraneDualUpdate`, `TriangleMembraneForce{,Al,AlBackward}`, `TriangleProject`, `SelfCollisionScan`, `VbdInit{,Backward}`, `VbdGather{Attachment,Bending,Spring,Triangle}{,Backward}`, `VbdSolveApply{,Backward}`.

## Required deps

- **`LeanSlang`** — `require LeanSlang from git "https://github.com/V-Sekai-fire/lean-slang.git" @ "v0.0.5"`. Provides the AST + emitter for Slang shader source. Pulled by `lake build` on first run.
- **`slangc`** — Slang's reference compiler. Lowers Slang source to SPIR-V (Vulkan), CPU code, HLSL, Metal in one pass. DiffCloth ships it under `E:\TOOL_cloth_dynamics\bin\slangc` with the runtime DLLs — point the codegen exe at that path or install slangc separately.

## Pipeline

1. CASSIE Lean source composes DiffCloth kernels for the CASSIE-shaped problem (`CassieAvbd/Step.lean`, `CassieAvbd/Codegen.lean`).
2. `lake exe avbd-codegen` runs `LeanSlang.Emit.run` on the composed terms → Slang source.
3. The codegen exe invokes `slangc -target spirv` and `slangc -target cpu` → two binary outputs.
4. Both get embedded as byte arrays into `modules/cassie/thirdparty/avbd/avbd_step.h` (gitignored).
5. C++ side: `RenderingDevice::shader_create_from_spirv` loads the SPIR-V on `Pose-mode-active && rd-not-null`; the CPU output runs in headless tests + when `RenderingDevice` is null.

## What this covers in the issue tracker

- **ENG-52 phase 4.1b** — the level-set schedule shipped under `ae1af56242` is exactly the input `Cloth.SlangCodegen.Spmv` consumes. Reuse > hand-rolled GLSL.
- **ENG-49 + ENG-50** — the AVBD inner step uses DiffCloth's already-proved `AttachmentDualUpdate` + `SpringForce` + `CGAlpha` + `CGBeta` + `DotReduce` kernels rather than re-deriving them in CASSIE's Lean tree.

## How to build

```
cd modules/cassie/lean
lake build              # resolves LeanSlang → builds Cloth + CassieAvbd
lake exe avbd-codegen   # writes ../thirdparty/avbd/avbd_step.h with embedded SPIR-V + CPU
lake exe emit_shaders   # DiffCloth's original shader-emit entry-point, kept available
```

`lake build` only needs to fetch `lean-slang @ v0.0.5` on first run. The Cloth tree is vendored. Mathlib closure (~1 GB disk) downloads transitively through LeanSlang on first build.

## What's NOT in this Lean tree

The CASSIE-specific theorem instantiations in `CassieAvbd/Step.lean` are still `trivial` placeholders. The actual proofs decompose into:

1. **SPD wrapper.** Cassie's cotangent + boundary-driver augmented matrix is SPD because the cotangent Laplacian is PSD + the proximity diagonal is PD. Cite `Cloth.Avbd.Spd` instantiated at CASSIE's matrix shape.
2. **Slang codegen wiring.** `CassieAvbd/Codegen.lean::main` currently writes a header stub. The DiffCloth `EmitShaders.lean` `IO Unit` body is the working reference for the slangc invocation + `IO.FS.writeFile` pattern.

Both are mechanical follow-ups — no new math.
