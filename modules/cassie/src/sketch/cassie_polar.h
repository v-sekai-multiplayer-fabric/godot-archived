#pragma once

// Closed-form polar decomposition for the 3×3 Wahba's problem.
// Replaces the prior QCP path (which held a 4-element quaternion in
// memory) with a direct R = H * (H^T H)^{-1/2} computation that stays
// in 3×3 matrix-land throughout.
//
// Why closed-form: the 3×3 symmetric eigendecomposition of (H^T H) has
// a published closed form via the cubic characteristic polynomial
// (Smith 1961 / Connelly 2008 trig substitution) — no Newton iteration,
// no Jacobi sweeps. Combined with the polar identity
// R = H * V * diag(1/sqrt(λ_i)) * V^T this gives a single-pass solve.
//
// Reflection fix: H from Wahba is a cross-covariance; if det(H) < 0
// the polar decomp produces an improper rotation. We flip the sign of
// the smallest-eigenvalue eigenvector before reassembly so the output
// has det(R) = +1. Equivalent to the SVD-era sign correction
// M(2,2) = sign(det(V·U^T)).
//
// The Lean spec at modules/cassie/lean/CassieAvbd/PolarDecomp.lean
// ports this algorithm verbatim and pins concrete fixtures via
// native_decide — see that file for the formal verification side.

#include "core/math/basis.h"
#include "core/math/vector3.h"
#include "core/variant/packed_array.h"

namespace cassie_polar {

// Closed-form 3×3 symmetric eigendecomposition. p_M is row-major
// 9-element symmetric matrix; on return:
//   r_lambda[0..2] are the eigenvalues (descending order)
//   r_V is the row-major orthonormal eigenvector matrix; column i is
//     the eigenvector for r_lambda[i]
//
// Smith 1961 / Connelly 2008 trig substitution. Closed-form, no
// iteration. Cost: ~80 flops + 2 trig calls.
void eigendecompose_3x3_symmetric(const double *p_M, double *r_lambda,
		double *r_V);

// Wahba solver via closed-form polar decomposition. No quaternion
// intermediate — operates entirely on 3×3 matrices.
Basis wahba_align(const PackedVector3Array &p_projection_tangents,
		const PackedVector3Array &p_rest_tangents);

} // namespace cassie_polar
