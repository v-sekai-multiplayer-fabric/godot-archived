## Port of Graph.cs + CycleDetection.cs from the CASSIE Unity research code.
##
## Reference:
##   "CASSIE: Curve And Surface Sketching in Immersive Environments"
##   Emilie Yu, Rahul Arora, Tibor Stanko, J. Andreas Bærentzen,
##   Karan Singh, Adrien Bousseau — ACM CHI 2021
##   https://em-yu.github.io/research/cassie/
##
## Algorithm summary (CycleDetection.cs):
##   Walk the planar graph carrying a surface normal via parallel transport.
##   At each node:
##     - Sharp node (degree != 2 or large turning angle): sort incident edges
##       by angle in the tangent plane and step to the next CW neighbour.
##     - Smooth node (degree 2, small turning angle): the only other edge.
##   A cycle closes when we return to the starting edge.
##   ShouldReverse() detects when the transported normal has flipped, which
##   signals that we should invert it to stay on the same side of the surface.
class_name SketchGraph extends RefCounted

# ── Data classes ──────────────────────────────────────────────────────────

class GraphNode:
	var id: int
	var position: Vector3
	var normal: Vector3        # averaged from incident edge normals at this end
	var edge_ids: Array = []   # int ids of incident edges, ordered CCW by angle
	var is_sharp: bool = false # degree != 2 or turning angle above threshold

	func _init(p_id: int, p_pos: Vector3, p_nrm: Vector3) -> void:
		id = p_id
		position = p_pos
		normal = p_nrm

	## The edge that follows edge_id in CCW order around this node.
	func get_next(edge_id: int) -> int:
		var i := edge_ids.find(edge_id)
		if i < 0:
			return -1
		return edge_ids[(i + 1) % edge_ids.size()]

	## The edge that precedes edge_id in CCW order around this node.
	func get_prev(edge_id: int) -> int:
		var i := edge_ids.find(edge_id)
		if i < 0:
			return -1
		return edge_ids[(i - 1 + edge_ids.size()) % edge_ids.size()]

	## Re-sort incident edges by their tangent angle in the plane of `n`.
	## Called after all edges are added. Mirrors INode.GetInPlane ordering.
	func sort_edges_in_plane(edges: Dictionary, n: Vector3) -> void:
		if edge_ids.size() <= 1:
			return
		# Compute a stable reference direction in the plane perpendicular to n
		var ref_tangent := _get_tangent_away(edges[edge_ids[0]], id)
		var ref_proj := _project_onto_plane(ref_tangent, n).normalized()
		if ref_proj.length_squared() < 1e-10:
			return

		edge_ids.sort_custom(func(a_id: int, b_id: int) -> bool:
			var ta := _project_onto_plane(_get_tangent_away(edges[a_id], id), n).normalized()
			var tb := _project_onto_plane(_get_tangent_away(edges[b_id], id), n).normalized()
			var ang_a := _signed_angle(ref_proj, ta, n)
			var ang_b := _signed_angle(ref_proj, tb, n)
			return ang_a < ang_b
		)

	## For a sharp node: return the edge just after `incoming_edge_id` in the
	## plane of `n`, going in the `next_cw` direction (port of GetInPlane).
	func get_in_plane(edges: Dictionary, incoming_edge_id: int, n: Vector3, next_cw: bool) -> int:
		if edge_ids.size() <= 1:
			return -1
		sort_edges_in_plane(edges, n)
		var i := edge_ids.find(incoming_edge_id)
		if i < 0:
			return -1
		if next_cw:
			return edge_ids[(i + 1) % edge_ids.size()]
		else:
			return edge_ids[(i - 1 + edge_ids.size()) % edge_ids.size()]

	static func _get_tangent_away(edge: RefCounted, node_id: int) -> Vector3:
		return edge.get_tangent_away_from(node_id)

	static func _project_onto_plane(v: Vector3, n: Vector3) -> Vector3:
		return v - n * v.dot(n)

	static func _signed_angle(from_v: Vector3, to_v: Vector3, axis: Vector3) -> float:
		var cross := from_v.cross(to_v)
		var sin_a := cross.length() * signf(cross.dot(axis))
		var cos_a := from_v.dot(to_v)
		return atan2(sin_a, cos_a)


