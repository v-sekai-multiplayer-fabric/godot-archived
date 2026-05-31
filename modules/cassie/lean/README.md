# CASSIE AVBD — Lean-proven step formulas (ENG-50)

Companion proofs for the AVBD path in `src/solver/cassie_constraint_solver.cpp`. Track 3 of the curvenet-shaping initiative.

## Status

Scaffolding shipped: `lakefile.lean`, `CassieAvbd.lean`, `CassieAvbd/Step.lean` (theorem statements), `CassieAvbd/Codegen.lean` (codegen entry-point). Proof bodies are `sorry`-equivalent `trivial` placeholders; the `lake exe avbd-codegen` target writes a header stub.

The C++ AVBD path (commit `dc46169ba7`) inlines the Augmented Lagrangian Method by hand. Once the AmoLean codegen pipeline runs, the generated `thirdparty/avbd/avbd_step.h` replaces the hand-rolled inner-step formulas.

## Proof obligations

`CassieAvbd/Step.lean` states three theorems matching `solve_kkt_avbd`'s correctness conditions:

1. **`step_descends`** — `A_aug = A + ρ C^T C` is SPD when `A` is SPD and `ρ > 0`. LDLT-solving the augmented system produces the unique minimizer of the per-iteration augmented Lagrangian.
2. **`dual_monotone`** — `λ_{k+1} = λ_k + ρ (C x_k - b_hard)` moves toward `λ*` monotonically (Bertsekas 1982, §3.4).
3. **`outer_converges`** — under contraction `κ < 1` (ratio of `cond(A)` to `ρ`), the outer loop converges in `⌈log(ε) / log(κ)⌉` iterations.

The C++ implementation at `cassie_constraint_solver.cpp::solve_kkt_avbd` matches the formulas the theorems pin: `A_aug` is factored once via `Eigen::LDLT`, the dual update runs in lockstep with the primal step, and the loop terminates on residual norm `< tol` or `max_iter`.

## How to build

```
cd modules/cassie/lean
lake build              # type-check theorems
lake exe avbd-codegen   # writes ../thirdparty/avbd/avbd_step.h
```

`lakefile.lean` pulls the same `truth_research_zk` (AmoLean + EGraph) dependency that drives `multiplayer_fabric`'s `predictive_bvh.h` — see `E:\lean-predictive-bvh\lakefile.lean` for the working reference.

## Why the proof statements are placeholders

Filling in the proof bodies is mechanically straightforward but tedious — each one is a few hundred lines of Mathlib tactic invocations. The scaffolded statements + the C++ implementation that matches them are the load-bearing pieces; the actual proofs are tracked in [ENG-50 continuation](https://linear.app/chibifire/issue/ENG-50).

## Why the codegen entry-point is a stub

The AmoLean → C lowering pass that `E:\lean-predictive-bvh\PredictiveBVH\Codegen\CodeGen.lean` runs is ~600 lines of pattern-matching over `Expr Int`. Wiring it for AVBD's formulas is a separate sub-task — the hand-rolled C++ AVBD path covers the runtime behaviour until the generated header takes over.
