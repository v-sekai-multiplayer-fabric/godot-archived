# Copyright (c) 2026 K. S. Ernest (iFire) Lee
# SPDX-License-Identifier: MIT
#
# CurvenetManipulators wires CassieSurfacePatch + CassieCurvenetExtractor +
# CassieProfileMover together with per-knot gizmo nodes. Drives the Path A
# (imported-mesh-edit) and Path B (stroke-built-mesh-edit) edit loops the
# xr_demo Pose/Edit-mode toggle switches between.
#
# Public surface used by other demo nodes:
#   - @export base_mesh: assign at editor time to enter Path A.
#   - adopt_mesh(ArrayMesh): swap the bound mesh at runtime (Path B handover).
#   - set_knot_transform_world(knot_idx, Transform3D): move a single knot
#     and refresh the deformed display. Suitable for XR pinch driving.
#   - set_pose_mode(bool): mode toggle hook for the UI panel.

extends Node3D

@export var base_mesh: Mesh
@export var target_curve_count: int = 200
@export var deformed_mesh_child: NodePath
@export var gizmo_parent: NodePath
# When set, _ready loads the resource at this res:// or absolute path and
# adopts the first Mesh it finds. Wins over base_mesh when both set.
# Supports .glb (via Godot's runtime glTF loader), .tres / .res / .mesh
# (native Godot resources). OBJ requires the editor importer; runtime
# .obj loading is deferred (DiffCloth-style parser).
@export var startup_mesh_path: String = ""
# Quest builds restrict ResourceLoader to res:// paths. Set this false in
# desktop builds to allow absolute paths.
@export var restrict_to_res_paths: bool = true

var _patch: CassieSurfacePatch
var _curvenet: CassieCurvenet
var _mover: CassieProfileMover
var _deformed_mesh_node: MeshInstance3D
var _gizmo_parent_node: Node3D
var _gizmos: Array[Node3D] = []
var _pose_mode: bool = false


func _ready() -> void:
	_deformed_mesh_node = get_node_or_null(deformed_mesh_child) as MeshInstance3D
	if _deformed_mesh_node == null:
		_deformed_mesh_node = MeshInstance3D.new()
		_deformed_mesh_node.name = "DeformedMesh"
		add_child(_deformed_mesh_node)
	_gizmo_parent_node = get_node_or_null(gizmo_parent) as Node3D
	if _gizmo_parent_node == null:
		_gizmo_parent_node = Node3D.new()
		_gizmo_parent_node.name = "KnotGizmos"
		add_child(_gizmo_parent_node)
	if startup_mesh_path != "":
		if not load_from_path(startup_mesh_path):
			push_warning("[CurvenetManipulators] failed to load %s; falling back to base_mesh" %
				startup_mesh_path)
			if base_mesh != null:
				adopt_mesh(base_mesh)
	elif base_mesh != null:
		adopt_mesh(base_mesh)


# Runtime mesh import. Returns true on success. Accepts a res:// path or
# an absolute path (gated by restrict_to_res_paths so Quest builds don't
# probe the filesystem outside the project).
func load_from_path(path: String) -> bool:
	if path.is_empty():
		return false
	if restrict_to_res_paths and not path.begins_with("res://"):
		push_warning("[CurvenetManipulators] absolute paths blocked; set restrict_to_res_paths = false to allow")
		return false
	if not ResourceLoader.exists(path):
		push_warning("[CurvenetManipulators] no resource at %s" % path)
		return false
	var resource: Resource = ResourceLoader.load(path)
	if resource == null:
		return false
	var mesh: Mesh = _extract_first_mesh(resource)
	if mesh == null:
		push_warning("[CurvenetManipulators] no Mesh inside %s" % path)
		return false
	adopt_mesh(mesh)
	return true


# Pull a Mesh out of either a direct Mesh resource or a PackedScene
# (glTF loads as a PackedScene whose root has MeshInstance3D children).
func _extract_first_mesh(resource: Resource) -> Mesh:
	if resource is Mesh:
		return resource as Mesh
	if resource is PackedScene:
		var scene: Node = (resource as PackedScene).instantiate()
		if scene == null:
			return null
		var mesh := _find_mesh_in_subtree(scene)
		scene.queue_free()
		return mesh
	return null


