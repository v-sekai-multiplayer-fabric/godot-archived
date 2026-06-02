#include "cassie_sketch_graph.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

void CassieSketchGraphNode::add_edge_id(int p_edge_id) {
	edge_ids.push_back(p_edge_id);
}

void CassieSketchGraphNode::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_id"), &CassieSketchGraphNode::get_id);
	ClassDB::bind_method(D_METHOD("get_position"), &CassieSketchGraphNode::get_position);
	ClassDB::bind_method(D_METHOD("get_normal"), &CassieSketchGraphNode::get_normal);
	ClassDB::bind_method(D_METHOD("get_edge_ids"), &CassieSketchGraphNode::get_edge_ids);
	ClassDB::bind_method(D_METHOD("get_degree"), &CassieSketchGraphNode::get_degree);
	ClassDB::bind_method(D_METHOD("get_is_sharp"), &CassieSketchGraphNode::get_is_sharp);
}

int CassieSketchGraphEdge::get_opposite(int node_id) const {
	return node_id == node_a_id ? node_b_id : node_a_id;
}

Vector3 CassieSketchGraphEdge::get_tangent_away_from(int node_id) const {
	const int n = points.size();
	if (n < 2) {
		return Vector3();
	}
	if (node_id == node_a_id) {
		return (points[1] - points[0]).normalized();
	}
	return (points[n - 2] - points[n - 1]).normalized();
}

void CassieSketchGraphEdge::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_id"), &CassieSketchGraphEdge::get_id);
	ClassDB::bind_method(D_METHOD("get_points"), &CassieSketchGraphEdge::get_points);
	ClassDB::bind_method(D_METHOD("get_normals"), &CassieSketchGraphEdge::get_normals);
	ClassDB::bind_method(D_METHOD("get_node_a_id"), &CassieSketchGraphEdge::get_node_a_id);
	ClassDB::bind_method(D_METHOD("get_node_b_id"), &CassieSketchGraphEdge::get_node_b_id);
	ClassDB::bind_method(D_METHOD("get_opposite", "node_id"),
			&CassieSketchGraphEdge::get_opposite);
}

// ── Graph implementation ────────────────────────────────────────────────────

void CassieSketchGraph::clear() {
	nodes.clear();
	edges.clear();
	next_node_id = 0;
	next_edge_id = 0;
}

int CassieSketchGraph::_find_or_create_node(const Vector3 &p_pos,
		const Vector3 &p_normal) {
	// Linear scan over existing nodes within merge_epsilon. For the
	// modest node counts the editing demo produces (low hundreds) this
	// is fine; the GDScript scaffold has a spatial hash but the C++
	// path stays simple until profiling motivates one.
	for (const KeyValue<int, Ref<CassieSketchGraphNode>> &e : nodes) {
		if (e.value.is_valid() &&
				p_pos.distance_to(e.value->get_position()) <= merge_epsilon) {
			return e.key;
		}
	}
	const int id = next_node_id++;
	Ref<CassieSketchGraphNode> node;
	node.instantiate();
	node->set_id(id);
	node->set_position(p_pos);
	Vector3 n = p_normal;
	if (n.length_squared() > real_t(1e-20)) {
		n = n.normalized();
	} else {
		n = Vector3(0, 1, 0);
	}
	node->set_normal(n);
	nodes.insert(id, node);
	return id;
}

void CassieSketchGraph::_update_node_normal(int p_node_id) {
	HashMap<int, Ref<CassieSketchGraphNode>>::Iterator it = nodes.find(p_node_id);
	if (!it) {
		return;
	}
	Ref<CassieSketchGraphNode> node = it->value;
	const PackedInt32Array eids = node->get_edge_ids();
	Vector3 acc;
	for (int i = 0; i < eids.size(); ++i) {
		HashMap<int, Ref<CassieSketchGraphEdge>>::Iterator eit = edges.find(eids[i]);
		if (!eit || eit->value.is_null()) {
			continue;
		}
		const PackedVector3Array nrms = eit->value->get_normals();
		if (nrms.is_empty()) {
			continue;
		}
		acc += eit->value->get_node_a_id() == p_node_id
				? nrms[0]
				: nrms[nrms.size() - 1];
	}
	if (acc.length_squared() > real_t(1e-10)) {
		node->set_normal(acc.normalized());
	}
}

