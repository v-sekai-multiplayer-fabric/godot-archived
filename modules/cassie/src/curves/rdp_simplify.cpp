#include "rdp_simplify.h"

PackedVector3Array cassie_rdp_remove_duplicates(const PackedVector3Array &p_pts) {
	const int n = p_pts.size();
	if (n < 2) {
		return p_pts;
	}

	int dup_count = 0;
	Vector3 prev = p_pts[0];
	for (int i = 1; i < n; ++i) {
		const Vector3 cur = p_pts[i];
		if (prev == cur) {
			++dup_count;
		} else {
			prev = cur;
		}
	}
	if (dup_count == 0) {
		return p_pts;
	}

	PackedVector3Array dst;
	dst.resize(n - dup_count);
	Vector3 *w = dst.ptrw();
	w[0] = p_pts[0];
	int j = 1;
	prev = p_pts[0];
	for (int i = 1; i < n; ++i) {
		const Vector3 cur = p_pts[i];
		if (prev != cur) {
			w[j++] = cur;
			prev = cur;
		}
	}
	return dst;
}

// Shortest distance from point p to the infinite line through a and b.
// |(p-a) x (p-b)| / |b-a|. Returns 0 if a == b (degenerate).
static float perpendicular_distance(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_p) {
	const Vector3 ab = p_b - p_a;
	const real_t ab_len2 = ab.length_squared();
	if (ab_len2 <= 0.0) {
		return float((p_p - p_a).length());
	}
	const Vector3 cross = (p_p - p_a).cross(p_p - p_b);
	return float(Math::sqrt(cross.length_squared() / ab_len2));
}

static void rdp_recursive(const PackedVector3Array &p_pts, float p_error,
		int p_first, int p_last, PackedInt32Array &r_keep) {
	const int span = p_last - p_first + 1;
	if (span < 3) {
		return;
	}

	const Vector3 a = p_pts[p_first];
	const Vector3 b = p_pts[p_last];

	float max_dist = p_error;
	int split = 0;
	for (int i = p_first + 1; i < p_last; ++i) {
		const float d = perpendicular_distance(a, b, p_pts[i]);
		if (d > max_dist) {
			max_dist = d;
			split = i;
		}
	}

	if (split != 0) {
		r_keep.push_back(split);
		rdp_recursive(p_pts, p_error, p_first, split, r_keep);
		rdp_recursive(p_pts, p_error, split, p_last, r_keep);
	}
}

PackedInt32Array cassie_rdp_reduce(const PackedVector3Array &p_pts, float p_error) {
	PackedInt32Array keep;
	const int n = p_pts.size();
	if (n == 0) {
		return keep;
	}
	if (n == 1) {
		keep.push_back(0);
		return keep;
	}
	if (n < 3) {
		keep.push_back(0);
		keep.push_back(1);
		return keep;
	}

	keep.push_back(0);
	keep.push_back(n - 1);
	rdp_recursive(p_pts, p_error, 0, n - 1, keep);
	keep.sort();
	return keep;
}