func _find_mesh_in_subtree(node: Node) -> Mesh:
	if node is MeshInstance3D:
		var mi := node as MeshInstance3D
		if mi.mesh != null:
			return mi.mesh
	for child in node.get_children():
		var found := _find_mesh_in_subtree(child)
		if found != null:
			return found
	return null


func adopt_mesh(mesh: Mesh) -> void:
	# Path A entry point (called from editor via base_mesh) and Path B
	# handover (called by xr_sketch_controller when a stroke-built mesh
	# becomes the new edit target).
	if mesh == null:
		return
	_patch = CassieSurfacePatch.new()
	_patch.set_mesh(mesh)
	_curvenet = CassieCurvenetExtractor.extract(_patch, target_curve_count)
	if _curvenet == null:
		return
	_mover = CassieProfileMover.new()
	_mover.bind(_patch, _curvenet)
	_refresh_display()
	_rebuild_gizmos()


func set_pose_mode(enabled: bool) -> void:
	_pose_mode = enabled
	if _curvenet != null:
		_curvenet.set_mode(
			CassieCurvenet.MODE_POSE if enabled else CassieCurvenet.MODE_EDIT)
	# Show gizmos only in pose mode — edit mode uses the existing stroke UI.
	if _gizmo_parent_node != null:
		_gizmo_parent_node.visible = enabled


func set_knot_transform_world(knot_idx: int, t: Transform3D) -> void:
	if _curvenet == null or _mover == null:
		return
	if not _curvenet.set_knot_transform(knot_idx, t):
		return
	_curvenet.compute_orientations()
	_refresh_display()
	_refresh_gizmo_positions()


# ── Topology ops surfaced for Edit-mode UI ───────────────────────────────

func add_curve(curve: CassieFinalStroke, start_idx: int, end_idx: int) -> int:
	if _curvenet == null:
		return -1
	var idx := _curvenet.add_curve(curve, start_idx, end_idx)
	if idx >= 0 and _mover != null and _patch != null:
		_mover.bind(_patch, _curvenet)
		_refresh_display()
	return idx


func delete_curve(curve_idx: int) -> bool:
	if _curvenet == null or not _curvenet.delete_curve(curve_idx):
		return false
	if _mover != null and _patch != null:
		_mover.bind(_patch, _curvenet)
		_refresh_display()
	return true


func replace_curve(curve_idx: int, new_curve: CassieFinalStroke) -> bool:
	if _curvenet == null or not _curvenet.replace_curve(curve_idx, new_curve):
		return false
	if _mover != null and _patch != null:
		_mover.bind(_patch, _curvenet)
		_refresh_display()
	return true


# ── Internal display helpers ─────────────────────────────────────────────

func _refresh_display() -> void:
	if _mover == null or _deformed_mesh_node == null:
		return
	var deformed := _mover.deform()
	if deformed != null:
		_deformed_mesh_node.mesh = deformed


func _rebuild_gizmos() -> void:
	if _gizmo_parent_node == null or _curvenet == null:
		return
	for child in _gizmos:
		if is_instance_valid(child):
			child.queue_free()
	_gizmos.clear()
	var knots := _curvenet.get_knots()
	var gizmo_mesh := SphereMesh.new()
	gizmo_mesh.radius = 0.015
	gizmo_mesh.height = 0.03
	for i in range(knots.size()):
		var knot: CassieCurvenetKnot = knots[i]
		if knot == null:
			continue
		var g := MeshInstance3D.new()
		g.name = "Knot_%d" % i
		g.mesh = gizmo_mesh
		g.transform = knot.get_rest_pose_transform()
		_gizmo_parent_node.add_child(g)
		_gizmos.append(g)
	_gizmo_parent_node.visible = _pose_mode


func _refresh_gizmo_positions() -> void:
	if _curvenet == null:
		return
	var knots := _curvenet.get_knots()
	for i in range(_gizmos.size()):
		if i >= knots.size():
			break
		var knot: CassieCurvenetKnot = knots[i]
		if knot != null and is_instance_valid(_gizmos[i]):
			_gizmos[i].transform = knot.get_rest_pose_transform()