void CassieSketchGraph::_update_node_sharpness(int p_node_id) {
	HashMap<int, Ref<CassieSketchGraphNode>>::Iterator it = nodes.find(p_node_id);
	if (!it) {
		return;
	}
	Ref<CassieSketchGraphNode> node = it->value;
	const int deg = node->get_degree();
	if (deg != 2) {
		node->set_is_sharp(deg > 2);
		return;
	}
	const PackedInt32Array eids = node->get_edge_ids();
	HashMap<int, Ref<CassieSketchGraphEdge>>::Iterator e0it = edges.find(eids[0]);
	HashMap<int, Ref<CassieSketchGraphEdge>>::Iterator e1it = edges.find(eids[1]);
	if (!e0it || !e1it) {
		node->set_is_sharp(false);
		return;
	}
	const Vector3 t0 = e0it->value->get_tangent_away_from(p_node_id);
	const Vector3 t1 = e1it->value->get_tangent_away_from(p_node_id);
	const real_t cosang = CLAMP(t0.dot(t1), real_t(-1.0), real_t(1.0));
	const real_t angle = Math::acos(cosang);
	// The two tangents both point AWAY from the node, so they're at the
	// supplementary of the curve's turning angle. A truly sharp corner
	// (small turning angle along the curve) gives `angle` close to π, a
	// smooth continuation gives `angle` close to π too. The simpler
	// reading: "sharp" iff the angular gap deviates from π by more than
	// the threshold (i.e., one tangent is not nearly opposite the other).
	node->set_is_sharp(Math::abs(real_t(Math::PI) - angle) > sharp_angle_threshold);
}

int CassieSketchGraph::add_stroke(const PackedVector3Array &p_points,
		const PackedVector3Array &p_normals) {
	if (p_points.size() < 2) {
		return -1;
	}
	const Vector3 pa = p_points[0];
	const Vector3 pb = p_points[p_points.size() - 1];
	const Vector3 na = p_normals.is_empty() ? Vector3(0, 1, 0) : p_normals[0];
	const Vector3 nb = p_normals.is_empty() ? Vector3(0, 1, 0)
			: p_normals[p_normals.size() - 1];

	const int node_a = _find_or_create_node(pa, na);
	const int node_b = _find_or_create_node(pb, nb);

	const int eid = next_edge_id++;
	Ref<CassieSketchGraphEdge> edge;
	edge.instantiate();
	edge->set_id(eid);
	edge->set_points(p_points);
	edge->set_normals(p_normals);
	edge->set_node_a_id(node_a);
	edge->set_node_b_id(node_b);
	edges.insert(eid, edge);

	nodes[node_a]->add_edge_id(eid);
	nodes[node_b]->add_edge_id(eid);

	_update_node_sharpness(node_a);
	_update_node_sharpness(node_b);
	_update_node_normal(node_a);
	_update_node_normal(node_b);
	return eid;
}

Ref<CassieSketchGraphNode> CassieSketchGraph::get_node(int p_id) const {
	HashMap<int, Ref<CassieSketchGraphNode>>::ConstIterator it = nodes.find(p_id);
	return it ? it->value : Ref<CassieSketchGraphNode>();
}

Ref<CassieSketchGraphEdge> CassieSketchGraph::get_edge(int p_id) const {
	HashMap<int, Ref<CassieSketchGraphEdge>>::ConstIterator it = edges.find(p_id);
	return it ? it->value : Ref<CassieSketchGraphEdge>();
}

TypedArray<CassieSketchGraphNode> CassieSketchGraph::get_all_nodes() const {
	TypedArray<CassieSketchGraphNode> result;
	for (const KeyValue<int, Ref<CassieSketchGraphNode>> &e : nodes) {
		result.push_back(e.value);
	}
	return result;
}

TypedArray<CassieSketchGraphEdge> CassieSketchGraph::get_all_edges() const {
	TypedArray<CassieSketchGraphEdge> result;
	for (const KeyValue<int, Ref<CassieSketchGraphEdge>> &e : edges) {
		result.push_back(e.value);
	}
	return result;
}