class GraphEdge:
	var id: int
	var points: PackedVector3Array   # ordered from node_a to node_b
	var normals: PackedVector3Array
	var node_a_id: int
	var node_b_id: int

	func _init(p_id: int, pts: PackedVector3Array, nrms: PackedVector3Array,
			na: int, nb: int) -> void:
		id = p_id
		points = pts
		normals = nrms
		node_a_id = na
		node_b_id = nb

	## Node at the other end from `node_id`.
	func get_opposite(node_id: int) -> int:
		return node_b_id if node_id == node_a_id else node_a_id

	## Tangent pointing INTO `node_id` (unit vector).
	func get_tangent_at(node_id: int) -> Vector3:
		var n := points.size()
		if n < 2:
			return Vector3.ZERO
		if node_id == node_a_id:
			return (points[0] - points[1]).normalized()  # INTO a = backwards along curve
		else:
			return (points[n - 1] - points[n - 2]).normalized()

	## Tangent pointing AWAY from `node_id` (unit vector).
	func get_tangent_away_from(node_id: int) -> Vector3:
		var n := points.size()
		if n < 2:
			return Vector3.ZERO
		if node_id == node_a_id:
			return (points[1] - points[0]).normalized()
		else:
			return (points[n - 2] - points[n - 1]).normalized()

	## Normal at `node_id` end (interpolated from normals array).
	func get_normal_at(node_id: int) -> Vector3:
		if normals.is_empty():
			return Vector3.UP
		if node_id == node_a_id:
			return normals[0]
		else:
			return normals[normals.size() - 1]

	## Parallel transport of vector `v` along the full stroke from
	## `from_node_id` to the opposite node.
	## Uses the discrete Rodrigues method: rotate v by the same rotation
	## that aligns each consecutive pair of segment tangents.
	func transport_vector(v: Vector3, from_node_id: int) -> Vector3:
		var pts := points
		var n := pts.size()
		if n < 2:
			return v

		var reversed := (from_node_id == node_b_id)
		var current := v

		var steps: int = n - 1
		for step in steps:
			var i := step if not reversed else (n - 2 - step)
			var t0 := (pts[i + 1] - pts[i]).normalized()
			var t1 := (pts[i] - pts[i + 1]).normalized() if reversed else \
					  ((pts[i + 2] - pts[i + 1]).normalized() if i + 2 < n else t0)
			if not reversed and i + 2 < n:
				t1 = (pts[i + 2] - pts[i + 1]).normalized()
			elif reversed and i - 1 >= 0:
				t1 = (pts[i - 1] - pts[i]).normalized()
			else:
				t1 = t0
			current = _rodrigues(current, t0, t1)

		return current

	## Rodrigues rotation: rotate `v` by the rotation taking unit `from` to unit `to`.
	static func _rodrigues(v: Vector3, from_t: Vector3, to_t: Vector3) -> Vector3:
		var f := from_t.normalized()
		var t := to_t.normalized()
		var axis := f.cross(t)
		var s := axis.length()
		var c := f.dot(t)
		if s < 1e-7:
			return v if c > 0.0 else -v  # parallel or anti-parallel
		axis /= s
		# v*cos + cross(axis,v)*sin + axis*(axis·v)*(1-cos)
		return v * c + axis.cross(v) * s + axis * axis.dot(v) * (1.0 - c)


# ── Graph ─────────────────────────────────────────────────────────────────

## Tolerance for merging stroke endpoints into the same graph node.
const MERGE_EPSILON := 0.02
## Turning angle (rad) above which a node is considered sharp.
const SHARP_ANGLE_THRESHOLD := deg_to_rad(30.0)

var nodes: Dictionary = {}   # int → GraphNode
var edges: Dictionary = {}   # int → GraphEdge
var _node_counter := 0
var _edge_counter := 0

# Spatial index: position key → node id  (coarse grid for O(1) lookup)
var _pos_grid: Dictionary = {}

## Add a stroke to the graph. Endpoints closer than MERGE_EPSILON to an
## existing node are merged. Returns the new edge id.
func add_stroke(points: PackedVector3Array, normals: PackedVector3Array) -> int:
	if points.size() < 2:
		push_warning("SketchGraph: stroke needs >= 2 points")
		return -1

	var pa := points[0]
	var pb := points[points.size() - 1]
	var na := normals[0] if not normals.is_empty() else Vector3.UP
	var nb := normals[normals.size() - 1] if not normals.is_empty() else Vector3.UP

	var node_a_id := _find_or_create_node(pa, na)
	var node_b_id := _find_or_create_node(pb, nb)

	var edge_id := _edge_counter
	_edge_counter += 1

	var edge := GraphEdge.new(edge_id, points, normals, node_a_id, node_b_id)
	edges[edge_id] = edge

	nodes[node_a_id].edge_ids.append(edge_id)
	nodes[node_b_id].edge_ids.append(edge_id)

	_update_node_sharpness(node_a_id)
	_update_node_sharpness(node_b_id)
	_update_node_normal(node_a_id)
	_update_node_normal(node_b_id)

	return edge_id

