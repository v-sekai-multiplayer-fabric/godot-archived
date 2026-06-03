import CassieInverse.Mesh
import CassieInverse.ChainWalk

/-!
# `CassieInverse.Fit` — cubic poly-Bezier refit per chain (EXPERIMENTAL / DEAD END)

**Status (2026-06-02)**: part of the retreated inversion pipeline. See
`CassieInverse/Mesh.lean` and the "Retreat from inversion" section of
the plan at `C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md`.
Documented dead-end; not on the forward build path.

First-cut implementation: one cubic Bezier segment per chain via
Schneider's INITIAL-guess formula (P0, P0 + α(P1 − P0), P3 − α(P2 − P3),
P3) with α = 0.3 chord-length. No iterative least-squares yet — the
GAN-loop critic + Diagnose will flag chains the critic rejects, and
those become the native_decide targets for the eventual Newton-refined
Schneider port (the existing `CassieAvbd.CurveGenerateBezier` Slang
module is the reference; porting it to a pure-Lean call site is the
next refinement once Phase C identifies the failing chains).

For chains of length ≥ 4 we use the two interior samples as tangent
hints; for length 3 we use the midpoint twice; length-2 chains become
a degenerate cubic (P1 = P0, P2 = P3) — geometrically a straight line.
-/
namespace CassieInverse

open CassieAvbd.CycleDetect

namespace Fit

/-- Output: one cubic Bezier per chain = 4 Vec3 control points. -/
def fitChainCubic (m : Mesh) (chain : Array VertexId) : Array Vec3 := Id.run do
  let n := chain.size
  if n < 2 then return #[]
  let p0 := m.positions[chain[0]!]!
  let p3 := m.positions[chain[n - 1]!]!
  if n = 2 then
    return #[p0, p0, p3, p3]
  -- Tangent hints from the closest interior samples.
  let p1Hint := m.positions[chain[1]!]!
  let p2Hint := m.positions[chain[n - 2]!]!
  let α : Float := 0.3
  let t01 := sub p1Hint p0
  let t32 := sub p2Hint p3
  let p1 := add p0 (scl t01 α)
  let p2 := add p3 (scl t32 α)
  return #[p0, p1, p2, p3]

/-- Map every chain to a cubic; drop chains too short to fit. -/
def fitAllChains (m : Mesh) (chains : Array (Array VertexId)) :
    Array (Array Vec3) := Id.run do
  let mut out : Array (Array Vec3) := #[]
  for c in chains do
    let cubic := fitChainCubic m c
    if cubic.size = 4 then out := out.push cubic
  return out

end Fit

end CassieInverse
