extends SceneTree

# Numerical correctness bench for the harmonic deform path. Both shapes
# drive the bound mover via a uniform-translation BC — the harmonic
# extension of a constant field IS the constant field for any subset of
# pinned boundary verts (gradient zero satisfies the free-edge Neumann
# automatically), so the bench gates pass even though
# CassieCurvenetExtractor only pins ~16 of 40 perimeter verts on the
# 10x10 grid. Different per-shape axes (Shape A +X, Shape B +Y) exercise
# distinct components of the float3 multi-RHS upload — a per-axis
# stride/byte-order regression would show in only one shape.
#
# Both gates print PASS/FAIL. Runs whichever solve path the harmonic
# build picked (GPU Jacobi3 when an RD is up, CPU PCG fallback otherwise);
# divergence between the two surfaces as a precision regression.

const SHAPE_A_QUADS := 10
const SHAPE_A_SHIFT := Vector3(1.0, 0.0, 0.0)   # +X identity translation
const SHAPE_A_TOL := 1e-3

const SHAPE_B_QUADS := 10
const SHAPE_B_SHIFT := Vector3(0.0, 0.5, 0.0)   # +Y identity translation
const SHAPE_B_TOL := 1e-3

# Shape C — uniform rotation of every knot about world Y by π/4. The
# slerp/lerp interp gives every sample the same rotation; the harmonic
# solve at the boundary lands the verts at R·rest. Tolerance is looser
# (1e-2) than the translation gates because of fp32 PCG drift on a
# non-constant BC + slerp drift along curves.
const SHAPE_C_QUADS := 10
const SHAPE_C_ANGLE := PI / 4.0
const SHAPE_C_AXIS := Vector3(0.0, 1.0, 0.0)
const SHAPE_C_TOL := 1e-2

# Two shapes × (rest + deformed) = 4 distinct meshes in the export glb, plus
# 4 sets of knot gizmos. Both deltas are uniform translations on different
# axes — the harmonic of a constant field is the constant field for any BC
# coverage (gradient is zero so the free-edge Neumann is satisfied). Picking
# different axes per shape exercises distinct components of the float3 RHS
# so a per-axis upload regression would show in only one of the two.


func _init() -> void:
	print("=== Analytic deform correctness bench ===")
	# Collect the four meshes (rest + deformed × two shapes) into one
	# Node3D, each at its own translation, then export the whole thing
	# as a single combined glb the user can open in Blender to eyeball
	# all four side-by-side. Each shape also exports a "knot gizmo" mesh
	# — an asymmetric box per knot, sized + rotated + translated by the
	# knot's transform so all three components are visually inspectable.
	var root := Node3D.new()
	var result_a := _run_shape_a()
	var result_b := _run_shape_b()
	var result_c := _run_shape_c()
	# 3x2 layout: rows are shapes, columns are rest vs deformed.
	# Grid mesh spans 0..10 in XZ; spacing of 40 clears with breathing
	# room so all 6 meshes are visually distinct.
	_add_to_root(root, result_a["rest_mesh"],     Vector3(  0, 0,   0), "shape_a_rest")
	_add_to_root(root, result_a["deformed_mesh"], Vector3( 40, 0,   0), "shape_a_deformed")
	_add_to_root(root, result_b["rest_mesh"],     Vector3(  0, 0,  40), "shape_b_rest")
	_add_to_root(root, result_b["deformed_mesh"], Vector3( 40, 0,  40), "shape_b_deformed")
	_add_to_root(root, result_c["rest_mesh"],     Vector3(  0, 0,  80), "shape_c_rest")
	_add_to_root(root, result_c["deformed_mesh"], Vector3( 40, 0,  80), "shape_c_deformed")
	# Knot gizmos at the same offsets. Box size is ~10% of the grid edge
	# so the gizmos read as discrete shapes without burying the surface.
	_add_to_root(root, _build_knot_gizmos(result_a["rest_knots"],     0.3), Vector3(  0, 0,   0), "shape_a_rest_knots")
	_add_to_root(root, _build_knot_gizmos(result_a["deformed_knots"], 0.3), Vector3( 40, 0,   0), "shape_a_deformed_knots")
	_add_to_root(root, _build_knot_gizmos(result_b["rest_knots"],     0.3), Vector3(  0, 0,  40), "shape_b_rest_knots")
	_add_to_root(root, _build_knot_gizmos(result_b["deformed_knots"], 0.3), Vector3( 40, 0,  40), "shape_b_deformed_knots")
	_add_to_root(root, _build_knot_gizmos(result_c["rest_knots"],     0.3), Vector3(  0, 0,  80), "shape_c_rest_knots")
	_add_to_root(root, _build_knot_gizmos(result_c["deformed_knots"], 0.3), Vector3( 40, 0,  80), "shape_c_deformed_knots")
	_write_glb(root, "deformed_analytic.glb")
	print("")
	print("SUMMARY:")
	print("  Shape A (uniform +X translation): %s" % ("PASS" if result_a["ok"] else "FAIL"))
	print("  Shape B (uniform +Y translation): %s" % ("PASS" if result_b["ok"] else "FAIL"))
	print("  Shape C (uniform Y rotation π/4): %s" % ("PASS" if result_c["ok"] else "FAIL"))
	if not (result_a["ok"] and result_b["ok"] and result_c["ok"]):
		quit(1)
	else:
		quit()