## Find all cycles in the graph. Returns an Array of cycles, each cycle
## being an Array of [edge_id: int, start_node_id: int] pairs.
func find_cycles() -> Array:
	var cycles: Array = []
	# Track (edge_id, start_node_id) pairs already used to start a cycle.
	var visited: Dictionary = {}

	for eid in edges:
		var edge: GraphEdge = edges[eid]
		for start_nid in [edge.node_a_id, edge.node_b_id]:
			var key := "%d_%d" % [eid, start_nid]
			if key in visited:
				continue
			visited[key] = true

			var seed_normal := nodes[start_nid].normal
			var cycle := _detect_cycle_from(eid, start_nid, seed_normal, visited)
			if cycle.size() >= 3:
				cycles.append(cycle)

	return cycles

## Find the cycle closest to `world_pos` (port of the greedy position-based
## DetectCycle overload in CycleDetection.cs).
func find_cycle_at(world_pos: Vector3) -> Array:
	# Find closest segment midpoint
	var best_eid := -1
	var best_dist := INF
	for eid in edges:
		var e: GraphEdge = edges[eid]
		var mid := e.points[e.points.size() / 2]
		var d := world_pos.distance_to(mid)
		if d < best_dist:
			best_dist = d
			best_eid = eid

	if best_eid < 0:
		return []

	var edge: GraphEdge = edges[best_eid]
	var seed := nodes[edge.node_a_id].normal
	var visited: Dictionary = {}
	return _detect_cycle_from(best_eid, edge.node_a_id, seed, visited)

# ── Core cycle-detection traversal ────────────────────────────────────────

## Port of CycleDetection.DetectCycle(Graph, ISegment, INode, seedNormal).
## Returns array of [edge_id, entered_via_node_id] steps, or [] on failure.
func _detect_cycle_from(start_eid: int, start_nid: int,
		seed_normal: Vector3, visited: Dictionary) -> Array:
	var path: Array = []          # [[edge_id, node_id], ...]
	var path_set: Dictionary = {} # edge_id → true, for O(1) Eulerian check

	var current_eid := start_eid
	var current_nid := start_nid
	var current_n   := seed_normal.normalized()

	var MAX_STEPS := edges.size() + 2
	for _step in MAX_STEPS:
		# Mark this half-edge as visited globally so find_cycles() skips it
		var key := "%d_%d" % [current_eid, current_nid]
		visited[key] = true

		path.append([current_eid, current_nid])
		path_set[current_eid] = true

		var edge: GraphEdge = edges[current_eid]
		var next_nid: int = edge.get_opposite(current_nid)

		# Transport the normal across the segment (full parallel transport)
		var transported_n := edge.transport_vector(current_n, current_nid)

		# ShouldReverse: if the transported normal opposes the surface normal
		# at the arriving node, flip it to stay on the same side.
		if _should_reverse(edge, current_nid, current_n):
			transported_n = -transported_n

		# Find next edge at next_nid
		var next_eid := _get_next_segment(next_nid, current_eid, transported_n)
		if next_eid < 0:
			return []  # dead end

		# Cycle closes when we return to the starting edge
		if next_eid == start_eid:
			return path  # success

		# Eulerian check: no edge visited twice (non-manifold guard)
		if next_eid in path_set:
			return []

		current_eid = next_eid
		current_nid = next_nid
		current_n   = transported_n

	return []  # exceeded max steps


## Port of CycleDetection.ShouldReverse().
## Returns true when the transported normal opposes the local surface normal.
func _should_reverse(edge: GraphEdge, from_nid: int, n: Vector3) -> bool:
	var to_nid := edge.get_opposite(from_nid)
	var transported := edge.transport_vector(n, from_nid)
	var local_n := nodes[to_nid].normal
	return transported.dot(local_n) < 0.0


