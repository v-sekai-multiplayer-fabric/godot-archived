#include "cassie_slang_gpu.h"

// SPIR-V byte arrays are baked at SCons build time from the .spv files
// at modules/cassie/thirdparty/avbd/. The .spv.gen.h headers each
// declare `cassie_slang_spirv::<name>_spv` and `<name>_spv_size`.
#include "../../../thirdparty/avbd/saxpby.spv.gen.h"
#include "../../../thirdparty/avbd/spmv.spv.gen.h"

#include "core/string/ustring.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_device_binds.h"
#include "servers/rendering/rendering_server.h"

namespace cassie_slang_gpu {

namespace {

Vector<uint8_t> _bytes_view(const uint8_t *p_data, size_t p_size) {
	Vector<uint8_t> v;
	v.resize(int(p_size));
	memcpy(v.ptrw(), p_data, p_size);
	return v;
}

// Wrap a raw float buffer into Vector<uint8_t> for storage_buffer_create.
Vector<uint8_t> _floats_to_bytes(const float *p_src, int p_count) {
	Vector<uint8_t> v;
	v.resize(int(p_count * sizeof(float)));
	if (p_count > 0) {
		memcpy(v.ptrw(), p_src, size_t(p_count) * sizeof(float));
	}
	return v;
}

Vector<uint8_t> _ints_to_bytes(const int32_t *p_src, int p_count) {
	Vector<uint8_t> v;
	v.resize(int(p_count * sizeof(int32_t)));
	if (p_count > 0) {
		memcpy(v.ptrw(), p_src, size_t(p_count) * sizeof(int32_t));
	}
	return v;
}

} // namespace

CassieSlangGpu::CassieSlangGpu() {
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

	// Load each kernel from the embedded byte arrays.
	struct KernelBlob {
		const uint8_t *data;
		size_t size;
		const char *name;
	};
	const KernelBlob blobs[KERNEL_COUNT] = {
		{ cassie_slang_spirv::spmv_spv,   cassie_slang_spirv::spmv_spv_size,   "cassie_slang_gpu_spmv" },
		{ cassie_slang_spirv::saxpby_spv, cassie_slang_spirv::saxpby_spv_size, "cassie_slang_gpu_saxpby" },
	};

	for (int i = 0; i < KERNEL_COUNT; ++i) {
		RenderingDevice::ShaderStageSPIRVData stage;
		stage.shader_stage = RenderingDevice::SHADER_STAGE_COMPUTE;
		stage.spirv = _bytes_view(blobs[i].data, blobs[i].size);

		Vector<RenderingDevice::ShaderStageSPIRVData> stages;
		stages.push_back(stage);

		shader[i] = rd->shader_create_from_spirv(stages, String(blobs[i].name));
		if (shader[i].is_null()) {
			ERR_PRINT("cassie_slang_gpu: shader_create_from_spirv failed for kernel " + itos(i));
			_destroy();
			return;
		}
		pipeline[i] = rd->compute_pipeline_create(shader[i]);
		if (pipeline[i].is_null()) {
			ERR_PRINT("cassie_slang_gpu: compute_pipeline_create failed for kernel " + itos(i));
			_destroy();
			return;
		}
	}
}

CassieSlangGpu::~CassieSlangGpu() {
	_destroy();
}

void CassieSlangGpu::_destroy() {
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

bool CassieSlangGpu::spmv(int p_rows, int p_cols,
		const int32_t *p_row_ptr,
		const int32_t *p_col_idx, int p_nnz,
		const float *p_values,
		const float *p_x,
		float *r_y) {
	if (rd == nullptr || pipeline[KERNEL_SPMV].is_null() || p_rows == 0) {
		return false;
	}

	// SpmvDf32 binding layout (set=0):
	//   0 : UBO   SpmvDf32Params { uint rows }
	//   1 : SSBO  rowPtr  (int32, length rows+1)
	//   2 : SSBO  colIdx  (int32, length nnz)
	//   3 : SSBO  values  (float, length nnz)
	//   4 : SSBO  x       (float, length cols)
	//   5 : SSBO  y       (float, length rows)  RW
	struct alignas(16) Params {
		uint32_t rows;
		uint32_t pad0 = 0;
		uint32_t pad1 = 0;
		uint32_t pad2 = 0;
	} params;
	params.rows = uint32_t(p_rows);

	Vector<uint8_t> param_bytes;
	param_bytes.resize(sizeof(Params));
	memcpy(param_bytes.ptrw(), &params, sizeof(Params));

	RID b_params = rd->uniform_buffer_create(param_bytes.size(), param_bytes);
	RID b_row_ptr = rd->storage_buffer_create(MAX(int((p_rows + 1) * sizeof(int32_t)), 4),
			_ints_to_bytes(p_row_ptr, p_rows + 1));
	RID b_col_idx = rd->storage_buffer_create(MAX(int(p_nnz * sizeof(int32_t)), 4),
			_ints_to_bytes(p_col_idx, p_nnz));
	RID b_values = rd->storage_buffer_create(MAX(int(p_nnz * sizeof(float)), 4),
			_floats_to_bytes(p_values, p_nnz));
	RID b_x = rd->storage_buffer_create(MAX(int(p_cols * sizeof(float)), 4),
			_floats_to_bytes(p_x, p_cols));

	Vector<uint8_t> y_zero;
	y_zero.resize(int(p_rows * sizeof(float)));
	memset(y_zero.ptrw(), 0, y_zero.size());
	RID b_y = rd->storage_buffer_create(y_zero.size(), y_zero);

	Vector<RenderingDevice::Uniform> uniforms;
	{
		RenderingDevice::Uniform u;
		u.uniform_type = RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER;
		u.binding = 0;
		u.append_id(b_params);
		uniforms.push_back(u);
	}
	const RID storage_rids[] = { b_row_ptr, b_col_idx, b_values, b_x, b_y };
	for (int i = 0; i < 5; ++i) {
		RenderingDevice::Uniform u;
		u.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
		u.binding = uint32_t(i + 1);
		u.append_id(storage_rids[i]);
		uniforms.push_back(u);
	}

	RID uniform_set = rd->uniform_set_create(uniforms, shader[KERNEL_SPMV], 0);

	const uint32_t groups = uint32_t((p_rows + 255) / 256);
	RenderingDevice::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, pipeline[KERNEL_SPMV]);
	rd->compute_list_bind_uniform_set(cl, uniform_set, 0);
	rd->compute_list_dispatch(cl, groups, 1, 1);
	rd->compute_list_end();
	rd->submit();
	rd->sync();

	Vector<uint8_t> y_back = rd->buffer_get_data(b_y);
	memcpy(r_y, y_back.ptr(), size_t(p_rows) * sizeof(float));

	rd->free_rid(uniform_set);
	rd->free_rid(b_y);
	rd->free_rid(b_x);
	rd->free_rid(b_values);
	rd->free_rid(b_col_idx);
	rd->free_rid(b_row_ptr);
	rd->free_rid(b_params);
	return true;
}

CsrHandle CassieSlangGpu::upload_matrix(int p_rows, int p_cols,
		const int32_t *p_row_ptr,
		const int32_t *p_col_idx, int p_nnz,
		const float *p_values) {
	CsrHandle h;
	if (rd == nullptr || pipeline[KERNEL_SPMV].is_null() || p_rows == 0) {
		return h;
	}

	struct alignas(16) Params {
		uint32_t rows;
		uint32_t pad0 = 0;
		uint32_t pad1 = 0;
		uint32_t pad2 = 0;
	} params;
	params.rows = uint32_t(p_rows);

	Vector<uint8_t> param_bytes;
	param_bytes.resize(sizeof(Params));
	memcpy(param_bytes.ptrw(), &params, sizeof(Params));

	h.b_params = rd->uniform_buffer_create(param_bytes.size(), param_bytes);
	h.b_row_ptr = rd->storage_buffer_create(MAX(int((p_rows + 1) * sizeof(int32_t)), 4),
			_ints_to_bytes(p_row_ptr, p_rows + 1));
	h.b_col_idx = rd->storage_buffer_create(MAX(int(p_nnz * sizeof(int32_t)), 4),
			_ints_to_bytes(p_col_idx, p_nnz));
	h.b_values = rd->storage_buffer_create(MAX(int(p_nnz * sizeof(float)), 4),
			_floats_to_bytes(p_values, p_nnz));

	// Persistent x and y scratch — allocated once, reused via buffer_update
	// and buffer_get_data on every spmv_uploaded call.
	Vector<uint8_t> zero_x;
	zero_x.resize(int(p_cols * sizeof(float)));
	memset(zero_x.ptrw(), 0, zero_x.size());
	h.b_x_scratch = rd->storage_buffer_create(MAX(int(zero_x.size()), 4), zero_x);

	Vector<uint8_t> zero_y;
	zero_y.resize(int(p_rows * sizeof(float)));
	memset(zero_y.ptrw(), 0, zero_y.size());
	h.b_y_scratch = rd->storage_buffer_create(zero_y.size(), zero_y);

	if (h.b_params.is_null() || h.b_row_ptr.is_null() || h.b_col_idx.is_null() ||
			h.b_values.is_null() || h.b_x_scratch.is_null() || h.b_y_scratch.is_null()) {
		free_matrix(h);
		return CsrHandle();
	}

	// Pre-build the uniform set so we don't pay uniform_set_create per
	// dispatch. The set references the persistent SSBOs by RID — as
	// long as those RIDs stay valid, the set remains bindable.
	Vector<RenderingDevice::Uniform> uniforms;
	{
		RenderingDevice::Uniform u;
		u.uniform_type = RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER;
		u.binding = 0;
		u.append_id(h.b_params);
		uniforms.push_back(u);
	}
	const RID storage_rids[] = { h.b_row_ptr, h.b_col_idx, h.b_values,
		h.b_x_scratch, h.b_y_scratch };
	for (int i = 0; i < 5; ++i) {
		RenderingDevice::Uniform u;
		u.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
		u.binding = uint32_t(i + 1);
		u.append_id(storage_rids[i]);
		uniforms.push_back(u);
	}
	h.uniform_set_spmv = rd->uniform_set_create(uniforms, shader[KERNEL_SPMV], 0);

	h.rows = p_rows;
	h.cols = p_cols;
	h.nnz = p_nnz;
	return h;
}

void CassieSlangGpu::free_matrix(CsrHandle &r_handle) {
	if (rd == nullptr) {
		return;
	}
	if (r_handle.uniform_set_spmv.is_valid()) {
		rd->free_rid(r_handle.uniform_set_spmv);
		r_handle.uniform_set_spmv = RID();
	}
	if (r_handle.b_y_scratch.is_valid()) {
		rd->free_rid(r_handle.b_y_scratch);
		r_handle.b_y_scratch = RID();
	}
	if (r_handle.b_x_scratch.is_valid()) {
		rd->free_rid(r_handle.b_x_scratch);
		r_handle.b_x_scratch = RID();
	}
	if (r_handle.b_values.is_valid()) {
		rd->free_rid(r_handle.b_values);
		r_handle.b_values = RID();
	}
	if (r_handle.b_col_idx.is_valid()) {
		rd->free_rid(r_handle.b_col_idx);
		r_handle.b_col_idx = RID();
	}
	if (r_handle.b_row_ptr.is_valid()) {
		rd->free_rid(r_handle.b_row_ptr);
		r_handle.b_row_ptr = RID();
	}
	if (r_handle.b_params.is_valid()) {
		rd->free_rid(r_handle.b_params);
		r_handle.b_params = RID();
	}
	r_handle.rows = 0;
	r_handle.cols = 0;
	r_handle.nnz = 0;
}

bool CassieSlangGpu::spmv_uploaded(const CsrHandle &p_handle,
		const float *p_x, float *r_y) {
	if (rd == nullptr || pipeline[KERNEL_SPMV].is_null() || !p_handle.is_valid()) {
		return false;
	}

	// Update x via buffer_update (no realloc), dispatch against the
	// pre-built uniform set, read back y via buffer_get_data. Avoids
	// the storage_buffer_create + uniform_set_create per-call churn
	// that pushed naive dispatch to 540 µs/call on RTX 3090.
	rd->buffer_update(p_handle.b_x_scratch, 0,
			uint32_t(p_handle.cols * sizeof(float)), p_x);

	const uint32_t groups = uint32_t((p_handle.rows + 255) / 256);
	RenderingDevice::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, pipeline[KERNEL_SPMV]);
	rd->compute_list_bind_uniform_set(cl, p_handle.uniform_set_spmv, 0);
	rd->compute_list_dispatch(cl, groups, 1, 1);
	rd->compute_list_end();
	rd->submit();
	rd->sync();

