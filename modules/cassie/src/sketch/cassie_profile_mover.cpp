#include "cassie_profile_mover.h"

#include "cassie_curvenet_knot.h"
#include "cassie_final_stroke.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/resources/curve.h"

namespace {

inline void insert_into_topk(int p_K, int *p_idx, real_t *p_dsq, int p_new_idx, real_t p_new_dsq) {
	for (int k = 0; k < p_K; ++k) {
		if (p_new_dsq < p_dsq[k]) {
			for (int j = p_K - 1; j > k; --j) {
				p_idx[j] = p_idx[j - 1];
				p_dsq[j] = p_dsq[j - 1];
			}
			p_idx[k] = p_new_idx;
			p_dsq[k] = p_new_dsq;
			return;
		}
	}
}

} // namespace

void CassieProfileMover::bind(const Ref<CassieSurfacePatch> &p_patch,
		const Ref<CassieCurvenet> &p_curvenet) {
	bound_patch = p_patch;
	bound_curvenet = p_curvenet;
	rest_vertex_positions.clear();
	triangles.clear();
	curve_sample_offset.clear();
	bind_sample_positions.clear();
	sample_knot_a.clear();
	sample_knot_b.clear();
	sample_t.clear();
	bind_knot_positions.clear();
	vertex_sample_indices.clear();
	vertex_sample_weights.clear();

	if (p_patch.is_null() || p_curvenet.is_null()) {
		return;
	}
	const int vc = p_patch->get_vertex_count();
	const int tc = p_patch->get_triangle_count();
	if (vc == 0 || tc == 0) {
		return;
	}

	// 1. Snapshot mesh.
	rest_vertex_positions.resize(vc);
	for (int i = 0; i < vc; ++i) {
		rest_vertex_positions[i] = p_patch->get_vertex_position(i);
	}
	triangles.resize(tc);
	for (int i = 0; i < tc; ++i) {
		triangles[i] = p_patch->get_triangle_indices(i);
	}

	// 2. Snapshot knot rest positions.
	const TypedArray<CassieCurvenetKnot> knots = p_curvenet->get_knots();
	const int kc = knots.size();
	bind_knot_positions.resize(kc);
	for (int i = 0; i < kc; ++i) {
		Ref<CassieCurvenetKnot> k = knots[i];
		bind_knot_positions[i] = k.is_valid()
				? k->get_rest_pose_transform().origin
				: Vector3();
	}

	// 3. Sample every curve.
	const TypedArray<CassieFinalStroke> curves = p_curvenet->get_curves();
	const int cc = curves.size();
	curve_sample_offset.reserve(cc + 1);
	curve_sample_offset.push_back(0);
	for (int c = 0; c < cc; ++c) {
		Ref<CassieFinalStroke> stroke = curves[c];
		if (stroke.is_null()) {
			curve_sample_offset.push_back(int(bind_sample_positions.size()));
			continue;
		}
		Ref<Curve3D> curve = stroke->get_curve();
		if (curve.is_null() || curve->get_baked_length() <= real_t(0.0)) {
			curve_sample_offset.push_back(int(bind_sample_positions.size()));
			continue;
		}
		const Vector2i endpoints = p_curvenet->get_curve_endpoint_knots(c);
		const real_t L = curve->get_baked_length();
		for (int s = 0; s < kSamplesPerCurve; ++s) {
			const real_t t = real_t(s) / real_t(kSamplesPerCurve - 1);
			const Vector3 pos = curve->sample_baked(t * L);
			bind_sample_positions.push_back(pos);
			sample_knot_a.push_back(endpoints.x);
			sample_knot_b.push_back(endpoints.y);
			sample_t.push_back(t);
		}
		curve_sample_offset.push_back(int(bind_sample_positions.size()));
	}

	// 4. Per-vertex K-nearest IDW. Brute-force over the sample list — Phase
	// 1.4a is bounded by demo-scale meshes; Phase 1.4b's BVH-driven cut bind
	// supersedes this.
	const int N_samples = int(bind_sample_positions.size());
	vertex_sample_indices.resize(vc * K);
	vertex_sample_weights.resize(vc * K);
	for (int i = 0; i < int(vertex_sample_indices.size()); ++i) {
		vertex_sample_indices[i] = -1;
		vertex_sample_weights[i] = real_t(0.0);
	}
	if (N_samples == 0) {
		return; // no curvenet to drive deform — bind() leaves identity behaviour
	}

	for (int v = 0; v < vc; ++v) {
		const Vector3 &p = rest_vertex_positions[v];
		int near_idx[K];
		real_t near_dsq[K];
		for (int k = 0; k < K; ++k) {
			near_idx[k] = -1;
			near_dsq[k] = real_t(INFINITY);
		}
		for (int s = 0; s < N_samples; ++s) {
			const real_t dsq = p.distance_squared_to(bind_sample_positions[s]);
			if (dsq < near_dsq[K - 1]) {
				insert_into_topk(K, near_idx, near_dsq, s, dsq);
			}
		}
		// Inverse-distance weights with epsilon to avoid division by zero.
		real_t w[K];
		real_t total_w = real_t(0.0);
		for (int k = 0; k < K; ++k) {
			if (near_idx[k] < 0) {
				w[k] = real_t(0.0);
				continue;
			}
			const real_t d = Math::sqrt(near_dsq[k]);
			w[k] = real_t(1.0) / (d + real_t(1e-6));
			total_w += w[k];
		}
		const real_t inv_total = total_w > real_t(1e-12) ? real_t(1.0) / total_w : real_t(0.0);
		for (int k = 0; k < K; ++k) {
			vertex_sample_indices[v * K + k] = near_idx[k];
			vertex_sample_weights[v * K + k] = w[k] * inv_total;
		}
	}
}