## Port of CycleDetection's next-segment selection.
## At `node_id`, coming from `incoming_eid`, carrying normal `n`:
##   - Smooth node (degree 2): only one other edge → return it.
##   - Sharp node (degree > 2): use GetInPlane to pick next CW neighbour.
func _get_next_segment(node_id: int, incoming_eid: int, n: Vector3) -> int:
	var node: GraphNode = nodes[node_id]
	if node.edge_ids.size() < 2:
		return -1  # dead end

	if node.is_sharp:
		# Sharp: sort by angle in the plane of n and pick next CW
		return node.get_in_plane(edges, incoming_eid, n, true)
	else:
		# Smooth (degree 2): return the other edge
		for eid in node.edge_ids:
			if eid != incoming_eid:
				return eid
		return -1

# ── Graph maintenance ──────────────────────────────────────────────────────

func _find_or_create_node(pos: Vector3, nrm: Vector3) -> int:
	var grid_key := _grid_key(pos)
	# Check this cell and its 26 neighbours
	for dx in [-1, 0, 1]:
		for dy in [-1, 0, 1]:
			for dz in [-1, 0, 1]:
				var nk := _grid_key(pos + Vector3(dx, dy, dz) * MERGE_EPSILON)
				if nk in _pos_grid:
					var nid: int = _pos_grid[nk]
					if pos.distance_to(nodes[nid].position) <= MERGE_EPSILON:
						return nid

	var nid := _node_counter
	_node_counter += 1
	nodes[nid] = GraphNode.new(nid, pos, nrm.normalized())
	_pos_grid[grid_key] = nid
	return nid

func _grid_key(pos: Vector3) -> String:
	var gx := floori(pos.x / MERGE_EPSILON)
	var gy := floori(pos.y / MERGE_EPSILON)
	var gz := floori(pos.z / MERGE_EPSILON)
	return "%d,%d,%d" % [gx, gy, gz]

## Recompute the averaged normal at a node from all incident edge normals.
func _update_node_normal(node_id: int) -> void:
	var node: GraphNode = nodes[node_id]
	var acc := Vector3.ZERO
	for eid in node.edge_ids:
		var e: GraphEdge = edges[eid]
		acc += e.get_normal_at(node_id)
	if acc.length_squared() > 1e-10:
		node.normal = acc.normalized()

## Mark a node as sharp when degree != 2 or the turning angle is large.
func _update_node_sharpness(node_id: int) -> void:
	var node: GraphNode = nodes[node_id]
	var deg := node.edge_ids.size()
	if deg != 2:
		node.is_sharp = (deg > 2)  # degree-1 endpoints are not sharp for traversal
		return
	# Degree 2: check the angle between the two tangents
	var e0: GraphEdge = edges[node.edge_ids[0]]
	var e1: GraphEdge = edges[node.edge_ids[1]]
	var t0 := e0.get_tangent_away_from(node_id)
	var t1 := e1.get_tangent_away_from(node_id)
	var angle := acos(clampf(t0.dot(t1), -1.0, 1.0))
	node.is_sharp = (angle > SHARP_ANGLE_THRESHOLD)

# ── Helpers ────────────────────────────────────────────────────────────────

func get_edge_count() -> int:
	return edges.size()

func get_node_count() -> int:
	return nodes.size()

## Sample a cycle's boundary points at roughly `target_edge_length` spacing.
## Returns PackedVector3Array of boundary positions (port of ICycle.GetSamples).
func sample_cycle_boundary(cycle: Array, target_edge_length: float) -> PackedVector3Array:
	var pts := PackedVector3Array()
	for step in cycle:
		var eid: int = step[0]
		var from_nid: int = step[1]
		var edge: GraphEdge = edges[eid]
		var reversed := (from_nid == edge.node_b_id)

		# Walk the edge points in traversal order, sub-sampling
		var ep := edge.points
		var n := ep.size()
		var seg_len := 0.0
		for i in (n - 1):
			seg_len += ep[i].distance_to(ep[i + 1])

		var samples := maxi(2, roundi(seg_len / target_edge_length))
		for s in samples:
			var t := float(s) / float(samples)
			var idx_f := t * (n - 1)
			var idx0 := clampi(floori(idx_f), 0, n - 2)
			var frac := idx_f - idx0
			var p := ep[idx0].lerp(ep[idx0 + 1], frac)
			if reversed:
				p = ep[n - 1 - idx0].lerp(ep[n - 2 - idx0], frac)
			pts.append(p)
	return pts
