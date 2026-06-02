extends SceneTree

# Cycle-finder iteration harness.
#
# Run:
#   bin/godot.<...>.exe --headless --path modules/cassie/test_server \
#       -s modules/cassie/test_server/cycle_iter.gd
#
# Loads hat.json from thirdparty/cassie-data/raw_data, builds the planar
# arrangement via the C++ CassieSketchGraph::build_from_polylines, then
# runs a GDScript cycle finder so we can iterate the algorithm without
# rebuilding the engine. Compares against the upstream patch borders.

const RAW_DATA_PATH := "res://../../../thirdparty/cassie-data/raw_data/hat.json"


func _init() -> void:
	print("[CycleIter] Loading hat.json")
	var f := FileAccess.open(RAW_DATA_PATH, FileAccess.READ)
	if f == null:
		# Fallback to absolute path so we don't depend on resource paths.
		f = FileAccess.open("E:/multiplayer-fabric-godot/thirdparty/cassie-data/raw_data/hat.json", FileAccess.READ)
	if f == null:
		printerr("Cannot open hat.json")
		quit(1); return
	var data: Dictionary = JSON.parse_string(f.get_as_text())
	var strokes: Array = data.get("allSketchedStrokes", [])
	var patches: Array = data.get("allCreatedPatches", [])
	print("[CycleIter] strokes=", strokes.size(), "  alg_borders=", patches.size())

	var polylines: Array[PackedVector3Array] = []
	var poly_to_sid := PackedInt32Array()
	for s in strokes:
		var ctrl: Array = s.get("ctrlPts", [])
		var poly := _tessellate_curve(ctrl, 5, 2.0)
		if poly.size() >= 2:
			polylines.append(poly)
			poly_to_sid.push_back(int(s.get("id", -1)))

	var graph := CassieSketchGraph.new()
	var t0 := Time.get_ticks_usec()
	graph.build_from_polylines(polylines, graph.get_merge_epsilon())
	var build_us := Time.get_ticks_usec() - t0
	print("[CycleIter] graph: nodes=", graph.get_node_count(),
			"  edges=", graph.get_edge_count(),
			"  build=", build_us, "us")

	# Build adjacency once for the GDScript cycle finder.
	var idx := _build_index(graph)
	idx.poly_to_sid = poly_to_sid

	# --- C++ baseline ---
	var t1 := Time.get_ticks_usec()
	var cpp_cycles := graph.find_cycles()
	var cpp_us := Time.get_ticks_usec() - t1
	print("[CycleIter] C++ find_cycles  cycles=", cpp_cycles.size(),
			"  time=", cpp_us, "us")

	# === Aggressive multi-axis sweep — try to break the matched ceiling. ===
	# Axes:
	#  - bezier samples-per-segment: 8 (default), 16 (denser flattening)
	#  - proximity: range around the sweet spot
	#  - subset-match scoring: count upstream patches that are SUBSETS of any
	#    of our cycles' stroke-id sets (lower bar, more permissive)
	# Grand union dedup by STROKE-ID set (not edge id) so we can merge across
	# proximities / spp values. Stroke-id sets are graph-independent.
	var grand_sid_sigs := {}
	var grand_sid_cycles: Array = []
	# Try Curve3D-based adaptive tessellation. stages=N + 4° tolerance
	# gives a polyline whose density follows curvature, not a fixed
	# samples-per-segment count.
	# Curve3D adaptive tessellation only — uniform-step and fixed-spp
	# under-perform. Sweep across stages × tolerance.
	var modes := [
		[0, 4, 4.0],
		[0, 5, 2.0],
		[0, 6, 1.0],
		[0, 7, 0.5],
		[0, 8, 0.25],
	]
	for mode in modes:
		var stages: int = mode[1]
		var tol_deg: float = mode[2]
		var mode_name: String = "tess(%d,%.2f°)" % [stages, tol_deg]
		var pls2: Array[PackedVector3Array] = []
		var poly_to_sid2 := PackedInt32Array()
		for s in strokes:
			var ctrl2: Array = s.get("ctrlPts", [])
			var poly2 := _tessellate_curve(ctrl2, stages, tol_deg)
			if poly2.size() >= 2:
				pls2.append(poly2)
				poly_to_sid2.push_back(int(s.get("id", -1)))
		for prox in [0.0006, 0.0008, 0.0010, 0.0012, 0.0014, 0.0016, 0.0018, 0.0022]:
			var g3 := CassieSketchGraph.new()
			g3.set_merge_epsilon(prox)
			g3.build_from_polylines(pls2, prox)
			var idx3 := _build_index(g3)
			idx3.poly_to_sid = poly_to_sid2
			# Union of all variants for this (spp, prox).
			var sigs := {}; var u: Array = []
			for use_g in [true, false]:
				for ccw in [true, false]:
					for excl in [true, false]:
						for c in _find_cycles_uncapped(idx3, use_g, ccw, excl):
							if c.is_empty(): continue
							var ss: Array = c.duplicate(); ss.sort()
							var sig: String = ",".join(ss.map(func(i): return str(i)))
							if not sigs.has(sig): sigs[sig] = true; u.append(c)
			var exact := _border_diff(u, idx3, patches)
			var subset_hit := _border_diff_subset(u, idx3, patches)
			# Add this sweep's cycles to the grand stroke-id-set union.
			for c in u:
				var sids := {}
				for eid in c:
					var pi: int = idx3.src_poly.get(eid, -1)
					if pi >= 0 and pi < idx3.poly_to_sid.size():
						sids[idx3.poly_to_sid[pi]] = true
				var arr: Array = sids.keys()
				arr.sort()
				var sig: String = ",".join(arr.map(func(i): return str(i)))
				if not grand_sid_sigs.has(sig):
					grand_sid_sigs[sig] = true
					grand_sid_cycles.append(arr)
			print("[CycleIter] %s prox=%.4f n=%d e=%d  unique=%d  exact=%d  subset=%d  walks(c=%d r=%d d=%d)" % [
					mode_name, prox, g3.get_node_count(), g3.get_edge_count(),
					u.size(), exact, subset_hit, _walk_closed, _walk_path_revisit, _walk_dead_end])
			_walk_closed = 0; _walk_path_revisit = 0; _walk_dead_end = 0

	# Grand union stats: how many unique stroke-id-sets did we see across
	# every (spp, prox, variant) combo, and how many match upstream patches.
	var alg_sigs := {}
	for p in patches:
		var pa: Array = []
		for s in p.get("strokesID", []): pa.append(int(s))
		pa.sort()
		alg_sigs[",".join(pa.map(func(i): return str(i)))] = true
	var grand_exact := 0
	for sig in grand_sid_sigs:
		if alg_sigs.has(sig): grand_exact += 1
	# Subset (any upstream patch ⊆ any grand cycle).
	var grand_subset := 0
	for p in patches:
		var ps := {}
		for s in p.get("strokesID", []): ps[int(s)] = true
		var hit := false
		for c_arr in grand_sid_cycles:
			var ok := true
			for k in ps:
				if not k in c_arr: ok = false; break
			if ok: hit = true; break
		if hit: grand_subset += 1
	print("[CycleIter] GRAND-by-sid:  unique=%d  exact=%d  subset=%d  (of %d patches)" % [
			grand_sid_cycles.size(), grand_exact, grand_subset, patches.size()])

	# Skip the variant-by-variant prints — focus on the sweep.

	# Per-proximity union — and an across-proximity GRAND union too.
	var grand_sigs := {}
	var grand_unique: Array = []
	var best_idx: GraphIndex = idx
	var best_matched := 0
	for prox in [0.0005, 0.001, 0.0015, 0.002, 0.003, 0.005]:
		var g2 := CassieSketchGraph.new()
		g2.set_merge_epsilon(prox)
		g2.build_from_polylines(polylines, prox)
		var idx2 := _build_index(g2)
		idx2.poly_to_sid = poly_to_sid
		var cyc_count := _union_sweep_collect(idx2, patches,
				"  prox=%.4f n=%d e=%d" % [prox, g2.get_node_count(), g2.get_edge_count()],
				grand_sigs, grand_unique)
		if cyc_count.matched > best_matched:
			best_matched = cyc_count.matched
			best_idx = idx2
	# Grand union across proximities — caveat: cycles from different
	# proximities reference different edge id spaces, so signature-dedup
	# only catches exact integer collisions. The per-proximity prints
	# above are the useful comparison.
	print("[CycleIter] grand_unique_across_prox=%d  best_single_matched=%d" % [
			grand_unique.size(), best_matched])

	# Dump best-matched variant for Blender.
	var best_cycles := _find_cycles_uncapped(best_idx, false, true, true)
	# Also union it with the across-variants set for the best idx.
	var best_seen := {}
	var best_unique_cycles: Array = []
	for use_graph in [true, false]:
		for want_ccw in [true, false]:
			for excl in [true, false]:
				for c in _find_cycles_uncapped(best_idx, use_graph, want_ccw, excl):
					if c.is_empty(): continue
					var s: Array = c.duplicate(); s.sort()
					var sig: String = ",".join(s.map(func(i): return str(i)))
					if not best_seen.has(sig):
						best_seen[sig] = true
						best_unique_cycles.append(c)
	_dump_cycles_obj("E:/tmp/hat_v8.obj", best_unique_cycles, best_idx)
	print("[CycleIter] matched_cpp_baseline=", _border_diff(cpp_cycles, idx, patches),
			" / ", patches.size())
	quit(0)


