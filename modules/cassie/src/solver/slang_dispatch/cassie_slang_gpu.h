#pragma once

// GPU dispatch for the Slang-emitted CASSIE kernels.
//
// Parallel architecture to the CPU dispatch wrappers under
// `src/solver/slang_dispatch/*_dispatch.{h,cpp}`. Same Lean → Slang
// source, just slangc -target spirv this time. The CPU and GPU paths
// produce bit-identical output (within float32 mantissa) on identical
// inputs — the CPU dispatch is the parity oracle for tests, and the
// GPU dispatch is the perf path for the Quest 3 90 Hz interactive
// deform.
//
// Construction probes `DisplayServer::can_create_rendering_device()`
// and `RenderingServer::create_local_rendering_device()`. On
// headless / driverless environments these return null and
// `is_available()` reports false — callers must fall back to the CPU
// path. The SPIR-V kernels are loaded from
// `<executable_dir>/../modules/cassie/thirdparty/avbd/*.spv` (dev
// build layout) or `res://modules/cassie/thirdparty/avbd/*.spv`
// (packed project), whichever resolves first.
//
// Not thread-safe — one instance per worker thread.

#include "core/object/ref_counted.h"
#include "core/templates/local_vector.h"
#include "core/templates/rid.h"
#include "core/templates/vector.h"

#include <cstdint>

class RenderingDevice;

namespace cassie_slang_gpu {

enum Kernel {
	KERNEL_SPMV = 0,
	KERNEL_SAXPBY,
	KERNEL_COUNT,
};

class CassieSlangGpu {
public:
	CassieSlangGpu();
	~CassieSlangGpu();

	bool is_available() const { return rd != nullptr; }

	// y = A · x, sparse, float32, CSR layout. row_ptr length rows + 1;
	// col_idx and values length nnz; x length cols; y length rows.
	// Allocates and frees the storage buffers per call — no persistent
	// matrix upload yet (deferred follow-up). Returns false if GPU is
	// unavailable or any dispatch step fails; caller falls back to CPU.
	bool spmv(int p_rows, int p_cols,
			const int32_t *p_row_ptr,
			const int32_t *p_col_idx, int p_nnz,
			const float *p_values,
			const float *p_x,
			float *r_y);

	// dst[i] = alpha * x[i] + beta * y[i]
	bool saxpby(int p_n, float p_alpha, float p_beta,
			const float *p_x,
			const float *p_y,
			float *r_dst);

private:
	RenderingDevice *rd = nullptr;
	RID shader[KERNEL_COUNT];
	RID pipeline[KERNEL_COUNT];

	bool _load_pipeline(int p_kernel, const String &p_spv_path);
	void _destroy();
};

// Resolve the avbd .spv directory: tries the dev-build path
// `<executable_dir>/../modules/cassie/thirdparty/avbd/` first, then
// `res://modules/cassie/thirdparty/avbd/`. Returns the first path
// where `spmv.spv` exists, or empty String if neither resolves.
String resolve_spv_dir();

} // namespace cassie_slang_gpu
