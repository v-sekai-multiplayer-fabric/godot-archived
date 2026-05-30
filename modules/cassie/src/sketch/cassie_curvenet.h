#pragma once

#include "cassie_curvenet_knot.h"
#include "cassie_final_stroke.h"
#include "cassie_surface_patch.h"

#include "core/io/resource.h"
#include "core/math/transform_3d.h"
#include "core/math/vector3.h"
#include "core/object/ref_counted.h"
#include "core/variant/typed_array.h"
#include "core/variant/variant.h"

// CassieCurvenet is the graph of Bézier curves layered over a surface
// patch — Pixar's curvenet primitive from de Goes et al., "Character
// Articulation through Profile Curves" (TOG 41/4 art. 139, 2022), extended
// by the Curvenet Adjustment layer from Nguyen et al., "Shaping the
// Elements" (SIGGRAPH '23 Talks).
//
// Step 1.2 (ENG-44) — this file — ships the data shell + bookkeeping. The
// orientation algorithm (Step 1.3 / ENG-45) writes into rest_pose_transform
// of each knot. The mode toggle + topology operations (Step 1.5 / ENG-47)
// are added on top.
//
// Knot identification:
//   - Each CassieCurvenetKnot::graph_node_id matches a graph node from
//     the sketch_graph.gd cycle-detection layer.
//   - is_intersection == (degree(graph_node) >= 3).
//   - projection_pose_tangents are snapshotted at build_from_graph time.
//   - rest_pose_tangents are re-evaluated on every update_rest_pose call.
class CassieCurvenet : public Resource {
	GDCLASS(CassieCurvenet, Resource);

public:
	enum Mode {
		MODE_EDIT = 0,
		MODE_POSE = 1,
	};

private:
	TypedArray<CassieFinalStroke> curves;
	TypedArray<CassieCurvenetKnot> knots;
	Ref<CassieSurfacePatch> bound_patch;
	Mode mode = MODE_EDIT;

protected:
	static void _bind_methods();

public:
	CassieCurvenet() = default;

	void set_curves(const TypedArray<CassieFinalStroke> &p_curves) { curves = p_curves; }
	TypedArray<CassieFinalStroke> get_curves() const { return curves; }

	void set_knots(const TypedArray<CassieCurvenetKnot> &p_knots) { knots = p_knots; }
	TypedArray<CassieCurvenetKnot> get_knots() const { return knots; }

	int get_curve_count() const { return curves.size(); }
	int get_knot_count() const { return knots.size(); }

	void set_mode(Mode p_mode) { mode = p_mode; }
	Mode get_mode() const { return mode; }

	void set_bound_patch(const Ref<CassieSurfacePatch> &p_patch) { bound_patch = p_patch; }
	Ref<CassieSurfacePatch> get_bound_patch() const { return bound_patch; }

	// Build the curvenet graph from the GDScript-side sketch_graph.gd
	// representation. p_graph_data is a Dictionary with keys "nodes" (an
	// Array of { "id": int, "position": Vector3, "incident_curve_ids":
	// PackedInt32Array }) and "curves" (TypedArray<CassieFinalStroke>).
	// Stays in GDScript-Dictionary form so the caller can build the data
	// however it wants — Tier-2 sketch_graph.gd or a hand-built test fixture.
	void build_from_graph(const Dictionary &p_graph_data);

	// Update the rest_pose_tangents on every knot by re-sampling the
	// current curves' anchor handles and projecting via p_patch. Cheap —
	// O(knots × incident_curves_per_knot). The world-space orientations
	// are NOT recomputed here; call compute_orientations() afterwards.
	void update_rest_pose(const Ref<CassieSurfacePatch> &p_patch);

	// Step 1.3 (ENG-45) — populated separately. The Step-1.2 shell
	// reduces to the identity branch: copies projection_pose_transform
	// into rest_pose_transform and flags needs_setup=true on every knot
	// that lacks ≥ 3 tangents AND no neighboring intersection. Tests in
	// ENG-44 only require the shell to be callable.
	void compute_orientations();
};

VARIANT_ENUM_CAST(CassieCurvenet::Mode);