// Discrete parallel transport along the polyline. At each interior vertex
// of the polyline, the local tangent changes; rotate `v` by the same
// smallest-angle rotation that takes the previous tangent to the next.
// The result keeps v perpendicular-to-tangent to leading order, which is
// the property upstream's Stroke.ParallelTransport relies on.
Vector3 CassieSketchGraphEdge::parallel_transport(const Vector3 &p_v,
		int p_from_node_id) const {
	if (points.size() < 2) {
		return p_v;
	}
	const bool forward = (p_from_node_id == node_a_id);
	Vector3 v = p_v;
	const int n = points.size();
	const Vector3 p0 = forward ? points[0] : points[n - 1];
	const Vector3 p1 = forward ? points[1] : points[n - 2];
	Vector3 prev_t = p1 - p0;
	if (prev_t.length_squared() < real_t(1e-20)) {
		return v;
	}
	prev_t.normalize();
	for (int i = 1; i < n - 1; ++i) {
		const Vector3 pa = forward ? points[i] : points[n - 1 - i];
		const Vector3 pb = forward ? points[i + 1] : points[n - 2 - i];
		Vector3 next_t = pb - pa;
		if (next_t.length_squared() < real_t(1e-20)) {
			continue;
		}
		next_t.normalize();
		const Vector3 axis_unnorm = prev_t.cross(next_t);
		const real_t l2 = axis_unnorm.length_squared();
		if (l2 < real_t(1e-12)) {
			prev_t = next_t;
			continue; // collinear — no rotation
		}
		const real_t cos_a = CLAMP(prev_t.dot(next_t), real_t(-1.0), real_t(1.0));
		const real_t angle = Math::acos(cos_a);
		const Vector3 axis = axis_unnorm / Math::sqrt(l2);
		v = v.rotated(axis, angle);
		prev_t = next_t;
	}
	return v;
}

int CassieSketchGraph::_next_edge_at(int p_node_id, int p_incoming_edge,
		const Vector3 &p_normal, bool p_want_next) const {
	HashMap<int, Ref<CassieSketchGraphNode>>::ConstIterator it =
			nodes.find(p_node_id);
	if (!it) {
		return -1;
	}
	const PackedInt32Array eids = it->value->get_edge_ids();
	if (eids.size() < 2) {
		return -1;
	}
	if (eids.size() == 2) {
		return eids[0] == p_incoming_edge ? eids[1] : eids[0];
	}
	HashMap<int, Ref<CassieSketchGraphEdge>>::ConstIterator inc =
			edges.find(p_incoming_edge);
	if (!inc) {
		return -1;
	}
	const Vector3 t_in = inc->value->get_tangent_away_from(p_node_id);
	const Vector3 ref_unnorm = t_in - p_normal * t_in.dot(p_normal);
	const Vector3 ref = ref_unnorm.normalized();
	if (ref.length_squared() < real_t(1e-10)) {
		const int idx = eids.find(p_incoming_edge);
		return idx >= 0 ? eids[(idx + 1) % eids.size()] : eids[0];
	}
	int best_eid = -1;
	// want_next=true picks smallest CCW angle in (0, 2π).
	// want_next=false picks largest CCW angle in (0, 2π) = smallest CW.
	real_t best_angle = p_want_next ? real_t(2.0) * real_t(Math::PI) + real_t(1.0)
									: real_t(-1.0);
	for (int i = 0; i < eids.size(); ++i) {
		const int eid = eids[i];
		if (eid == p_incoming_edge) {
			continue;
		}
		HashMap<int, Ref<CassieSketchGraphEdge>>::ConstIterator e_it = edges.find(eid);
		if (!e_it) {
			continue;
		}
		const Vector3 t = e_it->value->get_tangent_away_from(p_node_id);
		const Vector3 proj_unnorm = t - p_normal * t.dot(p_normal);
		const Vector3 proj = proj_unnorm.normalized();
		if (proj.length_squared() < real_t(1e-10)) {
			continue;
		}
		const Vector3 cross = ref.cross(proj);
		const real_t sin_a = cross.length() *
				(cross.dot(p_normal) >= 0 ? real_t(1.0) : real_t(-1.0));
		const real_t cos_a = CLAMP(ref.dot(proj), real_t(-1.0), real_t(1.0));
		real_t ang = Math::atan2(sin_a, cos_a);
		if (ang < 0) {
			ang += real_t(2.0) * real_t(Math::PI);
		}
		if (p_want_next) {
			if (ang < best_angle) {
				best_angle = ang;
				best_eid = eid;
			}
		} else {
			if (ang > best_angle) {
				best_angle = ang;
				best_eid = eid;
			}
		}
	}
	return best_eid;
}

