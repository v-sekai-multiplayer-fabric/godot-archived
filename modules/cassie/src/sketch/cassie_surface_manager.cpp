#include "cassie_surface_manager.h"

#include "../cassie_triangulator.h"

#include "core/object/class_db.h"
#include "scene/resources/mesh.h"

String CassieSurfaceManager::_cycle_signature(const PackedInt32Array &p_cycle) {
	const int n = p_cycle.size();
	if (n == 0) {
		return String();
	}
	LocalVector<int32_t> sorted;
	sorted.resize(n);
	for (int i = 0; i < n; ++i) {
		sorted[i] = p_cycle[i];
	}
	// std::sort would require <algorithm>; LocalVector::sort delegates
	// to the same so use it directly for trivial ints.
	for (uint32_t i = 1; i < sorted.size(); ++i) {
		const int32_t v = sorted[i];
		int j = int(i) - 1;
		while (j >= 0 && sorted[j] > v) {
			sorted[j + 1] = sorted[j];
			--j;
		}
		sorted[j + 1] = v;
	}
	String out;
	for (uint32_t i = 0; i < sorted.size(); ++i) {
		if (i > 0) {
			out += ",";
		}
		out += itos(sorted[i]);
	}
	return out;
}

Ref<CassieSurfacePatch> CassieSurfaceManager::_materialize_patch(
		const PackedInt32Array &p_cycle) const {
	if (graph.is_null()) {
		return Ref<CassieSurfacePatch>();
	}
	const PackedVector3Array boundary =
			graph->sample_cycle_boundary(p_cycle, target_edge_length);
	if (boundary.size() < 3) {
		return Ref<CassieSurfacePatch>();
	}
	Dictionary tri = CassieTriangulator::triangulate(boundary, target_edge_length);
	if (!bool(tri.get("success", false))) {
		return Ref<CassieSurfacePatch>();
	}
	const PackedVector3Array verts = tri["vertices"];
	const PackedInt32Array faces = tri["faces"];
	if (verts.size() < 3 || faces.size() < 3 || faces.size() % 3 != 0) {
		return Ref<CassieSurfacePatch>();
	}

	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_INDEX] = faces;
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);

	Ref<CassieSurfacePatch> patch;
	patch.instantiate();
	patch->set_mesh(mesh);
	return patch;
}

Dictionary CassieSurfaceManager::update() {
	Dictionary result;
	TypedArray<CassieSurfacePatch> new_patches;
	TypedArray<CassieSurfacePatch> removed_patches;
	if (graph.is_null()) {
		result["new_patches"] = new_patches;
		result["removed_patches"] = removed_patches;
		result["active_count"] = 0;
		return result;
	}

	const Array cycles = graph->find_cycles();
	HashSet<String> seen_sigs;
	for (int i = 0; i < cycles.size(); ++i) {
		const PackedInt32Array cycle = cycles[i];
		const String sig = _cycle_signature(cycle);
		if (sig.is_empty()) {
			continue;
		}
		if (seen_sigs.has(sig)) {
			continue;
		}
		seen_sigs.insert(sig);
		if (active_patches.has(sig)) {
			continue;
		}
		Ref<CassieSurfacePatch> patch = _materialize_patch(cycle);
		if (patch.is_valid()) {
			active_patches.insert(sig, patch);
			new_patches.push_back(patch);
		}
	}

	// Drop signatures we no longer see.
	LocalVector<String> stale;
	for (const KeyValue<String, Ref<CassieSurfacePatch>> &kv : active_patches) {
		if (!seen_sigs.has(kv.key)) {
			stale.push_back(kv.key);
			removed_patches.push_back(kv.value);
		}
	}
	for (uint32_t i = 0; i < stale.size(); ++i) {
		active_patches.erase(stale[i]);
	}

	result["new_patches"] = new_patches;
	result["removed_patches"] = removed_patches;
	result["active_count"] = active_patches.size();
	return result;
}

TypedArray<CassieSurfacePatch> CassieSurfaceManager::get_patches() const {
	TypedArray<CassieSurfacePatch> out;
	for (const KeyValue<String, Ref<CassieSurfacePatch>> &kv : active_patches) {
		out.push_back(kv.value);
	}
	return out;
}

void CassieSurfaceManager::clear() {
	active_patches.clear();
}

void CassieSurfaceManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_graph", "graph"),
			&CassieSurfaceManager::set_graph);
	ClassDB::bind_method(D_METHOD("get_graph"),
			&CassieSurfaceManager::get_graph);
	ClassDB::bind_method(D_METHOD("set_target_edge_length", "length"),
			&CassieSurfaceManager::set_target_edge_length);
	ClassDB::bind_method(D_METHOD("get_target_edge_length"),
			&CassieSurfaceManager::get_target_edge_length);
	ClassDB::bind_method(D_METHOD("update"), &CassieSurfaceManager::update);
	ClassDB::bind_method(D_METHOD("get_patch_count"),
			&CassieSurfaceManager::get_patch_count);
	ClassDB::bind_method(D_METHOD("get_patches"),
			&CassieSurfaceManager::get_patches);
	ClassDB::bind_method(D_METHOD("clear"), &CassieSurfaceManager::clear);
}
