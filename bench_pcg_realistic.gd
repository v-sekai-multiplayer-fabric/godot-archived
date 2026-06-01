extends SceneTree

# bench_pcg_realistic.gd — realistic-size Jacobi-PCG bench on CASSIE's
# harmonic deform pipeline.
#
# Invoke:
#   bin/godot.windows.editor.double.x86_64.console.exe \
#       --rendering-driver vulkan \
#       --script bench_pcg_realistic.gd <mesh.glb>
#
# What it does:
#   1. Loads <mesh.glb> via ResourceLoader, walks the scene for the
#      first MeshInstance3D's ArrayMesh.
#   2. Wraps it in a CassieSurfacePatch.
#   3. Auto-extracts a CassieCurvenet from the mesh's feature edges
#      via CassieCurvenetExtractor.extract (ENG-42, Step 1.0) — the
#      curves lie ON the surface by construction so the cut-cell
#      harmonic state actually builds a non-trivial partition.
#   4. Binds the mover and reports interior/boundary partition.
#   5. Runs deform() once on CPU; calls
#      CassieProfileMover.benchmark_gpu_pcg_solve (synthetic) for the
#      GPU per-iter cost reference.
#
# CC-BY attribution for the test mesh (test_mesh.glb):
#   model:   Stylized Humanoid Base Mesh - Female -Rigged-
#   uid:     cf4e4095eaca42078a15c692bf44f604
#   author:  noisychain
#   license: CC Attribution (CC-BY)
#   source:  https://sketchfab.com/3d-models/cf4e4095eaca42078a15c692bf44f604
#
# test_mesh.glb is gitignored (binary content; see .gitignore line
# referencing this script). To regenerate from a fresh clone:
#
#   Prereq: chibifire-blender-mcp addon enabled in Blender, Sketchfab
#   integration on, valid API key. Then via execute_blender_code:
#
#     # Clear scene WITHOUT factory_reset — factory_reset wipes addon
#     # preferences and forces the user to re-enter the Sketchfab API
#     # key. Iterate objects/meshes instead.
#     for o in list(bpy.data.objects):
#         bpy.data.objects.remove(o, do_unlink=True)
#     for m in list(bpy.data.meshes):
#         bpy.data.meshes.remove(m)
#
#     # download + import (uses mcp__blender__download_sketchfab_model
#     # internally, target_size in meters):
#     download_sketchfab_model("cf4e4095eaca42078a15c692bf44f604",
#                              target_size=1.7)
#     # select only the body sub-mesh; triangulate; export:
#     body = bpy.data.objects["Object_157"]
#     bpy.ops.object.select_all(action='DESELECT')
#     body.select_set(True)
#     bpy.context.view_layer.objects.active = body
#     bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
#     bpy.ops.object.modifier_add(type='TRIANGULATE')
#     bpy.ops.object.modifier_apply(modifier="Triangulate")
#     bpy.ops.export_scene.gltf(
#         filepath="<repo>/test_mesh.glb",
#         export_format='GLB', use_selection=True,
#         export_animations=False, export_skins=False, export_morph=False)
#
#   Resulting fixture: 8,649 verts / 15,960 tris, ~305 KB.

var mesh_path : String


