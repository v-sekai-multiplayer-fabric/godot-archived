#pragma once

// GPU dispatch for the MAS preconditioner (mas_precond ubershader).
// Paper: Wu/Wang/Wang 2022, "A GPU-Based Multilevel Additive Schwarz
// Preconditioner for Cloth and Deformable Body Simulation"
// (ACM TOG 41(4):63). Lean source at
// `modules/cassie/lean/CassieAvbd/MasPreconditioner.lean`.
//
// Parallel architecture to `cassie_slang_gpu`: one slangc-emitted
// ubershader, multiple compute pipelines built from the same shader
// module, one persistent handle per solver instance. The handle owns
// all GPU buffers (CSR matrix, hierarchy, M⁻¹ packed factorization)
// across the CG outer loop's lifetime — the per-iter apply only
// uploads the residual and downloads the preconditioned output.
//
// Not thread-safe. One instance per worker thread.

#include "../cassie_pcg.h"
#include "core/object/ref_counted.h"
#include "core/templates/local_vector.h"
#include "core/templates/rid.h"
#include "core/templates/vector.h"
#include "servers/rendering/rendering_device.h"

#include <cstdint>

namespace cassie_mas_gpu {

enum Kernel {
	// Bind-time chain (paper §5, §6). Dispatched once per
	// CassieMasGpu::build_mas_state call.
	KERNEL_MAS_MORTON_COMPUTE = 0,
	KERNEL_MAS_BUILD_CONNECT_MASK,
	KERNEL_MAS_AGGREGATION,
	KERNEL_MAS_ASSEMBLE_SUBMATRIX,
	KERNEL_MAS_GJ_INVERT,
	// Per-CG-iter apply (paper §7). Dispatched 3× per CG iter inside
	// the PCG outer loop.
	KERNEL_MAS_COARSEN_RESIDUAL,
	KERNEL_MAS_PER_DOMAIN_SOLVE,
	KERNEL_MAS_SUM_LEVELS,
	KERNEL_COUNT,
};

// Persistent state for one MAS preconditioner instance. Owns every
// GPU buffer the mas_precond ubershader references (19 bindings) +
// 8 uniform sets, one per entry-point pipeline. The CassieMasGpu
// instance that produced the handle owns its destructor — call
// `destroy_mas_state` before destroying the CassieMasGpu, or let the
// CassieMasGpu destructor sweep live handles.
struct MasGpuHandle {
	// --- Bindings 0..18 of mas_precond.slang ---
	// 0  ConstantBuffer<MasParams>  — ni, num_levels, domain_size,
	//                                 AABB extents, current level
	RID b_params;
	// 1-3  L_II CSR (read at bind only by assemble_submatrix; lives
	//      persistent for symmetry with the cg_pcg pattern)
	RID b_row_ptr;
	RID b_col_idx;
	RID b_values;
	// 4    RWStructuredBuffer<uint> — 60-bit Morton codes per vert
	//      (2 uints per code: low30 + high30)
	RID b_morton;
	// 5    StructuredBuffer<int> — sorted-slot → original vert index;
	//      built CPU-side by std::sort on Morton codes (plan locked
	//      decision: radix sort stays on CPU for n ≈ 6k)
	RID b_sorted_idx;
	// 6    RWStructuredBuffer<int> — flat (L × ni) map_l[i] parent
	//      supernode index per (level, vertex)
	RID b_map_per_level;
	// 7    StructuredBuffer<uint> — per-domain offset into m_inv_packed
	//      (prefix-sum of triangular row counts)
	RID b_domain_offsets;
	// 8    RWStructuredBuffer<float> — all domains' M⁻¹ packed in §7.1
	//      lower-triangular format; written by gj_invert, read by
	//      per_domain_solve
	RID b_m_inv_packed;
	// 9-10 RWStructuredBuffer<float3> — per-level r and z slices, flat
	//      across levels. Layout: level 0 occupies [0, ni); level l>0
	//      occupies [ni + Σ_{k<l} N_k, ni + Σ_{k≤l} N_k)
	RID b_r_per_level;
	RID b_z_per_level;
	// 11   StructuredBuffer<float3> — input residual (one per CG iter)
	RID b_r_input;
	// 12   RWStructuredBuffer<float3> — output z (one per CG iter,
	//      read by the CG outer loop's beta_update etc.)
	RID b_z_output;
	// 13-14  Inverted coarse map for deferred-reduction coarsen pass.
	//        coarse_offsets[s..s+1] = range of fine-vert indices for
	//        supernode s in coarse_indices. Flat across levels.
	RID b_coarse_offsets;
	RID b_coarse_indices;
	// 15   StructuredBuffer<uint> — N_l per level (L entries)
	RID b_level_sizes;
	// 16   StructuredBuffer<float3> — interior vert positions (rest
	//      pose, in original order; Morton compute reads these)
	RID b_positions;
	// 17   RWStructuredBuffer<uint> — per-supernode connectivity
	//      bitmask, one entry per supernode candidate
	RID b_connect_mask;
	// 18   RWStructuredBuffer<float> — per-domain σ² dense scratch
	//      written by assemble_submatrix, read by gj_invert
	RID b_dense_workspace;

