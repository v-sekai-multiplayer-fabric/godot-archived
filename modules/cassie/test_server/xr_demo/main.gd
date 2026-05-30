# Copyright (c) 2026 K. S. Ernest (iFire) Lee
# SPDX-License-Identifier: MIT
#
# Boot script for the CASSIE XR demo. Initializes OpenXR if available,
# then hands control to the scene tree.

extends Node3D


func _ready() -> void:
	var xr: XRInterface = XRServer.find_interface("OpenXR")
	if xr != null and xr.is_initialized():
		print("[CassieXR] OpenXR initialized")
		DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
		get_viewport().use_xr = true
	else:
		print("[CassieXR] running in flatscreen mode (no XR)")