# Returns nothing; prints the cycle count + matched.
func _run_variant(name: String, idx: GraphIndex, use_graph_normal: bool,
		want_ccw: bool, exclude_out_of_plane: bool, both_dirs: bool,
		patches: Array) -> void:
	var t := Time.get_ticks_usec()
	var cycles := _find_cycles_v(idx, use_graph_normal, want_ccw,
			exclude_out_of_plane, both_dirs)
	var us := Time.get_ticks_usec() - t
	# Dedup cycles by canonical edge-set signature.
	var sig_set := {}
	var unique: Array = []
	for c in cycles:
		var sorted_ids: Array = c.duplicate()
		sorted_ids.sort()
		var sig: String = ",".join(sorted_ids.map(func(i): return str(i)))
		if not sig_set.has(sig):
			sig_set[sig] = true
			unique.append(c)
	# Size histogram on unique cycles.
	var sizes := {}
	for c in unique:
		sizes[c.size()] = sizes.get(c.size(), 0) + 1
	var size_keys: Array = sizes.keys(); size_keys.sort()
	var size_str := ""
	for k in size_keys:
		size_str += "%d:%d " % [k, sizes[k]]
	var matched := _border_diff(unique, idx, patches)
	print("[CycleIter] %s  raw=%d  unique=%d  matched=%d  size=%s  time=%dus" % [
			name, cycles.size(), unique.size(), matched, size_str, us])