int CassieSketchGraph::_next_edge_planar(int p_node_id, int p_incoming_edge,
		const Vector3 &p_plane_normal) const {
	HashMap<int, Ref<CassieSketchGraphNode>>::ConstIterator it = nodes.find(p_node_id);
	if (!it) {
		return -1;
	}
	const Ref<CassieSketchGraphNode> node = it->value;
	const PackedInt32Array eids = node->get_edge_ids();
	if (eids.size() < 2) {
		return -1;
	}
	// Smooth (deg 2) fast path: return the other edge regardless of
	// plane orientation.
	if (eids.size() == 2) {
		return eids[0] == p_incoming_edge ? eids[1] : eids[0];
	}
	// Project each incident edge's tangent into the plane perpendicular
	// to p_plane_normal, then sort by signed angle. Pick the edge whose
	// projected tangent is the next CW after the incoming-reversed.
	HashMap<int, Ref<CassieSketchGraphEdge>>::ConstIterator inc =
			edges.find(p_incoming_edge);
	if (!inc) {
		return -1;
	}
	const Vector3 t_in = inc->value->get_tangent_away_from(p_node_id);
	const Vector3 ref_unnorm = t_in - p_plane_normal * t_in.dot(p_plane_normal);
	const Vector3 ref = ref_unnorm.normalized();
	if (ref.length_squared() < real_t(1e-10)) {
		// Degenerate — fall back to next index.
		const int idx = eids.find(p_incoming_edge);
		return idx >= 0 ? eids[(idx + 1) % eids.size()] : eids[0];
	}
	int best_eid = -1;
	real_t best_angle = real_t(2.0) * real_t(Math::PI) + real_t(1.0);
	for (int i = 0; i < eids.size(); ++i) {
		const int eid = eids[i];
		if (eid == p_incoming_edge) {
			continue;
		}
		HashMap<int, Ref<CassieSketchGraphEdge>>::ConstIterator e_it = edges.find(eid);
		if (!e_it) {
			continue;
		}
		const Vector3 t = e_it->value->get_tangent_away_from(p_node_id);
		const Vector3 proj_unnorm = t - p_plane_normal * t.dot(p_plane_normal);
		const Vector3 proj = proj_unnorm.normalized();
		if (proj.length_squared() < real_t(1e-10)) {
			continue;
		}
		// Signed angle CCW from ref to proj, in [0, 2π).
		const Vector3 cross = ref.cross(proj);
		const real_t sin_a = cross.length() *
				(cross.dot(p_plane_normal) >= 0 ? real_t(1.0) : real_t(-1.0));
		const real_t cos_a = CLAMP(ref.dot(proj), real_t(-1.0), real_t(1.0));
		real_t ang = Math::atan2(sin_a, cos_a);
		if (ang < 0) {
			ang += real_t(2.0) * real_t(Math::PI);
		}
		if (ang < best_angle) {
			best_angle = ang;
			best_eid = eid;
		}
	}
	return best_eid;
}

