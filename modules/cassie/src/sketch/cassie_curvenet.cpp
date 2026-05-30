#include "cassie_curvenet.h"

#include "core/object/class_db.h"
#include "core/variant/dictionary.h"

void CassieCurvenet::build_from_graph(const Dictionary &p_graph_data) {
	knots.clear();
	const Variant curves_var = p_graph_data.get("curves", Variant());
	if (curves_var.get_type() == Variant::ARRAY) {
		curves = TypedArray<CassieFinalStroke>(curves_var);
	} else {
		curves.clear();
	}

	const Array nodes = p_graph_data.get("nodes", Array());
	for (int i = 0; i < nodes.size(); ++i) {
		const Dictionary node = nodes[i];
		Ref<CassieCurvenetKnot> knot;
		knot.instantiate();
		knot->set_graph_node_id(int(node.get("id", -1)));

		Transform3D t;
		t.origin = node.get("position", Vector3());
		knot->set_projection_pose_transform(t);
		knot->set_rest_pose_transform(t);

		const PackedInt32Array incident = node.get("incident_curve_ids", PackedInt32Array());
		knot->set_is_intersection(incident.size() >= 3);

		// Snapshot tangents from the incident curves' anchor handles.
		// curves[id] is a CassieFinalStroke; its Curve3D anchor at the
		// shared node yields the (in, out) handle pair we treat as the
		// tangent set.
		PackedVector3Array tangents;
		for (int j = 0; j < incident.size(); ++j) {
			const int curve_id = incident[j];
			if (curve_id < 0 || curve_id >= curves.size()) {
				continue;
			}
			Ref<CassieFinalStroke> stroke = curves[curve_id];
			if (stroke.is_null()) {
				continue;
			}
			Ref<Curve3D> c = stroke->get_curve();
			if (c.is_null() || c->get_point_count() == 0) {
				continue;
			}
			// Pick the closer anchor — the curve might start or end at
			// this knot. For Step 1.2 we approximate by using the closer
			// of the two endpoint anchors; Step 1.3 will refine this when
			// it walks the actual graph topology.
			const Vector3 p = t.origin;
			const int last = c->get_point_count() - 1;
			const Vector3 a0 = c->get_point_position(0);
			const Vector3 aN = c->get_point_position(last);
			const bool at_start = p.distance_squared_to(a0) <= p.distance_squared_to(aN);
			const Vector3 tangent = at_start
					? c->get_point_out(0)
					: -c->get_point_in(last);
			if (tangent.length_squared() > 1e-12) {
				tangents.push_back(tangent.normalized());
			}
		}
		knot->set_projection_pose_tangents(tangents);
		knot->set_rest_pose_tangents(tangents);

		knots.push_back(knot);
	}
}

void CassieCurvenet::update_rest_pose(const Ref<CassieSurfacePatch> &p_patch) {
	for (int i = 0; i < knots.size(); ++i) {
		Ref<CassieCurvenetKnot> knot = knots[i];
		if (knot.is_null()) {
			continue;
		}
		Transform3D rest = knot->get_rest_pose_transform();
		if (p_patch.is_valid()) {
			const Dictionary projection = p_patch->project(rest.origin);
			if (bool(projection.get("on_surface", false))) {
				rest.origin = projection.get("projected", rest.origin);
			}
		}
		knot->set_rest_pose_transform(rest);
	}
}

void CassieCurvenet::compute_orientations() {
	// Step 1.2 shell — Step 1.3 (ENG-45) replaces this with the Pixar §3
	// algorithm (Wahba SVD on intersection knots, parallel-transport blend
	// on non-intersection knots). For now: keep the rest_pose_transform
	// position from update_rest_pose() but use the projection-pose
	// rotation as a starting basis. Flag knots that lack ≥ 3 tangents and
	// have no neighboring intersection so the demo UI can hide them.
	for (int i = 0; i < knots.size(); ++i) {
		Ref<CassieCurvenetKnot> knot = knots[i];
		if (knot.is_null()) {
			continue;
		}
		Transform3D rest = knot->get_rest_pose_transform();
		rest.basis = knot->get_projection_pose_transform().basis;
		knot->set_rest_pose_transform(rest);
		const bool can_orient = knot->get_is_intersection() ||
				knot->get_rest_pose_tangents().size() >= 1;
		knot->set_needs_setup(!can_orient);
	}
}

void CassieCurvenet::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_curves", "curves"), &CassieCurvenet::set_curves);
	ClassDB::bind_method(D_METHOD("get_curves"), &CassieCurvenet::get_curves);
	ClassDB::bind_method(D_METHOD("set_knots", "knots"), &CassieCurvenet::set_knots);
	ClassDB::bind_method(D_METHOD("get_knots"), &CassieCurvenet::get_knots);
	ClassDB::bind_method(D_METHOD("get_curve_count"), &CassieCurvenet::get_curve_count);
	ClassDB::bind_method(D_METHOD("get_knot_count"), &CassieCurvenet::get_knot_count);
	ClassDB::bind_method(D_METHOD("set_mode", "mode"), &CassieCurvenet::set_mode);
	ClassDB::bind_method(D_METHOD("get_mode"), &CassieCurvenet::get_mode);
	ClassDB::bind_method(D_METHOD("set_bound_patch", "patch"), &CassieCurvenet::set_bound_patch);
	ClassDB::bind_method(D_METHOD("get_bound_patch"), &CassieCurvenet::get_bound_patch);
	ClassDB::bind_method(D_METHOD("build_from_graph", "graph_data"),
			&CassieCurvenet::build_from_graph);
	ClassDB::bind_method(D_METHOD("update_rest_pose", "patch"),
			&CassieCurvenet::update_rest_pose);
	ClassDB::bind_method(D_METHOD("compute_orientations"),
			&CassieCurvenet::compute_orientations);

	BIND_ENUM_CONSTANT(MODE_EDIT);
	BIND_ENUM_CONSTANT(MODE_POSE);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "mode", PROPERTY_HINT_ENUM, "Edit,Pose"),
			"set_mode", "get_mode");
}
