# Copyright (c) 2023-present. This file is part of V-Sekai https://v-sekai.org/.
# Copyright (c) 2026 K. S. Ernest (iFire) Lee
# K. S. Ernest (Fire) Lee & Contributors (see .all-contributorsrc).
# sketch_tool.gd
# SPDX-License-Identifier: MIT
#
# CASSIE-adapted SketchTool: drives the live SimpleSketch ribbon AND
# accumulates samples into a CassieInputStroke for the beautify pipeline.
# Original xr-grid version only fed the ribbon.

class_name SketchTool extends Node3D

@export var CANVAS: NodePath
@onready var canvas: Node3D = get_node(CANVAS)

@export var active: bool = false
@export var pressure: float = 0.0
@export var color: Color = Color.BLACK

@onready var simple_sketch = preload("res://xr_demo/sketcher/simple_sketch.gd").new()

# In-flight stroke being filled while the trigger is held down.
var _input_stroke: CassieInputStroke = null
# The stroke handed off on the frame the trigger lifts.
var last_stroke: CassieInputStroke = null
# One-shot edge: hand.gd reads this after stroke_end fires.
var just_ended: bool = false

var prev_active: bool = false

# Bit-determinism: creation_time MUST be a per-stroke monotonic value
# (sample_index * sample_dt), NOT Time.get_ticks_msec. Two peers running
# Beautify on the same raw samples have to land on the same g1 sections
# and is_valid result, which means same creation_times. Wall-clock reads
# leak across the multiplayer fan-out and break the determinism contract.
@export var sample_dt: float = 1.0 / 60.0
var _sample_index: int = 0


func _ready() -> void:
	if canvas == null:
		printerr("Cannot make the canvas ready.")
		return
	simple_sketch.target_mesh = canvas.get_node("strokes").mesh


func _process(_delta: float) -> void:
	if active and not prev_active:
		# Stroke begin.
		simple_sketch.stroke_begin()
		_input_stroke = CassieInputStroke.new()
		_sample_index = 0

	if active and prev_active:
		var point: Vector3 = canvas.to_local(global_transform.origin)
		simple_sketch.stroke_add(point, pressure / canvas.scale.x, color)
		if _input_stroke != null:
			_input_stroke.add_sample(point, float(_sample_index) * sample_dt, pressure)
			_sample_index += 1

	if not active and prev_active:
		# Stroke end.
		simple_sketch.stroke_end()
		last_stroke = _input_stroke
		_input_stroke = null
		just_ended = true

	prev_active = active


# Called by the controlling Node after it has consumed `last_stroke`.
func clear_just_ended() -> void:
	just_ended = false
