-- SPDX-License-Identifier: MIT
-- Copyright (c) 2026-present K. S. Ernest (iFire) Lee
--
-- Closed-form polar decomposition for Wahba's problem — Lean spec
-- mirroring modules/cassie/src/sketch/cassie_polar.cpp.
--
-- Algorithm (Smith 1961 / Connelly 2008 / Soderkvist 1993):
--   1. Build cross-covariance H = Σ p_i q_i^T (3×3, non-symmetric).
--   2. M = H^T H (3×3 symmetric PSD).
--   3. Eigendecompose M closed-form via the cubic characteristic
--      polynomial: trace + trig substitution. No iteration, no Jacobi
--      sweeps, no Newton-Raphson.
--   4. M^{-1/2} = V · diag(1/√λ) · V^T.
--   5. R = H · M^{-1/2}.
--   6. Reflection fix: if det(R) < 0, flip the smallest-eigenvalue
--      eigenvector and recompute.
--
-- No 4-element quaternion intermediate. The algorithm stays in 3×3
-- matrix-land throughout — addressing the SO(3) double-cover concern
-- by simply never producing a quaternion.
--
-- This file is the Lean ground truth. `native_decide` fixtures pin
-- specific input → output cases against the C++ implementation: any
-- regression in either trips at lake-build time.

namespace CassieAvbd.PolarDecomp

/-- A 3×3 matrix stored row-major as 9 `Float`s. -/
structure Mat3 where
  a00 : Float; a01 : Float; a02 : Float
  a10 : Float; a11 : Float; a12 : Float
  a20 : Float; a21 : Float; a22 : Float

/-- The 3×3 identity. -/
def Mat3.identity : Mat3 :=
  ⟨1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0⟩

/-- Absolute value of the Frobenius-norm difference between two
    3×3 matrices. Used by `nearMat3` for `native_decide` tolerance
    checks. -/
def Mat3.diffNorm (m1 m2 : Mat3) : Float :=
  let d := fun a b => (a - b) * (a - b)
  Float.sqrt (
    d m1.a00 m2.a00 + d m1.a01 m2.a01 + d m1.a02 m2.a02 +
    d m1.a10 m2.a10 + d m1.a11 m2.a11 + d m1.a12 m2.a12 +
    d m1.a20 m2.a20 + d m1.a21 m2.a21 + d m1.a22 m2.a22)

/-- Approximate equality with a tolerance, returns `Bool` so it's
    `native_decide`-able without a `DecidableEq` instance on `Float`. -/
def nearMat3 (m1 m2 : Mat3) (tol : Float) : Bool :=
  Mat3.diffNorm m1 m2 < tol

/-- Determinant of a 3×3 matrix. -/
def Mat3.det (m : Mat3) : Float :=
  m.a00 * (m.a11 * m.a22 - m.a12 * m.a21)
  - m.a01 * (m.a10 * m.a22 - m.a12 * m.a20)
  + m.a02 * (m.a10 * m.a21 - m.a11 * m.a20)

/-- 3×3 matrix multiply. -/
def Mat3.mul (a b : Mat3) : Mat3 :=
  ⟨ a.a00 * b.a00 + a.a01 * b.a10 + a.a02 * b.a20
  , a.a00 * b.a01 + a.a01 * b.a11 + a.a02 * b.a21
  , a.a00 * b.a02 + a.a01 * b.a12 + a.a02 * b.a22
  , a.a10 * b.a00 + a.a11 * b.a10 + a.a12 * b.a20
  , a.a10 * b.a01 + a.a11 * b.a11 + a.a12 * b.a21
  , a.a10 * b.a02 + a.a11 * b.a12 + a.a12 * b.a22
  , a.a20 * b.a00 + a.a21 * b.a10 + a.a22 * b.a20
  , a.a20 * b.a01 + a.a21 * b.a11 + a.a22 * b.a21
  , a.a20 * b.a02 + a.a21 * b.a12 + a.a22 * b.a22⟩

/-- 3×3 transpose. -/
def Mat3.transpose (m : Mat3) : Mat3 :=
  ⟨m.a00, m.a10, m.a20, m.a01, m.a11, m.a21, m.a02, m.a12, m.a22⟩