func _add_to_root(p_root : Node3D, p_mesh : ArrayMesh, p_offset : Vector3, p_name : String) -> void:
	if p_mesh == null:
		return
	var inst := MeshInstance3D.new()
	inst.mesh = p_mesh
	inst.name = p_name
	inst.transform.origin = p_offset
	p_root.add_child(inst)
	inst.owner = p_root


func _write_glb(p_root : Node3D, p_out_path : String) -> void:
	var doc := GLTFDocument.new()
	var state := GLTFState.new()
	var err_a : int = doc.append_from_scene(p_root, state)
	var err_b : int = doc.write_to_filesystem(state, p_out_path)
	if err_a == OK and err_b == OK:
		print("wrote: %s" % ProjectSettings.globalize_path(p_out_path))
	else:
		print("glTF export errors: append=%d write=%d" % [err_a, err_b])


# Shape A — uniform +X translation. Tests the x-component of the float3
# multi-RHS solve. Identity on partial BC coverage because the harmonic
# extension of a constant is constant.
func _run_shape_a() -> Dictionary:
	print("\n--- Shape A: flat grid + uniform +X translation ---")
	var rest_mesh := _make_grid_mesh(SHAPE_A_QUADS)
	var patch := CassieSurfacePatch.new()
	patch.set_mesh(rest_mesh)
	var cn := CassieCurvenetExtractor.extract(patch, 200)
	if cn == null:
		print("  FAIL: curvenet extraction returned null")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": [], "deformed_knots": []}
	var mover := CassieProfileMover.new()
	mover.bind(patch, cn)
	if not mover.is_harmonic_ready():
		print("  FAIL: harmonic_ready=false after bind")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": [], "deformed_knots": []}
	print("  bound: %d verts, %d interior, %d boundary" %
			[patch.get_vertex_count(), mover.get_interior_count(),
			 mover.get_boundary_count()])

	var knots = cn.get_knots()
	var rest_knots : Array = []
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		rest_knots.append(k.get_rest_pose_transform())
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		var rest : Transform3D = k.get_rest_pose_transform()
		rest.origin += SHAPE_A_SHIFT
		k.set_rest_pose_transform(rest)
	var deformed_knots : Array = []
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		deformed_knots.append(k.get_rest_pose_transform())

	var t0 : int = Time.get_ticks_usec()
	var deformed : ArrayMesh = mover.deform()
	var dt_ms : float = (Time.get_ticks_usec() - t0) / 1000.0
	print("  deform: %.2f ms" % dt_ms)
	if deformed == null:
		print("  FAIL: deform returned null")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": rest_knots, "deformed_knots": deformed_knots}

	var arrays : Array = deformed.surface_get_arrays(0)
	var out : PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var max_err : float = 0.0
	for i in range(out.size()):
		var rest_v : Vector3 = patch.get_vertex_position(i)
		var expected : Vector3 = rest_v + SHAPE_A_SHIFT
		var err : float = out[i].distance_to(expected)
		if err > max_err:
			max_err = err
	print("  max ||v - expected||: %f" % max_err)
	print("  gate: < %f" % SHAPE_A_TOL)
	return {"ok": max_err < SHAPE_A_TOL,
			"rest_mesh": rest_mesh,
			"deformed_mesh": deformed,
			"rest_knots": rest_knots,
			"deformed_knots": deformed_knots}


