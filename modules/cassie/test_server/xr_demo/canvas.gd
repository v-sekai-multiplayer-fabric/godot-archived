# Copyright (c) 2026 K. S. Ernest (iFire) Lee
# SPDX-License-Identifier: MIT
#
# Beautified-mesh holder for the CASSIE XR demo. Receives ArrayMesh updates
# from XRSketchController whenever a stroke finishes beautify + triangulate
# and a cycle is detected in the sketch graph.

class_name BeautifiedCanvas extends MeshInstance3D


func _ready() -> void:
	if mesh == null:
		mesh = ArrayMesh.new()


func update_mesh(p_mesh: Mesh) -> void:
	mesh = p_mesh
