#include "cassie_polar.h"

#include "core/math/math_funcs.h"

#include <cmath>

namespace cassie_polar {

namespace {

// Row-major 3×3 accessor.
inline double get(const double *p_M, int p_i, int p_j) {
	return p_M[p_i * 3 + p_j];
}

inline void set(double *p_M, int p_i, int p_j, double p_v) {
	p_M[p_i * 3 + p_j] = p_v;
}

inline void mat3_mul(const double *p_A, const double *p_B, double *p_C) {
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			double s = 0.0;
			for (int k = 0; k < 3; ++k) {
				s += p_A[i * 3 + k] * p_B[k * 3 + j];
			}
			p_C[i * 3 + j] = s;
		}
	}
}

inline double mat3_det(const double *p_M) {
	return get(p_M, 0, 0) * (get(p_M, 1, 1) * get(p_M, 2, 2) - get(p_M, 1, 2) * get(p_M, 2, 1))
			- get(p_M, 0, 1) * (get(p_M, 1, 0) * get(p_M, 2, 2) - get(p_M, 1, 2) * get(p_M, 2, 0))
			+ get(p_M, 0, 2) * (get(p_M, 1, 0) * get(p_M, 2, 1) - get(p_M, 1, 1) * get(p_M, 2, 0));
}

// Eigenvector for a given eigenvalue λ of symmetric M, computed as
// the null vector of (M - λI). Uses the cross-product trick on two
// linearly independent rows. Returns a unit vector in p_out. Returns
// false if M - λI is rank-3 (numerically; means λ wasn't actually an
// eigenvalue) — caller picks an axis-aligned fallback.
bool eigenvector_for(const double *p_M, double p_lambda, double *p_out) {
	double A[9];
	for (int i = 0; i < 9; ++i) {
		A[i] = p_M[i];
	}
	A[0] -= p_lambda;
	A[4] -= p_lambda;
	A[8] -= p_lambda;
	// Try all three row-pair cross products and pick the largest result.
	double best[3] = { 0.0, 0.0, 0.0 };
	double best_norm2 = 0.0;
	for (int a = 0; a < 3; ++a) {
		for (int b = a + 1; b < 3; ++b) {
			const double r1[3] = { A[a * 3 + 0], A[a * 3 + 1], A[a * 3 + 2] };
			const double r2[3] = { A[b * 3 + 0], A[b * 3 + 1], A[b * 3 + 2] };
			const double c[3] = {
				r1[1] * r2[2] - r1[2] * r2[1],
				r1[2] * r2[0] - r1[0] * r2[2],
				r1[0] * r2[1] - r1[1] * r2[0]
			};
			const double n2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
			if (n2 > best_norm2) {
				best_norm2 = n2;
				best[0] = c[0];
				best[1] = c[1];
				best[2] = c[2];
			}
		}
	}
	if (best_norm2 <= 1e-30) {
		// Degenerate; fall back to canonical axis.
		p_out[0] = 1.0;
		p_out[1] = 0.0;
		p_out[2] = 0.0;
		return false;
	}
	const double inv = 1.0 / std::sqrt(best_norm2);
	p_out[0] = best[0] * inv;
	p_out[1] = best[1] * inv;
	p_out[2] = best[2] * inv;
	return true;
}

} // namespace

void eigendecompose_3x3_symmetric(const double *p_M, double *r_lambda,
		double *r_V) {
	// Smith 1961 / Connelly 2008 closed-form eigenvalues of a 3×3
	// symmetric matrix via the cubic characteristic polynomial. p_M is
	// row-major symmetric.
	const double a = get(p_M, 0, 0);
	const double b = get(p_M, 1, 1);
	const double c = get(p_M, 2, 2);
	const double d = get(p_M, 0, 1);
	const double e = get(p_M, 1, 2);
	const double f = get(p_M, 0, 2);

	const double p1 = d * d + f * f + e * e;
	if (p1 < 1e-30) {
		// Diagonal — eigenvalues are diagonal entries; sort descending.
		double tmp_lam[3] = { a, b, c };
		int idx[3] = { 0, 1, 2 };
		for (int i = 0; i < 2; ++i) {
			for (int j = i + 1; j < 3; ++j) {
				if (tmp_lam[idx[j]] > tmp_lam[idx[i]]) {
					const int t = idx[i];
					idx[i] = idx[j];
					idx[j] = t;
				}
			}
		}
		for (int i = 0; i < 3; ++i) {
			r_lambda[i] = tmp_lam[idx[i]];
			for (int j = 0; j < 3; ++j) {
				set(r_V, j, i, j == idx[i] ? 1.0 : 0.0);
			}
		}
		return;
	}

	const double q = (a + b + c) / 3.0;
	const double p2 = (a - q) * (a - q) + (b - q) * (b - q) + (c - q) * (c - q)
			+ 2.0 * p1;
	const double p = std::sqrt(p2 / 6.0);
	// B = (1/p) (M - q I)
	double B[9];
	for (int i = 0; i < 9; ++i) {
		B[i] = p_M[i];
	}
	B[0] -= q; B[4] -= q; B[8] -= q;
	for (int i = 0; i < 9; ++i) {
		B[i] /= p;
	}
	double r = 0.5 * mat3_det(B);
	// Clamp r to [-1, 1] to guard against floating-point drift.
	if (r < -1.0) r = -1.0;
	if (r > 1.0) r = 1.0;
	const double phi = std::acos(r) / 3.0;
	const double two_pi_over_3 = 2.0943951023931953; // 2π/3 high-precision constant
	// Descending order: eig1 is the largest.
	const double eig1 = q + 2.0 * p * std::cos(phi);
	const double eig3 = q + 2.0 * p * std::cos(phi + two_pi_over_3);
	const double eig2 = 3.0 * q - eig1 - eig3;
	r_lambda[0] = eig1;
	r_lambda[1] = eig2;
	r_lambda[2] = eig3;

	// Recover eigenvectors via null-space cross products.
	double v0[3], v1[3], v2[3];
	eigenvector_for(p_M, r_lambda[0], v0);
	eigenvector_for(p_M, r_lambda[2], v2);
	// v1 = v0 × v2 (orthonormal complement; cheaper than computing from M).
	v1[0] = v0[1] * v2[2] - v0[2] * v2[1];
	v1[1] = v0[2] * v2[0] - v0[0] * v2[2];
	v1[2] = v0[0] * v2[1] - v0[1] * v2[0];
	const double v1_n2 = v1[0] * v1[0] + v1[1] * v1[1] + v1[2] * v1[2];
	if (v1_n2 > 1e-30) {
		const double inv = 1.0 / std::sqrt(v1_n2);
		v1[0] *= inv;
		v1[1] *= inv;
		v1[2] *= inv;
	} else {
		// v0 and v2 colinear (degenerate; usually means a repeated
		// eigenvalue). Compute v1 from M - eig2 I directly.
		eigenvector_for(p_M, r_lambda[1], v1);
	}
	// Pack V column-major into row-major storage: V[i][j] = v_j[i].
	for (int i = 0; i < 3; ++i) {
		set(r_V, i, 0, v0[i]);
		set(r_V, i, 1, v1[i]);
		set(r_V, i, 2, v2[i]);
	}
}