# Returns Dictionary { unique: int, matched: int }
func _union_sweep_collect(idx: GraphIndex, patches: Array, label: String,
		grand_sigs: Dictionary, grand_unique: Array) -> Dictionary:
	var sigs := {}
	var unique: Array = []
	for use_graph in [true, false]:
		for want_ccw in [true, false]:
			for excl in [true, false]:
				for c in _find_cycles_uncapped(idx, use_graph, want_ccw, excl):
					if c.is_empty(): continue
					var sorted_ids: Array = c.duplicate(); sorted_ids.sort()
					var sig: String = ",".join(sorted_ids.map(func(i): return str(i)))
					if not sigs.has(sig):
						sigs[sig] = true
						unique.append(c)
					if not grand_sigs.has(sig):
						grand_sigs[sig] = true
						grand_unique.append(c)
	var matched := _border_diff(unique, idx, patches)
	print("[CycleIter] %s  unique=%d  matched=%d" % [label, unique.size(), matched])
	return { "unique": unique.size(), "matched": matched }


# Take the UNION of every variant — graph/local normal × CCW/CW × incl/excl
# × initial reversed true/false. Dedup. Reports total unique cycles + matched.
func _union_sweep(idx: GraphIndex, patches: Array, label: String) -> void:
	var t := Time.get_ticks_usec()
	var sigs := {}
	var unique: Array = []
	for use_graph in [true, false]:
		for want_ccw in [true, false]:
			for excl in [true, false]:
				var cycles := _find_cycles_uncapped(idx, use_graph, want_ccw, excl)
				for c in cycles:
					if c.is_empty(): continue
					var sorted_ids: Array = c.duplicate(); sorted_ids.sort()
					var sig: String = ",".join(sorted_ids.map(func(i): return str(i)))
					if not sigs.has(sig):
						sigs[sig] = true
						unique.append(c)
	var us := Time.get_ticks_usec() - t
	var matched := _border_diff(unique, idx, patches)
	# Size dist
	var sizes := {}
	for c in unique: sizes[c.size()] = sizes.get(c.size(), 0) + 1
	var size_keys: Array = sizes.keys(); size_keys.sort()
	var size_str := ""
	for k in size_keys: size_str += "%d:%d " % [k, sizes[k]]
	print("[CycleIter] %s  unique=%d  matched=%d  size=%s  time=%dus" % [
			label, unique.size(), matched, size_str, us])


func _run_uncapped(name: String, idx: GraphIndex, use_graph_normal: bool,
		want_ccw: bool, exclude_oop: bool, patches: Array) -> void:
	var t := Time.get_ticks_usec()
	var cycles := _find_cycles_uncapped(idx, use_graph_normal, want_ccw, exclude_oop)
	var us := Time.get_ticks_usec() - t
	var sig_set := {}
	var unique: Array = []
	for c in cycles:
		if c.is_empty(): continue
		var sorted_ids: Array = c.duplicate(); sorted_ids.sort()
		var sig: String = ",".join(sorted_ids.map(func(i): return str(i)))
		if not sig_set.has(sig): sig_set[sig] = true; unique.append(c)
	var sizes := {}
	for c in unique: sizes[c.size()] = sizes.get(c.size(), 0) + 1
	var size_keys: Array = sizes.keys(); size_keys.sort()
	var size_str := ""
	for k in size_keys: size_str += "%d:%d " % [k, sizes[k]]
	var matched := _border_diff(unique, idx, patches)
	print("[CycleIter] %s  raw=%d  unique=%d  matched=%d  size=%s  time=%dus" % [
			name, cycles.size(), unique.size(), matched, size_str, us])