// CycleDetection.cs port — see Assets/Scripts/Data/Graph/CycleDetection.cs
// in upstream Unity CASSIE. Maintains a `current_normal` propagated by
// parallel transport along each segment; selects the next edge at each
// node via CCW (next) or CW (previous) angular ordering relative to that
// transported normal; flips the `reversed` flag when the next node's
// stored normal opposes the transported one.
//
// Adds an explicit manifold cycle counter per edge — caps cycles per
// segment at 2 (one per side), which prevents the outer-face walk from
// being enumerated and stops redundant re-walks of inner faces.
Array CassieSketchGraph::find_cycles() const {
	Array out;
	const int edge_count = edges.size();
	if (edge_count < 3) {
		return out;
	}
	// Half-edge visit set: (edge_id << 32) | start_node_id.
	HashSet<uint64_t> visited;
	// Per-edge cycle count for the manifold constraint.
	HashMap<int, int> cycle_count;
	for (const KeyValue<int, Ref<CassieSketchGraphEdge>> &kv : edges) {
		cycle_count[kv.key] = 0;
	}
	for (const KeyValue<int, Ref<CassieSketchGraphEdge>> &kv : edges) {
		const int eid = kv.key;
		const int starts[2] = { kv.value->get_node_a_id(),
								kv.value->get_node_b_id() };
		for (int side = 0; side < 2; ++side) {
			const int start_nid = starts[side];
			const uint64_t key0 =
					(uint64_t(uint32_t(eid)) << 32) | uint64_t(uint32_t(start_nid));
			if (visited.has(key0)) {
				continue;
			}
			// Manifold check at entry: segment already in 2 cycles → outer
			// face / non-planar reuse; skip per upstream's
			// `g.ExistingCyclesCount(currentSegment) >= 2` break.
			if (cycle_count[eid] >= 2) {
				continue;
			}
			Ref<CassieSketchGraphNode> seed_node = get_node(start_nid);
			if (seed_node.is_null()) {
				continue;
			}
			// Initial normal: stored seed-node normal. For raw_data input
			// (no per-vertex normals) this is the default (0,1,0); for
			// authored sketches it'll be the per-stroke normal acc.
			Vector3 current_normal = seed_node->get_normal();
			bool reversed = false;

			LocalVector<int> path;
			HashSet<int> path_set;
			int current_eid = eid;
			int current_nid = start_nid;
			const int max_steps = edge_count + 2;
			bool closed = false;
			for (int step = 0; step < max_steps; ++step) {
				if (cycle_count[current_eid] >= 2) {
					break;
				}
				const uint64_t kvis =
						(uint64_t(uint32_t(current_eid)) << 32) |
						uint64_t(uint32_t(current_nid));
				visited.insert(kvis);
				path.push_back(current_eid);
				path_set.insert(current_eid);

				Ref<CassieSketchGraphEdge> cur_edge = get_edge(current_eid);
				if (cur_edge.is_null()) {
					break;
				}
				const int next_nid = cur_edge->get_opposite(current_nid);
				// Parallel transport the normal along this segment.
				current_normal = cur_edge->parallel_transport(
						current_normal, current_nid);
				if (current_normal.length_squared() > real_t(1e-10)) {
					current_normal = current_normal.normalized();
				}
				// Angular pick at the next node — CCW (want_next=true if
				// !reversed, equivalent to "previous" in upstream's
				// convention). Sharp-node GetInPlane path not implemented;
				// non-sharp ordering covers the common case.
				const int next_eid = _next_edge_at(next_nid, current_eid,
						current_normal, /*p_want_next=*/!reversed);
				if (next_eid < 0) {
					break;
				}
				// Normal-consistency check at next node: if the stored node
				// normal opposes our transported one, flip reversed flag.
				Ref<CassieSketchGraphNode> next_node = get_node(next_nid);
				if (next_node.is_valid()) {
					const Vector3 nn = next_node->get_normal();
					if (nn.length_squared() > real_t(1e-10) &&
							current_normal.length_squared() > real_t(1e-10) &&
							current_normal.dot(nn) < 0) {
						reversed = !reversed;
					}
				}
				if (next_eid == eid && next_nid == start_nid) {
					if (path.size() >= 3) {
						PackedInt32Array cycle;
						cycle.resize(int(path.size()));
						int *w = cycle.ptrw();
						for (uint32_t i = 0; i < path.size(); ++i) {
							w[i] = path[i];
						}
						out.push_back(cycle);
						for (uint32_t i = 0; i < path.size(); ++i) {
							cycle_count[path[i]]++;
						}
						closed = true;
					}
					break;
				}
				if (path_set.has(next_eid)) {
					break;
				}
				current_eid = next_eid;
				current_nid = next_nid;
			}
			(void)closed;
		}
	}
	return out;
}