func _init():
	mesh_path = ""
	for arg in OS.get_cmdline_args():
		if arg.ends_with(".glb") or arg.ends_with(".gltf"):
			# Resolve relative paths against the current working
			# directory so the bench can be run from anywhere.
			if arg.is_absolute_path():
				mesh_path = arg
			else:
				mesh_path = arg.simplify_path()
			break
	if mesh_path.is_empty():
		print("usage: bench_pcg_realistic.gd <mesh.glb>")
		quit()
		return

	print("=== Bench: CASSIE harmonic deform on realistic mesh ===")
	print("mesh: %s" % mesh_path)

	var mesh := _load_array_mesh(mesh_path)
	if mesh == null:
		print("FAIL: no ArrayMesh in scene")
		quit()
		return

	var arrays : Array = mesh.surface_get_arrays(0)
	var verts : PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var faces : PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	print("verts=%d  triangles=%d" % [verts.size(), faces.size() / 3])

	# Wrap as a CassieSurfacePatch — internal storage matches
	# (Vector3[] + int[]) directly.
	var patch := CassieSurfacePatch.new()
	patch.set_mesh(mesh)

	# Auto-extract a curvenet from the mesh's feature edges (ENG-42,
	# Step 1.0). The extractor scores per-edge by dihedral angle +
	# discrete mean curvature, traces feature polylines, and fits
	# Curve3Ds to them. Output curves lie ON the surface by
	# construction — they're traced from existing mesh edges — so the
	# bind() boundary partition is non-trivial without needing a
	# hand-authored sketch curve.
	#
	# target_curve_count=200 matches the extractor's scale-invariant
	# target (50–500 curves regardless of mesh size).
	var aabb := _recompute_aabb(verts)
	print("recomputed AABB: pos=%v  size=%v  (mesh.get_aabb()=%v..%v)" % [
			aabb.position, aabb.size,
			mesh.get_aabb().position, mesh.get_aabb().size])

	var t_extract_us := Time.get_ticks_usec()
	var curvenet : CassieCurvenet = CassieCurvenetExtractor.extract(
			patch, 200, 1e-3, 1e-2, 0.0)
	var extract_ms : float = (Time.get_ticks_usec() - t_extract_us) / 1000.0
	print("curvenet extract: %.3f ms  curve_count=%d" % [extract_ms,
			curvenet.get_curve_count() if curvenet != null else -1])

	# Bind + deform on CPU. CassieProfileMover currently routes solve()
	# through cassie_pcg::solve_sparse — the GPU integration (task #56)
	# is what this bench validates we should ship.
	var mover := CassieProfileMover.new()
	var t_bind_us := Time.get_ticks_usec()
	mover.bind(patch, curvenet)
	print("bind: %.3f ms  bound=%s" % [(Time.get_ticks_usec() - t_bind_us) / 1000.0,
			str(mover.is_bound())])
	print("  vertex_count=%d  interior=%d  boundary=%d" % [
			mover.get_vertex_count(),
			mover.get_interior_count(),
			mover.get_boundary_count(),
	])

	if not mover.is_harmonic_ready():
		# The synthetic curve through the bounding box doesn't lie on
		# the mesh surface — for character meshes the curve needs to
		# follow geometry. Fall back to a procedural subdivided plane
		# (~10k verts) where the centre-line curve does lie on the
		# surface and produces a real interior/boundary partition.
		print("harmonic state not ready on %s — falling back to procedural plane" % mesh_path)
		mover = _build_procedural_plane_mover(100)
		if mover == null or not mover.is_harmonic_ready():
			print("FAIL: procedural fallback also failed")
			quit()
			return
		print("  fallback: vertex_count=%d  interior=%d  boundary=%d" % [
				mover.get_vertex_count(),
				mover.get_interior_count(),
				mover.get_boundary_count(),
		])

	# Phase 1 of the block-solve plan — connected-components diagnostic
	# on L_II. If the curvenet's feature curves form closed loops on the
	# surface, L_II partitions into disjoint blocks → smaller per-block
	# condition numbers → far fewer PCG iters per block. If
	# component_count == 1 the decomposition gives nothing.
	var comp := mover.count_interior_components()
	if comp.has("available") and bool(comp["available"]):
		print("L_II graph: %d interior verts, %d connected components" %
				[comp["interior_count"], comp["component_count"]])
		print("  largest=%d  smallest=%d" % [
				comp["largest_component"], comp["smallest_component"]])
		var sizes : PackedInt32Array = comp["sizes"]
		if sizes.size() > 0:
			sizes.sort()
			var p50 : int = sizes[sizes.size() / 2]
			var p90 : int = sizes[int(sizes.size() * 0.9)]
			print("  size p50=%d  p90=%d  max=%d" % [
					p50, p90, sizes[sizes.size() - 1]])

	# Real deform() wall time — the realtime gate. CPU path is ~18s; the
	# GPU Jacobi3 path now lives inside CassieProfileMoverHarmonic and
	# kicks in whenever a RenderingDevice is available.
	#
	# Apply a known, easy-to-reverse curvenet displacement: shift every
	# knot by +0.5 in X. Pure uniform translation is harmonic for any
	# BC coverage, so the deformed mesh should equal rest + (0.5, 0, 0)
	# exactly. The glb below exports BOTH meshes so Blender overlay =
	# drag the deformed by (-0.5, 0, 0) and check they match.
	#
	# Rotation BC is covered by Shape C in bench_pcg_analytic.gd. The
	# realistic bench stays translation-only until ENG-65 phase 1's
	# follow-on (per-vertex J applied to interior_detail) lands, since
	# rotation BC currently leaves un-rotated interior_detail in the
	# output → visible artifact at non-zero distance from origin.
	var rest_mesh : ArrayMesh = mover.get_bound_mesh()
	var test_shift : Vector3 = Vector3(0.5, 0.0, 0.0)
	var knots = curvenet.get_knots()
	for ki in range(knots.size()):
		var knot = knots[ki]
		if knot == null:
			continue
		var rest_xform : Transform3D = knot.get_rest_pose_transform()
		rest_xform.origin += test_shift
		knot.set_rest_pose_transform(rest_xform)
	var t0_deform : int = Time.get_ticks_usec()
	var deformed_mesh : ArrayMesh = mover.deform()
	var dt_deform_ms : float = (Time.get_ticks_usec() - t0_deform) / 1000.0
	print("Deform wall time: %.2f ms  (uniform +%s shift)" %
			[dt_deform_ms, str(test_shift)])
	if dt_deform_ms < 35.0:
		print("  REALTIME GATE: PASS (<35 ms)")
	else:
		print("  REALTIME GATE: FAIL (>=35 ms)")
	# Numerical check on the uniform-shift identity: every vertex should
	# be at rest_pos + test_shift.
	if deformed_mesh != null and rest_mesh != null:
		var ra : Array = rest_mesh.surface_get_arrays(0)
		var da : Array = deformed_mesh.surface_get_arrays(0)
		var rv : PackedVector3Array = ra[Mesh.ARRAY_VERTEX]
		var dv : PackedVector3Array = da[Mesh.ARRAY_VERTEX]
		var n : int = min(rv.size(), dv.size())
		var max_err : float = 0.0
		for vi in range(n):
			var expected : Vector3 = rv[vi] + test_shift
			var err : float = dv[vi].distance_to(expected)
			if err > max_err:
				max_err = err
		print("  identity error: max=%f  (gate: <0.001)" % max_err)
		if max_err < 0.001:
			print("  IDENTITY GATE: PASS")
		else:
			print("  IDENTITY GATE: FAIL")

	# Apples-to-apples CPU vs GPU on the REAL L_II this bound mover
	# already holds. compare_cpu_gpu_solve uses the same matrix + diag
	# preconditioner the deform path would use; only the RHS is
	# synthetic (sin pattern) so both paths have something non-trivial
	# to converge on.
	var cmp := mover.compare_cpu_gpu_solve(100)
	if cmp.has("available") and cmp["available"]:
		print("CPU vs GPU on real L_II (Ni=%d, nnz=%d):" % [cmp["ni"], cmp["nnz"]])
		print("  CPU: %.3f ms  (%d iters, residual=%f)" %
				[cmp["cpu_solve_ms"], cmp["cpu_iters"], cmp["cpu_residual"]])
		print("  GPU: %.3f ms  (%d fixed iters, ||r||²=%f)" %
				[cmp["gpu_solve_ms"], cmp["gpu_max_iter"], cmp["gpu_residual"]])
		print("  drift: max=%f  mean=%f" % [cmp["max_drift"], cmp["mean_drift"]])
	else:
		print("compare_cpu_gpu_solve unavailable: %s" %
				str(cmp.get("error", "no RD")))

	# Jacobi3 vs MAS3 on the same L_II — first MAS-PCG result. Both paths
	# drive the cg_pcg3 (float3) outer loop; only the per-iter
	# preconditioner step differs. MAS3 cross-RD-roundtrips r/z per iter
	# (cassie_slang_gpu and cassie_mas_gpu each create their own local
	# RD); the wall time captures that overhead honestly. Production
	# deform integration shares a single RD — paths to compare to once
	# that lands.
	#
	# max_iter = 200 balances:
	# - convergence: Jacobi3 needs ~743 iters; 200 gets the residual a
	#   third of the way down so we can SEE preconditioner effect
	# - Windows TDR (~2 s GPU work kill threshold): Jacobi3 single-list
	#   at ~500 µs/iter × 200 = 100 ms; MAS3 cross-RD at ~4.7 ms/iter
	#   × 200 = 940 ms. Both comfortably under TDR.
	var mas := mover.compare_jacobi_mas_solve(200)
	if mas.has("available") and bool(mas["available"]):
		print("Jacobi3 vs MAS3 on real L_II (Ni=%d, nnz=%d):" %
				[mas["ni"], mas["nnz"]])
		print("  Jacobi3: %.3f ms (||r||²=%f)" %
				[mas["jacobi3_ms"], mas["jacobi3_residual"]])
		print("  MAS3:    %.3f ms (||r||²=%f)" %
				[mas["mas3_ms"], mas["mas3_residual"]])
		print("  drift: max=%f  mean=%f" %
				[mas["max_drift"], mas["mean_drift"]])
		var ratio : float = (mas["mas3_ms"] / mas["jacobi3_ms"]) if mas["jacobi3_ms"] > 0.0 else 0.0
		print("  wall ratio (MAS3 / Jacobi3): %.2fx" % ratio)
	else:
		print("compare_jacobi_mas_solve unavailable: %s" %
				str(mas.get("error", "no RD")))

	# Export both rest + deformed in one glb so Blender can overlay
	# them. Both meshes are at origin in the glb — the rest stays where
	# the model is, the deformed mesh has the +0.5 X shift baked into
	# its vertices. To verify in Blender: select the deformed instance,
	# translate by (-0.5, 0, 0). It should overlay the rest mesh
	# exactly. Any visible offset is the GPU PCG residual error.
	if deformed_mesh != null and rest_mesh != null:
		var out_path := "deformed_gpu.glb"
		var doc := GLTFDocument.new()
		var state := GLTFState.new()
		var root := Node3D.new()
		var inst_rest := MeshInstance3D.new()
		inst_rest.mesh = rest_mesh
		inst_rest.name = "rest"
		root.add_child(inst_rest)
		inst_rest.owner = root
		var inst_def := MeshInstance3D.new()
		inst_def.mesh = deformed_mesh
		inst_def.name = "deformed_plus_x_0p5"
		root.add_child(inst_def)
		inst_def.owner = root
		var err_a : int = doc.append_from_scene(root, state)
		var err_b : int = doc.write_to_filesystem(state, out_path)
		if err_a == OK and err_b == OK:
			print("wrote: %s" % ProjectSettings.globalize_path(out_path))
			print("  to overlay in Blender: translate 'deformed_plus_x_0p5' by (-0.5, 0, 0)")
		else:
			print("glTF export errors: append=%d write=%d" % [err_a, err_b])

	quit()


