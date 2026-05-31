#pragma once

// Track 5 Phase D — Wahba's problem solver via the Quaternion
// Characteristic Polynomial method (Theobald 2005, Liu et al. 2010).
//
// Replaces Eigen::JacobiSVD<Matrix3d> in cassie_curvenet::wahba_align.
// The user requested that the output be a 3x3 Basis directly — no
// quaternion variable held in memory — so the eigenvector components
// of the QCP K matrix are substituted symbolically into the
// rotation-matrix entries.
//
// Mathematical correspondence with the original SVD path:
//   * Both minimize Sum |R p_i - q_i|^2.
//   * Both produce a proper rotation (det = +1) via a sign-correction
//     step — SVD's was M(2,2) = sign(det(VU^T)); QCP's is q_w >= 0
//     applied inside cassie_eigen::largest_eigenvector_4x4.

#include "core/math/basis.h"
#include "core/math/vector3.h"
#include "core/variant/packed_array.h"

namespace cassie_qcp {

// Computes the optimal rotation R minimizing Sum_i |R p_i - q_i|^2 via
// the QCP method. p_projection_tangents and p_rest_tangents are the
// matched tangent pairs; minimum 3 entries for a well-determined
// solution. Returns Basis() (identity) when fewer are provided so the
// caller falls through to its parallel-transport branch.
Basis wahba_align(const PackedVector3Array &p_projection_tangents,
		const PackedVector3Array &p_rest_tangents);

} // namespace cassie_qcp