# --- helpers ---

# Build a Godot Curve3D from upstream's ctrlPts polybezier. Each cubic
# segment uses 4 control points sharing endpoints with the next.
func _ctrl_pts_to_curve3d(ctrl: Array) -> Curve3D:
	var curve := Curve3D.new()
	var n := ctrl.size()
	if n < 2: return curve
	if n == 2:
		# Line segment — encoded with zero handles so it's straight.
		curve.add_point(_v3(ctrl[0]))
		curve.add_point(_v3(ctrl[1]))
		return curve
	var segments := (n - 1) / 3
	if segments < 1: return curve
	for s in segments:
		var p0 := _v3(ctrl[3 * s])
		var p1 := _v3(ctrl[3 * s + 1])  # out-handle of p0 (absolute)
		var p2 := _v3(ctrl[3 * s + 2])  # in-handle of p3 (absolute)
		var p3 := _v3(ctrl[3 * s + 3])
		if s == 0:
			curve.add_point(p0, Vector3.ZERO, p1 - p0)
		# Add the next knot. in_handle is RELATIVE to position.
		curve.add_point(p3, p2 - p3,
				Vector3.ZERO if s == segments - 1 else _v3(ctrl[3 * (s + 1) + 1]) - p3)
	return curve


# Tessellate Curve3D adaptively. stages=5 gives fine resolution; deg=4 keeps
# the polyline within 4° of the true curve tangent.
func _tessellate_curve(ctrl: Array, stages: int, tol_deg: float) -> PackedVector3Array:
	var c := _ctrl_pts_to_curve3d(ctrl)
	return c.tessellate(stages, tol_deg)


# Curve3D.tessellate handles both straight segments and polybeziers; we
# don't need a separate fixed-step or uniform-arclen helper.


func _v3(d: Dictionary) -> Vector3:
	return Vector3(d.get("x", 0.0), d.get("y", 0.0), d.get("z", 0.0))


# Cached, lookup-friendly view over the C++ graph.
class GraphIndex:
	var node_ids: PackedInt32Array      # all node ids
	var edge_ids: PackedInt32Array      # all edge ids
	var positions := {}                 # node_id → Vector3
	var node_edges := {}                # node_id → PackedInt32Array
	var endpoints := {}                 # edge_id → Vector2i (a, b)
	var tangent_a := {}                 # edge_id → Vector3 (tangent leaving a)
	var tangent_b := {}                 # edge_id → Vector3 (tangent leaving b)
	var src_poly := {}                  # edge_id → int (polyline idx)
	var poly_to_sid := PackedInt32Array()
	var graph_normal: Vector3


func _build_index(graph: CassieSketchGraph) -> GraphIndex:
	var idx := GraphIndex.new()
	idx.node_ids = PackedInt32Array()
	for n in graph.get_all_nodes():
		idx.node_ids.push_back(n.get_id())
		idx.positions[n.get_id()] = n.get_position()
		idx.node_edges[n.get_id()] = n.get_edge_ids()
	idx.edge_ids = PackedInt32Array()
	for e in graph.get_all_edges():
		var eid := e.get_id()
		idx.edge_ids.push_back(eid)
		idx.endpoints[eid] = Vector2i(e.get_node_a_id(), e.get_node_b_id())
		var pts := e.get_points()
		var ta := (pts[1] - pts[0]).normalized()
		var tb := (pts[pts.size()-2] - pts[pts.size()-1]).normalized()
		idx.tangent_a[eid] = ta
		idx.tangent_b[eid] = tb
		idx.src_poly[eid] = e.get_source_polyline_idx()

	# Graph PCA plane normal — for "canvas-style" sketches this is the
	# canvas; for fully-3D shapes it's a fallback used at sharp seeds.
	var centroid := Vector3.ZERO
	for nid in idx.node_ids:
		centroid += idx.positions[nid]
	if idx.node_ids.size() > 0:
		centroid /= idx.node_ids.size()
	var cxx := 0.0; var cyy := 0.0; var czz := 0.0
	var cxy := 0.0; var cxz := 0.0; var cyz := 0.0
	for nid in idx.node_ids:
		var d: Vector3 = idx.positions[nid] - centroid
		cxx += d.x * d.x; cyy += d.y * d.y; czz += d.z * d.z
		cxy += d.x * d.y; cxz += d.x * d.z; cyz += d.y * d.z
	var n := Vector3(0, 1, 0)
	var trace := cxx + cyy + czz
	for _i in range(8):
		var cn := Vector3(
				cxx * n.x + cxy * n.y + cxz * n.z,
				cxy * n.x + cyy * n.y + cyz * n.z,
				cxz * n.x + cyz * n.y + czz * n.z)
		var r := n * trace - cn
		if r.length_squared() < 1e-20: break
		n = r.normalized()
	idx.graph_normal = n
	return idx