func _load_array_mesh(p_path : String) -> ArrayMesh:
	# ResourceLoader.load wants the .glb to have a .import file from an
	# editor pass; under --script we don't have that. Use GLTFDocument
	# directly — it reads the .glb bytes and builds a runtime scene
	# graph with no import side effects.
	#
	# Register GLTFDocumentExtensionConvertImporterMesh so generate_scene
	# materializes regular MeshInstance3D + ArrayMesh nodes instead of
	# the ImporterMeshInstance3D + ImporterMesh shapes the raw glTF
	# pipeline produces.
	GLTFDocument.register_gltf_document_extension(
			GLTFDocumentExtensionConvertImporterMesh.new())

	var fa := FileAccess.open(p_path, FileAccess.READ)
	if fa == null:
		print("FileAccess.open failed for: %s" % p_path)
		return null
	print("file size: %d bytes" % fa.get_length())
	fa.close()

	var doc := GLTFDocument.new()
	var state := GLTFState.new()
	var err : int = doc.append_from_file(p_path, state)
	print("append_from_file err=%d" % err)
	if err != OK:
		return null
	var scene : Node = doc.generate_scene(state)
	if scene == null:
		print("generate_scene returned null")
		return null
	print("scene root: %s (%s)  child count=%d" %
			[scene.name, scene.get_class(), scene.get_child_count()])
	_dump_tree(scene, 0)
	var found := _find_mesh(scene)
	scene.queue_free()
	if found == null:
		print("no MeshInstance3D found in scene")
		return null
	print("found mesh: %s  surface_count=%d" % [found.get_class(), found.get_surface_count()])
	if found is ArrayMesh:
		return found as ArrayMesh
	# Wrap a non-ArrayMesh by copying surface 0.
	var copy := ArrayMesh.new()
	copy.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,
			(found as Mesh).surface_get_arrays(0))
	return copy


