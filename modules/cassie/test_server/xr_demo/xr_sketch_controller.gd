# Copyright (c) 2026 K. S. Ernest (iFire) Lee
# SPDX-License-Identifier: MIT
#
# State-machine driver that pipes finished CassieInputStrokes through
# beautify → triangulate and pushes the result to the canvas mesh.
# Honors [No blocking waits]: each frame advances at most one phase of one
# stroke, so Quest 3 sketcher latency stays bounded.
#
# State machine:
#   IDLE         → pop next pending stroke → FITTING
#   FITTING      → CassieBeautifier.beautify(fit_to_constraints=false) →
#                  produce a raw Curve3D, then move to SOLVING
#   SOLVING      → CassieBeautifier.beautify(fit_to_constraints=true) →
#                  resolve constraints + planarity, then move to
#                  TRIANGULATING
#   TRIANGULATING→ sample boundary, run CassieTriangulator, push mesh,
#                  return to IDLE

extends Node3D

const IDLE := 0
const FITTING := 1
const SOLVING := 2
const TRIANGULATING := 3

const MAX_PENDING := 8 # Backpressure cap; new strokes past this are dropped + logged.

@export var canvas: NodePath
@export var beautifier_params: CassieBeautifierParams
@export var hand_left_path: NodePath
@export var hand_right_path: NodePath
# Path B → Path A handover (ENG-48). When set, completed triangulated meshes
# are also fed into CurvenetManipulators.adopt_mesh so subsequent strokes
# can edit the freshly-built surface.
@export var curvenet_manipulators_path: NodePath

var _canvas: MeshInstance3D
var _curvenet_manipulators: Node
var _beautifier: CassieBeautifier
var _sketch_context: CassieSketchContext
var _pending: Array[CassieInputStroke] = []
var _state: int = IDLE

# Per-stroke working state.
var _current_stroke: CassieInputStroke = null
var _current_curve: Curve3D = null
var _current_intersections: Array = []

# Persistent registry of committed FinalStrokes. Fed into the sketch context
# so the next beautify pass sees prior strokes as intersection targets.
var _committed_strokes: Array[CassieFinalStroke] = []


func _ready() -> void:
	_canvas = get_node_or_null(canvas) as MeshInstance3D
	_curvenet_manipulators = get_node_or_null(curvenet_manipulators_path)
	_beautifier = CassieBeautifier.new()
	_sketch_context = CassieSketchContext.new()
	if beautifier_params == null:
		beautifier_params = CassieBeautifierParams.new()
	var hand_left := get_node_or_null(hand_left_path)
	var hand_right := get_node_or_null(hand_right_path)
	if hand_left != null and hand_left.has_signal("stroke_completed"):
		hand_left.stroke_completed.connect(_enqueue_stroke)
	if hand_right != null and hand_right.has_signal("stroke_completed"):
		hand_right.stroke_completed.connect(_enqueue_stroke)


func _enqueue_stroke(stroke: CassieInputStroke) -> void:
	if _pending.size() >= MAX_PENDING:
		print_verbose("[CassieXR] pending queue full; dropping stroke")
		return
	_pending.append(stroke)


func _process(_delta: float) -> void:
	match _state:
		IDLE:
			if _pending.is_empty():
				return
			_current_stroke = _pending.pop_front()
			_state = FITTING
		FITTING:
			var fit := _beautifier.beautify(
				_current_stroke, _sketch_context, beautifier_params, false, false)
			if not fit.get("is_valid", false):
				_reset_after_failure()
				return
			_current_curve = fit.get("curve", null)
			if _current_curve == null:
				_reset_after_failure()
				return
			_state = SOLVING
		SOLVING:
			var solved := _beautifier.beautify(
				_current_stroke, _sketch_context, beautifier_params, true,
				_sketch_context.mirror_enabled)
			if solved.get("is_valid", false) and solved.get("curve", null) != null:
				_current_curve = solved["curve"]
				_current_intersections = solved.get("detected_intersections", [])
				_commit_and_split()
			_state = TRIANGULATING
		TRIANGULATING:
			_emit_triangulated()
			_reset_after_success()


func _commit_and_split() -> void:
	# Smallest Tier 4 demo slice: split each previously-committed stroke at
	# the new stroke's intersection point on it, then append the new stroke.
	# Multi-intersection-per-old-stroke (grouping ICs by intersected stroke)
	# is a follow-up generalisation.
	var snap_threshold: float = max(beautifier_params.min_distance_between_anchors, 0.001)
	for ic in _current_intersections:
		if ic == null:
			continue
		var old_stroke: CassieFinalStroke = ic.get_intersected_stroke()
		if old_stroke == null or not _committed_strokes.has(old_stroke):
			continue
		var single_ic: Array[CassieIntersectionConstraint] = [ic]
		var substrokes: Array = CassieFinalStroke.split_at_constraints(
			old_stroke, single_ic, snap_threshold)
		_committed_strokes.erase(old_stroke)
		for piece in substrokes:
			_committed_strokes.append(piece)
	var new_stroke := CassieFinalStroke.new()
	new_stroke.set_curve(_current_curve, false)
	_committed_strokes.append(new_stroke)
	_sketch_context.set_existing_strokes(_committed_strokes)


func _emit_triangulated() -> void:
	if _canvas == null or _current_curve == null:
		return
	if _current_curve.get_baked_length() <= 0.0:
		return
	# Tessellate evenly along arc length for the triangulator's boundary input.
	var boundary: PackedVector3Array = _current_curve.tessellate_even_length(
		5, max(0.01, beautifier_params.min_distance_between_anchors))
	if boundary.size() < 3:
		return
	var triangulator := CassieTriangulator.new()
	var mesh: ArrayMesh = triangulator.triangulate(boundary, beautifier_params.min_distance_between_anchors)
	if mesh != null and _canvas.has_method("update_mesh"):
		_canvas.update_mesh(mesh)
	# Path B → Path A handover: feed the triangulated surface into the
	# curvenet manipulator so subsequent strokes can edit it.
	if mesh != null and _curvenet_manipulators != null and \
			_curvenet_manipulators.has_method("adopt_mesh"):
		_curvenet_manipulators.adopt_mesh(mesh)


func _reset_after_success() -> void:
	_current_stroke = null
	_current_curve = null
	_current_intersections.clear()
	_state = IDLE


func _reset_after_failure() -> void:
	print_verbose("[CassieXR] stroke rejected at state %d" % _state)
	_reset_after_success()
