#include "cassie_mas_gpu.h"

#include "core/string/ustring.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

// Per-entry SPIR-V byte arrays. Generated at SCons build time by
// modules/cassie/spv_to_header.py from
// modules/cassie/thirdparty/avbd/mas_precond.<entry>.spv. The byte
// arrays live in namespace cassie_slang_spirv (shared with the
// cg_pcg ubershader's .gen.h files).
#include "../../../thirdparty/avbd/mas_precond.mas_morton_compute.spv.gen.h"
#include "../../../thirdparty/avbd/mas_precond.mas_build_connect_mask.spv.gen.h"
#include "../../../thirdparty/avbd/mas_precond.mas_aggregation.spv.gen.h"
#include "../../../thirdparty/avbd/mas_precond.mas_assemble_submatrix.spv.gen.h"
#include "../../../thirdparty/avbd/mas_precond.mas_gj_invert.spv.gen.h"
#include "../../../thirdparty/avbd/mas_precond.mas_coarsen_residual.spv.gen.h"
#include "../../../thirdparty/avbd/mas_precond.mas_per_domain_solve.spv.gen.h"
#include "../../../thirdparty/avbd/mas_precond.mas_sum_levels.spv.gen.h"

namespace cassie_mas_gpu {

namespace {

Vector<uint8_t> _bytes_view(const uint8_t *p_data, size_t p_size) {
	Vector<uint8_t> v;
	v.resize(int(p_size));
	memcpy(v.ptrw(), p_data, p_size);
	return v;
}

} // namespace

CassieMasGpu::CassieMasGpu() {
	if (!DisplayServer::can_create_rendering_device()) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	rd = rs->create_local_rendering_device();
	if (rd == nullptr) {
		return;
	}

	// Load each kernel from its embedded byte array. Order MUST match
	// the enum Kernel { ... } in the header.
	struct KernelBlob {
		const uint8_t *data;
		size_t size;
		const char *name;
	};
	using namespace cassie_slang_spirv;
	const KernelBlob blobs[KERNEL_COUNT] = {
		{ mas_precond_mas_morton_compute_spv,
		  mas_precond_mas_morton_compute_spv_size,
		  "cassie_mas_gpu_morton_compute" },
		{ mas_precond_mas_build_connect_mask_spv,
		  mas_precond_mas_build_connect_mask_spv_size,
		  "cassie_mas_gpu_build_connect_mask" },
		{ mas_precond_mas_aggregation_spv,
		  mas_precond_mas_aggregation_spv_size,
		  "cassie_mas_gpu_aggregation" },
		{ mas_precond_mas_assemble_submatrix_spv,
		  mas_precond_mas_assemble_submatrix_spv_size,
		  "cassie_mas_gpu_assemble_submatrix" },
		{ mas_precond_mas_gj_invert_spv,
		  mas_precond_mas_gj_invert_spv_size,
		  "cassie_mas_gpu_gj_invert" },
		{ mas_precond_mas_coarsen_residual_spv,
		  mas_precond_mas_coarsen_residual_spv_size,
		  "cassie_mas_gpu_coarsen_residual" },
		{ mas_precond_mas_per_domain_solve_spv,
		  mas_precond_mas_per_domain_solve_spv_size,
		  "cassie_mas_gpu_per_domain_solve" },
		{ mas_precond_mas_sum_levels_spv,
		  mas_precond_mas_sum_levels_spv_size,
		  "cassie_mas_gpu_sum_levels" },
	};

	for (int i = 0; i < KERNEL_COUNT; ++i) {
		RenderingDevice::ShaderStageSPIRVData stage;
		stage.shader_stage = RenderingDevice::SHADER_STAGE_COMPUTE;
		stage.spirv = _bytes_view(blobs[i].data, blobs[i].size);

		Vector<RenderingDevice::ShaderStageSPIRVData> stages;
		stages.push_back(stage);

		shader[i] = rd->shader_create_from_spirv(stages, String(blobs[i].name));
		if (shader[i].is_null()) {
			ERR_PRINT("cassie_mas_gpu: shader_create_from_spirv failed for kernel " + itos(i));
			_destroy();
			return;
		}
		pipeline[i] = rd->compute_pipeline_create(shader[i]);
		if (pipeline[i].is_null()) {
			ERR_PRINT("cassie_mas_gpu: compute_pipeline_create failed for kernel " + itos(i));
			_destroy();
			return;
		}
	}
}

CassieMasGpu::~CassieMasGpu() {
	_destroy();
}

void CassieMasGpu::_destroy() {
	if (rd == nullptr) {
		return;
	}
	for (int i = 0; i < KERNEL_COUNT; ++i) {
		if (pipeline[i].is_valid()) {
			rd->free_rid(pipeline[i]);
			pipeline[i] = RID();
		}
		if (shader[i].is_valid()) {
			rd->free_rid(shader[i]);
			shader[i] = RID();
		}
	}
	memdelete(rd);
	rd = nullptr;
}

// --- Stubs for build / apply / destroy ---
//
// The remaining methods are scaffolded for follow-up commits in the
// MAS port's execution order:
//
// - build_mas_state: needs the CPU-side hierarchy build via DisjointSet
//   (mirrors the connected-components diagnostic at ENG-61) + per-level
//   buffer uploads + per-domain assemble + GJ dispatch. ~250 LOC.
//
// - apply_mas_gpu: 3-dispatch sequence (coarsen + per_domain_solve +
//   sum_levels) inside one compute list. ~80 LOC.
//
// - destroy_mas_state: free 19 buffer RIDs + 8 uniform set RIDs.
//   Mostly mechanical. ~30 LOC.

MasGpuHandle CassieMasGpu::build_mas_state(
		const cassie_pcg::CSRMatrix &p_L_II, const Vector3 *p_positions) {
	MasGpuHandle h;
	// TODO(Row 10b): full implementation.
	(void)p_L_II;
	(void)p_positions;
	return h;
}

bool CassieMasGpu::apply_mas_gpu(const MasGpuHandle &p_handle,
		const float *p_r, float *r_z) {
	// TODO(Row 10c): 3-dispatch sequence.
	(void)p_handle;
	(void)p_r;
	(void)r_z;
	return false;
}

void CassieMasGpu::destroy_mas_state(MasGpuHandle &r_handle) {
	if (rd == nullptr || !r_handle.is_valid()) {
		return;
	}
	// Free uniform sets first (they reference the buffers below).
	for (int i = 0; i < KERNEL_COUNT; ++i) {
		if (r_handle.uniform_sets[i].is_valid()) {
			rd->free_rid(r_handle.uniform_sets[i]);
			r_handle.uniform_sets[i] = RID();
		}
	}
	// Free all 19 buffers.
	RID *bufs[] = {
		&r_handle.b_params, &r_handle.b_row_ptr, &r_handle.b_col_idx,
		&r_handle.b_values, &r_handle.b_morton, &r_handle.b_sorted_idx,
		&r_handle.b_map_per_level, &r_handle.b_domain_offsets,
		&r_handle.b_m_inv_packed, &r_handle.b_r_per_level,
		&r_handle.b_z_per_level, &r_handle.b_r_input, &r_handle.b_z_output,
		&r_handle.b_coarse_offsets, &r_handle.b_coarse_indices,
		&r_handle.b_level_sizes, &r_handle.b_positions,
		&r_handle.b_connect_mask, &r_handle.b_dense_workspace,
	};
	for (RID *r : bufs) {
		if (r->is_valid()) {
			rd->free_rid(*r);
			*r = RID();
		}
	}
}

} // namespace cassie_mas_gpu
