#include "cassie_triangulator.h"

#include "refine.h"

#include "DMWT.h"
#include "MingCurve.h"
#include "Point3.h"

#include "polygon_triangulation.h"

#include "core/object/class_db.h"
#include "core/error/error_macros.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "core/string/print_string.h"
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
	// Per-stage timing — only emitted when run with --verbose. Lets the
	// pipeline bench (ENG-81) break down where the per-cycle 16 ms goes.
	const bool verbose = OS::get_singleton()->has_environment("CASSIE_TRIANGULATOR_PROFILE");
	const Time *time = verbose ? Time::get_singleton() : nullptr;
	uint64_t t_mc = 0, t_dmwt_prep = 0, t_dmwt_start = 0, t_pack = 0, t_refine = 0;
	// edgeProtect sub-stages (ENG-82 hot-block localization).
	uint64_t t_ep_perturb = 0, t_ep_isprot1 = 0, t_ep_corner = 0,
			 t_ep_midpts = 0, t_ep_finalize = 0;
	int ep_perturb_iters = 0;

	const uint64_t t_mc0 = verbose ? time->get_ticks_usec() : 0;
	const int point_limit = 1000000;
	mwt::MingCurve curve(flat_boundary.data(), nB, point_limit, false);
	if (verbose) {
		// Mirror MingCurve::edgeProtect(true) body with per-stage timing.
		// Behaviour-preserving: identical call sequence via *Probe()
		// forwarders exposed in MingCurve.h.
		const uint64_t t_ep_perturb0 = time->get_ticks_usec();
		while (!curve.passTetGenProbe()) {
			curve.isDeGen = true;
			curve.perturbPtsProbe(0.0001); // plainPTB default in MingCurve.cpp
			ep_perturb_iters++;
			if (ep_perturb_iters > 500) {
				curve.badInput = true;
				break;
			}
		}
		t_ep_perturb = time->get_ticks_usec() - t_ep_perturb0;

		const uint64_t t_ep_isprot10 = time->get_ticks_usec();
		const bool already_protected = curve.isProtectedProbe();
		t_ep_isprot1 = time->get_ticks_usec() - t_ep_isprot10;

		if (!already_protected && !curve.badInput) {
			const uint64_t t_ep_corner0 = time->get_ticks_usec();
			curve.protectCornerProbe();
			t_ep_corner = time->get_ticks_usec() - t_ep_corner0;

			const uint64_t t_ep_midpts0 = time->get_ticks_usec();
			curve.insertMidPointsProbe();
			t_ep_midpts = time->get_ticks_usec() - t_ep_midpts0;
		}

		if (curve.badInput) {
			return make_failure();
		}
		const uint64_t t_ep_finalize0 = time->get_ticks_usec();
		curve.getCurveAfterEPProbe();
		t_ep_finalize = time->get_ticks_usec() - t_ep_finalize0;
		t_mc = time->get_ticks_usec() - t_mc0;
	} else {
		if (!curve.edgeProtect(true)) {
			return make_failure();
		}
	}

	const int ptn = curve.getNumOfPoints();
	double *pts = curve.getPoints();
	double *deGenPts = curve.getDeGenPoints();

	const uint64_t t_pp0 = verbose ? time->get_ticks_usec() : 0;
	mwt::DMWT dmwt(ptn, pts, deGenPts, curve.isDeGen);
	dmwt.setWeights(0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
	dmwt.setDot(false);
	dmwt.preprocess();
	if (verbose) {
		t_dmwt_prep = time->get_ticks_usec() - t_pp0;
	}

	const uint64_t t_st0 = verbose ? time->get_ticks_usec() : 0;
	if (!dmwt.start()) {
		return make_failure();
	}
	if (verbose) {
		t_dmwt_start = time->get_ticks_usec() - t_st0;
	}

	const uint64_t t_pk0 = verbose ? time->get_ticks_usec() : 0;
	std::vector<double> verts;
	std::vector<int> faces;
	dmwt.getResultVectors(verts, faces);

	PackedVector3Array packed_verts;
	PackedInt32Array packed_idx;
	dmwt_to_packed(verts, faces, packed_verts, packed_idx);
	if (verbose) {
		t_pack = time->get_ticks_usec() - t_pk0;
	}

	// Keep a copy of the DMWT surface as the reference so refined vertices
	// are projected back onto it after each smooth pass (prevents drift).
	const PackedVector3Array ref_verts = packed_verts;
	const PackedInt32Array ref_idx = packed_idx;
	const uint64_t t_rf0 = verbose ? time->get_ticks_usec() : 0;
	refine_patch(packed_verts, packed_idx, p_target_edge_length, ref_verts, ref_idx);
	if (verbose) {
		t_refine = time->get_ticks_usec() - t_rf0;
	}

	if (verbose) {
		print_line(vformat(
				"[CassieTriangulator] nB=%d  mingcurve=%d us  dmwt_prep=%d us  "
				"dmwt_start=%d us  pack=%d us  refine=%d us  total=%d us",
				nB, int(t_mc), int(t_dmwt_prep), int(t_dmwt_start),
				int(t_pack), int(t_refine),
				int(t_mc + t_dmwt_prep + t_dmwt_start + t_pack + t_refine)));
		print_line(vformat(
				"[CassieTriangulator]   edgeProtect: perturb=%d us (iters=%d)  "
				"isprotected=%d us  protectCorner=%d us  insertMidPoints=%d us  "
				"finalize=%d us",
				int(t_ep_perturb), ep_perturb_iters, int(t_ep_isprot1),
				int(t_ep_corner), int(t_ep_midpts), int(t_ep_finalize)));
	}

	return arrays_to_dict(packed_verts, packed_idx);
}
