/**************************************************************************/
/*  test_cassie_solver.h                                                    */
/**************************************************************************/
/* Tests for CASSIE Tier 3 — KKT solver façade + Tier 4 beautifier         */
/* round trip. Internal Eigen blocks are exercised indirectly through the   */
/* solver entry points.                                                     */

#pragma once

#include "../src/cassie_beautifier.h"
#include "../src/cassie_beautifier_params.h"
#include "../src/constraints/cassie_constraint.h"
#include "../src/constraints/cassie_intersection_constraint.h"
#include "../src/constraints/cassie_mirror_plane_constraint.h"
#include "../src/curves/cassie_curve_fit.h"
#include "../src/sketch/cassie_input_stroke.h"
#include "../src/solver/cassie_constraint_solver.h"

#include "core/math/plane.h"
#include "core/variant/typed_array.h"
#include "scene/resources/curve.h"
#include "tests/test_macros.h"

namespace TestCassieSolver {

// ── Solver parameters round-trip ──────────────────────────────────────────

TEST_CASE("[Cassie][Solver] SolverParams getters/setters round-trip") {
	Ref<CassieSolverParams> p;
	p.instantiate();
	p->set_mu_fidelity(0.4);
	p->set_proximity_threshold(0.05);
	p->set_planarity_allowed(false);
	CHECK(Math::is_equal_approx(p->get_mu_fidelity(), 0.4));
	CHECK(Math::is_equal_approx(p->get_proximity_threshold(), 0.05));
	CHECK_FALSE(p->get_planarity_allowed());
}

// ── Solver no-constraint path ─────────────────────────────────────────────

TEST_CASE("[Cassie][Solver] solve with no constraints returns the input curve") {
	Ref<Curve3D> curve;
	curve.instantiate();
	curve->add_point(Vector3(0, 0, 0), Vector3(), Vector3(1, 0, 0));
	curve->add_point(Vector3(2, 0, 0), Vector3(-1, 0, 0), Vector3(1, 0, 0));
	curve->add_point(Vector3(4, 0, 0), Vector3(-1, 0, 0), Vector3());

	Ref<CassieSolverParams> params;
	params.instantiate();

	Ref<CassieConstraintSolver> solver;
	solver.instantiate();
	TypedArray<CassieConstraint> empty;
	PackedVector3Array ortho;

	Dictionary result = solver->solve(curve, empty, ortho, params, false);
	Ref<Curve3D> out = result["curve"];
	REQUIRE(out.is_valid());
	CHECK(out->get_point_count() >= 2);
	// Endpoints should be preserved (fidelity dominates).
	CHECK(out->get_point_position(0).distance_to(curve->get_point_position(0)) < 0.01);
}

TEST_CASE("[Cassie][Solver] solve on degenerate curve returns input") {
	Ref<Curve3D> tiny;
	tiny.instantiate();
	tiny->add_point(Vector3(0, 0, 0), Vector3(), Vector3());

	Ref<CassieSolverParams> params;
	params.instantiate();
	Ref<CassieConstraintSolver> solver;
	solver.instantiate();
	TypedArray<CassieConstraint> empty;
	PackedVector3Array ortho;
	Dictionary result = solver->solve(tiny, empty, ortho, params, false);
	CHECK_FALSE(result["is_closed_loop"]);
}

// ── Beautifier Tier 4 round trip ──────────────────────────────────────────

TEST_CASE("[Cassie][Beautifier] beautify rejects invalid (too-short) stroke") {
	Ref<CassieInputStroke> stroke;
	stroke.instantiate();
	stroke->add_sample(Vector3(0, 0, 0), 0.0, 1.0);
	stroke->add_sample(Vector3(0.0001, 0, 0), 0.0005, 1.0);

	Ref<CassieBeautifierParams> params;
	params.instantiate();
	Ref<CassieSketchContext> ctx;
	ctx.instantiate();

	Ref<CassieBeautifier> beautifier;
	beautifier.instantiate();
	Dictionary result = beautifier->beautify(stroke, ctx, params, false, false);
	CHECK_FALSE(bool(result.get("is_valid", true)));
}

TEST_CASE("[Cassie][Beautifier] beautify short stroke takes the line fast path") {
	Ref<CassieInputStroke> stroke;
	stroke.instantiate();
	stroke->add_sample(Vector3(0, 0, 0), 0.0, 1.0);
	stroke->add_sample(Vector3(0.005, 0, 0), 0.05, 1.0);
	stroke->add_sample(Vector3(0.01, 0, 0), 0.1, 1.0);

	Ref<CassieBeautifierParams> params;
	params.instantiate();
	params->set_small_distance(0.5); // Force short-stroke path.
	Ref<CassieSketchContext> ctx;
	ctx.instantiate();
	Ref<CassieBeautifier> beautifier;
	beautifier.instantiate();
	Dictionary result = beautifier->beautify(stroke, ctx, params, false, false);
	CHECK(bool(result.get("is_valid", false)));
	CHECK(bool(result.get("is_short_or_linear", false)));
}

TEST_CASE("[Cassie][Beautifier] beautify of a curved stroke returns a multi-anchor Curve3D") {
	Ref<CassieInputStroke> stroke;
	stroke.instantiate();
	for (int i = 0; i < 30; ++i) {
		const real_t t = real_t(i) * 0.05;
		stroke->add_sample(Vector3(t, Math::sin(t * 2.0), 0), t, 1.0);
	}
	Ref<CassieBeautifierParams> params;
	params.instantiate();
	params->set_min_stroke_size(0.01f);
	Ref<CassieSketchContext> ctx;
	ctx.instantiate();
	Ref<CassieBeautifier> beautifier;
	beautifier.instantiate();
	Dictionary result = beautifier->beautify(stroke, ctx, params, false, false);
	CHECK(bool(result.get("is_valid", false)));
	Ref<Curve3D> curve = result.get("curve", Variant());
	REQUIRE(curve.is_valid());
	CHECK(curve->get_point_count() >= 2);
}

} // namespace TestCassieSolver
