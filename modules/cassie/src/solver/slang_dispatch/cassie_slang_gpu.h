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

// Persistent upload handle for a CSR matrix. The matrix-shaped buffers
// (params UBO + row_ptr + col_idx + values SSBOs) live on the GPU for
// the handle's lifetime; the dispatch path that consumes a CsrHandle
// only uploads x and downloads y per call. Use for inner-loop CG
// dispatches where the matrix is reused N times per frame.
//
// Ownership: the CassieSlangGpu instance that produced the handle. Call
// `free_matrix` before destroying the CassieSlangGpu, OR let the
// CassieSlangGpu destructor sweep all live handles. Reusing a freed
// handle is undefined.
struct CsrHandle {
	RID b_params;
	RID b_row_ptr;
	RID b_col_idx;
	RID b_values;
	// Persistent scratch buffers for x (input) and y (output) of
	// spmv_uploaded — allocated once at upload_matrix time, reused
	// across every dispatch via buffer_update / buffer_get_data. Avoids
	// the storage_buffer_create alloc churn that dominated per-call
	// dispatch cost on the first cut (539 µs → expected ~50 µs on
	// RTX 3090; see ENG-61 follow-up).
	RID b_x_scratch;
	RID b_y_scratch;
	// Uniform set built once and reused — uniform_set_create per call
	// was another non-trivial overhead.
	RID uniform_set_spmv;
	int rows = 0;
	int cols = 0;
	int nnz = 0;

	bool is_valid() const { return b_params.is_valid(); }
};

class CassieSlangGpu {
public:
	CassieSlangGpu();
	~CassieSlangGpu();

	bool is_available() const { return rd != nullptr; }

	// y = A · x, sparse, float32, CSR layout. row_ptr length rows + 1;
	// col_idx and values length nnz; x length cols; y length rows.
	// Allocates 6 buffers (1 UBO, 5 SSBOs) per call and frees them
	// before returning. For inner-loop CG, switch to
	// upload_matrix + spmv_uploaded — that path keeps the 4 matrix
	// buffers persistent and only round-trips x and y per dispatch.
	bool spmv(int p_rows, int p_cols,
			const int32_t *p_row_ptr,
			const int32_t *p_col_idx, int p_nnz,
			const float *p_values,
			const float *p_x,
			float *r_y);

	// Upload a CSR matrix's params UBO + row_ptr/col_idx/values SSBOs
	// to the GPU and return a handle for repeated dispatch. Returns an
	// invalid handle if GPU is unavailable or any allocation fails.
	CsrHandle upload_matrix(int p_rows, int p_cols,
			const int32_t *p_row_ptr,
			const int32_t *p_col_idx, int p_nnz,
			const float *p_values);

	// Release the GPU buffers backing a handle. Idempotent — invalid
	// handles are no-ops. Zeros the handle's RIDs.
	void free_matrix(CsrHandle &r_handle);

	// y = A · x using a pre-uploaded matrix. Only x is uploaded and y
	// is downloaded per call; A's three SSBOs + params UBO are reused.
	// p_x length must equal handle.cols; r_y length must equal
	// handle.rows. Returns false on dispatch failure.
	bool spmv_uploaded(const CsrHandle &p_handle,
			const float *p_x, float *r_y);

	// Dispatch p_count repeated SPMVs in a single compute list, one
	// submit, one sync. Each iter writes y back to x for the next
	// iter (so this computes y = A^p_count · x). The point of the
	// method is NOT correctness — it's purely a microbenchmark for
	// measuring per-dispatch incremental cost vs the fixed
	// submit+sync overhead. If per-dispatch cost in a batched list
	// is small, command batching is a viable substitute for an
	// ubershader. p_iterations >= 1.
	bool spmv_batched_benchmark(const CsrHandle &p_handle,
			const float *p_x, float *r_y, int p_iterations);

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
