## ENet-based fabric transport for CASSIE network tests.
##
## Two channels:
##   0 — unreliable (entity position packets, 30 Hz)
##   1 — reliable   (strokes, surfaces, commands)
##
## Usage:
##   var fabric := FabricENet.new()
##   add_child(fabric)
##   fabric.start_server(9000)          # or
##   fabric.connect_to_server("127.0.0.1", 9000)
class_name FabricENet extends Node

signal peer_connected(peer_id: int)
signal peer_disconnected(peer_id: int)
signal stroke_received(peer_id: int, points: PackedVector3Array, normals: PackedVector3Array)
signal surface_received(peer_id: int, vertices: PackedVector3Array, indices: PackedInt32Array)
signal command_received(peer_id: int, cmd: Dictionary)

enum _MsgType { ENTITY = 0, STROKE = 1, SURFACE = 2, COMMAND = 3 }

var _peer := ENetMultiplayerPeer.new()
var _mode := ""  # "server" | "client"

# ── Setup ──────────────────────────────────────────────────────────────────

func start_server(port: int = 9000, max_clients: int = 16) -> Error:
	var err := _peer.create_server(port, max_clients)
	if err != OK:
		push_error("[FabricENet] create_server failed: %s" % err)
		return err
	multiplayer.multiplayer_peer = _peer
	multiplayer.peer_connected.connect(_on_peer_connected)
	multiplayer.peer_disconnected.connect(_on_peer_disconnected)
	_mode = "server"
	print("[FabricENet] Server listening on :%d" % port)
	return OK

func connect_to_server(address: String, port: int = 9000) -> Error:
	var err := _peer.create_client(address, port)
	if err != OK:
		push_error("[FabricENet] create_client failed: %s" % err)
		return err
	multiplayer.multiplayer_peer = _peer
	multiplayer.connected_to_server.connect(_on_connected_to_server)
	multiplayer.connection_failed.connect(_on_connection_failed)
	_mode = "client"
	print("[FabricENet] Connecting to %s:%d …" % [address, port])
	return OK

func get_unique_id() -> int:
	return multiplayer.get_unique_id()

func is_server() -> bool:
	return _mode == "server"

func is_connected_to_server() -> bool:
	return _mode == "client" and multiplayer.has_multiplayer_peer() \
		and _peer.get_connection_status() == MultiplayerPeer.CONNECTION_CONNECTED

# ── Sending ────────────────────────────────────────────────────────────────

## Broadcast a completed stroke to all peers (reliable).
func send_stroke(points: PackedVector3Array, normals: PackedVector3Array) -> void:
	_rpc_broadcast.rpc(_pack_stroke(points, normals))

## Broadcast a triangulated surface mesh to all peers (reliable).
func send_surface(vertices: PackedVector3Array, indices: PackedInt32Array) -> void:
	_rpc_broadcast.rpc(_pack_surface(vertices, indices))

## Broadcast a command dict (reliable).
func send_command(cmd: Dictionary) -> void:
	_rpc_broadcast.rpc(_pack_command(cmd))

# ── RPC plumbing ───────────────────────────────────────────────────────────

@rpc("any_peer", "reliable")
func _rpc_broadcast(data: PackedByteArray) -> void:
	var sender := multiplayer.get_remote_sender_id()
	_dispatch(sender, data)
	if _mode == "server":
		# Relay to every other peer
		for pid in multiplayer.get_peers():
			if pid != sender:
				rpc_id(pid, "_rpc_broadcast", data)

# ── Dispatch received bytes ────────────────────────────────────────────────

func _dispatch(sender: int, data: PackedByteArray) -> void:
	if data.is_empty():
		return
	var msg_type: int = data[0]
	match msg_type:
		_MsgType.STROKE:
			var parsed := _unpack_stroke(data)
			stroke_received.emit(sender, parsed[0], parsed[1])
		_MsgType.SURFACE:
			var parsed := _unpack_surface(data)
			surface_received.emit(sender, parsed[0], parsed[1])
		_MsgType.COMMAND:
			var parsed := _unpack_command(data)
			command_received.emit(sender, parsed)

# ── Serialisation helpers ──────────────────────────────────────────────────

func _pack_stroke(pts: PackedVector3Array, nrm: PackedVector3Array) -> PackedByteArray:
	var buf := StreamPeerBuffer.new()
	buf.put_u8(_MsgType.STROKE)
	buf.put_u32(pts.size())
	for v in pts:
		buf.put_float(v.x); buf.put_float(v.y); buf.put_float(v.z)
	for v in nrm:
		buf.put_float(v.x); buf.put_float(v.y); buf.put_float(v.z)
	return buf.data_array

func _unpack_stroke(data: PackedByteArray) -> Array:
	var buf := StreamPeerBuffer.new()
	buf.data_array = data
	buf.get_u8()  # type byte
	var n := buf.get_u32()
	var pts := PackedVector3Array()
	var nrm := PackedVector3Array()
	for _i in n:
		pts.append(Vector3(buf.get_float(), buf.get_float(), buf.get_float()))
	for _i in n:
		nrm.append(Vector3(buf.get_float(), buf.get_float(), buf.get_float()))
	return [pts, nrm]

func _pack_surface(verts: PackedVector3Array, idx: PackedInt32Array) -> PackedByteArray:
	var buf := StreamPeerBuffer.new()
	buf.put_u8(_MsgType.SURFACE)
	buf.put_u32(verts.size())
	buf.put_u32(idx.size())
	for v in verts:
		buf.put_float(v.x); buf.put_float(v.y); buf.put_float(v.z)
	for i in idx:
		buf.put_32(i)
	return buf.data_array

func _unpack_surface(data: PackedByteArray) -> Array:
	var buf := StreamPeerBuffer.new()
	buf.data_array = data
	buf.get_u8()
	var nv := buf.get_u32()
	var ni := buf.get_u32()
	var verts := PackedVector3Array()
	var idx := PackedInt32Array()
	for _i in nv:
		verts.append(Vector3(buf.get_float(), buf.get_float(), buf.get_float()))
	for _i in ni:
		idx.append(buf.get_32())
	return [verts, idx]

func _pack_command(cmd: Dictionary) -> PackedByteArray:
	var buf := StreamPeerBuffer.new()
	buf.put_u8(_MsgType.COMMAND)
	var json := JSON.stringify(cmd).to_utf8_buffer()
	buf.put_u32(json.size())
	for b in json:
		buf.put_u8(b)
	return buf.data_array

func _unpack_command(data: PackedByteArray) -> Dictionary:
	var buf := StreamPeerBuffer.new()
	buf.data_array = data
	buf.get_u8()
	var n := buf.get_u32()
	var raw := PackedByteArray()
	for _i in n:
		raw.append(buf.get_u8())
	return JSON.parse_string(raw.get_string_from_utf8())

# ── Multiplayer callbacks ─────────────────────────────────────────────────

func _on_peer_connected(id: int) -> void:
	print("[FabricENet] Peer connected: %d" % id)
	peer_connected.emit(id)

func _on_peer_disconnected(id: int) -> void:
	print("[FabricENet] Peer disconnected: %d" % id)
	peer_disconnected.emit(id)

func _on_connected_to_server() -> void:
	print("[FabricENet] Connected to server as peer %d" % multiplayer.get_unique_id())
	peer_connected.emit(1)

func _on_connection_failed() -> void:
	push_error("[FabricENet] Connection failed")

func _exit_tree() -> void:
	if multiplayer.has_multiplayer_peer():
		multiplayer.multiplayer_peer = null