func _dump_tree(n : Node, depth : int) -> void:
	print("%s- %s (%s)" % ["  ".repeat(depth), n.name, n.get_class()])
	for c in n.get_children():
		_dump_tree(c, depth + 1)


# Recompute an AABB from raw vertex positions. The mesh's own AABB
# is the bind-pose volume on skinned meshes — stale after any rig
# operation, even after transforms are applied at export time, because
# glTF carries vertex positions as-is but the AABB metadata predates
# the rig collapse.
func _recompute_aabb(p_verts : PackedVector3Array) -> AABB:
	if p_verts.is_empty():
		return AABB()
	var lo : Vector3 = p_verts[0]
	var hi : Vector3 = p_verts[0]
	for v in p_verts:
		lo = lo.min(v)
		hi = hi.max(v)
	return AABB(lo, hi - lo)


# Procedural subdivided plane + centre-line curvenet — guaranteed to
# produce a non-trivial harmonic state. Used as a fallback when a real
# mesh fixture's bounding-box curve doesn't intersect any surface.
func _build_procedural_plane_mover(side : int) -> CassieProfileMover:
	var verts := PackedVector3Array()
	var faces := PackedInt32Array()
	for j in range(side + 1):
		for i in range(side + 1):
			verts.append(Vector3(float(i) - 0.5 * float(side),
					0.0, float(j) - 0.5 * float(side)))
	for j in range(side):
		for i in range(side):
			var v0 := j * (side + 1) + i
			var v1 := v0 + 1
			var v2 := v0 + (side + 1)
			var v3 := v2 + 1
			faces.append_array([v0, v2, v1, v1, v2, v3])

	var arrays : Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = verts
	arrays[Mesh.ARRAY_INDEX] = faces
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)

	var patch := CassieSurfacePatch.new()
	patch.set_mesh(mesh)

	# Curve along the x-axis at z=0 — lies exactly on the plane.
	var half := 0.5 * float(side)
	var curve := Curve3D.new()
	curve.add_point(Vector3(-half, 0.0, 0.0))
	curve.add_point(Vector3(half, 0.0, 0.0))
	var stroke := CassieFinalStroke.new()
	stroke.set_curve(curve)

	var curvenet := CassieCurvenet.new()
	var graph := {
		"curves": [stroke],
		"nodes": [
			{ "id": 0, "position": Vector3(-half, 0.0, 0.0),
					"incident_curve_ids": PackedInt32Array([0]) },
			{ "id": 1, "position": Vector3(half, 0.0, 0.0),
					"incident_curve_ids": PackedInt32Array([0]) },
		],
	}
	curvenet.build_from_graph(graph)
	curvenet.set_bound_patch(patch)

	var m := CassieProfileMover.new()
	m.bind(patch, curvenet)
	return m


func _find_mesh(n : Node) -> Mesh:
	if n is MeshInstance3D and (n as MeshInstance3D).mesh != null:
		return (n as MeshInstance3D).mesh
	# glTF runtime scenes use ImporterMeshInstance3D which holds an
	# ImporterMesh. Materialize the ArrayMesh via get_mesh().
	if n is ImporterMeshInstance3D:
		var im : ImporterMesh = (n as ImporterMeshInstance3D).mesh
		if im != null:
			return im.get_mesh()
	for child in n.get_children():
		var m := _find_mesh(child)
		if m != null:
			return m
	return null
