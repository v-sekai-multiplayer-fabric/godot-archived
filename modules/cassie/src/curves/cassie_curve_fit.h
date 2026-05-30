#pragma once

#include "core/math/vector3.h"
#include "core/object/ref_counted.h"
#include "core/variant/variant.h"
#include "scene/resources/curve.h"

// Schneider's recursive cubic Bezier fitter.
// Port of E:\cassie\Assets\Scripts\Curves\BezierCurve.cs (FitCurve and helpers).
//
// Pipeline: input samples -> RDP simplify -> chord-length parameterise ->
// 2x2 Cramer normal-equation solve (GenerateBezier) -> Newton-Raphson
// reparameterise up to 20 iterations -> recursive subdivide on error.
//
// Output is a baked-ready Curve3D (Godot composite cubic Bezier) where each
// fitted CubicBezier segment becomes one anchor pair via the conversion:
//   absolute (P0,P1,P2,P3) -> (anchor=P0, out=P1-P0) + (anchor=P3, in=P2-P3).
//
// Tier 3 mutators (cut_at, split_for_constraints, project_constraint) live in
// the same source file and are added once Tier 3 needs them.

// Fits a single straight segment as a degenerate cubic Bezier
// (handles control = anchors). Returns a Curve3D with two anchors.
Ref<Curve3D> cassie_fit_line(const Vector3 &p_a, const Vector3 &p_b);

// Fits one or more cubic Bezier segments through p_points using Schneider's
// algorithm. p_error is the per-segment fit tolerance; p_rdp_error is the
// pre-pass polyline-simplification tolerance.
// Returns null Ref if p_points has fewer than 2 entries.
Ref<Curve3D> cassie_fit_curve(const PackedVector3Array &p_points,
		float p_error = 1e-2f, float p_rdp_error = 2e-3f);

// Pass-B mutator: trims p_curve at the chord-length-normalized parameter
// p_t in [0, 1]. If p_throw_before, the segment before t is discarded and
// the result curve starts at the cut point. Otherwise the segment after t
// is discarded and the result ends at the cut point. When the cut falls
// within p_snap_threshold of an existing anchor it snaps to that anchor
// instead of splitting via De Casteljau. Returns a new Curve3D; the input
// is not mutated.
//
// Port of BezierCurve.CutAt (E:\cassie\Assets\Scripts\Curves\BezierCurve.cs).
Ref<Curve3D> cassie_curve_cut_at(const Ref<Curve3D> &p_curve, float p_t,
		bool p_throw_before, float p_snap_threshold);