Basis wahba_align(const PackedVector3Array &p_projection_tangents,
		const PackedVector3Array &p_rest_tangents) {
	const int n = MIN(p_projection_tangents.size(), p_rest_tangents.size());
	if (n < 3) {
		return Basis();
	}

	// Cross-covariance H = sum p_i q_i^T (3×3, generally non-symmetric).
	double H[9] = { 0 };
	for (int i = 0; i < n; ++i) {
		const Vector3 p = p_projection_tangents[i];
		const Vector3 q = p_rest_tangents[i];
		const double px = double(p.x), py = double(p.y), pz = double(p.z);
		const double qx = double(q.x), qy = double(q.y), qz = double(q.z);
		H[0] += px * qx; H[1] += px * qy; H[2] += px * qz;
		H[3] += py * qx; H[4] += py * qy; H[5] += py * qz;
		H[6] += pz * qx; H[7] += pz * qy; H[8] += pz * qz;
	}

	// M = H^T H (symmetric PSD).
	double M[9];
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			double s = 0.0;
			for (int k = 0; k < 3; ++k) {
				s += H[k * 3 + i] * H[k * 3 + j];
			}
			M[i * 3 + j] = s;
		}
	}

	// Closed-form eigendecomposition of M.
	double lambda[3];
	double V[9];
	eigendecompose_3x3_symmetric(M, lambda, V);

	// M^{-1/2} = V diag(1/sqrt(λ_i)) V^T. Clamp eigenvalues away from
	// zero — when H is singular (rank-deficient inputs) one eigenvalue
	// degenerates. The clamp keeps the polar identity well-defined.
	double inv_sqrt[3];
	const double kFloor = 1e-12;
	for (int i = 0; i < 3; ++i) {
		const double l = lambda[i] > kFloor ? lambda[i] : kFloor;
		inv_sqrt[i] = 1.0 / std::sqrt(l);
	}
	double VinvSqrt[9];
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			VinvSqrt[i * 3 + j] = get(V, i, j) * inv_sqrt[j];
		}
	}
	// M^{-1/2} = VinvSqrt * V^T.
	double Minvhalf[9];
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			double s = 0.0;
			for (int k = 0; k < 3; ++k) {
				s += VinvSqrt[i * 3 + k] * get(V, j, k);
			}
			Minvhalf[i * 3 + j] = s;
		}
	}

	// R = H * M^{-1/2}.
	double R[9];
	mat3_mul(H, Minvhalf, R);

	// Reflection fix: if H is sign-flipped (det(H) < 0 or equivalently
	// det(R) < 0 after the polar step), flip the third eigenvector of
	// V (smallest eigenvalue) and recompute. This mirrors the SVD-era
	// M(2,2) = sign(det(V*U^T)) correction.
	if (mat3_det(R) < 0.0) {
		// Flip the column of V corresponding to the smallest eigenvalue.
		set(V, 0, 2, -get(V, 0, 2));
		set(V, 1, 2, -get(V, 1, 2));
		set(V, 2, 2, -get(V, 2, 2));
		// Recompute VinvSqrt and M^{-1/2}.
		for (int i = 0; i < 3; ++i) {
			for (int j = 0; j < 3; ++j) {
				VinvSqrt[i * 3 + j] = get(V, i, j) * inv_sqrt[j];
			}
		}
		for (int i = 0; i < 3; ++i) {
			for (int j = 0; j < 3; ++j) {
				double s = 0.0;
				for (int k = 0; k < 3; ++k) {
					s += VinvSqrt[i * 3 + k] * get(V, j, k);
				}
				Minvhalf[i * 3 + j] = s;
			}
		}
		mat3_mul(H, Minvhalf, R);
	}

	return Basis(
			Vector3(real_t(R[0]), real_t(R[3]), real_t(R[6])),
			Vector3(real_t(R[1]), real_t(R[4]), real_t(R[7])),
			Vector3(real_t(R[2]), real_t(R[5]), real_t(R[8])));
}

} // namespace cassie_polar
