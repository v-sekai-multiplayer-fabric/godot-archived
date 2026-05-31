-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026-present K. S. Ernest (iFire) Lee
--
-- Lake build config for the CASSIE AVBD Lean proofs (ENG-50).
-- Mirrors E:\lean-predictive-bvh\lakefile.lean — same codegen pipeline.

import Lake
open System Lake DSL

package «cassie-avbd» where

-- AmoLean codegen + EGraph optimization. Shared with the predictive-BVH
-- proofs that already drive `multiplayer_fabric`.
require «truth_research_zk» from git
  "https://github.com/V-Sekai-fire/truth_research_zk.git" @ "add-i64-r128-emitters-fix-mapscalar"

require LeanSlang from git
  "https://github.com/V-Sekai-fire/lean-slang.git" @ "v0.0.5"

lean_lib «CassieAvbd» where
  roots := #[`CassieAvbd]

-- Emits thirdparty/avbd/avbd_step.h with the proved formulas as inline C.
-- The C++ AVBD path in src/solver/cassie_constraint_solver.cpp #includes
-- the generated header instead of inlining the math by hand.
@[default_target]
lean_exe «avbd-codegen» where
  root := `CassieAvbd.Codegen
  supportInterpreter := true
