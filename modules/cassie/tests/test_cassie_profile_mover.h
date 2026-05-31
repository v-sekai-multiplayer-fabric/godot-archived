/**************************************************************************/
/*  test_cassie_profile_mover.h                                            */
/**************************************************************************/
/* Tests for CassieProfileMover (ENG-46 phase 1.4a — IDW fallback).        */

#pragma once

#include "../src/sketch/cassie_curvenet.h"
#include "../src/sketch/cassie_curvenet_extractor.h"
#include "../src/sketch/cassie_curvenet_knot.h"
#include "../src/sketch/cassie_profile_mover.h"
#include "../src/sketch/cassie_surface_patch.h"

#include "core/math/vector3.h"
#include "scene/resources/mesh.h"
#include "tests/test_macros.h"

namespace TestCassieProfileMover {

static Ref<ArrayMesh> _build_mesh(const Vector<Vector3> &p_verts,
		const Vector<int> &p_indices) {
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	PackedVector3Array pv;
	pv.resize(p_verts.size());
	for (int i = 0; i < p_verts.size(); ++i) {
		pv.write[i] = p_verts[i];
	}
	arrays[Mesh::ARRAY_VERTEX] = pv;
	PackedInt32Array pi;
	pi.resize(p_indices.size());
	for (int i = 0; i < p_indices.size(); ++i) {
		pi.write[i] = p_indices[i];
	}
	arrays[Mesh::ARRAY_INDEX] = pi;
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

static Ref<ArrayMesh> _make_cube_mesh() {
	Vector<Vector3> v;
	v.push_back(Vector3(0, 0, 0));
	v.push_back(Vector3(1, 0, 0));
	v.push_back(Vector3(0, 1, 0));
	v.push_back(Vector3(1, 1, 0));
	v.push_back(Vector3(0, 0, 1));
	v.push_back(Vector3(1, 0, 1));
	v.push_back(Vector3(0, 1, 1));
	v.push_back(Vector3(1, 1, 1));
	const int faces[12][3] = {
		{ 0, 2, 1 }, { 1, 2, 3 },
		{ 4, 5, 6 }, { 5, 7, 6 },
		{ 0, 1, 4 }, { 1, 5, 4 },
		{ 2, 6, 3 }, { 3, 6, 7 },
		{ 0, 4, 2 }, { 2, 4, 6 },
		{ 1, 3, 5 }, { 3, 7, 5 },
	};
	Vector<int> idx;
	for (int f = 0; f < 12; ++f) {
		idx.push_back(faces[f][0]);
		idx.push_back(faces[f][1]);
		idx.push_back(faces[f][2]);
	}
	return _build_mesh(v, idx);
}

TEST_CASE("[Cassie][ProfileMover] null-bind leaves is_bound false") {
	Ref<CassieProfileMover> mover;
	mover.instantiate();
	mover->bind(Ref<CassieSurfacePatch>(), Ref<CassieCurvenet>());
	CHECK_FALSE(mover->is_bound());
	CHECK(mover->deform().is_null());
}

TEST_CASE("[Cassie][ProfileMover] bind / deform identity passes mesh through unchanged") {
	Ref<CassieSurfacePatch> patch;
	patch.instantiate();
	patch->set_mesh(_make_cube_mesh());
	Ref<CassieCurvenet> cn = CassieCurvenetExtractor::extract(patch, 200);
	REQUIRE(cn.is_valid());
	REQUIRE(cn->get_knot_count() == 8);

	Ref<CassieProfileMover> mover;
	mover.instantiate();
	mover->bind(patch, cn);
	REQUIRE(mover->is_bound());
	REQUIRE(mover->get_vertex_count() == 8);
	REQUIRE(mover->get_sample_count() > 0);

	// Zero-displacement deform: result must equal rest mesh to numerical precision.
	Ref<ArrayMesh> deformed = mover->deform();
	REQUIRE(deformed.is_valid());
	const Array arrays = deformed->surface_get_arrays(0);
	const PackedVector3Array out_verts = arrays[Mesh::ARRAY_VERTEX];
	REQUIRE(out_verts.size() == 8);
	for (int i = 0; i < 8; ++i) {
		const Vector3 rest = patch->get_vertex_position(i);
		CHECK_MESSAGE(out_verts[i].distance_to(rest) < 1e-6,
				vformat("vertex %d drifted: rest=%s, deformed=%s",
						i, String(rest), String(out_verts[i])));
	}
}

TEST_CASE("[Cassie][ProfileMover] uniform knot translation translates the mesh by the same vector") {
	// Σ w_i = 1 guarantees uniform translation passes through exactly.
	Ref<CassieSurfacePatch> patch;
	patch.instantiate();
	patch->set_mesh(_make_cube_mesh());
	Ref<CassieCurvenet> cn = CassieCurvenetExtractor::extract(patch, 200);
	REQUIRE(cn.is_valid());

	Ref<CassieProfileMover> mover;
	mover.instantiate();
	mover->bind(patch, cn);
	REQUIRE(mover->is_bound());

	// Translate every knot by the same vector.
	const Vector3 shift(real_t(0.5), real_t(-0.25), real_t(0.75));
	const TypedArray<CassieCurvenetKnot> knots = cn->get_knots();
	for (int i = 0; i < knots.size(); ++i) {
		Ref<CassieCurvenetKnot> k = knots[i];
		Transform3D rest = k->get_rest_pose_transform();
		rest.origin += shift;
		k->set_rest_pose_transform(rest);
	}

	Ref<ArrayMesh> deformed = mover->deform();
	REQUIRE(deformed.is_valid());
	const Array arrays = deformed->surface_get_arrays(0);
	const PackedVector3Array out_verts = arrays[Mesh::ARRAY_VERTEX];
	REQUIRE(out_verts.size() == 8);
	for (int i = 0; i < 8; ++i) {
		const Vector3 expected = patch->get_vertex_position(i) + shift;
		CHECK_MESSAGE(out_verts[i].distance_to(expected) < 1e-5,
				vformat("vertex %d expected %s got %s",
						i, String(expected), String(out_verts[i])));
	}
}

} // namespace TestCassieProfileMover
