#include "cassie_qcp.h"

#include "../solver/cassie_eigen.h"

#include "core/math/math_funcs.h"

namespace cassie_qcp {

Basis wahba_align(const PackedVector3Array &p_projection_tangents,
		const PackedVector3Array &p_rest_tangents) {
	const int n = MIN(p_projection_tangents.size(), p_rest_tangents.size());
	if (n < 3) {
		return Basis(); // identity — caller falls through to parallel transport
	}

	// Cross-covariance H = Sum p_i q_i^T (3x3, generally non-symmetric).
	double Hxx = 0.0, Hxy = 0.0, Hxz = 0.0;
	double Hyx = 0.0, Hyy = 0.0, Hyz = 0.0;
	double Hzx = 0.0, Hzy = 0.0, Hzz = 0.0;
	for (int i = 0; i < n; ++i) {
		const Vector3 p = p_projection_tangents[i];
		const Vector3 q = p_rest_tangents[i];
		const double px = double(p.x), py = double(p.y), pz = double(p.z);
		const double qx = double(q.x), qy = double(q.y), qz = double(q.z);
		Hxx += px * qx; Hxy += px * qy; Hxz += px * qz;
		Hyx += py * qx; Hyy += py * qy; Hyz += py * qz;
		Hzx += pz * qx; Hzy += pz * qy; Hzz += pz * qz;
	}

	// Build the symmetric 4x4 K matrix (Theobald 2005). Rows / cols are
	// indexed (w, x, y, z) per QCP convention.
	double K[16];
	K[0 * 4 + 0] = Hxx + Hyy + Hzz;
	K[0 * 4 + 1] = Hyz - Hzy;
	K[0 * 4 + 2] = Hzx - Hxz;
	K[0 * 4 + 3] = Hxy - Hyx;
	K[1 * 4 + 0] = Hyz - Hzy;
	K[1 * 4 + 1] = Hxx - Hyy - Hzz;
	K[1 * 4 + 2] = Hxy + Hyx;
	K[1 * 4 + 3] = Hzx + Hxz;
	K[2 * 4 + 0] = Hzx - Hxz;
	K[2 * 4 + 1] = Hxy + Hyx;
	K[2 * 4 + 2] = -Hxx + Hyy - Hzz;
	K[2 * 4 + 3] = Hyz + Hzy;
	K[3 * 4 + 0] = Hxy - Hyx;
	K[3 * 4 + 1] = Hzx + Hxz;
	K[3 * 4 + 2] = Hyz + Hzy;
	K[3 * 4 + 3] = -Hxx - Hyy + Hzz;

	// Largest-eigenvalue eigenvector — proportional to the optimal
	// quaternion (w, x, y, z). cassie_eigen::largest_eigenvector_4x4
	// normalizes the sign so w >= 0 (canonical SO(3) representative).
	double q[4];
	cassie_eigen::largest_eigenvector_4x4(K, q);

	// Renormalize (Jacobi eigenvectors are unit-length to machine
	// precision but the sum-of-squares can drift if K is poorly scaled).
	const double inv_n = 1.0 / Math::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	const double qw = q[0] * inv_n;
	const double qx = q[1] * inv_n;
	const double qy = q[2] * inv_n;
	const double qz = q[3] * inv_n;

	// Closed-form expansion of the quaternion into a 3x3 rotation
	// matrix. Substituting directly here avoids holding a quaternion
	// variable in memory — addresses the SO(3) double-cover concern by
	// committing to a single representation (the Basis itself).
	//
	// R = [[1 - 2(y^2+z^2),  2(xy - wz),       2(xz + wy)],
	//      [2(xy + wz),      1 - 2(x^2+z^2),   2(yz - wx)],
	//      [2(xz - wy),      2(yz + wx),       1 - 2(x^2+y^2)]]
	const double xx = qx * qx;
	const double yy = qy * qy;
	const double zz = qz * qz;
	const double xy = qx * qy;
	const double xz = qx * qz;
	const double yz = qy * qz;
	const double wx = qw * qx;
	const double wy = qw * qy;
	const double wz = qw * qz;

	// Basis takes column vectors. R(row, col) entries:
	const double r00 = 1.0 - 2.0 * (yy + zz);
	const double r01 = 2.0 * (xy - wz);
	const double r02 = 2.0 * (xz + wy);
	const double r10 = 2.0 * (xy + wz);
	const double r11 = 1.0 - 2.0 * (xx + zz);
	const double r12 = 2.0 * (yz - wx);
	const double r20 = 2.0 * (xz - wy);
	const double r21 = 2.0 * (yz + wx);
	const double r22 = 1.0 - 2.0 * (xx + yy);

	return Basis(
			Vector3(real_t(r00), real_t(r10), real_t(r20)),
			Vector3(real_t(r01), real_t(r11), real_t(r21)),
			Vector3(real_t(r02), real_t(r12), real_t(r22)));
}

} // namespace cassie_qcp
