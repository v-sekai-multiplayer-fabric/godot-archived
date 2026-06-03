import CassieInverse.ChainWalk
import CassieInverse.EdgeFeature

/-!
# `CassieInverse.AdaptiveK` — log-sweep K-threshold picker (EXPERIMENTAL / DEAD END)

**Status (2026-06-02)**: part of the retreated inversion pipeline. See
`CassieInverse/Mesh.lean` and the "Retreat from inversion" section of
the plan at `C:/Users/ernest.lee/.claude/plans/playful-marinating-harp.md`.
Documented dead-end; not on the forward build path.

Mirrors `CassieCurvenetExtractor::extract_graph_data`'s K-sweep: log-
spaced candidate K values, for each one keep the top-K edges by
feature score and count the resulting chains, pick the K whose chain
count is closest to `targetCurveCount`. The sweep avoids the
dihedral-threshold cliff that drowns dense scans in noise or starves
sparse low-poly meshes.

Output: the `Array Bool` keep-mask at the chosen K, plus the K value
itself for logging.
-/
namespace CassieInverse

open CassieAvbd.CycleDetect

namespace AdaptiveK

/-- Default log-K sweep — 10 values between K = max(20, totalEdges/64)
    and totalEdges. Matches the order-of-magnitude shape of the C++
    extractor's sweep without being a literal port. -/
def candidateKs (nEdges : Nat) : Array Nat := Id.run do
  if nEdges = 0 then return #[]
  let lo := if nEdges / 64 < 20 then 20 else nEdges / 64
  let hi := nEdges
  if hi ≤ lo then return #[hi]
  let mut out : Array Nat := #[]
  let logLo := Float.log lo.toFloat
  let logHi := Float.log hi.toFloat
  for i in [:10] do
    let t : Float := i.toFloat / 9.0
    let l : Float := logLo + (logHi - logLo) * t
    let k := (Float.exp l).toUInt64.toNat
    let kClamp := if k < 1 then 1 else if k > nEdges then nEdges else k
    if out.isEmpty ∨ out.back! ≠ kClamp then out := out.push kClamp
  return out

/-- Boolean keep-mask: top `k` edges by `scores` are `true`. -/
def topKMask (scores : Array Float) (k : Nat) : Array Bool := Id.run do
  let n := scores.size
  if k ≥ n then return Array.replicate n true
  -- Sort edge indices by score descending; mark first k as kept.
  let idxScored : Array (Nat × Float) :=
    (Array.range n).map (fun i => (i, scores[i]!))
  let sorted := idxScored.qsort (fun a b => a.2 > b.2)
  let mut mask : Array Bool := Array.replicate n false
  for i in [:k] do
    mask := mask.set! sorted[i]!.1 true
  return mask

/-- Pick the K from the log-sweep whose chain count is closest to
    `target`. Returns `(K, chainCount, keepMask)`. -/
def sweep (m : Mesh) (edges : Array Edge) (scores : Array Float)
    (target : Nat) : Nat × Nat × Array Bool := Id.run do
  let ks := candidateKs edges.size
  let mut bestK : Nat := 0
  let mut bestCount : Nat := 0
  let mut bestDist : Int := 1000000000
  let mut bestMask : Array Bool := Array.replicate edges.size false
  for k in ks do
    let mask := topKMask scores k
    let count := ChainWalk.countChains m edges mask
    let dist : Int := ((count : Int) - (target : Int)).natAbs
    if dist < bestDist then
      bestDist := dist
      bestK := k
      bestCount := count
      bestMask := mask
  return (bestK, bestCount, bestMask)

end AdaptiveK

end CassieInverse
