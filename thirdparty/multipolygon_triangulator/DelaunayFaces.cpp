#include "DelaunayFaces.h"

// Primary: Godot Delaunay3D with TETRAHEDRALIZE_FLAG_NO_SNAP and
// TETRAHEDRALIZE_FLAG_NO_FILTER. NO_SNAP preserves MingCurve's sub-grid
// y-perturbations; NO_FILTER keeps the near-flat tets they generate as
// candidate triangles for DMWT.
//
// Fallback to 2D (Delaunay2D on dominant-axis projection) only when Delaunay3D
// returns empty — this occurs for exactly-flat inputs before MingCurve has
// added perturbations (e.g. passTetGen's first call on the original boundary).
//
// The flat-axis projection avoids the degenerate XY projection for XZ-plane
// inputs (y=0): we find the axis with the smallest coordinate span and project
// onto the other two. For CASSIE's XZ-plane sketches, this gives (x,z).

#include "delaunay_geogram.h"   // cassie::delaunay_triangulate_2d_raw
#include "core/math/delaunay_3d.h"
#include "core/math/vector3.h"
#include "core/templates/vector.h"

#include <algorithm>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace {

struct TriangleKeyHash {
	std::size_t operator()(uint64_t k) const noexcept {
		k ^= k >> 33;
		k *= 0xff51afd7ed558ccdULL;
		k ^= k >> 33;
		k *= 0xc4ceb9fe1a85ec53ULL;
		k ^= k >> 33;
		return static_cast<std::size_t>(k);
	}
};

uint64_t make_key(int a, int b, int c) {
	return (uint64_t(uint32_t(a)) << 42) | (uint64_t(uint32_t(b)) << 21) |
			uint64_t(uint32_t(c));
}

}  // namespace

namespace cassie {

DelaunayFaces::DelaunayFaces() = default;
DelaunayFaces::~DelaunayFaces() { clear(); }

void DelaunayFaces::clear() {
	delete[] trifacelist;
	trifacelist      = nullptr;
	numberoftrifaces = 0;
}

bool DelaunayFaces::compute(const double *points, int npoints) {
	clear();
	if (points == nullptr || npoints < 4) {
		return false;
	}

	// Build Vector<Vector3> from the input doubles.
	// In precision=double builds Vector3 stores doubles, so the full
	// precision is preserved end-to-end. CASSIE is only tested in
	// precision=double; single-precision builds may lose sub-real_t features.
	Vector<Vector3> pts;
	pts.resize(npoints);
	for (int i = 0; i < npoints; ++i) {
		pts.write[i] = Vector3(points[i * 3], points[i * 3 + 1], points[i * 3 + 2]);
	}

	Vector<Delaunay3D::OutputSimplex> tets = Delaunay3D::tetrahedralize(pts,
			Delaunay3D::TETRAHEDRALIZE_FLAG_NO_SNAP | Delaunay3D::TETRAHEDRALIZE_FLAG_NO_FILTER);

	if (!tets.is_empty()) {
		// Extract unique triangular faces from the tetrahedra.
		static const int kFacetVerts[4][3] = {
			{ 1, 2, 3 }, { 0, 2, 3 }, { 0, 1, 3 }, { 0, 1, 2 },
		};
		std::unordered_set<uint64_t, TriangleKeyHash> seen;
		seen.reserve(static_cast<std::size_t>(tets.size()) * 4u);
		std::vector<int> tris;
		tris.reserve(static_cast<std::size_t>(tets.size()) * 12u);
		for (int c = 0; c < tets.size(); ++c) {
			int v[4] = {
				static_cast<int>(tets[c].points[0]),
				static_cast<int>(tets[c].points[1]),
				static_cast<int>(tets[c].points[2]),
				static_cast<int>(tets[c].points[3]),
			};
			for (int f = 0; f < 4; ++f) {
				int a = v[kFacetVerts[f][0]];
				int b = v[kFacetVerts[f][1]];
				int d = v[kFacetVerts[f][2]];
				if (a > b) { std::swap(a, b); }
				if (b > d) { std::swap(b, d); }
				if (a > b) { std::swap(a, b); }
				if (seen.insert(make_key(a, b, d)).second) {
					tris.push_back(a);
					tris.push_back(b);
					tris.push_back(d);
				}
			}
		}
		if (!tris.empty()) {
			numberoftrifaces = static_cast<int>(tris.size() / 3);
			trifacelist      = new int[tris.size()];
			std::copy(tris.begin(), tris.end(), trifacelist);
			return true;
		}
	}

	// Delaunay3D returned empty or produced no faces: exactly-flat input.
	// Fall back to Delaunay2D on the dominant-axis projection.
	double lo[3] = { points[0], points[1], points[2] };
	double hi[3] = { points[0], points[1], points[2] };
	for (int i = 1; i < npoints; ++i) {
		for (int a = 0; a < 3; ++a) {
			if (points[i * 3 + a] < lo[a]) lo[a] = points[i * 3 + a];
			if (points[i * 3 + a] > hi[a]) hi[a] = points[i * 3 + a];
		}
	}
	const double span[3] = { hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] };
	int flat = 0;
	if (span[1] < span[flat]) flat = 1;
	if (span[2] < span[flat]) flat = 2;
	const int ax0 = (flat + 1) % 3;
	const int ax1 = (flat + 2) % 3;

	std::vector<double> xy;
	xy.reserve(static_cast<std::size_t>(npoints) * 2u);
	for (int i = 0; i < npoints; ++i) {
		xy.push_back(points[i * 3 + ax0]);
		xy.push_back(points[i * 3 + ax1]);
	}
	int *face_idx = nullptr;
	int face_count = 0;
	if (!cassie::delaunay_triangulate_2d_raw(xy.data(), npoints, &face_idx, &face_count) ||
			face_count == 0) {
		return false;
	}
	numberoftrifaces = face_count;
	trifacelist      = face_idx;
	return true;
}

}  // namespace cassie
