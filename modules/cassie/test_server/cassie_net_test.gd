## Headless integration test: ENet networking + CASSIE triangulation.
##
## Run with:
##   godot --headless --path modules/cassie/test_server -- --test-net
##
## Tests:
##   1. Server starts on ENet port 9100
##   2. Client connects (loopback)
##   3. Client draws a triangular stroke and sends it
##   4. Server receives stroke, detects the cycle
##   5. Server calls CassieTriangulator.triangulate()
##   6. Server broadcasts the resulting mesh back
##   7. Client receives and validates vertex/face counts
##   8. Test passes with a summary of results
extends SceneTree

const PORT := 9100
const TARGET_EDGE_LEN := 0.1
const CONNECT_TIMEOUT_SEC := 5.0
const TEST_TIMEOUT_SEC := 15.0

var _server_fabric: FabricENet
var _client_fabric: FabricENet
var _graph: SketchGraph

var _results: Array = []   # [[name, passed, detail], ...]
var _client_connected := false
var _stroke_received_by_server := false
var _surface_received_by_client := false
var _surface_verts: PackedVector3Array
var _surface_faces: PackedInt32Array
var _elapsed := 0.0

func _initialize() -> void:
	if not "--test-net" in OS.get_cmdline_user_args():
		return  # not our entry point

	print("\n╔══════════════════════════════════════════╗")
	print("║   CASSIE ENet Integration Test           ║")
	print("╚══════════════════════════════════════════╝\n")

	_graph = SketchGraph.new()

	# --- Server ---
	_server_fabric = FabricENet.new()
	root.add_child(_server_fabric)
	_server_fabric.stroke_received.connect(_server_on_stroke)
	_server_fabric.peer_connected.connect(_server_on_peer)

	var err := _server_fabric.start_server(PORT)
	_assert("Server starts on port %d" % PORT, err == OK, "Error %s" % err)

	# --- Client ---
	_client_fabric = FabricENet.new()
	root.add_child(_client_fabric)
	_client_fabric.peer_connected.connect(_client_on_connected)
	_client_fabric.surface_received.connect(_client_on_surface)

	err = _client_fabric.connect_to_server("127.0.0.1", PORT)
	_assert("Client initiates connection", err == OK, "Error %s" % err)

func _process(delta: float) -> bool:
	if not "--test-net" in OS.get_cmdline_user_args():
		return false  # don't interfere with normal boot

	_elapsed += delta

	# Phase 1: wait for client to connect, then send a stroke
	if not _client_connected and _elapsed < CONNECT_TIMEOUT_SEC:
		return false  # keep processing

	if not _client_connected:
		_assert("Client connects within %gs" % CONNECT_TIMEOUT_SEC, false,
				"Timed out after %gs" % _elapsed)
		_finish()
		return true

	# Phase 2: send the stroke exactly once after connecting
	if _client_connected and not _stroke_received_by_server and _elapsed < 1.0:
		return false  # brief wait for ENet handshake to settle

	if _client_connected and not _stroke_received_by_server:
		_send_test_stroke()

	# Phase 3: wait for surface to bounce back
	if not _surface_received_by_client and _elapsed < TEST_TIMEOUT_SEC:
		return false

	if not _surface_received_by_client:
		_assert("Surface received by client within %gs" % TEST_TIMEOUT_SEC,
				false, "Timed out")
		_finish()
		return true

	_validate_surface()
	_finish()
	return true

# ── Phase helpers ──────────────────────────────────────────────────────────

func _send_test_stroke() -> void:
	# Build 3 strokes forming a planar triangle:
	#   A = (0,0,0)  B = (1,0,0)  C = (0.5, 0, 0.866)
	# All normals point UP (+Y).
	var A := Vector3(0.0, 0.0, 0.0)
	var B := Vector3(1.0, 0.0, 0.0)
	var C := Vector3(0.5, 0.0, 0.866)
	var up := Vector3.UP

	var strokes := [
		[_make_stroke(A, B), _make_normals(A, B, up)],
		[_make_stroke(B, C), _make_normals(B, C, up)],
		[_make_stroke(C, A), _make_normals(C, A, up)],
	]

	for s in strokes:
		var pts: PackedVector3Array = s[0]
		var nrm: PackedVector3Array = s[1]
		_graph.add_stroke(pts, nrm)
		_client_fabric.send_stroke(pts, nrm)

	print("[Client] Sent 3 strokes forming a triangle")

func _make_stroke(from_pt: Vector3, to_pt: Vector3, subdivisions: int = 4) -> PackedVector3Array:
	var pts := PackedVector3Array()
	for i in (subdivisions + 1):
		pts.append(from_pt.lerp(to_pt, float(i) / float(subdivisions)))
	return pts

func _make_normals(from_pt: Vector3, to_pt: Vector3, nrm: Vector3,
		subdivisions: int = 4) -> PackedVector3Array:
	var nrms := PackedVector3Array()
	for _i in (subdivisions + 1):
		nrms.append(nrm)
	return nrms

# ── Server callbacks ───────────────────────────────────────────────────────

var _server_strokes_received := 0
var _server_graph := SketchGraph.new()