# Shape B — uniform translation. With all knots moved by the same shift,
# the harmonic extension is the constant function, so every interior
# vert displaces by exactly the shift. Hits the same code path the
# production deform uses with whatever real fixture is loaded.
func _run_shape_b() -> Dictionary:
	print("\n--- Shape B: identity translation on a flat grid ---")
	var rest_mesh := _make_grid_mesh(SHAPE_B_QUADS)
	var patch := CassieSurfacePatch.new()
	patch.set_mesh(rest_mesh)
	var cn := CassieCurvenetExtractor.extract(patch, 200)
	if cn == null:
		print("  FAIL: curvenet extraction returned null")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": [], "deformed_knots": []}
	var mover := CassieProfileMover.new()
	mover.bind(patch, cn)
	if not mover.is_harmonic_ready():
		print("  FAIL: harmonic_ready=false after bind")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": [], "deformed_knots": []}
	print("  bound: %d verts, %d interior, %d boundary" %
			[patch.get_vertex_count(), mover.get_interior_count(),
			 mover.get_boundary_count()])

	var knots = cn.get_knots()
	var rest_knots : Array = []
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		rest_knots.append(k.get_rest_pose_transform())
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		var rest : Transform3D = k.get_rest_pose_transform()
		rest.origin += SHAPE_B_SHIFT
		k.set_rest_pose_transform(rest)
	var deformed_knots : Array = []
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		deformed_knots.append(k.get_rest_pose_transform())

	var t0 : int = Time.get_ticks_usec()
	var deformed : ArrayMesh = mover.deform()
	var dt_ms : float = (Time.get_ticks_usec() - t0) / 1000.0
	print("  deform: %.2f ms" % dt_ms)
	if deformed == null:
		print("  FAIL: deform returned null")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": rest_knots, "deformed_knots": deformed_knots}

	var arrays : Array = deformed.surface_get_arrays(0)
	var out : PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var max_err : float = 0.0
	for i in range(out.size()):
		var rest_v : Vector3 = patch.get_vertex_position(i)
		var expected : Vector3 = rest_v + SHAPE_B_SHIFT
		var err : float = out[i].distance_to(expected)
		if err > max_err:
			max_err = err
	print("  max ||v - expected||: %f" % max_err)
	print("  gate: < %f" % SHAPE_B_TOL)
	return {"ok": max_err < SHAPE_B_TOL,
			"rest_mesh": rest_mesh,
			"deformed_mesh": deformed,
			"rest_knots": rest_knots,
			"deformed_knots": deformed_knots}


# Shape C — rotate every knot by SHAPE_C_ANGLE about world Y. Every
# vertex (x, y, z) is expected to land at R·(x, y, z) for the same R
# applied uniformly. Validates the ENG-65 phase 1 rotation pickup
# (knot Transform3D delta + slerp/lerp along curve + boundary basis
# compose). Tolerance is 1e-2 (vs 1e-3 for translation) — accounts
# for fp32 PCG drift on a non-constant BC + slerp drift at curve
# midpoints.
func _run_shape_c() -> Dictionary:
	print("\n--- Shape C: uniform Y rotation by π/4 ---")
	var rest_mesh := _make_grid_mesh(SHAPE_C_QUADS)
	var patch := CassieSurfacePatch.new()
	patch.set_mesh(rest_mesh)
	var cn := CassieCurvenetExtractor.extract(patch, 200)
	if cn == null:
		print("  FAIL: curvenet extraction returned null")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": [], "deformed_knots": []}
	var mover := CassieProfileMover.new()
	mover.bind(patch, cn)
	if not mover.is_harmonic_ready():
		print("  FAIL: harmonic_ready=false after bind")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": [], "deformed_knots": []}
	print("  bound: %d verts, %d interior, %d boundary" %
			[patch.get_vertex_count(), mover.get_interior_count(),
			 mover.get_boundary_count()])

	# Build the world-space rotation R; apply to every knot's
	# rest_pose_transform via T_curr = R * T_bind so the basis carries
	# R and the origin rotates with it. deform()'s knot_delta_xform =
	# T_curr * T_bind^-1 then collapses to pure (R, 0).
	var R := Basis(SHAPE_C_AXIS, SHAPE_C_ANGLE)
	var knots = cn.get_knots()
	var rest_knots : Array = []
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		rest_knots.append(k.get_rest_pose_transform())
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		var rest : Transform3D = k.get_rest_pose_transform()
		var new_xform : Transform3D
		new_xform.basis = R * rest.basis
		new_xform.origin = R * rest.origin
		k.set_rest_pose_transform(new_xform)
	var deformed_knots : Array = []
	for i in range(knots.size()):
		var k = knots[i]
		if k == null:
			continue
		deformed_knots.append(k.get_rest_pose_transform())

	var t0 : int = Time.get_ticks_usec()
	var deformed : ArrayMesh = mover.deform()
	var dt_ms : float = (Time.get_ticks_usec() - t0) / 1000.0
	print("  deform: %.2f ms" % dt_ms)
	if deformed == null:
		print("  FAIL: deform returned null")
		return {"ok": false, "rest_mesh": rest_mesh, "deformed_mesh": null,
				"rest_knots": rest_knots, "deformed_knots": deformed_knots}

	var arrays : Array = deformed.surface_get_arrays(0)
	var out : PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var max_err : float = 0.0
	for i in range(out.size()):
		var rest_v : Vector3 = patch.get_vertex_position(i)
		var expected : Vector3 = R * rest_v
		var err : float = out[i].distance_to(expected)
		if err > max_err:
			max_err = err
	print("  max ||v - R·rest||: %f" % max_err)
	print("  gate: < %f" % SHAPE_C_TOL)
	return {"ok": max_err < SHAPE_C_TOL,
			"rest_mesh": rest_mesh,
			"deformed_mesh": deformed,
			"rest_knots": rest_knots,
			"deformed_knots": deformed_knots}