func _tangent_away_from(idx: GraphIndex, eid: int, from_nid: int) -> Vector3:
	var ep: Vector2i = idx.endpoints[eid]
	if from_nid == ep.x:
		return idx.tangent_a[eid]
	return idx.tangent_b[eid]


# Pick the next edge at a node by CCW angular order in the plane
# perpendicular to `plane_n`, excluding the incoming edge and tangents
# that fall outside the plane (within 30° of the normal).
func _next_edge_at(idx: GraphIndex, node_id: int, incoming_eid: int,
		plane_n: Vector3, want_ccw: bool) -> int:
	var eids: PackedInt32Array = idx.node_edges[node_id]
	if eids.size() < 2: return -1
	if eids.size() == 2:
		return eids[1] if eids[0] == incoming_eid else eids[0]
	var t_in := _tangent_away_from(idx, incoming_eid, node_id)
	var ref_uv := t_in - plane_n * t_in.dot(plane_n)
	if ref_uv.length_squared() < 1e-10:
		var ix := eids.find(incoming_eid)
		return eids[(ix + 1) % eids.size()] if ix >= 0 else eids[0]
	var ref := ref_uv.normalized()
	var best_eid := -1
	var best_angle := (TAU + 1.0) if want_ccw else -1.0
	for eid in eids:
		if eid == incoming_eid: continue
		var t := _tangent_away_from(idx, eid, node_id)
		if absf(t.dot(plane_n)) > 0.5: continue  # out-of-plane
		var p := t - plane_n * t.dot(plane_n)
		if p.length_squared() < 1e-10: continue
		p = p.normalized()
		var cross := ref.cross(p)
		var sin_a := cross.length() * (1.0 if cross.dot(plane_n) >= 0 else -1.0)
		var cos_a: float = clamp(ref.dot(p), -1.0, 1.0)
		var ang := atan2(sin_a, cos_a)
		if ang < 0: ang += TAU
		if want_ccw:
			if ang < best_angle: best_angle = ang; best_eid = eid
		else:
			if ang > best_angle: best_angle = ang; best_eid = eid
	return best_eid


# Diagnostics on walk failure mode.
var _walk_closed := 0
var _walk_path_revisit := 0
var _walk_dead_end := 0


# Walk EVERY half-edge once, no cycle_count cap. Returns ALL cycles found
# (some non-face / non-minimal); caller dedupes.
func _find_cycles_uncapped(idx: GraphIndex, use_graph_normal: bool,
		want_ccw: bool, exclude_oop: bool) -> Array:
	var cycles: Array = []
	var local_n := {}
	if not use_graph_normal:
		for nid in idx.node_ids:
			local_n[nid] = _node_local_plane(idx, nid, idx.graph_normal)
	var stub_count := {}
	for eid in idx.edge_ids: stub_count[eid] = 0  # always 0 → no cap

	for seed_eid in idx.edge_ids:
		var ep: Vector2i = idx.endpoints[seed_eid]
		for start_nid in [ep.x, ep.y]:
			var path := _walk(idx, seed_eid, start_nid, use_graph_normal,
					local_n, want_ccw, exclude_oop, stub_count)
			if not path.is_empty():
				cycles.append(path)
	return cycles


