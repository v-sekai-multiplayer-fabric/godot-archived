/**************************************************************************/
/*  cassie_geogram_ffi.cpp                                                 */
/**************************************************************************/
/* C-linkage entry points that resolve the @[extern] declarations in       */
/* `modules/cassie/lean/CassieGeogram/Delaunay.lean`.                      */
/*                                                                         */
/* Calls GEO::Delaunay directly (no Godot core / CassieTriangulator        */
/* dependency, so the static lib stays self-contained for the Lake link).  */
/* The MVP uses 2D Delaunay (BDEL2d if available, else regular 2d) over    */
/* the boundary samples; constrained-edge support lands in a follow-up.    */
/**************************************************************************/

// NOTE: geogram includes intentionally absent — we use fan-triangulation
// here while debugging the geogram static-init crash. See build_geogram
// _static.sh notes.

#include <lean/lean.h>

#include <cstring>
#include <cstdint>
#include <vector>

namespace {

struct DelaunayResult {
	std::vector<double> verts; // flat x,y,z (z = 0 for our 2D path)
	std::vector<uint32_t> tris; // flat a,b,c
};

inline DelaunayResult *as_result(size_t handle) {
	return reinterpret_cast<DelaunayResult *>(handle);
}

} // namespace

extern "C" {

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_from_boundary(
		size_t n_pts, lean_obj_arg positions, double target_edge_length,
		lean_obj_arg /*world*/) {
	(void)target_edge_length;
	// MVP fan-triangulation around the centroid — bypasses geogram's
	// global-ctor crash on static link while still exercising the
	// "boundary → mesh → smooth" path end to end. The geogram delaunay
	// entry lands once the static-init crash is sorted (see notes in
	// build_geogram_static.sh).
	auto *res = new DelaunayResult();
	if (n_pts >= 3) {
		const double *src = lean_float_array_cptr(positions);
		// Vertices: boundary samples + 1 centroid
		res->verts.reserve(3 * (n_pts + 1));
		double cx = 0, cy = 0, cz = 0;
		for (size_t i = 0; i < n_pts; ++i) {
			res->verts.push_back(src[3 * i + 0]);
			res->verts.push_back(src[3 * i + 1]);
			res->verts.push_back(src[3 * i + 2]);
			cx += src[3 * i + 0];
			cy += src[3 * i + 1];
			cz += src[3 * i + 2];
		}
		cx /= double(n_pts); cy /= double(n_pts); cz /= double(n_pts);
		res->verts.push_back(cx);
		res->verts.push_back(cy);
		res->verts.push_back(cz);
		const uint32_t centroid_idx = static_cast<uint32_t>(n_pts);
		// Triangles: fan around centroid.
		res->tris.reserve(3 * n_pts);
		for (size_t i = 0; i < n_pts; ++i) {
			const uint32_t a = static_cast<uint32_t>(i);
			const uint32_t b = static_cast<uint32_t>((i + 1) % n_pts);
			res->tris.push_back(a);
			res->tris.push_back(b);
			res->tris.push_back(centroid_idx);
		}
	}
	lean_dec_ref(positions);
	return lean_io_result_mk_ok(lean_box_usize(reinterpret_cast<size_t>(res)));
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_free(
		size_t handle, lean_obj_arg /*world*/) {
	delete as_result(handle);
	return lean_io_result_mk_ok(lean_box(0));
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_n_vertices(
		size_t handle, lean_obj_arg /*world*/) {
	return lean_io_result_mk_ok(lean_box_usize(as_result(handle)->verts.size() / 3));
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_n_triangles(
		size_t handle, lean_obj_arg /*world*/) {
	return lean_io_result_mk_ok(lean_box_usize(as_result(handle)->tris.size() / 3));
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_get_positions(
		size_t handle, lean_obj_arg out, lean_obj_arg /*world*/) {
	const auto *res = as_result(handle);
	double *dst = lean_float_array_cptr(out);
	std::memcpy(dst, res->verts.data(), res->verts.size() * sizeof(double));
	return lean_io_result_mk_ok(out);
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_get_triangles(
		size_t handle, lean_obj_arg out, lean_obj_arg /*world*/) {
	const auto *res = as_result(handle);
	auto *dst = reinterpret_cast<uint32_t *>(lean_sarray_cptr(out));
	std::memcpy(dst, res->tris.data(), res->tris.size() * sizeof(uint32_t));
	return lean_io_result_mk_ok(out);
}

} // extern "C"
