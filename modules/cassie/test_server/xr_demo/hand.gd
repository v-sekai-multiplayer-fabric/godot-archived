# Copyright (c) 2023-present. This file is part of V-Sekai https://v-sekai.org/.
# Copyright (c) 2026 K. S. Ernest (iFire) Lee
# K. S. Ernest (Fire) Lee & Contributors (see .all-contributorsrc).
# hand.gd — CASSIE-adapted XRController3D hand.
# SPDX-License-Identifier: MIT
#
# Differences from upstream xr-grid:
# - Removed the save/load mesh debug paths.
# - Emits stroke_completed(stroke: CassieInputStroke) on the frame the
#   trigger lifts and the SketchTool has a finished stroke.

extends XRController3D

signal stroke_completed(stroke: CassieInputStroke)

@onready var sketch_tool: Node3D = $SketchTool


func _process(_delta: float) -> void:
	var pressed: float = get_float("trigger")
	var max_size: float = 0.01
	if pressed <= 0.05:
		sketch_tool.active = false
	else:
		sketch_tool.active = true
		sketch_tool.pressure = pressed * max_size

	if sketch_tool.just_ended:
		var stroke: CassieInputStroke = sketch_tool.last_stroke
		if stroke != null and stroke.get_sample_count() >= 2:
			stroke_completed.emit(stroke)
		sketch_tool.clear_just_ended()
