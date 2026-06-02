/**************************************************************************/
/*  cassie_geogram_ffi.cpp                                                 */
/**************************************************************************/
/* C-linkage entry points that resolve the @[extern] declarations in       */
/* `modules/cassie/lean/CassieGeogram/Delaunay.lean`.                      */
/*                                                                         */
/* Implementation strategy: re-use cassie_triangulator::triangulate (which */
/* already wraps geogram-BDEL with constrained boundary refinement) and    */
/* materialize the result into a heap-allocated DelaunayHandle holding the */
/* output vertices + triangles. Lean owns the handle lifetime via          */
/* delaunayFree.                                                           */
/**************************************************************************/

#include "../cassie_triangulator.h"

#include "core/variant/dictionary.h"

#include <lean/lean.h>

#include <cstring>
#include <vector>

namespace {

struct DelaunayResult {
	PackedVector3Array vertices;
	PackedInt32Array triangles;
};

inline DelaunayResult *as_result(size_t handle) {
	return reinterpret_cast<DelaunayResult *>(handle);
}

} // namespace

extern "C" {

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_from_boundary(
		size_t n_pts, lean_obj_arg positions, double target_edge_length,
		lean_obj_arg /*world*/) {
	PackedVector3Array boundary;
	boundary.resize(int(n_pts));
	const double *src = lean_float_array_cptr(positions);
	for (size_t i = 0; i < n_pts; ++i) {
		boundary.set(int(i),
				Vector3(static_cast<real_t>(src[3 * i + 0]),
						static_cast<real_t>(src[3 * i + 1]),
						static_cast<real_t>(src[3 * i + 2])));
	}
	const Dictionary r = CassieTriangulator::triangulate(boundary,
			static_cast<real_t>(target_edge_length));
	auto *res = new DelaunayResult();
	if (bool(r.get("success", false))) {
		res->vertices = r.get("vertices", PackedVector3Array());
		res->triangles = r.get("faces", PackedInt32Array());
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
	return lean_io_result_mk_ok(lean_box_usize(size_t(as_result(handle)->vertices.size())));
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_n_triangles(
		size_t handle, lean_obj_arg /*world*/) {
	return lean_io_result_mk_ok(lean_box_usize(size_t(as_result(handle)->triangles.size() / 3)));
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_get_positions(
		size_t handle, lean_obj_arg out, lean_obj_arg /*world*/) {
	const auto *res = as_result(handle);
	out = lean_ensure_exclusive_float_array(out);
	double *dst = lean_float_array_cptr(out);
	for (int i = 0; i < res->vertices.size(); ++i) {
		const Vector3 v = res->vertices[i];
		dst[3 * i + 0] = static_cast<double>(v.x);
		dst[3 * i + 1] = static_cast<double>(v.y);
		dst[3 * i + 2] = static_cast<double>(v.z);
	}
	return lean_io_result_mk_ok(out);
}

LEAN_EXPORT lean_obj_res cassie_geogram_delaunay_get_triangles(
		size_t handle, lean_obj_arg out, lean_obj_arg /*world*/) {
	const auto *res = as_result(handle);
	out = lean_ensure_exclusive_byte_array(out);
	auto *dst = reinterpret_cast<uint32_t *>(lean_byte_array_cptr(out));
	for (int i = 0; i < res->triangles.size(); ++i) {
		dst[i] = static_cast<uint32_t>(res->triangles[i]);
	}
	return lean_io_result_mk_ok(out);
}

} // extern "C"
