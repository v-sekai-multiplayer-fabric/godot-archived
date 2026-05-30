extends Node

@export var port: int = 8443
@export var cert_path: String = "res://test_certs/dev.crt"
@export var key_path: String = "res://test_certs/dev.key"

var wt_server: WebTransportPeer

func _ready():
    print("[CASSIE-SRV] Starting WebTransport test server on port ", port)
    
    var cert = X509Certificate.new()
    if cert.load(cert_path) != OK:
        push_error("[CASSIE-SRV] Failed to load cert: " + cert_path)
        get_tree().quit(1)
        return
    
    var key = CryptoKey.new()
    if key.load(key_path) != OK:
        push_error("[CASSIE-SRV] Failed to load key: " + key_path)
        get_tree().quit(1)
        return
    
    wt_server = WebTransportPeer.new()
    var err = wt_server.create_server(port, "/cassie", cert, key)
    if err != OK:
        push_error("[CASSIE-SRV] create_server failed: ", err)
        get_tree().quit(1)
        return
    
    print("[CASSIE-SRV] Listening on wss://localhost:", port, "/cassie")

func _process(_delta):
    if wt_server == null:
        return
    wt_server.poll()
    
    while wt_server.get_available_packet_count() > 0:
        var packet = wt_server.get_packet()
        var peer_id = wt_server.get_packet_peer()
        var json_str = packet.get_string_from_utf8()
        print("[CASSIE-SRV] Peer ", peer_id, " sent: ", json_str)
        
        var req = JSON.parse_string(json_str)
        if req == null or not req.has("method"):
            _send_err(peer_id, "Invalid JSON or missing 'method'")
            continue
        
        match req["method"]:
            "echo":
                _send_ok(peer_id, {"echo": req.get("params", {}), "ts": Time.get_unix_time_from_system()})
            "triangulate":
                _handle_triangulate(peer_id, req.get("params", {}))
            "status":
                _send_ok(peer_id, {"status": "ok", "module": "cassie_native", "classes": [
                    "CassieTriangulator", "CassiePath3D", "CassieSurface",
                    "PolygonTriangulation", "PolygonTriangulationGodot",
                    "IntrinsicTriangulation"
                ]})
            _:
                _send_err(peer_id, "Unknown method: " + str(req["method"]))

func _handle_triangulate(peer_id: int, params: Dictionary):
    var raw_boundary = params.get("boundary", [])
    var target_len = params.get("target_edge_length", 0.05)
    
    if raw_boundary.size() < 3:
        _send_err(peer_id, "Need >= 3 boundary points")
        return
    
    var boundary := PackedVector3Array()
    for pt in raw_boundary:
        if pt is Array and pt.size() >= 3:
            boundary.append(Vector3(float(pt[0]), float(pt[1]), float(pt[2])))
        elif pt is Dictionary and pt.has_all(["x","y","z"]):
            boundary.append(Vector3(float(pt["x"]), float(pt["y"]), float(pt["z"])))
    
    var result = CassieTriangulator.triangulate(boundary, target_len)
    if not result["success"]:
        _send_err(peer_id, "Triangulation failed")
        return
    
    var verts = result["vertices"]
    var faces = result["faces"]
    
    # Convert to JSON-friendly arrays
    var vert_arr: Array = []
    for i in range(verts.size()):
        var v = verts[i]
        vert_arr.append([v.x, v.y, v.z])
    
    var face_arr: Array = []
    for i in range(faces.size()):
        face_arr.append(faces[i])
    
    _send_ok(peer_id, {
        "vertices": vert_arr,
        "faces": face_arr,
        "vertex_count": verts.size(),
        "triangle_count": faces.size() / 3
    })

func _send_ok(peer_id: int, data: Dictionary):
    data["ok"] = true
    var pkt = JSON.stringify(data).to_utf8_buffer()
    wt_server.put_packet(pkt)

func _send_err(peer_id: int, msg: String):
    var pkt = JSON.stringify({"ok": false, "error": msg}).to_utf8_buffer()
    wt_server.put_packet(pkt)

func _exit_tree():
    if wt_server:
        wt_server.close()
        print("[CASSIE-SRV] Server stopped")
