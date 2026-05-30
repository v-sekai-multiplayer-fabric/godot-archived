#include "cassie_triangulator.h"

#include "refine.h"

#include "DMWT.h"
#include "MingCurve.h"
#include "Point3.h"

#include "polygon_triangulation.h"

#include "core/object/class_db.h"
#include "core/error/error_macros.h"
#include "core/templates/vector.h"
#include "core/variant/variant.h"

#include <cmath>
#include <mutex>
#include <vector>

void CassieTriangulator::_bind_methods() {
	ClassDB::bind_static_method("CassieTriangulator",
			D_METHOD("triangulate", "boundary", "target_edge_length"),
			&CassieTriangulator::triangulate);
}

namespace {

Dictionary make_failure() {
	Dictionary out;
	out["success"] = false;
	out["vertices"] = PackedVector3Array();
	out["faces"] = PackedInt32Array();
	return out;
}

Dictionary arrays_to_dict(PackedVector3Array &p_verts, PackedInt32Array &p_idx) {
	Dictionary out;
	out["success"] = true;
	out["vertices"] = p_verts;
	out["faces"] = p_idx;
	return out;
}

// Build Godot packed arrays from flat double/int vectors from DMWT.
void dmwt_to_packed(const std::vector<double> &verts, const std::vector<int> &faces,
		PackedVector3Array &out_verts, PackedInt32Array &out_idx) {
	const int nv = int(verts.size()) / 3;
	out_verts.resize(nv);
	for (int i = 0; i < nv; ++i) {
		out_verts.set(i, Vector3(
				float(verts[3 * i]),
				float(verts[3 * i + 1]),
				float(verts[3 * i + 2])));
	}
	out_idx.resize(int(faces.size()));
	for (int i = 0; i < int(faces.size()); ++i) {
		out_idx.set(i, faces[i]);
	}
}

} // namespace

Dictionary CassieTriangulator::triangulate(const PackedVector3Array &p_boundary, float p_target_edge_length) {
	// Geogram's RNG is process-global; serialize calls.
	static std::mutex triangulate_mu;
	std::lock_guard<std::mutex> lock(triangulate_mu);

	// Reset MingCurve's perturbation RNG for deterministic results.
	mwt::reset_perturb_rng(0u);

	const int nB = p_boundary.size();
	if (nB < 3) {
		return make_failure();
	}
	if (!(p_target_edge_length > 0.0f)) {
		return make_failure();
	}

	// Flatten boundary to stride-3 double array.
	std::vector<double> flat_boundary;
	flat_boundary.reserve(static_cast<size_t>(nB) * 3);
	for (int i = 0; i < nB; ++i) {
		const Vector3 p = p_boundary[i];
		flat_boundary.push_back(double(p.x));
		flat_boundary.push_back(double(p.y));
		flat_boundary.push_back(double(p.z));
	}

	// nB == 3 fast path: single triangle, skip DMWT.
	if (nB == 3) {
		const double ax = flat_boundary[0], ay = flat_boundary[1], az = flat_boundary[2];
		const double bx = flat_boundary[3], by = flat_boundary[4], bz = flat_boundary[5];
		const double cx = flat_boundary[6], cy = flat_boundary[7], cz = flat_boundary[8];
		const double e1x = bx - ax, e1y = by - ay, e1z = bz - az;
		const double e2x = cx - ax, e2y = cy - ay, e2z = cz - az;
		const double nx = e1y * e2z - e1z * e2y;
		const double ny = e1z * e2x - e1x * e2z;
		const double nz = e1x * e2y - e1y * e2x;
		if (0.5 * std::sqrt(nx * nx + ny * ny + nz * nz) < 1e-9) {
			return make_failure();
		}
		PackedVector3Array verts = { Vector3(float(ax), float(ay), float(az)),
			Vector3(float(bx), float(by), float(bz)),
			Vector3(float(cx), float(cy), float(cz)) };
		PackedInt32Array idx = { 0, 1, 2 };
		// Pass the triangle itself as the reference surface.
		refine_patch(verts, idx, p_target_edge_length, verts, idx);
		return arrays_to_dict(verts, idx);
	}

	// nB >= 4: MingCurve edge-protection → DMWT → refine.
	const int point_limit = 1000000;
	mwt::MingCurve curve(flat_boundary.data(), nB, point_limit, false);
	if (!curve.edgeProtect(true)) {
		return make_failure();
	}

	const int ptn = curve.getNumOfPoints();
	double *pts = curve.getPoints();
	double *deGenPts = curve.getDeGenPoints();

	mwt::DMWT dmwt(ptn, pts, deGenPts, curve.isDeGen);
	dmwt.setWeights(0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
	dmwt.setDot(false);
	dmwt.preprocess();
	if (!dmwt.start()) {
		return make_failure();
	}

	std::vector<double> verts;
	std::vector<int> faces;
	dmwt.getResultVectors(verts, faces);

	PackedVector3Array packed_verts;
	PackedInt32Array packed_idx;
	dmwt_to_packed(verts, faces, packed_verts, packed_idx);

	// Keep a copy of the DMWT surface as the reference so refined vertices
	// are projected back onto it after each smooth pass (prevents drift).
	const PackedVector3Array ref_verts = packed_verts;
	const PackedInt32Array ref_idx = packed_idx;
	refine_patch(packed_verts, packed_idx, p_target_edge_length, ref_verts, ref_idx);

	return arrays_to_dict(packed_verts, packed_idx);
}