Ref<ArrayMesh> CassieProfileMover::deform() const {
	if (bound_patch.is_null() || bound_curvenet.is_null() ||
			rest_vertex_positions.is_empty()) {
		return Ref<ArrayMesh>();
	}

	const int vc = int(rest_vertex_positions.size());
	const int tc = int(triangles.size());

	// 1. Per-knot displacement = current rest-pose origin minus bind-time origin.
	const TypedArray<CassieCurvenetKnot> knots = bound_curvenet->get_knots();
	const int kc = MIN(knots.size(), int(bind_knot_positions.size()));
	LocalVector<Vector3> knot_delta;
	knot_delta.resize(kc);
	for (int i = 0; i < kc; ++i) {
		Ref<CassieCurvenetKnot> k = knots[i];
		const Vector3 curr = k.is_valid()
				? k->get_rest_pose_transform().origin
				: bind_knot_positions[i];
		knot_delta[i] = curr - bind_knot_positions[i];
	}

	// 2. Per-sample delta interpolates along curve from endpoint knots.
	const int N_samples = int(bind_sample_positions.size());
	LocalVector<Vector3> sample_delta;
	sample_delta.resize(N_samples);
	for (int s = 0; s < N_samples; ++s) {
		const int ka = sample_knot_a[s];
		const int kb = sample_knot_b[s];
		const real_t t = sample_t[s];
		const Vector3 da = (ka >= 0 && ka < kc) ? knot_delta[ka] : Vector3();
		const Vector3 db = (kb >= 0 && kb < kc) ? knot_delta[kb] : da;
		sample_delta[s] = da.lerp(db, t);
	}

	// 3. Per-vertex weighted sum of sample displacements.
	PackedVector3Array out_verts;
	out_verts.resize(vc);
	for (int v = 0; v < vc; ++v) {
		Vector3 disp;
		for (int k = 0; k < K; ++k) {
			const int s = vertex_sample_indices[v * K + k];
			if (s < 0) {
				continue;
			}
			disp += vertex_sample_weights[v * K + k] * sample_delta[s];
		}
		out_verts.write[v] = rest_vertex_positions[v] + disp;
	}

	// 4. Reassemble as ArrayMesh with face-averaged normals.
	PackedInt32Array out_idx;
	out_idx.resize(tc * 3);
	for (int t = 0; t < tc; ++t) {
		out_idx.write[t * 3] = triangles[t].x;
		out_idx.write[t * 3 + 1] = triangles[t].y;
		out_idx.write[t * 3 + 2] = triangles[t].z;
	}
	PackedVector3Array out_normals;
	out_normals.resize(vc);
	for (int v = 0; v < vc; ++v) {
		out_normals.write[v] = Vector3();
	}
	for (int t = 0; t < tc; ++t) {
		const Vector3i tri = triangles[t];
		const Vector3 &a = out_verts[tri.x];
		const Vector3 &b = out_verts[tri.y];
		const Vector3 &c = out_verts[tri.z];
		const Vector3 fn = (b - a).cross(c - a);
		out_normals.write[tri.x] += fn;
		out_normals.write[tri.y] += fn;
		out_normals.write[tri.z] += fn;
	}
	for (int v = 0; v < vc; ++v) {
		out_normals.write[v] = out_normals[v].normalized();
	}

	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = out_verts;
	arrays[Mesh::ARRAY_INDEX] = out_idx;
	arrays[Mesh::ARRAY_NORMAL] = out_normals;
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

Ref<ArrayMesh> CassieProfileMover::get_bound_mesh() const {
	if (rest_vertex_positions.is_empty()) {
		return Ref<ArrayMesh>();
	}
	const int vc = int(rest_vertex_positions.size());
	const int tc = int(triangles.size());
	PackedVector3Array verts;
	verts.resize(vc);
	for (int i = 0; i < vc; ++i) {
		verts.write[i] = rest_vertex_positions[i];
	}
	PackedInt32Array idx;
	idx.resize(tc * 3);
	for (int t = 0; t < tc; ++t) {
		idx.write[t * 3] = triangles[t].x;
		idx.write[t * 3 + 1] = triangles[t].y;
		idx.write[t * 3 + 2] = triangles[t].z;
	}
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_INDEX] = idx;
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

void CassieProfileMover::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bind", "patch", "curvenet"),
			&CassieProfileMover::bind);
	ClassDB::bind_method(D_METHOD("deform"), &CassieProfileMover::deform);
	ClassDB::bind_method(D_METHOD("get_bound_mesh"),
			&CassieProfileMover::get_bound_mesh);
	ClassDB::bind_method(D_METHOD("get_crack_edge_count"),
			&CassieProfileMover::get_crack_edge_count);
	ClassDB::bind_method(D_METHOD("is_bound"), &CassieProfileMover::is_bound);
	ClassDB::bind_method(D_METHOD("get_vertex_count"),
			&CassieProfileMover::get_vertex_count);
	ClassDB::bind_method(D_METHOD("get_sample_count"),
			&CassieProfileMover::get_sample_count);
}
