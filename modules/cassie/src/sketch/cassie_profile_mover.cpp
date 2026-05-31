#include "cassie_profile_mover.h"

#include "cassie_curvenet_knot.h"
#include "cassie_final_stroke.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/resources/curve.h"

#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>

// PIMPL state for the harmonic solve — Eigen types live here so the
// public header stays free of Eigen includes.
struct CassieProfileMoverHarmonic {
	Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> ldlt_factor;
	Eigen::SparseMatrix<double> L_IB;
};

CassieProfileMover::CassieProfileMover() = default;
CassieProfileMover::~CassieProfileMover() = default;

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

	// 2b. Reset crack accounting; the cut pass runs after sampling.
	crack_edge_count_value = 0;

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

	// 3b. Cut-cell crack pass — duplicates mesh vertices that lie on a
	// curvenet curve when their incident triangles straddle the curve. All
	// downstream bookkeeping (IDW K-nearest, harmonic Laplacian, deform
	// output) sees the cut topology, so re-fetch vc after the cut.
	_apply_cut_topology();
	const int vc_post_cut = int(rest_vertex_positions.size());

	// 4. Per-vertex K-nearest IDW. Brute-force fell over at 100k+ vertices,
	// so build a DynamicBVH over the sample positions and query with an
	// expanding box until the K-th nearest distance lies inside the box.
	const int N_samples = int(bind_sample_positions.size());
	vertex_sample_indices.resize(vc_post_cut * K);
	vertex_sample_weights.resize(vc_post_cut * K);
	for (int i = 0; i < int(vertex_sample_indices.size()); ++i) {
		vertex_sample_indices[i] = -1;
		vertex_sample_weights[i] = real_t(0.0);
	}
	sample_bvh.clear();
	if (N_samples == 0) {
		return; // no curvenet to drive deform — bind() leaves identity behaviour
	}

	const real_t kPointEps = real_t(1e-4);
	for (int s = 0; s < N_samples; ++s) {
		const Vector3 &p = bind_sample_positions[s];
		AABB box(p - Vector3(kPointEps, kPointEps, kPointEps),
				Vector3(kPointEps, kPointEps, kPointEps) * real_t(2.0));
		sample_bvh.insert(box, reinterpret_cast<void *>(uintptr_t(s)));
	}
	// Initial search radius = 4× average consecutive-sample spacing.
	double total_spacing = 0.0;
	int spacing_count = 0;
	for (uint32_t c = 0; c + 1 < curve_sample_offset.size(); ++c) {
		const int s0 = curve_sample_offset[c];
		const int s1 = curve_sample_offset[c + 1];
		for (int s = s0; s + 1 < s1; ++s) {
			total_spacing += double(
					bind_sample_positions[s].distance_to(bind_sample_positions[s + 1]));
			++spacing_count;
		}
	}
	initial_sample_search_radius = spacing_count > 0
			? real_t(total_spacing / double(spacing_count)) * real_t(4.0)
			: real_t(1.0);
	if (initial_sample_search_radius <= real_t(0.0)) {
		initial_sample_search_radius = real_t(1.0);
	}

	struct NearestKCollector {
		const CassieProfileMover *self;
		Vector3 query;
		int *near_idx;
		real_t *near_dsq;
		int top_k;
		bool operator()(void *p_data) {
			const int s = int(uintptr_t(p_data));
			const real_t dsq = query.distance_squared_to(self->bind_sample_positions[s]);
			if (dsq < near_dsq[top_k - 1]) {
				insert_into_topk(top_k, near_idx, near_dsq, s, dsq);
			}
			return false; // keep visiting
		}
	};

	for (int v = 0; v < vc_post_cut; ++v) {
		const Vector3 &p = rest_vertex_positions[v];
		int near_idx[K];
		real_t near_dsq[K];
		for (int k = 0; k < K; ++k) {
			near_idx[k] = -1;
			near_dsq[k] = real_t(INFINITY);
		}
		NearestKCollector c{ this, p, near_idx, near_dsq, K };
		real_t r = initial_sample_search_radius;
		for (int attempt = 0; attempt < 24; ++attempt) {
			AABB box(p - Vector3(r, r, r), Vector3(r, r, r) * real_t(2.0));
			sample_bvh.aabb_query(box, c);
			// Converged once K slots are filled AND the farthest of the K
			// lies within the search radius (any unseen sample would be
			// strictly farther).
			if (near_idx[K - 1] >= 0 &&
					Math::sqrt(near_dsq[K - 1]) <= r) {
				break;
			}
			r *= real_t(2.0);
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

	// Phase 1.4b — build the harmonic-solve state on top of the IDW state.
	// On failure (degenerate geometry, no boundary identified, sparse-LDLT
	// rejected, etc.), harmonic_ready stays false and deform() falls back
	// to IDW.
	_build_harmonic_state();
}

int CassieProfileMover::get_forward_level_size(int p_level) const {
	if (p_level < 0 || p_level + 1 >= int(forward_level_offset.size())) {
		return 0;
	}
	return forward_level_offset[p_level + 1] - forward_level_offset[p_level];
}

int CassieProfileMover::get_backward_level_size(int p_level) const {
	if (p_level < 0 || p_level + 1 >= int(backward_level_offset.size())) {
		return 0;
	}
	return backward_level_offset[p_level + 1] - backward_level_offset[p_level];
}

void CassieProfileMover::_apply_cut_topology() {
	// Vertex-doubling cut. For each mesh vertex whose nearest curvenet
	// sample is within ~half an edge, classify each incident triangle by
	// the sign of (centroid - vertex) · side_normal where side_normal =
	// curve_tangent × vertex_surface_normal. When both signs are present,
	// duplicate the vertex: the original keeps the negative-side
	// triangles, the duplicate (appended to rest_vertex_positions) takes
	// the positive-side triangles. The cotangent Laplacian then has no
	// cross-curve cot contributions because no triangle uses both copies.

	const int vc = int(rest_vertex_positions.size());
	const int tc = int(triangles.size());
	const int N_samples = int(bind_sample_positions.size());
	if (vc == 0 || tc == 0 || N_samples == 0) {
		return;
	}

	// Average edge length sets the on-curve threshold.
	double total_edge = 0.0;
	int edge_count = 0;
	for (int t = 0; t < tc; ++t) {
		const Vector3i tri = triangles[t];
		const Vector3 &a = rest_vertex_positions[tri.x];
		const Vector3 &b = rest_vertex_positions[tri.y];
		const Vector3 &c = rest_vertex_positions[tri.z];
		total_edge += double(a.distance_to(b)) + double(b.distance_to(c)) + double(c.distance_to(a));
		edge_count += 3;
	}
	const double avg_edge = edge_count > 0 ? total_edge / double(edge_count) : 1.0;
	const real_t on_curve_thresh = real_t(avg_edge * 0.5);
	const real_t on_curve_thresh_sq = on_curve_thresh * on_curve_thresh;

	// Per-vertex incident-triangle list.
	LocalVector<LocalVector<int>> vert_to_tris;
	vert_to_tris.resize(vc);
	for (int t = 0; t < tc; ++t) {
		vert_to_tris[triangles[t].x].push_back(t);
		vert_to_tris[triangles[t].y].push_back(t);
		vert_to_tris[triangles[t].z].push_back(t);
	}

	// Per-vertex average surface normal (sum of incident face normals).
	LocalVector<Vector3> vert_normals;
	vert_normals.resize(vc);
	for (int v = 0; v < vc; ++v) {
		vert_normals[v] = Vector3();
	}
	for (int t = 0; t < tc; ++t) {
		const Vector3i tri = triangles[t];
		const Vector3 &a = rest_vertex_positions[tri.x];
		const Vector3 &b = rest_vertex_positions[tri.y];
		const Vector3 &c = rest_vertex_positions[tri.z];
		const Vector3 fn = (b - a).cross(c - a);
		vert_normals[tri.x] += fn;
		vert_normals[tri.y] += fn;
		vert_normals[tri.z] += fn;
	}
	for (int v = 0; v < vc; ++v) {
		const Vector3 n = vert_normals[v];
		if (n.length_squared() > real_t(1e-12)) {
			vert_normals[v] = n.normalized();
		}
	}

	// Find the curve a given sample belongs to.
	auto curve_of_sample = [&](int p_sample) -> int {
		for (uint32_t c = 0; c + 1 < curve_sample_offset.size(); ++c) {
			if (p_sample >= curve_sample_offset[c] &&
					p_sample < curve_sample_offset[c + 1]) {
				return int(c);
			}
		}
		return -1;
	};

	int doubled_count = 0;
	for (int v = 0; v < vc; ++v) {
		const Vector3 &p = rest_vertex_positions[v];
		// Nearest sample (brute force — N_samples is small compared to vc).
		int near_s = -1;
		real_t near_dsq = real_t(INFINITY);
		for (int s = 0; s < N_samples; ++s) {
			const real_t dsq = p.distance_squared_to(bind_sample_positions[s]);
			if (dsq < near_dsq) {
				near_dsq = dsq;
				near_s = s;
			}
		}
		if (near_s < 0 || near_dsq > on_curve_thresh_sq) {
			continue;
		}
		const int c_idx = curve_of_sample(near_s);
		if (c_idx < 0) {
			continue;
		}
		const int s0 = curve_sample_offset[c_idx];
		const int s1 = curve_sample_offset[c_idx + 1];
		// Only cut at curve interiors. Endpoint samples mark knot
		// positions where multiple curves can converge; cutting there
		// would slit the mesh open at every knot (a cube corner sits at
		// a 3-curve intersection — cutting it produces 16 vertices for
		// what should stay as 8).
		if (near_s == s0 || near_s == s1 - 1) {
			continue;
		}
		const int prev_s = near_s - 1;
		const int next_s = near_s + 1;
		if (prev_s == next_s) {
			continue;
		}
		const Vector3 tangent = (bind_sample_positions[next_s] - bind_sample_positions[prev_s]).normalized();
		const Vector3 side_n_raw = tangent.cross(vert_normals[v]);
		if (side_n_raw.length_squared() < real_t(1e-12)) {
			continue;
		}
		const Vector3 side_n = side_n_raw.normalized();

		// Classify incident triangles by side.
		const LocalVector<int> &incident = vert_to_tris[v];
		LocalVector<int> tris_pos;
		LocalVector<int> tris_neg;
		for (uint32_t i = 0; i < incident.size(); ++i) {
			const int t = incident[i];
			const Vector3i tri = triangles[t];
			const Vector3 centroid = (rest_vertex_positions[tri.x] +
											 rest_vertex_positions[tri.y] +
											 rest_vertex_positions[tri.z]) /
					real_t(3.0);
			const real_t side_val = (centroid - p).dot(side_n);
			if (side_val > real_t(0.0)) {
				tris_pos.push_back(t);
			} else {
				tris_neg.push_back(t);
			}
		}
		if (tris_pos.is_empty() || tris_neg.is_empty()) {
			continue; // all triangles on one side — no cut here
		}

		// Duplicate the vertex; route positive-side triangles to the copy.
		const int v_dup = int(rest_vertex_positions.size());
		rest_vertex_positions.push_back(p);
		for (uint32_t i = 0; i < tris_pos.size(); ++i) {
			const int t = tris_pos[i];
			Vector3i &cut_tri = triangles[t];
			if (cut_tri.x == v) {
				cut_tri.x = v_dup;
			}
			if (cut_tri.y == v) {
				cut_tri.y = v_dup;
			}
			if (cut_tri.z == v) {
				cut_tri.z = v_dup;
			}
		}
		++doubled_count;
	}
	crack_edge_count_value = doubled_count;
}

void CassieProfileMover::_build_harmonic_state() {
	harmonic_ready = false;
	mesh_to_partition.clear();
	is_boundary.clear();
	interior_to_mesh.clear();
	boundary_to_mesh.clear();
	boundary_driver_sample.clear();
	boundary_rest_offset.clear();
	interior_detail.clear();
	harmonic_impl.reset();

	const int vc = int(rest_vertex_positions.size());
	const int tc = int(triangles.size());
	const int N_samples = int(bind_sample_positions.size());
	if (vc < 3 || tc == 0 || N_samples == 0) {
		return;
	}

	// Average mesh edge length — sets the boundary "near a curve" threshold.
	double total_edge = 0.0;
	int edge_count = 0;
	for (int t = 0; t < tc; ++t) {
		const Vector3i tri = triangles[t];
		const Vector3 &a = rest_vertex_positions[tri.x];
		const Vector3 &b = rest_vertex_positions[tri.y];
		const Vector3 &c = rest_vertex_positions[tri.z];
		total_edge += double(a.distance_to(b)) + double(b.distance_to(c)) + double(c.distance_to(a));
		edge_count += 3;
	}
	const double avg_edge = edge_count > 0 ? total_edge / double(edge_count) : 1.0;
	const double boundary_thresh = avg_edge * 1.25; // < ~one edge from a curve sample
	const double boundary_thresh_sq = boundary_thresh * boundary_thresh;

	// Classify each vertex by distance to its nearest sample (already
	// available in vertex_sample_indices[v * K + 0] from the IDW pass).
	mesh_to_partition.resize(vc);
	is_boundary.resize(vc);
	for (int v = 0; v < vc; ++v) {
		const int nearest_s = vertex_sample_indices[v * K + 0];
		if (nearest_s < 0) {
			is_boundary[v] = false;
			continue;
		}
		const double dsq = double(rest_vertex_positions[v].distance_squared_to(
				bind_sample_positions[nearest_s]));
		is_boundary[v] = dsq <= boundary_thresh_sq;
	}
	// Build I-list and B-list.
	for (int v = 0; v < vc; ++v) {
		if (is_boundary[v]) {
			mesh_to_partition[v] = int(boundary_to_mesh.size());
			boundary_to_mesh.push_back(v);
		} else {
			mesh_to_partition[v] = int(interior_to_mesh.size());
			interior_to_mesh.push_back(v);
		}
	}
	const int Ni = int(interior_to_mesh.size());
	const int Nb = int(boundary_to_mesh.size());
	if (Ni == 0 || Nb == 0) {
		return; // need both partitions
	}

	// Boundary driver assignments — each boundary vertex tracks its nearest
	// sample and the rest-pose offset from sample to vertex.
	boundary_driver_sample.resize(Nb);
	boundary_rest_offset.resize(Nb);
	for (int b = 0; b < Nb; ++b) {
		const int v = boundary_to_mesh[b];
		const int s = vertex_sample_indices[v * K + 0];
		boundary_driver_sample[b] = s;
		boundary_rest_offset[b] = rest_vertex_positions[v] - bind_sample_positions[s];
	}

	// Assemble the cotangent Laplacian L over the full mesh.
	std::vector<Eigen::Triplet<double>> triplets;
	triplets.reserve(size_t(tc) * 12);
	auto cot_at = [](const Vector3 &p, const Vector3 &q, const Vector3 &r) -> double {
		const Vector3 u = q - p;
		const Vector3 v = r - p;
		const double dot = double(u.dot(v));
		const double cross = double(u.cross(v).length());
		return cross > 1e-12 ? dot / cross : 0.0;
	};
	for (int t = 0; t < tc; ++t) {
		const Vector3i tri = triangles[t];
		const Vector3 &a = rest_vertex_positions[tri.x];
		const Vector3 &b = rest_vertex_positions[tri.y];
		const Vector3 &c = rest_vertex_positions[tri.z];
		// Cot at vertex k of the angle opposite to the edge (i, j).
		const double half_cot_a = 0.5 * cot_at(a, b, c);
		const double half_cot_b = 0.5 * cot_at(b, c, a);
		const double half_cot_c = 0.5 * cot_at(c, a, b);
		auto add_edge = [&](int i, int j, double w) {
			triplets.emplace_back(i, j, -w);
			triplets.emplace_back(j, i, -w);
			triplets.emplace_back(i, i, w);
			triplets.emplace_back(j, j, w);
		};
		add_edge(tri.y, tri.z, half_cot_a); // edge (b, c) ← cot at a
		add_edge(tri.z, tri.x, half_cot_b); // edge (c, a) ← cot at b
		add_edge(tri.x, tri.y, half_cot_c); // edge (a, b) ← cot at c
	}
	Eigen::SparseMatrix<double> L(vc, vc);
	L.setFromTriplets(triplets.begin(), triplets.end());

	// Partition into L_II + L_IB. Iterate the assembled L's non-zeros and
	// route each entry into the appropriate block.
	std::vector<Eigen::Triplet<double>> tri_II;
	std::vector<Eigen::Triplet<double>> tri_IB;
	tri_II.reserve(L.nonZeros());
	tri_IB.reserve(L.nonZeros());
	for (int k = 0; k < L.outerSize(); ++k) {
		for (Eigen::SparseMatrix<double>::InnerIterator it(L, k); it; ++it) {
			const int i = int(it.row());
			const int j = int(it.col());
			if (is_boundary[i]) {
				continue; // boundary rows aren't part of the harmonic solve
			}
			const int li = mesh_to_partition[i];
			if (is_boundary[j]) {
				tri_IB.emplace_back(li, mesh_to_partition[j], it.value());
			} else {
				tri_II.emplace_back(li, mesh_to_partition[j], it.value());
			}
		}
	}
	harmonic_impl.reset(new CassieProfileMoverHarmonic());
	Eigen::SparseMatrix<double> L_II(Ni, Ni);
	L_II.setFromTriplets(tri_II.begin(), tri_II.end());
	harmonic_impl->L_IB.resize(Ni, Nb);
	harmonic_impl->L_IB.setFromTriplets(tri_IB.begin(), tri_IB.end());
	L_II.makeCompressed();
	harmonic_impl->L_IB.makeCompressed();

	// Regularize the diagonal slightly so SimplicialLDLT doesn't trip on
	// numerical-zero rows produced by degenerate triangles or isolated
	// interior vertices.
	for (int i = 0; i < Ni; ++i) {
		L_II.coeffRef(i, i) += 1e-9;
	}

	harmonic_impl->ldlt_factor.compute(L_II);
	if (harmonic_impl->ldlt_factor.info() != Eigen::Success) {
		// SimplicialLDLT rejected the matrix (not PSD, etc.) — fall back.
		harmonic_impl.reset();
		return;
	}

	// ENG-52 — build the level-set schedule for L's forward/backward
	// substitution. For row i, level[i] = 1 + max(level[j]) for all j with
	// L(i, j) != 0 and j < i. Rows with no off-diagonal nonzeros land at
	// level 0. Within a level, rows can solve in parallel; serialize
	// between levels. The same schedule reversed drives backward sub.
	{
		const Eigen::SparseMatrix<double> L_view = harmonic_impl->ldlt_factor.matrixL();
		LocalVector<int> level;
		level.resize(Ni);
		int max_level = 0;
		for (int i = 0; i < Ni; ++i) {
			level[i] = 0;
		}
		for (int k = 0; k < L_view.outerSize(); ++k) {
			for (Eigen::SparseMatrix<double>::InnerIterator it(L_view, k); it; ++it) {
				const int row = int(it.row());
				const int col = int(it.col());
				if (col >= row) {
					continue;
				}
				const int candidate = level[col] + 1;
				if (candidate > level[row]) {
					level[row] = candidate;
				}
			}
		}
		for (int i = 0; i < Ni; ++i) {
			if (level[i] > max_level) {
				max_level = level[i];
			}
		}
		const int num_levels = max_level + 1;
		forward_level_offset.resize(num_levels + 1);
		for (int k = 0; k <= num_levels; ++k) {
			forward_level_offset[k] = 0;
		}
		for (int i = 0; i < Ni; ++i) {
			++forward_level_offset[level[i] + 1];
		}
		for (int k = 1; k <= num_levels; ++k) {
			forward_level_offset[k] += forward_level_offset[k - 1];
		}
		forward_level_rows.resize(Ni);
		LocalVector<int> cursor;
		cursor.resize(num_levels);
		for (int k = 0; k < num_levels; ++k) {
			cursor[k] = forward_level_offset[k];
		}
		for (int i = 0; i < Ni; ++i) {
			const int lv = level[i];
			forward_level_rows[cursor[lv]++] = i;
		}
		// Backward sub mirrors the schedule — same rows, traversed in
		// reverse level order.
		backward_level_offset.resize(num_levels + 1);
		backward_level_rows.resize(Ni);
		for (int k = 0; k <= num_levels; ++k) {
			backward_level_offset[k] = forward_level_offset[num_levels] -
					forward_level_offset[num_levels - k];
		}
		int b_cursor = 0;
		for (int k = num_levels - 1; k >= 0; --k) {
			const int lo = forward_level_offset[k];
			const int hi = forward_level_offset[k + 1];
			for (int j = lo; j < hi; ++j) {
				backward_level_rows[b_cursor++] = forward_level_rows[j];
			}
		}
	}

	// Detail offsets: d = x_I_rest - L_II^{-1} (-L_IB x_B_rest).
	Eigen::VectorXd xb_rest(Nb);
	Eigen::VectorXd yb_rest(Nb);
	Eigen::VectorXd zb_rest(Nb);
	for (int b = 0; b < Nb; ++b) {
		const Vector3 &p = rest_vertex_positions[boundary_to_mesh[b]];
		xb_rest[b] = double(p.x);
		yb_rest[b] = double(p.y);
		zb_rest[b] = double(p.z);
	}
	const Eigen::VectorXd rhs_x_rest = -harmonic_impl->L_IB * xb_rest;
	const Eigen::VectorXd rhs_y_rest = -harmonic_impl->L_IB * yb_rest;
	const Eigen::VectorXd rhs_z_rest = -harmonic_impl->L_IB * zb_rest;
	const Eigen::VectorXd xi_harm = harmonic_impl->ldlt_factor.solve(rhs_x_rest);
	const Eigen::VectorXd yi_harm = harmonic_impl->ldlt_factor.solve(rhs_y_rest);
	const Eigen::VectorXd zi_harm = harmonic_impl->ldlt_factor.solve(rhs_z_rest);
	if (harmonic_impl->ldlt_factor.info() != Eigen::Success) {
		harmonic_impl.reset();
		return;
	}

	interior_detail.resize(Ni);
	for (int i = 0; i < Ni; ++i) {
		const Vector3 &p = rest_vertex_positions[interior_to_mesh[i]];
		interior_detail[i] = Vector3(
				real_t(double(p.x) - xi_harm[i]),
				real_t(double(p.y) - yi_harm[i]),
				real_t(double(p.z) - zi_harm[i]));
	}
	harmonic_ready = true;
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

	// 3. Per-vertex deformed positions.
	PackedVector3Array out_verts;
	out_verts.resize(vc);
	if (harmonic_ready) {
		// Harmonic path: boundary positions track their driving sample;
		// interior positions = sparse-Cholesky solve + cached detail offset.
		const int Nb = int(boundary_to_mesh.size());
		const int Ni = int(interior_to_mesh.size());
		Eigen::VectorXd xb(Nb), yb(Nb), zb(Nb);
		for (int b = 0; b < Nb; ++b) {
			const int s = boundary_driver_sample[b];
			const Vector3 boundary_pos = (s >= 0 && s < N_samples)
					? bind_sample_positions[s] + sample_delta[s] + boundary_rest_offset[b]
					: rest_vertex_positions[boundary_to_mesh[b]];
			xb[b] = double(boundary_pos.x);
			yb[b] = double(boundary_pos.y);
			zb[b] = double(boundary_pos.z);
			out_verts.write[boundary_to_mesh[b]] = boundary_pos;
		}
		const Eigen::VectorXd xi = harmonic_impl->ldlt_factor.solve(
				-harmonic_impl->L_IB * xb);
		const Eigen::VectorXd yi = harmonic_impl->ldlt_factor.solve(
				-harmonic_impl->L_IB * yb);
		const Eigen::VectorXd zi = harmonic_impl->ldlt_factor.solve(
				-harmonic_impl->L_IB * zb);
		if (harmonic_impl->ldlt_factor.info() == Eigen::Success) {
			for (int i = 0; i < Ni; ++i) {
				const Vector3 harm(real_t(xi[i]), real_t(yi[i]), real_t(zi[i]));
				out_verts.write[interior_to_mesh[i]] = harm + interior_detail[i];
			}
		} else {
			// Solve failed — emit rest interior so the user sees something.
			for (int i = 0; i < Ni; ++i) {
				out_verts.write[interior_to_mesh[i]] = rest_vertex_positions[interior_to_mesh[i]];
			}
		}
	} else {
		// IDW fallback path.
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
	ClassDB::bind_method(D_METHOD("is_harmonic_ready"),
			&CassieProfileMover::is_harmonic_ready);
	ClassDB::bind_method(D_METHOD("get_interior_count"),
			&CassieProfileMover::get_interior_count);
	ClassDB::bind_method(D_METHOD("get_boundary_count"),
			&CassieProfileMover::get_boundary_count);
	ClassDB::bind_method(D_METHOD("get_forward_level_count"),
			&CassieProfileMover::get_forward_level_count);
	ClassDB::bind_method(D_METHOD("get_backward_level_count"),
			&CassieProfileMover::get_backward_level_count);
	ClassDB::bind_method(D_METHOD("get_forward_level_size", "level"),
			&CassieProfileMover::get_forward_level_size);
	ClassDB::bind_method(D_METHOD("get_backward_level_size", "level"),
			&CassieProfileMover::get_backward_level_size);
}