# Parameterized variant of the GD cycle finder.
#  use_graph_normal: true → use idx.graph_normal at every step (PCA plane)
#                    false → use each node's local best-fit normal
#  want_ccw: pick CCW (true) or CW (false) at each step
#  exclude_out_of_plane: reject tangents within 30° of the plane normal
#  both_dirs: per seed, also try the opposite direction (small union gain)
func _find_cycles_v(idx: GraphIndex, use_graph_normal: bool, want_ccw: bool,
		exclude_out_of_plane: bool, both_dirs: bool) -> Array:
	var cycles: Array = []
	var visited := {}
	var cycle_count := {}
	for eid in idx.edge_ids: cycle_count[eid] = 0
	# Per-node local plane normal cache.
	var local_n := {}
	if not use_graph_normal:
		for nid in idx.node_ids:
			local_n[nid] = _node_local_plane(idx, nid, idx.graph_normal)

	for seed_eid in idx.edge_ids:
		var ep: Vector2i = idx.endpoints[seed_eid]
		var sides := [ep.x, ep.y]
		for start_nid in sides:
			var key0: int = (seed_eid << 32) | (start_nid & 0xffffffff)
			if visited.has(key0): continue
			if cycle_count[seed_eid] >= 2: continue
			visited[key0] = true
			var dirs := [want_ccw]
			if both_dirs: dirs.append(not want_ccw)
			for d in dirs:
				var path := _walk(idx, seed_eid, start_nid, use_graph_normal,
						local_n, d, exclude_out_of_plane, cycle_count)
				if path != null:
					cycles.append(path)
					for pe in path:
						cycle_count[pe] = cycle_count.get(pe, 0) + 1
					break  # one cycle per seed half-edge
	return cycles


func _walk(idx: GraphIndex, seed_eid: int, start_nid: int,
		use_graph_normal: bool, local_n: Dictionary, want_ccw: bool,
		exclude_oop: bool, cycle_count: Dictionary) -> Array:
	var path: Array = []
	var path_set := {}
	var cur_eid := seed_eid
	var cur_nid := start_nid
	var reversed := false
	# Seed walking normal: at non-sharp nodes use local plane; at the
	# graph level (use_graph_normal=true) use the global PCA normal.
	# Upstream: if seed node is sharp, fall back to graph plane.
	var seed_local: Vector3 = local_n.get(start_nid, idx.graph_normal)
	var seed_is_sharp := _node_is_sharp(idx, start_nid, seed_local)
	var cur_normal: Vector3
	if use_graph_normal or seed_is_sharp:
		cur_normal = idx.graph_normal
	else:
		cur_normal = seed_local
	var max_steps: int = idx.edge_ids.size() + 2
	for _step in max_steps:
		if cycle_count[cur_eid] >= 2: return []
		path.append(cur_eid)
		path_set[cur_eid] = true
		var cep: Vector2i = idx.endpoints[cur_eid]
		var next_nid: int = cep.y if cur_nid == cep.x else cep.x
		# Parallel transport the walking normal across the edge in the
		# direction we're traversing it. We approximate via the rotation
		# that takes the edge's start-tangent to its end-tangent.
		var t_start := _tangent_away_from(idx, cur_eid, cur_nid)
		var t_end := -_tangent_away_from(idx, cur_eid, next_nid)
		var axis := t_start.cross(t_end)
		var axis_l2 := axis.length_squared()
		if axis_l2 > 1e-12:
			var cos_a: float = clamp(t_start.dot(t_end), -1.0, 1.0)
			var ang := acos(cos_a)
			cur_normal = cur_normal.rotated(axis / sqrt(axis_l2), ang).normalized()
		# Sign-align next node's stored local normal to cur_normal; if they
		# oppose, flip `reversed` (per CycleDetection.cs ShouldReverse).
		var next_local: Vector3 = local_n.get(next_nid, idx.graph_normal)
		if next_local.length_squared() > 1e-10 and next_local.dot(cur_normal) < 0:
			reversed = not reversed
		# Plane normal for the angular pick — local at non-sharp nodes, the
		# parallel-transported walking normal at sharp nodes (paper §5.1).
		var plane_n: Vector3
		if use_graph_normal:
			plane_n = idx.graph_normal
		else:
			var sharp := _node_is_sharp(idx, next_nid, next_local)
			plane_n = cur_normal if sharp else next_local
		var pick_ccw: bool = (want_ccw if not reversed else not want_ccw)
		var next_eid := _next_at(idx, next_nid, cur_eid, plane_n, pick_ccw, exclude_oop)
		if next_eid < 0:
			_walk_dead_end += 1; return []
		if next_eid == seed_eid and next_nid == start_nid:
			if path.size() >= 3:
				_walk_closed += 1; return path
			_walk_dead_end += 1; return []
		if path_set.has(next_eid):
			_walk_path_revisit += 1; return []
		cur_eid = next_eid
		cur_nid = next_nid
	return []


# Sharp test (paper §5.1): node is sharp if max |t·n| > 0.5 across incident
# edge tangents. (paper: max_i |τᵢ·n| > cos(π/2 − θ) with θ = 30°.)
func _node_is_sharp(idx: GraphIndex, nid: int, plane_n: Vector3) -> bool:
	var eids: PackedInt32Array = idx.node_edges[nid]
	if eids.size() < 3: return false
	var m := 0.0
	for eid in eids:
		var t := _tangent_away_from(idx, eid, nid)
		var d: float = absf(t.dot(plane_n))
		if d > m: m = d
	return m > 0.5


