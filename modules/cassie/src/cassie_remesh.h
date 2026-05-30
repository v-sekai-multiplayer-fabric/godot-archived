#pragma once
#include "core/math/vector3.h"
#include "core/variant/variant.h"

// Uniform remeshing with edge collapse and surface projection.
//
// p_ref_verts / p_ref_indices: original DMWT surface to project onto after
// each smooth pass. Pass empty arrays to skip projection.
void cassie_remesh(PackedVector3Array &p_verts, PackedInt32Array &p_indices,
		float p_target_edge_length, int p_iterations = 3,
		const PackedVector3Array &p_ref_verts = PackedVector3Array(),
		const PackedInt32Array &p_ref_indices = PackedInt32Array());
