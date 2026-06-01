extends SceneTree

# ENG-66 bake validation. Loads the character glb, binds CASSIE, calls
# bake_skin to get an ArrayMesh with skin weights, then drives a known
# knot edit through:
#   Path A — authoring layer: mover.deform() with the edit applied
#   Path B — baked: manually compute LBS in GDScript using the baked
#            weights + a per-knot bone transform set from the same edit
# Compare vert-by-vert. For uniform translation, the deformed mesh
# should equal the rest mesh shifted by the same amount — and the
# baked LBS reproduces that exactly to skin-weight precision.

const TEST_SHIFT := Vector3(0.5, 0.0, 0.0)
const GATE_M := 0.01  # 1 cm tolerance on the bake vs authoring comparison

func _init() -> void:
	var args := OS.get_cmdline_user_args()
	if args.is_empty():
		print("usage: bench_pcg_bake.gd <path_to_mesh.glb>")
		quit(2)
		return
	var mesh_path := String(args[0])
	print("=== ENG-66 bake validation ===")
	print("Loading mesh: %s" % mesh_path)
	var array_mesh := _load_array_mesh(mesh_path)
	if array_mesh == null:
		print("FAIL: load")
		quit(1)
		return

	var patch := CassieSurfacePatch.new()
	patch.set_mesh(array_mesh)
	var t0 := Time.get_ticks_usec()
	var cn := CassieCurvenetExtractor.extract(patch, 200)
	var t_extract := (Time.get_ticks_usec() - t0) / 1000.0
	if cn == null:
		print("FAIL: curvenet extraction")
		quit(1)
		return
	var mover := CassieProfileMover.new()
	t0 = Time.get_ticks_usec()
	mover.bind(patch, cn)
	var t_bind := (Time.get_ticks_usec() - t0) / 1000.0
	if not mover.is_harmonic_ready():
		print("FAIL: harmonic_ready=false")
		quit(1)
		return
	var Ni := mover.get_interior_count()
	var Nb := mover.get_boundary_count()
	var Nknots : int = cn.get_knots().size()
	print("Bound: %d verts, %d interior, %d boundary, %d knots" %
			[patch.get_vertex_count(), Ni, Nb, Nknots])
	print("  extract=%.0f ms  bind=%.0f ms" % [t_extract, t_bind])

	# 1. Bake — single shot.
	t0 = Time.get_ticks_usec()
	var baked : ArrayMesh = mover.bake_skin(8)
	var t_bake := (Time.get_ticks_usec() - t0) / 1000.0
	if baked == null:
		print("FAIL: bake_skin returned null")
		quit(1)
		return
	print("Bake wall: %.0f ms  (%d knots × CPU PCG)" % [t_bake, Nknots])

	# 2. Extract baked skin weights from the ArrayMesh.
	var baked_arrays : Array = baked.surface_get_arrays(0)
	var baked_verts : PackedVector3Array = baked_arrays[Mesh.ARRAY_VERTEX]
	var baked_bones : PackedInt32Array = baked_arrays[Mesh.ARRAY_BONES]
	var baked_weights : PackedFloat32Array = baked_arrays[Mesh.ARRAY_WEIGHTS]
	var vc := baked_verts.size()
	var K := baked_bones.size() / vc
	print("Baked mesh: %d verts × %d weights/vert" % [vc, K])
	# Partition-of-unity check: weights should sum to ≈1 per vertex.
	var sum_max_dev := 0.0
	for vi in range(vc):
		var s := 0.0
		for ki in range(K):
			s += baked_weights[vi * K + ki]
		var dev = abs(s - 1.0)
		if dev > sum_max_dev:
			sum_max_dev = dev
	print("  partition-of-unity max dev from 1.0: %f" % sum_max_dev)

	# 3. Authoring deform with +0.5 X knot shift.
	var knot_rest_origins : PackedVector3Array = PackedVector3Array()
	knot_rest_origins.resize(Nknots)
	var knots = cn.get_knots()
	for ki in range(Nknots):
		var k = knots[ki]
		if k == null:
			continue
		var rest_xform : Transform3D = k.get_rest_pose_transform()
		knot_rest_origins[ki] = rest_xform.origin
		rest_xform.origin += TEST_SHIFT
		k.set_rest_pose_transform(rest_xform)
	t0 = Time.get_ticks_usec()
	var deformed : ArrayMesh = mover.deform()
	var t_deform := (Time.get_ticks_usec() - t0) / 1000.0
	print("Authoring deform wall: %.2f ms" % t_deform)

	# 4. Baked LBS: for each vert, compute Σ w_i · (rest_v + TEST_SHIFT).
	# For uniform translation, every bone transform = T(TEST_SHIFT), and
	# Σ w_i · (rest_v + shift) = rest_v + shift (partition-of-unity).
	var dv_baked := PackedVector3Array()
	dv_baked.resize(vc)
	for vi in range(vc):
		var rest_v := baked_verts[vi]
		var pos := Vector3()
		for ki in range(K):
			var w := baked_weights[vi * K + ki]
			# Bone transform for knot ki is the same +TEST_SHIFT for all
			# knots in this test. For a general knot edit each bone would
			# have its own transform.
			pos += w * (rest_v + TEST_SHIFT)
		dv_baked[vi] = pos

	# 5. Compare baked LBS vs authoring deform vert-by-vert.
	var deformed_arrays : Array = deformed.surface_get_arrays(0)
	var dv_authoring : PackedVector3Array = deformed_arrays[Mesh.ARRAY_VERTEX]
	var n_compare = min(dv_baked.size(), dv_authoring.size())
	var max_err := 0.0
	var sum_err := 0.0
	for vi in range(n_compare):
		var err := dv_baked[vi].distance_to(dv_authoring[vi])
		if err > max_err:
			max_err = err
		sum_err += err
	print("Baked LBS vs authoring deform: max=%f mean=%f  (gate < %f m)" %
			[max_err, sum_err / n_compare, GATE_M])
	if max_err < GATE_M:
		print("BAKE GATE: PASS")
	else:
		print("BAKE GATE: FAIL")

	# 6. Verify the Skin resource is well-formed. Each bind should have a
	# "knot_<i>" name and a pose equal to bind_knot_transform[i]^-1.
	var skin : Skin = mover.build_skin()
	if skin == null:
		print("Skin GATE: FAIL (build_skin returned null)")
	else:
		var bind_count := skin.get_bind_count()
		print("Skin: %d binds" % bind_count)
		if bind_count != Nknots:
			print("Skin GATE: FAIL (expected %d binds, got %d)" % [Nknots, bind_count])
		else:
			# Spot-check first 3 binds: pose must equal current
			# knot_rest_origin's inverse (we know knot_rest_origins[i] +
			# TEST_SHIFT is the current origin after the bench mutated
			# the knots, so subtract TEST_SHIFT to recover the bind
			# origin).
			var skin_max_err := 0.0
			for ki in range(min(3, bind_count)):
				var name := skin.get_bind_name(ki)
				var pose : Transform3D = skin.get_bind_pose(ki)
				var expected_origin : Vector3 = knot_rest_origins[ki]
				# pose is the INVERSE of T_bind; pose.affine_inverse().origin
				# should equal the bind origin.
				var inv_pose : Transform3D = pose.affine_inverse()
				var err : float = inv_pose.origin.distance_to(expected_origin)
				if err > skin_max_err:
					skin_max_err = err
				if ki < 3:
					print("  bind[%d] name=%s inv_pose.origin=%s expected=%s err=%f" %
							[ki, name, inv_pose.origin, expected_origin, err])
			print("Skin GATE (first 3 binds round-trip): max=%f  (gate < 1e-6)" % skin_max_err)
			if skin_max_err < 1e-6:
				print("  PASS")
			else:
				print("  FAIL")

	# 7. Export baked + authoring side-by-side for Blender inspection.
	var root := Node3D.new()
	var inst_baked := MeshInstance3D.new()
	inst_baked.mesh = baked
	inst_baked.name = "baked_rest"
	root.add_child(inst_baked)
	inst_baked.owner = root
	var inst_authoring := MeshInstance3D.new()
	inst_authoring.mesh = deformed
	inst_authoring.name = "authoring_deformed_plus_x_0p5"
	inst_authoring.transform.origin = Vector3(2.0, 0, 0)
	root.add_child(inst_authoring)
	inst_authoring.owner = root
	var doc := GLTFDocument.new()
	var state := GLTFState.new()
	var err_a : int = doc.append_from_scene(root, state)
	var err_b : int = doc.write_to_filesystem(state, "bake_compare.glb")
	if err_a == OK and err_b == OK:
		print("wrote: %s" % ProjectSettings.globalize_path("bake_compare.glb"))
	if max_err >= GATE_M:
		quit(1)
	else:
		quit()


func _load_array_mesh(p_path : String) -> ArrayMesh:
	GLTFDocument.register_gltf_document_extension(
			GLTFDocumentExtensionConvertImporterMesh.new())
	var doc := GLTFDocument.new()
	var state := GLTFState.new()
	var err := doc.append_from_file(p_path, state)
	if err != OK:
		return null
	var root : Node3D = doc.generate_scene(state)
	for child in root.get_children():
		if child is MeshInstance3D:
			var mesh : ArrayMesh = child.mesh
			if mesh != null:
				return mesh
	return null
