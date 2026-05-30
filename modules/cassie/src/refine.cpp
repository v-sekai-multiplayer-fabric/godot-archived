#include "refine.h"

void refine_patch(PackedVector3Array &p_verts, PackedInt32Array &p_indices,
		float p_target_edge_length,
		const PackedVector3Array &p_ref_verts,
		const PackedInt32Array &p_ref_indices) {
	cassie_remesh(p_verts, p_indices, p_target_edge_length, 3, p_ref_verts, p_ref_indices);
}