func _server_on_peer(peer_id: int) -> void:
	print("[Server] Peer %d connected" % peer_id)

func _server_on_stroke(peer_id: int, pts: PackedVector3Array,
		nrm: PackedVector3Array) -> void:
	_server_strokes_received += 1
	_server_graph.add_stroke(pts, nrm)
	print("[Server] Received stroke %d (%d pts) from peer %d" % [
			_server_strokes_received, pts.size(), peer_id])

	if _server_strokes_received < 3:
		return  # wait for all 3 strokes
	_stroke_received_by_server = true

	_assert("Server receives all 3 strokes", true, "")

	# Detect cycles
	var cycles := _server_graph.find_cycles()
	_assert("Cycle detected from 3 strokes", cycles.size() >= 1,
			"Found %d cycles" % cycles.size())

	if cycles.is_empty():
		return

	# Sample boundary
	var boundary := _server_graph.sample_cycle_boundary(cycles[0], TARGET_EDGE_LEN)
	_assert("Boundary sampled (>= 3 pts)", boundary.size() >= 3,
			"%d pts" % boundary.size())

	if boundary.size() < 3:
		return

	print("[Server] Triangulating boundary of %d points …" % boundary.size())

	# Triangulate
	var result: Dictionary = CassieTriangulator.triangulate(boundary, TARGET_EDGE_LEN)
	_assert("CassieTriangulator.triangulate() succeeds", result.get("success", false),
			"vertices=%d faces=%d" % [
				result.get("vertices", PackedVector3Array()).size(),
				result.get("faces", PackedInt32Array()).size()])

	if not result.get("success", false):
		return

	var verts: PackedVector3Array = result["vertices"]
	var faces: PackedInt32Array   = result["faces"]
	print("[Server] Mesh: %d vertices, %d triangles" % [verts.size(), faces.size() / 3])

	# Broadcast mesh to all clients
	_server_fabric.send_surface(verts, faces)

# ── Client callbacks ───────────────────────────────────────────────────────

func _client_on_connected(_peer_id: int) -> void:
	_client_connected = true
	print("[Client] Connected as peer %d" % _client_fabric.get_unique_id())

func _client_on_surface(peer_id: int, verts: PackedVector3Array,
		faces: PackedInt32Array) -> void:
	print("[Client] Received surface from peer %d: %d verts, %d tris" % [
			peer_id, verts.size(), faces.size() / 3])
	_surface_received_by_client = true
	_surface_verts = verts
	_surface_faces = faces

# ── Validation ─────────────────────────────────────────────────────────────

func _validate_surface() -> void:
	_assert("Surface has vertices", _surface_verts.size() > 0,
			"%d verts" % _surface_verts.size())
	_assert("Surface has triangles", _surface_faces.size() >= 3,
			"%d indices" % _surface_faces.size())
	_assert("Face count is multiple of 3", _surface_faces.size() % 3 == 0,
			"%d %% 3 = %d" % [_surface_faces.size(), _surface_faces.size() % 3])

	# All face indices in range
	var max_idx := _surface_verts.size() - 1
	var bad_indices := 0
	for idx in _surface_faces:
		if idx < 0 or idx > max_idx:
			bad_indices += 1
	_assert("All face indices in range [0, %d]" % max_idx, bad_indices == 0,
			"%d out-of-range indices" % bad_indices)

	# Mesh approximately covers the unit-ish triangle
	var aabb_min := Vector3(INF, INF, INF)
	var aabb_max := Vector3(-INF, -INF, -INF)
	for v in _surface_verts:
		aabb_min = Vector3(minf(aabb_min.x, v.x), minf(aabb_min.y, v.y), minf(aabb_min.z, v.z))
		aabb_max = Vector3(maxf(aabb_max.x, v.x), maxf(aabb_max.y, v.y), maxf(aabb_max.z, v.z))
	_assert("Mesh AABB spans ~1 unit in X", aabb_max.x - aabb_min.x > 0.5,
			"span_x=%.3f" % (aabb_max.x - aabb_min.x))
	_assert("Mesh AABB spans ~0.866 units in Z", aabb_max.z - aabb_min.z > 0.4,
			"span_z=%.3f" % (aabb_max.z - aabb_min.z))

# ── Reporting ──────────────────────────────────────────────────────────────

func _assert(name: String, passed: bool, detail: String) -> void:
	_results.append([name, passed, detail])
	var icon := "✓" if passed else "✗"
	var msg := "%s %s" % [icon, name]
	if detail != "":
		msg += "  (%s)" % detail
	print(msg)

func _finish() -> void:
	var passed := 0
	var failed := 0
	for r in _results:
		if r[1]: passed += 1
		else: failed += 1

	print("\n──────────────────────────────────────────")
	if failed == 0:
		print("ALL %d TESTS PASSED" % passed)
	else:
		print("%d PASSED  /  %d FAILED" % [passed, failed])
		for r in _results:
			if not r[1]:
				print("  FAIL: %s" % r[0])
	print("──────────────────────────────────────────\n")

	quit(0 if failed == 0 else 1)
