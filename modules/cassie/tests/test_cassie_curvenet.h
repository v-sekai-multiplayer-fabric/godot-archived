/**************************************************************************/
/*  test_cassie_curvenet.h                                                 */
/**************************************************************************/
/* Tests for ENG-44 / Step 1.2 — CassieCurvenet + CassieCurvenetKnot.      */
/* Algorithm-level tests for the Pixar orientation routine ship with      */
/* Step 1.3 (ENG-45).                                                      */

#pragma once

#include "../src/sketch/cassie_curvenet.h"
#include "../src/sketch/cassie_curvenet_knot.h"
#include "../src/sketch/cassie_final_stroke.h"

#include "core/math/transform_3d.h"
#include "core/math/vector3.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"
#include "core/variant/variant.h"
#include "scene/resources/curve.h"
#include "tests/test_macros.h"

namespace TestCassieCurvenet {

TEST_CASE("[Cassie][Curvenet] empty curvenet has no curves or knots") {
	Ref<CassieCurvenet> cn;
	cn.instantiate();
	CHECK_EQ(cn->get_curve_count(), 0);
	CHECK_EQ(cn->get_knot_count(), 0);
	CHECK_EQ(int(cn->get_mode()), int(CassieCurvenet::MODE_EDIT));
}

TEST_CASE("[Cassie][Curvenet] mode toggle round-trips") {
	Ref<CassieCurvenet> cn;
	cn.instantiate();
	cn->set_mode(CassieCurvenet::MODE_POSE);
	CHECK_EQ(int(cn->get_mode()), int(CassieCurvenet::MODE_POSE));
	cn->set_mode(CassieCurvenet::MODE_EDIT);
	CHECK_EQ(int(cn->get_mode()), int(CassieCurvenet::MODE_EDIT));
}

TEST_CASE("[Cassie][Curvenet] build_from_graph classifies intersections by valence") {
	// Three curves meeting at one node = degree-3 intersection. The remaining
	// endpoints are degree-1 (not intersections).
	Ref<Curve3D> c0;
	c0.instantiate();
	c0->add_point(Vector3(0, 0, 0), Vector3(), Vector3(1, 0, 0));
	c0->add_point(Vector3(1, 0, 0), Vector3(-1, 0, 0), Vector3());
	Ref<Curve3D> c1;
	c1.instantiate();
	c1->add_point(Vector3(0, 0, 0), Vector3(), Vector3(0, 1, 0));
	c1->add_point(Vector3(0, 1, 0), Vector3(0, -1, 0), Vector3());
	Ref<Curve3D> c2;
	c2.instantiate();
	c2->add_point(Vector3(0, 0, 0), Vector3(), Vector3(0, 0, 1));
	c2->add_point(Vector3(0, 0, 1), Vector3(0, 0, -1), Vector3());

	Ref<CassieFinalStroke> s0;
	s0.instantiate();
	s0->set_curve(c0);
	Ref<CassieFinalStroke> s1;
	s1.instantiate();
	s1->set_curve(c1);
	Ref<CassieFinalStroke> s2;
	s2.instantiate();
	s2->set_curve(c2);
	TypedArray<CassieFinalStroke> strokes;
	strokes.push_back(s0);
	strokes.push_back(s1);
	strokes.push_back(s2);

	Array nodes;
	{
		Dictionary node;
		node["id"] = 0;
		node["position"] = Vector3(0, 0, 0);
		PackedInt32Array incident;
		incident.push_back(0);
		incident.push_back(1);
		incident.push_back(2);
		node["incident_curve_ids"] = incident;
		nodes.push_back(node);
	}
	for (int i = 0; i < 3; ++i) {
		Dictionary node;
		node["id"] = i + 1;
		node["position"] = i == 0 ? Vector3(1, 0, 0)
									: (i == 1 ? Vector3(0, 1, 0) : Vector3(0, 0, 1));
		PackedInt32Array incident;
		incident.push_back(i);
		node["incident_curve_ids"] = incident;
		nodes.push_back(node);
	}

	Dictionary graph;
	graph["curves"] = strokes;
	graph["nodes"] = nodes;

	Ref<CassieCurvenet> cn;
	cn.instantiate();
	cn->build_from_graph(graph);
	REQUIRE(cn->get_knot_count() == 4);
	Ref<CassieCurvenetKnot> center = cn->get_knots()[0];
	REQUIRE(center.is_valid());
	CHECK(center->get_is_intersection());
	CHECK_EQ(center->get_projection_pose_tangents().size(), 3);
	for (int i = 1; i <= 3; ++i) {
		Ref<CassieCurvenetKnot> endpoint = cn->get_knots()[i];
		REQUIRE(endpoint.is_valid());
		CHECK_FALSE(endpoint->get_is_intersection());
	}
}

TEST_CASE("[Cassie][Curvenet] CassieCurvenetKnot transform fields round-trip") {
	Ref<CassieCurvenetKnot> knot;
	knot.instantiate();
	knot->set_graph_node_id(42);
	const Transform3D t = Transform3D().translated(Vector3(1, 2, 3));
	knot->set_projection_pose_transform(t);
	knot->set_rest_pose_transform(t);
	knot->set_is_intersection(true);
	knot->set_needs_setup(true);

	CHECK_EQ(knot->get_graph_node_id(), 42);
	CHECK_EQ(knot->get_projection_pose_transform().origin, Vector3(1, 2, 3));
	CHECK_EQ(knot->get_rest_pose_transform().origin, Vector3(1, 2, 3));
	CHECK(knot->get_is_intersection());
	CHECK(knot->get_needs_setup());

	// solve_world_transform returns the rest pose for Step 1.2.
	CHECK_EQ(knot->solve_world_transform().origin, Vector3(1, 2, 3));
}

TEST_CASE("[Cassie][Curvenet] compute_orientations is callable on an empty curvenet") {
	Ref<CassieCurvenet> cn;
	cn.instantiate();
	cn->compute_orientations(); // must not crash
	CHECK_EQ(cn->get_knot_count(), 0);
}

} // namespace TestCassieCurvenet