PackedVector3Array CassieSketchGraph::sample_cycle_boundary(
		const PackedInt32Array &p_cycle_edge_ids,
		real_t p_target_edge_length) const {
	PackedVector3Array out;
	const int N = p_cycle_edge_ids.size();
	if (N < 3 || p_target_edge_length <= 0) {
		return out;
	}
	for (int i = 0; i < N; ++i) {
		const int eid = p_cycle_edge_ids[i];
		Ref<CassieSketchGraphEdge> edge = get_edge(eid);
		if (edge.is_null()) {
			continue;
		}
		// The exit node from edge `eid` is the node it shares with the
		// next edge in the cycle (wraparound at the end).
		const int next_eid = p_cycle_edge_ids[(i + 1) % N];
		Ref<CassieSketchGraphEdge> next_edge = get_edge(next_eid);
		if (next_edge.is_null()) {
			continue;
		}
		const int a = edge->get_node_a_id();
		const int b = edge->get_node_b_id();
		const int na = next_edge->get_node_a_id();
		const int nb = next_edge->get_node_b_id();
		int exit_nid = -1;
		if (a == na || a == nb) {
			exit_nid = a;
		} else if (b == na || b == nb) {
			exit_nid = b;
		} else {
			continue;
		}
		const int entry_nid = edge->get_opposite(exit_nid);
		const bool reversed = (entry_nid == b);

		const PackedVector3Array pts = edge->get_points();
		const int M = pts.size();
		if (M < 2) {
			continue;
		}
		real_t seg_len = 0;
		for (int j = 0; j < M - 1; ++j) {
			seg_len += pts[j].distance_to(pts[j + 1]);
		}
		const int samples = MAX(2,
				int(Math::round(seg_len / p_target_edge_length)));

		// Walk edge points from entry → exit. When `reversed`, mirror
		// the parametric lookup so the output stays in CCW cycle order.
		for (int s = 0; s < samples; ++s) {
			const real_t t = real_t(s) / real_t(samples);
			const real_t idx_f = t * real_t(M - 1);
			const int idx0 = CLAMP(int(Math::floor(idx_f)), 0, M - 2);
			const real_t frac = idx_f - real_t(idx0);
			Vector3 p;
			if (!reversed) {
				p = pts[idx0].lerp(pts[idx0 + 1], frac);
			} else {
				p = pts[M - 1 - idx0].lerp(pts[M - 2 - idx0], frac);
			}
			out.push_back(p);
		}
	}
	return out;
}

void CassieSketchGraph::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_merge_epsilon", "value"),
			&CassieSketchGraph::set_merge_epsilon);
	ClassDB::bind_method(D_METHOD("get_merge_epsilon"),
			&CassieSketchGraph::get_merge_epsilon);
	ClassDB::bind_method(D_METHOD("clear"), &CassieSketchGraph::clear);
	ClassDB::bind_method(D_METHOD("add_stroke", "points", "normals"),
			&CassieSketchGraph::add_stroke);
	ClassDB::bind_method(D_METHOD("get_edge_count"),
			&CassieSketchGraph::get_edge_count);
	ClassDB::bind_method(D_METHOD("get_node_count"),
			&CassieSketchGraph::get_node_count);
	ClassDB::bind_method(D_METHOD("get_node", "id"),
			&CassieSketchGraph::get_node);
	ClassDB::bind_method(D_METHOD("get_edge", "id"),
			&CassieSketchGraph::get_edge);
	ClassDB::bind_method(D_METHOD("get_all_nodes"),
			&CassieSketchGraph::get_all_nodes);
	ClassDB::bind_method(D_METHOD("get_all_edges"),
			&CassieSketchGraph::get_all_edges);
	ClassDB::bind_method(D_METHOD("find_cycles"),
			&CassieSketchGraph::find_cycles);
	ClassDB::bind_method(D_METHOD("sample_cycle_boundary",
			"cycle_edge_ids", "target_edge_length"),
			&CassieSketchGraph::sample_cycle_boundary);
}