	// One uniform set per ubershader pipeline. slangc strips bindings
	// an entry doesn't reference, so each pipeline has its own subset
	// and Godot validates strictly. All sets share the SSBOs/UBO
	// above — only the bound subset differs.
	// Indexed by Kernel enum value.
	RID uniform_sets[KERNEL_COUNT];

	// Topology metadata for the dispatch shape.
	int ni = 0;          // interior vert count
	int nnz = 0;         // L_II non-zeros
	int num_levels = 0;  // L
	int domain_size = 32;
	int total_domains = 0;  // Σ_l ceil(N_l / σ)
	// total_coarse_supernodes = Σ_{l>0} N_l (for the coarsen pass
	// dispatch size; level 0 is handled by a separate identity copy)
	int total_coarse_supernodes = 0;

	bool is_valid() const { return b_params.is_valid(); }
};

class CassieMasGpu {
public:
	CassieMasGpu();
	// Shared-RD constructor — uses an externally-provided RenderingDevice
	// instead of creating its own. Caller retains ownership of the RD.
	// Enables in-compute-list MAS dispatch via apply_mas_to_compute_list
	// (no host roundtrip per CG iter). Pass cassie_slang_gpu's
	// get_rd() to wire cg + MAS through the same Vulkan logical device.
	explicit CassieMasGpu(RenderingDevice *p_external_rd);
	~CassieMasGpu();

	bool is_available() const { return rd != nullptr; }

	// Build the MAS preconditioner state for a given L_II + interior-
	// vertex positions. Runs:
	//   1. Compute AABB from positions
	//   2. Dispatch mas_morton_compute → fills b_morton
	//   3. Download Morton codes
	//   4. CPU std::sort verts by Morton code → sorted_to_original
	//   5. CPU build hierarchy via DisjointSet (paper §5.2 skipping):
	//      - For each level l: assign supernodes; build coarse_offsets
	//        and coarse_indices for the inverted map
	//   6. Upload sorted_idx, map_per_level, coarse_offsets/indices,
	//      level_sizes, domain_offsets
	//   7. For each (domain, level):
	//      - Dispatch mas_assemble_submatrix → fills dense_workspace
	//      - Dispatch mas_gj_invert → fills m_inv_packed
	//
	// Returns an invalid handle if GPU is unavailable or any
	// allocation fails.
	MasGpuHandle build_mas_state(const cassie_pcg::CSRMatrix &p_L_II,
			const Vector3 *p_positions);

	// Apply M⁻¹ to a float3 residual vector. Reads p_r (length
	// 3 × handle.ni floats); writes r_z (same length). Internally:
	//   1. mas_coarsen_residual: deferred-reduction restrict r → r^(l)
	//   2. mas_per_domain_solve: per-warp SymMV on packed M⁻¹
	//   3. mas_sum_levels: prolongate + sum z^(l) → z_output
	//
	// Three dispatches, one compute list, one submit per call. The
	// CG outer loop calls this in place of jacobi_z each iter.
	bool apply_mas_gpu(const MasGpuHandle &p_handle,
			const float *p_r, float *r_z);

	// In-compute-list MAS apply. Same algorithm as apply_mas_gpu but
	// uses GPU buffer_copy + dispatch on a caller-owned compute list,
	// reading from p_external_r and writing to p_external_z buffers
	// that the caller's CG outer loop owns. NO submit/sync — the
	// caller's compute_list_end + submit + sync covers it.
	//
	// Requires p_external_r / p_external_z to live on the SAME RD as
	// this CassieMasGpu instance — i.e., this instance was constructed
	// with the shared-RD constructor. Returns false otherwise.
	//
	// p_external_r and p_external_z must be float[ni * 4] (Slang
	// float3 padded to 16-byte alignment). Sizes are NOT validated
	// at runtime — caller is responsible.
	bool apply_mas_to_compute_list(const MasGpuHandle &p_handle,
			RID p_external_r, RID p_external_z,
			RenderingDevice::ComputeListID p_cl);

	// Build a uniform set once for all per_domain_solve dispatches that
	// will use the same external_r / external_z. The caller owns the
	// returned RID; free via rd->free_rid when done. Amortizes the
	// ~50 µs/call uniform_set_create cost across many CG iters.
	RID build_external_uniform_set(const MasGpuHandle &p_handle,
			RID p_external_r, RID p_external_z);

	// apply_mas_to_compute_list variant using a pre-built uniform set.
	bool apply_mas_to_compute_list_cached(const MasGpuHandle &p_handle,
			RID p_external_uniform_set,
			RenderingDevice::ComputeListID p_cl);

	// Release every GPU buffer + uniform set in the handle.
	// Idempotent on invalid handles.
	void destroy_mas_state(MasGpuHandle &r_handle);

private:
	RenderingDevice *rd = nullptr;
	bool owns_rd = true;
	RID shader[KERNEL_COUNT];
	RID pipeline[KERNEL_COUNT];

	bool _load_pipeline(int p_kernel, const String &p_spv_path);
	void _destroy();
};

} // namespace cassie_mas_gpu
