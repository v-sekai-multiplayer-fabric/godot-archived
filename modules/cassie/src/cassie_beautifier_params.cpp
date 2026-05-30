#include "cassie_beautifier_params.h"

#include "core/object/class_db.h"

#define BIND_PARAM(name) \
	ClassDB::bind_method(D_METHOD("set_" #name, "value"), &CassieBeautifierParams::set_##name); \
	ClassDB::bind_method(D_METHOD("get_" #name), &CassieBeautifierParams::get_##name);

void CassieBeautifierParams::_bind_methods() {
	BIND_PARAM(samples_ablation_duration);
	BIND_PARAM(small_distance);
	BIND_PARAM(small_angle);
	BIND_PARAM(bezier_fitting_error);
	BIND_PARAM(rdp_error);
	BIND_PARAM(mu_fidelity);
	BIND_PARAM(proximity_threshold);
	BIND_PARAM(angular_proximity_threshold);
	BIND_PARAM(min_distance_between_anchors);
	BIND_PARAM(discontinuity_angular_threshold);
	BIND_PARAM(hook_discontinuity_angular_threshold);
	BIND_PARAM(min_section_length);
	BIND_PARAM(max_hook_length);
	BIND_PARAM(max_hook_stroke_ratio);
	BIND_PARAM(min_sketching_time);
	BIND_PARAM(min_stroke_size);
	BIND_PARAM(max_beziers_for_solver);
	BIND_PARAM(project_to_surface_distance_threshold);
	BIND_PARAM(project_to_mirror_distance_threshold);
	BIND_PARAM(snap_to_existing_node_threshold);
	BIND_PARAM(planarity_allowed);
	BIND_PARAM(project_on_surface);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "samples_ablation_duration"),
			"set_samples_ablation_duration", "get_samples_ablation_duration");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "small_distance"),
			"set_small_distance", "get_small_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "small_angle"),
			"set_small_angle", "get_small_angle");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bezier_fitting_error"),
			"set_bezier_fitting_error", "get_bezier_fitting_error");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rdp_error"),
			"set_rdp_error", "get_rdp_error");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mu_fidelity"),
			"set_mu_fidelity", "get_mu_fidelity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "proximity_threshold"),
			"set_proximity_threshold", "get_proximity_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "angular_proximity_threshold"),
			"set_angular_proximity_threshold", "get_angular_proximity_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_distance_between_anchors"),
			"set_min_distance_between_anchors", "get_min_distance_between_anchors");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "discontinuity_angular_threshold"),
			"set_discontinuity_angular_threshold", "get_discontinuity_angular_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hook_discontinuity_angular_threshold"),
			"set_hook_discontinuity_angular_threshold", "get_hook_discontinuity_angular_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_section_length"),
			"set_min_section_length", "get_min_section_length");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_hook_length"),
			"set_max_hook_length", "get_max_hook_length");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_hook_stroke_ratio"),
			"set_max_hook_stroke_ratio", "get_max_hook_stroke_ratio");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_sketching_time"),
			"set_min_sketching_time", "get_min_sketching_time");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_stroke_size"),
			"set_min_stroke_size", "get_min_stroke_size");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "planarity_allowed"),
			"set_planarity_allowed", "get_planarity_allowed");
}

#undef BIND_PARAM
