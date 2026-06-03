# Copyright (c) 2026 K. S. Ernest (iFire) Lee
# SPDX-License-Identifier: MIT
#
# Thin glue between hand input and the native CassieSketcher Node3D.
# Previously this script ran the FITTING / SOLVING / TRIANGULATING state
# machine itself in GDScript — that logic has moved into the engine
# module's CassieSketcher (see modules/cassie/src/cassie_sketcher.{h,cpp})
# so it can be:
#   1. shared with xr-grid (which instantiates one CassieSketcher node
#      directly and never touches this file);
#   2. bit-deterministic — the native chain runs synchronously inside
#      commit_stroke() with no wall-clock reads, so two peers replaying
#      the same raw samples land on identical FinalStrokes.
#
# This script just enqueues completed CassieInputStrokes onto the
# sketcher and mirrors patch_added meshes onto the legacy canvas
# MeshInstance3D for the existing flatscreen + XR demo wiring.

extends Node3D

const MAX_PENDING := 8

@export var canvas: NodePath
@export var beautifier_params: CassieBeautifierParams
@export var hand_left_path: NodePath
@export var hand_right_path: NodePath
@export var curvenet_manipulators_path: NodePath
@export var sketcher_path: NodePath

var _canvas: MeshInstance3D
var _curvenet_manipulators: Node
var _sketcher: CassieSketcher
var _pending: Array[CassieInputStroke] = []


func _ready() -> void:
	_canvas = get_node_or_null(canvas) as MeshInstance3D
	_curvenet_manipulators = get_node_or_null(curvenet_manipulators_path)

	_sketcher = get_node_or_null(sketcher_path) as CassieSketcher
	if _sketcher == null:
		# Auto-provision so existing scenes without a Sketcher node still
		# work — the new flow becomes opt-in via the inspector path.
		_sketcher = CassieSketcher.new()
		add_child(_sketcher)
	if beautifier_params != null:
		_sketcher.set_beautifier_params(beautifier_params)

	_sketcher.patch_added.connect(_on_patch_added)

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
	if _pending.is_empty():
		return
	var stroke: CassieInputStroke = _pending.pop_front()
	var sid: int = _sketcher.begin_stroke(Vector3.ZERO, 0.0)
	# Replay the captured InputStroke's samples through the native chain.
	# The first sample was already pushed by begin_stroke; we synthesize
	# a matching sample dt so add_sample's monotonic time matches the
	# canonical multiplayer encoding.
	var pts := stroke.get_points()
	var weights := stroke.get_weights()
	# Reset the in-flight stroke's first sample to the real first point.
	# A clean API would let begin_stroke take an empty seed, but this
	# replay path is only used by the legacy enqueue→commit flow; live
	# input goes directly through sketch_tool.gd / hand.gd in a follow-up.
	for i in range(pts.size()):
		_sketcher.add_sample(sid, pts[i], weights[i] if i < weights.size() else 0.0)
	var result: Dictionary = _sketcher.commit_stroke(sid)
	if not result.get("ok", false):
		print_verbose("[CassieXR] stroke rejected by sketcher")


func _on_patch_added(patch: CassieSurfacePatch) -> void:
	if _canvas == null or patch == null:
		return
	var mesh: Mesh = patch.get_mesh()
	if mesh == null:
		return
	if _canvas.has_method("update_mesh"):
		_canvas.update_mesh(mesh)
	if _curvenet_manipulators != null and _curvenet_manipulators.has_method("adopt_mesh"):
		_curvenet_manipulators.adopt_mesh(mesh)