	Vector<uint8_t> y_back = rd->buffer_get_data(p_handle.b_y_scratch);
	memcpy(r_y, y_back.ptr(), size_t(p_handle.rows) * sizeof(float));
	return true;
}

bool CassieSlangGpu::spmv_batched_benchmark(const CsrHandle &p_handle,
		const float *p_x, float *r_y, int p_iterations) {
	if (rd == nullptr || pipeline[KERNEL_SPMV].is_null() || !p_handle.is_valid() ||
			p_iterations < 1) {
		return false;
	}

	// Upload initial x to the persistent x scratch.
	rd->buffer_update(p_handle.b_x_scratch, 0,
			uint32_t(p_handle.cols * sizeof(float)), p_x);

	const uint32_t groups = uint32_t((p_handle.rows + 255) / 256);
	RenderingDevice::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, pipeline[KERNEL_SPMV]);
	rd->compute_list_bind_uniform_set(cl, p_handle.uniform_set_spmv, 0);
	for (int i = 0; i < p_iterations; ++i) {
		rd->compute_list_dispatch(cl, groups, 1, 1);
		// NOTE: we deliberately omit a memory barrier between dispatches
		// here. Since rows == cols for this benchmark fixture and y is
		// written to a separate buffer from x, there's no correctness
		// hazard for the timing measurement — the kernel reads x and
		// writes y, and the next iter still reads x (since we don't
		// re-feed y back into x). The N dispatches are effectively
		// independent and so the GPU schedules them maximally
		// concurrently — exactly the lower bound on per-dispatch
		// driver overhead we want to measure.
	}
	rd->compute_list_end();
	rd->submit();
	rd->sync();

	Vector<uint8_t> y_back = rd->buffer_get_data(p_handle.b_y_scratch);
	memcpy(r_y, y_back.ptr(), size_t(p_handle.rows) * sizeof(float));
	return true;
}

