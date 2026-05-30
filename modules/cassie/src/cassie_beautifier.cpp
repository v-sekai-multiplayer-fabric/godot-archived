#include "cassie_beautifier.h"

#include "constraints/cassie_intersection_finder.h"
#include "curves/cassie_curve_fit.h"
#include "solver/cassie_constraint_solver.h"

#include "core/object/class_db.h"
#include "core/templates/vector.h"

void CassieSketchContext::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_existing_strokes", "strokes"),
			&CassieSketchContext::set_existing_strokes);
	ClassDB::bind_method(D_METHOD("get_existing_strokes"),
			&CassieSketchContext::get_existing_strokes);
	ClassDB::bind_method(D_METHOD("set_ortho_directions", "directions"),
			&CassieSketchContext::set_ortho_directions);
	ClassDB::bind_method(D_METHOD("get_ortho_directions"),
			&CassieSketchContext::get_ortho_directions);
	ClassDB::bind_method(D_METHOD("set_mirror_plane", "plane"),
			&CassieSketchContext::set_mirror_plane);
	ClassDB::bind_method(D_METHOD("get_mirror_plane"),
			&CassieSketchContext::get_mirror_plane);
	ClassDB::bind_method(D_METHOD("set_mirror_enabled", "enabled"),
			&CassieSketchContext::set_mirror_enabled);
	ClassDB::bind_method(D_METHOD("is_mirror_enabled"),
			&CassieSketchContext::is_mirror_enabled);

	ADD_PROPERTY(PropertyInfo(Variant::PLANE, "mirror_plane"),
			"set_mirror_plane", "get_mirror_plane");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mirror_enabled"),
			"set_mirror_enabled", "is_mirror_enabled");
}

Dictionary CassieBeautifier::beautify(
		const Ref<CassieInputStroke> &p_stroke,
		const Ref<CassieSketchContext> &p_context,
		const Ref<CassieBeautifierParams> &p_params,
		bool p_fit_to_constraints,
		bool p_mirror) {
	Dictionary result;
	result["is_valid"] = false;
	result["is_short_or_linear"] = false;
	result["curve"] = Ref<Curve3D>();
	result["intersections"] = TypedArray<CassieIntersectionConstraint>();
	result["mirror_constraints"] = TypedArray<CassieMirrorPlaneConstraint>();
	result["applied_anchors"] = PackedInt32Array();
	result["rejected_count"] = 0;
	result["planar"] = false;
	result["is_closed_loop"] = false;

	if (p_stroke.is_null() || p_params.is_null()) {
		return result;
	}

	const float min_time = p_params->get_min_sketching_time();
	const float min_size = p_params->get_min_stroke_size();
	if (!p_stroke->is_valid(min_time, min_size)) {
		return result;
	}
	result["is_valid"] = true;

	const PackedVector3Array safe_points = p_stroke->get_safe_points(
			p_params->get_samples_ablation_duration());
	if (safe_points.size() < 2) {
		return result;
	}

	// Short-stroke fast path → straight line fit.
	if (safe_points.size() == 2 || p_stroke->get_length() < p_params->get_small_distance()) {
		Ref<Curve3D> line = cassie_fit_line(safe_points[0], safe_points[safe_points.size() - 1]);
		result["curve"] = line;
		result["is_short_or_linear"] = true;
		return result;
	}

	// Schneider fitter.
	Ref<Curve3D> fitted = cassie_fit_curve(safe_points,
			p_params->get_bezier_fitting_error(), p_params->get_rdp_error());
	if (fitted.is_null() || fitted->get_point_count() < 2) {
		return result;
	}
	result["curve"] = fitted;

	if (!p_fit_to_constraints) {
		return result;
	}

	// Collect constraint candidates.
	TypedArray<CassieConstraint> candidates;
	if (p_context.is_valid()) {
		TypedArray<CassieIntersectionConstraint> inters = cassie_find_intersections(
				fitted, p_context->get_existing_strokes(),
				p_params->get_proximity_threshold(),
				p_params->get_min_distance_between_anchors());
		for (int i = 0; i < inters.size(); ++i) {
			candidates.push_back(inters[i]);
		}

		if (p_mirror && p_context->is_mirror_enabled()) {
			Ref<CassieMirrorPlaneConstraint> mirror = cassie_detect_mirror_plane_intersection(
					fitted, p_context->get_mirror_plane(),
					p_params->get_proximity_threshold());
			if (mirror.is_valid()) {
				candidates.push_back(mirror);
			}
		}
	}

	// Configure and run the solver.
	Ref<CassieSolverParams> solver_params;
	solver_params.instantiate();
	solver_params->set_mu_fidelity(double(p_params->get_mu_fidelity()));
	solver_params->set_proximity_threshold(double(p_params->get_proximity_threshold()));
	solver_params->set_angular_proximity_threshold(double(p_params->get_angular_proximity_threshold()));
	solver_params->set_min_distance_between_anchors(double(p_params->get_min_distance_between_anchors()));
	solver_params->set_planarity_allowed(p_params->get_planarity_allowed());

	Ref<CassieConstraintSolver> solver;
	solver.instantiate();
	PackedVector3Array ortho;
	if (p_context.is_valid()) {
		ortho = p_context->get_ortho_directions();
	}

	// Closed-loop detection: endpoints coincide within proximity threshold.
	const Vector3 first = fitted->get_point_position(0);
	const Vector3 last = fitted->get_point_position(fitted->get_point_count() - 1);
	const bool is_closed = first.distance_to(last) < p_params->get_proximity_threshold();

	Dictionary solved = solver->solve(fitted, candidates, ortho, solver_params, is_closed);
	for (const Variant *key = solved.next(nullptr); key != nullptr; key = solved.next(key)) {
		result[*key] = solved[*key];
	}
	return result;
}

void CassieBeautifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("beautify", "stroke", "context", "params",
								 "fit_to_constraints", "mirror"),
			&CassieBeautifier::beautify);
}