# Best-fit plane normal at a node from incident edge tangents. Falls back
# to p_fallback (graph plane) if the tangent cloud is degenerate.
func _node_local_plane(idx: GraphIndex, nid: int, p_fallback: Vector3) -> Vector3:
	var eids: PackedInt32Array = idx.node_edges[nid]
	if eids.size() < 2: return p_fallback
	var tans: Array[Vector3] = []
	for eid in eids:
		tans.append(_tangent_away_from(idx, eid, nid))
	var cxx := 0.0; var cyy := 0.0; var czz := 0.0
	var cxy := 0.0; var cxz := 0.0; var cyz := 0.0
	for t in tans:
		cxx += t.x*t.x; cyy += t.y*t.y; czz += t.z*t.z
		cxy += t.x*t.y; cxz += t.x*t.z; cyz += t.y*t.z
	var seed := p_fallback
	for i in range(1, tans.size()):
		var c := tans[0].cross(tans[i])
		if c.length_squared() > 1e-10: seed = c.normalized(); break
	var n := seed
	var trace := cxx + cyy + czz
	for _i in range(4):
		var cn := Vector3(cxx*n.x + cxy*n.y + cxz*n.z,
						 cxy*n.x + cyy*n.y + cyz*n.z,
						 cxz*n.x + cyz*n.y + czz*n.z)
		var r := n * trace - cn
		if r.length_squared() < 1e-20: break
		n = r.normalized()
	# Sign-align to fallback so adjacent nodes' planes are consistent.
	if n.dot(p_fallback) < 0: n = -n
	return n


func _next_at(idx: GraphIndex, node_id: int, incoming_eid: int,
		plane_n: Vector3, want_ccw: bool, exclude_oop: bool) -> int:
	var eids: PackedInt32Array = idx.node_edges[node_id]
	if eids.size() < 2: return -1
	if eids.size() == 2:
		return eids[1] if eids[0] == incoming_eid else eids[0]
	var t_in := _tangent_away_from(idx, incoming_eid, node_id)
	var ref_uv := t_in - plane_n * t_in.dot(plane_n)
	if ref_uv.length_squared() < 1e-10:
		var ix := eids.find(incoming_eid)
		return eids[(ix + 1) % eids.size()] if ix >= 0 else eids[0]
	var ref := ref_uv.normalized()
	var best_eid := -1
	var best_angle := (TAU + 1.0) if want_ccw else -1.0
	# Per upstream Node.GetInPlane: when no edge has a good (>=0.7) in-plane
	# projection, fall back to the one with the LARGEST projection (least
	# out-of-plane). Track that here.
	var fb_eid := -1
	var fb_mag := 0.0
	for eid in eids:
		if eid == incoming_eid: continue
		var t := _tangent_away_from(idx, eid, node_id)
		var p := t - plane_n * t.dot(plane_n)
		var p_mag: float = sqrt(p.length_squared())
		if exclude_oop and p_mag < 0.7:
			# Track fallback even though we won't use it for the angular sort.
			if p_mag > fb_mag: fb_mag = p_mag; fb_eid = eid
			continue
		if p.length_squared() < 1e-10: continue
		p = p / p_mag
		var cross := ref.cross(p)
		var sin_a := cross.length() * (1.0 if cross.dot(plane_n) >= 0 else -1.0)
		var cos_a: float = clamp(ref.dot(p), -1.0, 1.0)
		var ang := atan2(sin_a, cos_a)
		if ang < 0: ang += TAU
		if want_ccw:
			if ang < best_angle: best_angle = ang; best_eid = eid
		else:
			if ang > best_angle: best_angle = ang; best_eid = eid
	# Fallback: if no in-plane neighbor passed the threshold, use the best-
	# projected one — what upstream does to avoid orphaning sharp nodes.
	if best_eid < 0 and fb_eid >= 0:
		return fb_eid
	return best_eid