bool CassieSlangGpu::saxpby(int p_n, float p_alpha, float p_beta,
		const float *p_x,
		const float *p_y,
		float *r_dst) {
	if (rd == nullptr || pipeline[KERNEL_SAXPBY].is_null() || p_n == 0) {
		return false;
	}

	// Saxpby binding layout (set=0):
	//   0 : UBO   SaxpbyParams { uint n; float alpha; float beta }
	//   1 : SSBO  x   (float, length n)
	//   2 : SSBO  y   (float, length n)
	//   3 : SSBO  dst (float, length n)  RW
	struct alignas(16) Params {
		uint32_t n;
		float alpha;
		float beta;
		uint32_t pad0 = 0;
	} params;
	params.n = uint32_t(p_n);
	params.alpha = p_alpha;
	params.beta = p_beta;

	Vector<uint8_t> param_bytes;
	param_bytes.resize(sizeof(Params));
	memcpy(param_bytes.ptrw(), &params, sizeof(Params));

	RID b_params = rd->uniform_buffer_create(param_bytes.size(), param_bytes);
	RID b_x = rd->storage_buffer_create(int(p_n * sizeof(float)),
			_floats_to_bytes(p_x, p_n));
	RID b_y = rd->storage_buffer_create(int(p_n * sizeof(float)),
			_floats_to_bytes(p_y, p_n));

	Vector<uint8_t> dst_zero;
	dst_zero.resize(int(p_n * sizeof(float)));
	memset(dst_zero.ptrw(), 0, dst_zero.size());
	RID b_dst = rd->storage_buffer_create(dst_zero.size(), dst_zero);

	Vector<RenderingDevice::Uniform> uniforms;
	{
		RenderingDevice::Uniform u;
		u.uniform_type = RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER;
		u.binding = 0;
		u.append_id(b_params);
		uniforms.push_back(u);
	}
	const RID storage_rids[] = { b_x, b_y, b_dst };
	for (int i = 0; i < 3; ++i) {
		RenderingDevice::Uniform u;
		u.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
		u.binding = uint32_t(i + 1);
		u.append_id(storage_rids[i]);
		uniforms.push_back(u);
	}

	RID uniform_set = rd->uniform_set_create(uniforms, shader[KERNEL_SAXPBY], 0);

	const uint32_t groups = uint32_t((p_n + 255) / 256);
	RenderingDevice::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, pipeline[KERNEL_SAXPBY]);
	rd->compute_list_bind_uniform_set(cl, uniform_set, 0);
	rd->compute_list_dispatch(cl, groups, 1, 1);
	rd->compute_list_end();
	rd->submit();
	rd->sync();

	Vector<uint8_t> dst_back = rd->buffer_get_data(b_dst);
	memcpy(r_dst, dst_back.ptr(), size_t(p_n) * sizeof(float));

	rd->free_rid(uniform_set);
	rd->free_rid(b_dst);
	rd->free_rid(b_y);
	rd->free_rid(b_x);
	rd->free_rid(b_params);
	return true;
}

String resolve_spv_dir() {
	// Kept as a stub for the file-load fallback design that was
	// superseded by the embedded byte-array headers. Returns empty
	// String now — callers should not need to resolve a path.
	return String();
}

} // namespace cassie_slang_gpu