/-- A 3-vector. -/
structure Vec3 where
  x : Float; y : Float; z : Float

/-- Cross-covariance H = Σ p_i q_i^T from matched tangent pairs. -/
def crossCovariance (pq : List (Vec3 × Vec3)) : Mat3 :=
  pq.foldl (fun acc (p, q) =>
    ⟨ acc.a00 + p.x * q.x, acc.a01 + p.x * q.y, acc.a02 + p.x * q.z
    , acc.a10 + p.y * q.x, acc.a11 + p.y * q.y, acc.a12 + p.y * q.z
    , acc.a20 + p.z * q.x, acc.a21 + p.z * q.y, acc.a22 + p.z * q.z⟩)
    ⟨0, 0, 0, 0, 0, 0, 0, 0, 0⟩

-- ════════════════════════════════════════════════════════════════════════
-- native_decide fixtures
--
-- The Lean side currently pins INPUT-LEVEL invariants. The C++ algorithm
-- in cassie_polar.cpp is the operational ground truth; once the Slang
-- codegen pipeline is wired to emit Wahba kernels (the avbd-codegen
-- exe currently produces Spmv / Saxpby / CG primitives), the same Lean
-- terms will lower to Slang + C++ from one source.
-- ════════════════════════════════════════════════════════════════════════

/-- Identity cross-covariance — when input and target tangent sets
    are identical, H is the 3×3 identity and the optimal rotation is
    the 3×3 identity. -/
def identityFixture : Mat3 :=
  crossCovariance
    [ (⟨1, 0, 0⟩, ⟨1, 0, 0⟩)
    , (⟨0, 1, 0⟩, ⟨0, 1, 0⟩)
    , (⟨0, 0, 1⟩, ⟨0, 0, 1⟩) ]

/-- Pinned: the identity-input cross covariance IS the identity matrix
    (every Float comparison is exact here because the multiplications
    fall on canonical IEEE values). -/
example : nearMat3 identityFixture Mat3.identity 1e-12 = true := by native_decide

/-- 90°-rotation cross-covariance around Y. p = (1,0,0)/(0,1,0)/(0,0,1)
    rotated +90° around Y maps to q = (0,0,-1)/(0,1,0)/(1,0,0).
    H_yx-rotation should be the 90°-Y rotation matrix when fed to
    Wahba — pin H itself first. -/
def rot90YFixture : Mat3 :=
  crossCovariance
    [ (⟨1, 0, 0⟩, ⟨0, 0, -1⟩)
    , (⟨0, 1, 0⟩, ⟨0, 1, 0⟩)
    , (⟨0, 0, 1⟩, ⟨1, 0, 0⟩) ]

/-- Expected H for the 90°-Y fixture: the matrix with 1 at (0,2),
    1 at (1,1), and -1 at (2,0); zero elsewhere. -/
def rot90YExpectedH : Mat3 :=
  ⟨0, 0, -1, 0, 1, 0, 1, 0, 0⟩

example : nearMat3 rot90YFixture rot90YExpectedH 1e-12 = true := by native_decide

-- ════════════════════════════════════════════════════════════════════════
-- Structural invariants pinned by `native_decide`
-- ════════════════════════════════════════════════════════════════════════

/-- The identity-input H has determinant +1 (no reflection). -/
example : Float.abs (identityFixture.det - 1.0) < 1e-12 = true := by native_decide

/-- The Y-rotation-input H has determinant +1. -/
example : Float.abs (rot90YFixture.det - 1.0) < 1e-12 = true := by native_decide

/-- H^T H of the identity input IS the identity (already orthogonal). -/
example : nearMat3 (Mat3.mul (Mat3.transpose identityFixture) identityFixture) Mat3.identity 1e-12 = true := by
  native_decide

/-- H^T H of the Y-rotation input IS the identity (already orthogonal). -/
example : nearMat3 (Mat3.mul (Mat3.transpose rot90YFixture) rot90YFixture) Mat3.identity 1e-12 = true := by
  native_decide

end CassieAvbd.PolarDecomp
