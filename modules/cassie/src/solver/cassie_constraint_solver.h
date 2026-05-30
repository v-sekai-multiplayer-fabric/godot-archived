#pragma once

// Public Tier-3 solver façade. Intentionally has NO Eigen in its
// signatures — Eigen is an implementation detail confined to the .cpp.

#include "../constraints/cassie_constraint.h"
#include "../constraints/cassie_intersection_constraint.h"
#include "../constraints/cassie_mirror_plane_constraint.h"

#include "core/io/resource.h"
#include "core/math/plane.h"
#include "core/math/vector3.h"
#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"
#include "scene/resources/curve.h"

// Solver parameter bundle. Maps to E:\cassie\Assets\Scripts\Create\Sketch\
// Beautify\ConstraintSolver.cs SolverParams.
class CassieSolverParams : public Resource {
	GDCLASS(CassieSolverParams, Resource);

	double mu_fidelity = 0.7;
	double w_p = 0.5;
	double w_t = 0.5;
	double proximity_threshold = 0.02;
	double angular_proximity_threshold = 0.5;
	double min_distance_between_anchors = 0.01;
	bool planarity_allowed = true;

protected:
	static void _bind_methods();

public:
	CassieSolverParams() = default;

	void set_mu_fidelity(double p_v) { mu_fidelity = p_v; }
	double get_mu_fidelity() const { return mu_fidelity; }
	void set_w_p(double p_v) { w_p = p_v; }
	double get_w_p() const { return w_p; }
	void set_w_t(double p_v) { w_t = p_v; }
	double get_w_t() const { return w_t; }
	void set_proximity_threshold(double p_v) { proximity_threshold = p_v; }
	double get_proximity_threshold() const { return proximity_threshold; }
	void set_angular_proximity_threshold(double p_v) { angular_proximity_threshold = p_v; }
	double get_angular_proximity_threshold() const { return angular_proximity_threshold; }
	void set_min_distance_between_anchors(double p_v) { min_distance_between_anchors = p_v; }
	double get_min_distance_between_anchors() const { return min_distance_between_anchors; }
	void set_planarity_allowed(bool p_v) { planarity_allowed = p_v; }
	bool get_planarity_allowed() const { return planarity_allowed; }
};

// Greedy outer-loop KKT solver. Port of ConstraintSolver.cs.
//
// Usage:
//   var solver := CassieConstraintSolver.new()
//   var result := solver.solve(curve, constraints, ortho_dirs, params, is_closed)
//   var beautified : Curve3D = result["curve"]
//
// Result dictionary keys:
//   "curve"               : Curve3D (beautified)
//   "intersections"       : TypedArray<CassieIntersectionConstraint>
//   "mirror_constraints"  : TypedArray<CassieMirrorPlaneConstraint>
//   "applied_anchors"     : PackedInt32Array
//   "rejected_count"      : int
//   "planar"              : bool
//   "is_closed_loop"      : bool
class CassieConstraintSolver : public RefCounted {
	GDCLASS(CassieConstraintSolver, RefCounted);

protected:
	static void _bind_methods();

public:
	CassieConstraintSolver() = default;

	// Returns a Dictionary as documented above. p_constraints is a flat
	// array of CassieConstraint-derived candidates. p_ortho_directions
	// supplies snap directions for the planarity constraint (typically the
	// world XYZ axes); pass an empty array to disable ortho snapping.
	Dictionary solve(
			const Ref<Curve3D> &p_curve,
			const TypedArray<CassieConstraint> &p_constraints,
			const PackedVector3Array &p_ortho_directions,
			const Ref<CassieSolverParams> &p_params,
			bool p_is_closed);
};
