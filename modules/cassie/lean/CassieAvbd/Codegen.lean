-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026-present K. S. Ernest (iFire) Lee
--
-- Slang codegen for CASSIE — composes DiffCloth's `Cloth.SlangCodegen.*`
-- kernels into the CASSIE-relevant subset, emits the Slang source via
-- `LeanSlang.emit`, then invokes `slangc -target spirv` to produce the
-- SPIR-V binaries that `RenderingDevice::shader_create_from_spirv`
-- loads.
--
-- Pipeline:
--
--   1. Pick the kernels CASSIE needs from `Cloth.SlangCodegen.*` —
--      same list `CassieAvbd.Step.kernelNames` pins via `native_decide`.
--   2. `LeanSlang.emit` pretty-prints each as Slang source.
--   3. Write to `<outDir>/<name>.slang`.
--   4. Spawn `slangc <name>.slang -target spirv -o <name>.spv` per
--      kernel; stream stderr through Lean for diagnosability.
--
-- ENG-52 phase 4.1b consumes Spmv + Saxpby for the sparse triangular
-- back-sub. ENG-49 / ENG-50 use the AVBD per-step blocks
-- (AttachmentDualUpdate, SpringForce, AttachmentProject, CGAlpha,
-- CGBeta, DotReduce).
--
-- The CPU fallback path stays on the Eigen `SimplicialLDLT::solve`
-- that ENG-46 phase 1.4b already ships — slangc-CPU output is a
-- follow-up if/when we want to fold the fallback into the same source.

import LeanSlang
import Cloth.SlangCodegen.AttachmentDualUpdate
import Cloth.SlangCodegen.AttachmentProject
import Cloth.SlangCodegen.CGAlpha
import Cloth.SlangCodegen.CGBeta
import Cloth.SlangCodegen.DotReduce
import Cloth.SlangCodegen.Saxpby
import Cloth.SlangCodegen.Spmv
import Cloth.SlangCodegen.SpringForce

open Cloth.SlangCodegen
open LeanSlang

namespace CassieAvbd.Codegen

/-- The CASSIE-relevant subset. Each entry is `(filename_stem,
    shader_module)`. The names mirror `CassieAvbd.kernelNames`. -/
def kernels : List (String × SlangShaderModule) :=
  -- ENG-52 phase 4.1b — sparse triangular back-sub building blocks.
  [ ("spmv",                   Spmv.shader)
  , ("saxpby",                 Saxpby.shader)
    -- ENG-49 / ENG-50 — AVBD inner-step blocks.
  , ("dot_reduce",             DotReduce.shader)
  , ("cg_alpha",               CGAlpha.shader)
  , ("cg_beta",                CGBeta.shader)
  , ("attachment_dual_update", AttachmentDualUpdate.shader)
  , ("spring_force",           SpringForce.shader)
  , ("attachment_project",     AttachmentProject.shader)
  ]

end CassieAvbd.Codegen

/-- Invoke `slangc <input> -target spirv -o <output>`. Captures stdout +
    stderr and prints them so failures are diagnosable from the lake
    output. Returns the process exit code. -/
private def runSlangc (input : System.FilePath) (output : System.FilePath) :
    IO UInt32 := do
  let result ← IO.Process.output {
    cmd := "slangc"
    args := #[input.toString, "-target", "spirv", "-o", output.toString]
  }
  if result.stdout.length > 0 then
    IO.println s!"  [slangc stdout] {result.stdout.trim}"
  if result.stderr.length > 0 then
    IO.eprintln s!"  [slangc stderr] {result.stderr.trim}"
  return UInt32.ofNat result.exitCode.toNat

/-- Entry point — `lake exe avbd-codegen [output-dir]`. -/
def main (args : List String) : IO UInt32 := do
  let outDir : System.FilePath := match args with
    | []     => "../thirdparty/avbd"
    | a :: _ => System.FilePath.mk a
  IO.FS.createDirAll outDir

  let mut emitted := 0
  let mut compiled := 0
  let mut failed := 0

  for (name, m) in CassieAvbd.Codegen.kernels do
    let slangPath := outDir / (name ++ ".slang")
    let spvPath   := outDir / (name ++ ".spv")
    IO.FS.writeFile slangPath (LeanSlang.emit m ++ "\n")
    IO.println s!"emit  {slangPath}"
    emitted := emitted + 1

    let rc ← runSlangc slangPath spvPath
    if rc == 0 then
      IO.println s!"spirv {spvPath}"
      compiled := compiled + 1
    else
      IO.eprintln s!"FAIL  {slangPath} (slangc exit {rc})"
      failed := failed + 1

  IO.println s!""
  IO.println s!"emitted {emitted} Slang sources; {compiled} compiled to SPIR-V, {failed} failed"
  return if failed == 0 then 0 else 1