# DEPRECATED — kept for backward-compat with the old _find_cycles_gd caller.
func _find_cycles_gd(idx: GraphIndex) -> Array:
	var cycles: Array = []
	var visited := {}            # uint64 → true
	var cycle_count := {}        # eid → int
	for eid in idx.edge_ids:
		cycle_count[eid] = 0

	for seed_eid in idx.edge_ids:
		var ep: Vector2i = idx.endpoints[seed_eid]
		var sides := [ep.x, ep.y]
		for start_nid in sides:
			var key0: int = (seed_eid << 32) | (start_nid & 0xffffffff)
			if visited.has(key0): continue
			if cycle_count[seed_eid] >= 2: continue
			visited[key0] = true
			# Walk.
			var path: Array = []
			var path_set: Dictionary = {}
			var cur_eid := seed_eid
			var cur_nid: int = start_nid
			var plane_n: Vector3 = idx.graph_normal
			var max_steps: int = idx.edge_ids.size() + 2
			for _step in max_steps:
				if cycle_count[cur_eid] >= 2: break
				path.append(cur_eid)
				path_set[cur_eid] = true
				var cep: Vector2i = idx.endpoints[cur_eid]
				var next_nid: int = cep.y if cur_nid == cep.x else cep.x
				var next_eid: int = _next_edge_at(idx, next_nid, cur_eid, plane_n, true)
				if next_eid < 0: break
				if next_eid == seed_eid and next_nid == start_nid:
					if path.size() >= 3:
						cycles.append(path.duplicate())
						for pe in path:
							cycle_count[pe] = cycle_count.get(pe, 0) + 1
							var prev_nid := -1
							# (visited bookkeeping for in-cycle half-edges
							# omitted here for brevity — see C++ port.)
					break
				if path_set.has(next_eid): break
				cur_eid = next_eid
				cur_nid = next_nid
	return cycles


# For each detected cycle, map its edges → polyline indices (stroke ids)
# via the source_polyline_idx field. Compare set-equality against the
# upstream patches' strokesID set.
# Write each cycle's boundary polyline to a plain Wavefront OBJ — one
# line-loop "l" per cycle. Blender can import these as a set of closed
# curves to overlay on the upstream wireframe.
func _dump_cycles_obj(path: String, cycles: Array, idx: GraphIndex) -> void:
	var f := FileAccess.open(path, FileAccess.WRITE)
	if f == null:
		printerr("[CycleIter] cannot write ", path); return
	var vidx := 1
	for cycle in cycles:
		# Sample boundary by walking edge polylines.
		var pts: Array[Vector3] = []
		var nid: int = -1
		# Determine start node: the node shared between the first edge and
		# the cycle's last edge (so traversal direction is consistent).
		var e0: Vector2i = idx.endpoints[cycle[0]]
		var e1: Vector2i = idx.endpoints[cycle[1] if cycle.size() > 1 else cycle[0]]
		if e0.x == e1.x or e0.x == e1.y:
			nid = e0.y
		else:
			nid = e0.x
		# Start with that node's position.
		pts.append(idx.positions[nid])
		# Walk the edges in order, appending the exit node positions.
		for eid in cycle:
			var ep: Vector2i = idx.endpoints[eid]
			nid = ep.y if nid == ep.x else ep.x
			pts.append(idx.positions[nid])
		var v_start := vidx
		for p in pts:
			f.store_line("v %f %f %f" % [p.x, p.y, p.z])
			vidx += 1
		var line := "l"
		for i in pts.size():
			line += " %d" % (v_start + i)
		line += " %d" % v_start  # close
		f.store_line(line)
	f.close()
	print("[CycleIter] wrote ", cycles.size(), " cycles to ", path)


# Count upstream patches whose strokesID set is a SUBSET of at least one
# detected cycle's stroke-id set. More permissive — captures cases where
# our cycle wraps the patch with extra surrounding strokes.
func _border_diff_subset(cycles: Array, idx: GraphIndex, alg_patches: Array) -> int:
	var cycle_sets: Array[Dictionary] = []
	for cycle in cycles:
		var ids := {}
		for eid in cycle:
			var pi: int = idx.src_poly.get(eid, -1)
			if pi >= 0 and pi < idx.poly_to_sid.size():
				ids[idx.poly_to_sid[pi]] = true
		cycle_sets.append(ids)
	var hits := 0
	for p in alg_patches:
		var p_sids := {}
		for s in p.get("strokesID", []): p_sids[int(s)] = true
		for cs in cycle_sets:
			var all_in := true
			for k in p_sids:
				if not cs.has(k): all_in = false; break
			if all_in:
				hits += 1; break
	return hits


func _border_diff(cycles: Array, idx: GraphIndex, alg_patches: Array) -> int:
	var alg_sigs := {}
	for p in alg_patches:
		var sids: Array = p.get("strokesID", [])
		var ids := []
		for s in sids: ids.append(int(s))
		ids.sort()
		alg_sigs[",".join(ids.map(func(i): return str(i)))] = true
	var matched := 0
	for cycle in cycles:
		var ids := {}
		for eid in cycle:
			var pi: int = idx.src_poly.get(eid, -1)
			if pi >= 0 and pi < idx.poly_to_sid.size():
				ids[idx.poly_to_sid[pi]] = true
		var sorted := ids.keys()
		sorted.sort()
		var sig: String = ",".join(sorted.map(func(i): return str(i)))
		if alg_sigs.has(sig): matched += 1
	return matched
