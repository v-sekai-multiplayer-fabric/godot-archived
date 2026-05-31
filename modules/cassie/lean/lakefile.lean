-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026-present K. S. Ernest (iFire) Lee
--
-- Lake build config for the CASSIE AVBD Lean proofs + Slang kernels
-- (ENG-50 + ENG-52 phase 4.1b).
--
-- Imports DiffCloth's `Cloth.Avbd` (host-side AVBD precomputes) and
-- `Cloth.SlangCodegen` (Spmv / Saxpby / CG primitives, AVBD per-step
-- blocks). See memory/reference_lean-shader-slang.md for the pipeline
-- rationale — Lean kernel → LeanSlang.Emit → slangc → SPIR-V + CPU.

import Lake
open System Lake DSL

package «cassie-avbd» where

-- DiffCloth supplies the proved AVBD kernel library — Spmv, Saxpby,
-- CGAlpha/CGBeta, DotReduce(Serial), AttachmentDualUpdate, SpringForce
-- (+Backward), AttachmentForce(+Al / AlBackward), AttachmentProject,
-- SpringProject, TriangleBending, SelfCollisionScan — plus the
-- AdjacencySpring / AdjacencyKwise / Coloring host-side data.
-- CASSIE just imports + composes.
require «Cloth» from git
  "https://github.com/V-Sekai/TOOL_cloth_dynamics.git" @ "main" / "lean"

-- LeanSlang itself comes in transitively through Cloth's lakefile.

lean_lib «CassieAvbd» where
  roots := #[`CassieAvbd]

-- Emits modules/cassie/thirdparty/avbd/avbd_step.h from the composed
-- DiffCloth kernels. The pipeline is the same as DiffCloth's
-- `emit_shaders` exe — slangc lowers the Lean-generated Slang source to
-- SPIR-V (GPU) and CPU (fallback) in one pass.
@[default_target]
lean_exe «avbd-codegen» where
  root := `CassieAvbd.Codegen
  supportInterpreter := true
