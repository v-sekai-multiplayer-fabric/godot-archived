#pragma once

#include "cassie_sketch_graph.h"
#include "cassie_surface_patch.h"

#include "core/io/resource.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"

// CassieSurfaceManager — reactive cycle → patch lifecycle on top of
// CassieSketchGraph (ENG-77 follow-up). Wraps the
// find_cycles → sample_cycle_boundary → CassieTriangulator → set_mesh
// chain into a single update() call that emits patches for new cycles
// and drops patches for cycles that dissolved.
//
// Identifies cycles by canonical signature (sorted edge ids joined),
// so the same cycle re-detected on later updates reuses its existing
// patch instead of being re-triangulated. The XR demo can call
// surface_mgr.update() once per stroke commit and read the returned
// dict for changed patches.

class CassieSurfaceManager : public Resource {
	GDCLASS(CassieSurfaceManager, Resource);

	Ref<CassieSketchGraph> graph;
	real_t target_edge_length = real_t(0.1);

	// Canonical signature → active patch. Signature is the cycle's
	// edge ids sorted ascending and joined with ',' — stable across
	// find_cycles invocations regardless of traversal start.
	HashMap<String, Ref<CassieSurfacePatch>> active_patches;

	static String _cycle_signature(const PackedInt32Array &p_cycle);
	Ref<CassieSurfacePatch> _materialize_patch(const PackedInt32Array &p_cycle) const;

protected:
	static void _bind_methods();

public:
	CassieSurfaceManager() = default;

	void set_graph(const Ref<CassieSketchGraph> &p_graph) { graph = p_graph; }
	Ref<CassieSketchGraph> get_graph() const { return graph; }

	void set_target_edge_length(real_t p_l) { target_edge_length = p_l; }
	real_t get_target_edge_length() const { return target_edge_length; }

	// Scan the graph's current cycles. Returns:
	//   "new_patches":     TypedArray<CassieSurfacePatch> — created this call
	//   "removed_patches": TypedArray<CassieSurfacePatch> — gone this call
	//   "active_count":    int — total active after the update
	// Idempotent: calling update() twice with no graph mutation yields
	// empty new/removed arrays and an unchanged active count.
	Dictionary update();

	int get_patch_count() const { return active_patches.size(); }
	TypedArray<CassieSurfacePatch> get_patches() const;
	void clear();
};