func _make_grid_mesh(p_quads : int) -> ArrayMesh:
	var n : int = p_quads + 1
	var verts := PackedVector3Array()
	verts.resize(n * n)
	for z in range(n):
		for x in range(n):
			verts[z * n + x] = Vector3(float(x), 0.0, float(z))
	var idx := PackedInt32Array()
	idx.resize(p_quads * p_quads * 6)
	var k : int = 0
	for z in range(p_quads):
		for x in range(p_quads):
			var a : int = z * n + x
			var b : int = z * n + (x + 1)
			var c : int = (z + 1) * n + x
			var d : int = (z + 1) * n + (x + 1)
			idx[k]     = a
			idx[k + 1] = b
			idx[k + 2] = c
			idx[k + 3] = c
			idx[k + 4] = b
			idx[k + 5] = d
			k += 6
	return _build_mesh(verts, idx)


func _make_cube_mesh() -> ArrayMesh:
	var verts := PackedVector3Array()
	verts.resize(8)
	verts[0] = Vector3(0, 0, 0)
	verts[1] = Vector3(1, 0, 0)
	verts[2] = Vector3(0, 1, 0)
	verts[3] = Vector3(1, 1, 0)
	verts[4] = Vector3(0, 0, 1)
	verts[5] = Vector3(1, 0, 1)
	verts[6] = Vector3(0, 1, 1)
	verts[7] = Vector3(1, 1, 1)
	var idx := PackedInt32Array([
		0, 2, 1, 1, 2, 3,    # -z
		4, 5, 6, 5, 7, 6,    # +z
		0, 4, 2, 2, 4, 6,    # -x
		1, 3, 5, 3, 7, 5,    # +x
		0, 1, 4, 1, 5, 4,    # -y
		2, 6, 3, 3, 6, 7,    # +y
	])
	return _build_mesh(verts, idx)


# Asymmetric box per knot: elongated along X (1.0) so rotation is
# visually obvious, half-height in Y (0.5), shallow in Z (0.25). The
# box is multiplied by p_gizmo_size in local space then placed by the
# knot's Transform3D — origin = translation, basis = rotation+scale.
# 8 verts / 12 tris per knot; 100 knots = 800 verts total. Trivial
# render cost in Blender.
func _build_knot_gizmos(p_transforms : Array, p_gizmo_size : float) -> ArrayMesh:
	if p_transforms.is_empty():
		return null
	var s : float = p_gizmo_size
	var base_verts : Array = [
		Vector3(-0.5,  -0.25, -0.125) * s,
		Vector3( 0.5,  -0.25, -0.125) * s,
		Vector3(-0.5,   0.25, -0.125) * s,
		Vector3( 0.5,   0.25, -0.125) * s,
		Vector3(-0.5,  -0.25,  0.125) * s,
		Vector3( 0.5,  -0.25,  0.125) * s,
		Vector3(-0.5,   0.25,  0.125) * s,
		Vector3( 0.5,   0.25,  0.125) * s,
	]
	var box_tris : Array = [
		0, 2, 1, 1, 2, 3,    # -z
		4, 5, 6, 5, 7, 6,    # +z
		0, 4, 2, 2, 4, 6,    # -x
		1, 3, 5, 3, 7, 5,    # +x
		0, 1, 4, 1, 5, 4,    # -y
		2, 6, 3, 3, 6, 7,    # +y
	]
	var verts := PackedVector3Array()
	var idx := PackedInt32Array()
	for t in p_transforms:
		var base : int = verts.size()
		for bv in base_verts:
			verts.append((t as Transform3D) * bv)
		for ti in box_tris:
			idx.append(base + ti)
	return _build_mesh(verts, idx)


func _build_mesh(p_verts : PackedVector3Array, p_idx : PackedInt32Array) -> ArrayMesh:
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = p_verts
	arrays[Mesh.ARRAY_INDEX] = p_idx
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh
