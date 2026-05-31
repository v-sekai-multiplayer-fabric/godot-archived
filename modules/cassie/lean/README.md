# CASSIE Lean tree

Composes DiffCloth's proved AVBD kernel library + LeanSlang codegen into the CASSIE-specific Slang kernels the C++ solver and Profile Mover consume.

## Sources

- **`E:\TOOL_cloth_dynamics\lean\` (V-Sekai/TOOL_cloth_dynamics)** — the proved AVBD library. Provides:
  - `Cloth.Avbd.{AdjacencySpring, AdjacencyKwise, Coloring}` — host-side AVBD precomputes.
  - `Cloth.SlangCodegen.*` — 20 compute kernels (Spmv, Saxpby variants, CGAlpha/CGBeta, DotReduce, AttachmentDualUpdate, SpringForce/+Backward, AttachmentForce/+Al/+AlBackward, AttachmentProject, SpringProject, TriangleBending, SelfCollisionScan).
- **`LeanSlang`** (transitively, via DiffCloth's lakefile) — the Lean AST + emitter for Slang shader source (`scalar / vec / mat / rwBuf / roBuf / SV_DispatchThreadID etc.`).
- **`slangc`** — Slang's reference compiler. Lowers Slang source to SPIR-V (Vulkan), CPU code, HLSL, Metal in one pass. DiffCloth ships it under `E:\TOOL_cloth_dynamics\bin\slangc` with the runtime DLLs.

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
lake build              # pulls TOOL_cloth_dynamics → resolves LeanSlang → builds CassieAvbd
lake exe avbd-codegen   # writes ../thirdparty/avbd/avbd_step.h with embedded SPIR-V + CPU
```

The `lake build` step fetches `TOOL_cloth_dynamics @ main` and (transitively) `lean-slang @ v0.0.5` and `truth_research_zk`. Internet + ~1 GB disk for Mathlib closure on first build.

## What's NOT in this Lean tree

The CASSIE-specific theorem instantiations in `CassieAvbd/Step.lean` are still `trivial` placeholders. The actual proofs decompose into:

1. **SPD wrapper.** Cassie's cotangent + boundary-driver augmented matrix is SPD because the cotangent Laplacian is PSD + the proximity diagonal is PD. Cite `Cloth.Avbd.Spd` instantiated at CASSIE's matrix shape.
2. **Slang codegen wiring.** `CassieAvbd/Codegen.lean::main` currently writes a header stub. The DiffCloth `EmitShaders.lean` `IO Unit` body is the working reference for the slangc invocation + `IO.FS.writeFile` pattern.

Both are mechanical follow-ups — no new math.
