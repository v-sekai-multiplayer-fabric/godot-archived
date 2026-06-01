/**************************************************************************/
/*  test_cassie_pipeline_bench.h                                           */
/**************************************************************************/
/* Editing-pipeline perf baseline: graph populate → find_cycles →          */
/* sample_cycle_boundary → SurfaceManager::update().                       */
/*                                                                         */
/* All cases are TEST_CASE_PENDING so normal CI skips them. Run with:      */
/*   bin/godot.<...>.exe --test --test-case="*CassiePipelineBench*"        */
/* Grep the output for "[CassiePipelineBench]" to extract the table.       */

#pragma once

#include "../src/sketch/cassie_sketch_graph.h"
#include "../src/sketch/cassie_surface_manager.h"
#include "../src/sketch/cassie_surface_patch.h"

#include "core/math/vector3.h"
#include "core/os/time.h"
#include "core/variant/variant.h"
#include "scene/resources/mesh.h"
#include "tests/test_macros.h"

namespace TestCassiePipelineBench {

// ── Stroke generation helpers ─────────────────────────────────────────────

static PackedVector3Array _segment(const Vector3 &a, const Vector3 &b,
		int p_samples = 8) {
	PackedVector3Array pts;
	pts.resize(p_samples);
	for (int i = 0; i < p_samples; ++i) {
		const real_t t = real_t(i) / real_t(p_samples - 1);
		pts.write[i] = a.lerp(b, t);
	}
	return pts;
}

static PackedVector3Array _up_normals(int p_count) {
	PackedVector3Array out;
	out.resize(p_count);
	for (int i = 0; i < p_count; ++i) {
		out.write[i] = Vector3(0, 0, 1); // strokes lie in the xy plane
	}
	return out;
}

// Equilateral-ish triangle in xy — the verification-gate workload. One
// cycle of three edges; cheapest non-degenerate input to the pipeline.
static void _build_triangle(Ref<CassieSketchGraph> p_g) {
	const Vector3 v0(0, 0, 0);
	const Vector3 v1(1, 0, 0);
	const Vector3 v2(real_t(0.5), real_t(0.866), 0);
	p_g->add_stroke(_segment(v0, v1), _up_normals(8));
	p_g->add_stroke(_segment(v1, v2), _up_normals(8));
	p_g->add_stroke(_segment(v2, v0), _up_normals(8));
}

// N×N grid of unit-spaced nodes in the xy plane joined by horizontal +
// vertical strokes. Produces (N-1)² minimal quad cycles. Stroke count is
// 2·N·(N-1); node count is N²; edge count equals stroke count.
static void _build_grid(Ref<CassieSketchGraph> p_g, int N) {
	const real_t spacing = real_t(0.5);
	// Horizontal strokes: rows of N-1 segments × N rows.
	for (int j = 0; j < N; ++j) {
		for (int i = 0; i < N - 1; ++i) {
			const Vector3 a(real_t(i) * spacing, real_t(j) * spacing, 0);
			const Vector3 b(real_t(i + 1) * spacing, real_t(j) * spacing, 0);
			p_g->add_stroke(_segment(a, b), _up_normals(8));
		}
	}
	// Vertical strokes: columns of N-1 segments × N columns.
	for (int i = 0; i < N; ++i) {
		for (int j = 0; j < N - 1; ++j) {
			const Vector3 a(real_t(i) * spacing, real_t(j) * spacing, 0);
			const Vector3 b(real_t(i) * spacing, real_t(j + 1) * spacing, 0);
			p_g->add_stroke(_segment(a, b), _up_normals(8));
		}
	}
}

// ── Memory-proxy collection ───────────────────────────────────────────────

struct PipelineCounts {
	int node_count = 0;
	int edge_count = 0;
	int cycle_count = 0;
	int total_boundary_pts = 0;
	int total_mesh_vertices = 0;
	int total_mesh_faces = 0;
};

// Sum mesh-array sizes across all active patches. Each patch is one
// ArrayMesh surface authored by CassieTriangulator → ARRAY_VERTEX +
// ARRAY_INDEX, so vertex count = ARRAY_VERTEX.size() and face count =
// ARRAY_INDEX.size() / 3.
static void _accumulate_mesh_counts(const TypedArray<CassieSurfacePatch> &p_patches,
		PipelineCounts &r_counts) {
	for (int i = 0; i < p_patches.size(); ++i) {
		Ref<CassieSurfacePatch> patch = p_patches[i];
		if (patch.is_null()) {
			continue;
		}
		Ref<Mesh> mesh = patch->get_mesh();
		if (mesh.is_null() || mesh->get_surface_count() == 0) {
			continue;
		}
		Array arrays = mesh->surface_get_arrays(0);
		if (arrays.size() < Mesh::ARRAY_MAX) {
			continue;
		}
		PackedVector3Array verts = arrays[Mesh::ARRAY_VERTEX];
		PackedInt32Array idx = arrays[Mesh::ARRAY_INDEX];
		r_counts.total_mesh_vertices += verts.size();
		r_counts.total_mesh_faces += idx.size() / 3;
	}
}

// ── Core measurement routine ──────────────────────────────────────────────
//
// One scale → six lines of output, all prefixed with [CassiePipelineBench]
// for grep extraction. Stages:
//   populate_us         — sum of add_stroke() calls
//   find_cycles_us      — single find_cycles() invocation (warmed)
//   sample_boundary_us  — sum of sample_cycle_boundary() across all cycles
//   manager_update_us   — full update() (signature → triangulate → mesh)
//   counts              — node/edge/cycle/boundary-pt totals
//   mesh                — vertex + face totals across all patches
//
// Returns the total wall time consumed by the four timed stages so the
// caller can enforce a soft budget on optional larger scales.
static uint64_t _run_scale(const String &p_label, int p_grid_N,
		real_t p_target_edge_length) {
	const Time *time = Time::get_singleton();

	// Build the graph fresh for the populate measurement. The triangle
	// case uses _build_triangle; everything else uses _build_grid.
	auto build_into = [&](Ref<CassieSketchGraph> g) {
		if (p_grid_N <= 0) {
			_build_triangle(g);
		} else {
			_build_grid(g, p_grid_N);
		}
	};

	// Warm-up: populate, find_cycles, sample, materialize once on a
	// throwaway graph + manager so JIT, allocator, and CSR-style cache
	// effects don't bleed into the first measured stage.
	{
		Ref<CassieSketchGraph> warm_g;
		warm_g.instantiate();
		build_into(warm_g);
		Array warm_cycles = warm_g->find_cycles();
		for (int i = 0; i < warm_cycles.size(); ++i) {
			const PackedInt32Array c = warm_cycles[i];
			warm_g->sample_cycle_boundary(c, p_target_edge_length);
		}
		Ref<CassieSurfaceManager> warm_mgr;
		warm_mgr.instantiate();
		warm_mgr->set_graph(warm_g);
		warm_mgr->set_target_edge_length(p_target_edge_length);
		warm_mgr->update();
	}

	// Stage 1 — graph populate (sum of add_stroke calls).
	Ref<CassieSketchGraph> g;
	g.instantiate();
	const uint64_t pop_t0 = time->get_ticks_usec();
	build_into(g);
	const uint64_t pop_us = time->get_ticks_usec() - pop_t0;

	PipelineCounts counts;
	counts.node_count = g->get_node_count();
	counts.edge_count = g->get_edge_count();

	// Stage 2 — find_cycles.
	const uint64_t fc_t0 = time->get_ticks_usec();
	Array cycles = g->find_cycles();
	const uint64_t fc_us = time->get_ticks_usec() - fc_t0;
	counts.cycle_count = cycles.size();

	// Stage 3 — sample_cycle_boundary summed across all cycles.
	uint64_t sb_us = 0;
	for (int i = 0; i < cycles.size(); ++i) {
		const PackedInt32Array c = cycles[i];
		const uint64_t sb_t0 = time->get_ticks_usec();
		PackedVector3Array boundary = g->sample_cycle_boundary(c, p_target_edge_length);
		sb_us += time->get_ticks_usec() - sb_t0;
		counts.total_boundary_pts += boundary.size();
	}

	// Stage 4 — SurfaceManager::update (full materialize-and-track loop).
	Ref<CassieSurfaceManager> mgr;
	mgr.instantiate();
	mgr->set_graph(g);
	mgr->set_target_edge_length(p_target_edge_length);
	const uint64_t mu_t0 = time->get_ticks_usec();
	Dictionary upd = mgr->update();
	const uint64_t mu_us = time->get_ticks_usec() - mu_t0;

	const TypedArray<CassieSurfacePatch> new_p = upd["new_patches"];
	_accumulate_mesh_counts(new_p, counts);

	// Godot's String::sprintf only supports %d/%f/%s — cast uint64 µs
	// to int (max ~2.1 G µs ≈ 35 min, plenty of headroom for this bench).
	MESSAGE(vformat(
			"[CassiePipelineBench] %s  populate=%d us  find_cycles=%d us  "
			"sample_boundary=%d us  manager_update=%d us",
			p_label, int(pop_us), int(fc_us), int(sb_us), int(mu_us)));
	MESSAGE(vformat(
			"[CassiePipelineBench] %s  nodes=%d  edges=%d  cycles=%d  "
			"boundary_pts=%d  mesh_verts=%d  mesh_faces=%d",
			p_label, counts.node_count, counts.edge_count, counts.cycle_count,
			counts.total_boundary_pts, counts.total_mesh_vertices,
			counts.total_mesh_faces));

	return pop_us + fc_us + sb_us + mu_us;
}

// ── Trivial scale ─────────────────────────────────────────────────────────

TEST_CASE_PENDING("[Cassie][PipelineBench] Trivial: 3-stroke triangle, 1 cycle") {
	_run_scale("trivial(3-stroke-triangle)", /*grid_N=*/ 0, real_t(0.15));
}

// ── Small scale ───────────────────────────────────────────────────────────

TEST_CASE_PENDING("[Cassie][PipelineBench] Small: 4x4 grid, 9 quad cycles") {
	_run_scale("small(4x4-grid)", /*grid_N=*/ 4, real_t(0.1));
}

// ── Medium scale ──────────────────────────────────────────────────────────

TEST_CASE_PENDING("[Cassie][PipelineBench] Medium: 8x8 grid, 49 quad cycles") {
	_run_scale("medium(8x8-grid)", /*grid_N=*/ 8, real_t(0.1));
}

// ── Optional larger scale, guarded by a 2-second wall budget ──────────────
//
// 16x16 = 225 cycles. find_cycles is roughly O(E · (E+2) · d_max), so this
// scale is where the planar finder is expected to feel non-trivial. If the
// summed measured wall time exceeds 2 s we MESSAGE the breach instead of
// failing — this case is opt-in (TEST_CASE_PENDING) and only meaningful
// when the four stages all complete within a single interactive frame's
// worth of headroom.

TEST_CASE_PENDING("[Cassie][PipelineBench] Large: 16x16 grid, 225 quad cycles (2 s budget)") {
	const uint64_t budget_us = 2'000'000ULL;
	const uint64_t total_us = _run_scale("large(16x16-grid)", /*grid_N=*/ 16, real_t(0.1));
	if (total_us > budget_us) {
		MESSAGE(vformat(
				"[CassiePipelineBench] large(16x16-grid) BUDGET-EXCEEDED  "
				"total=%d us (budget=%d us) — treat as soft skip; tune "
				"target_edge_length or drop scale.",
				int(total_us), int(budget_us)));
	}
}

} // namespace TestCassiePipelineBench
