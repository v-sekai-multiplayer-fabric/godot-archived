/**************************************************************************/
/*  test_cassie_slang_dispatch.h                                           */
/**************************************************************************/
/* Smoke test for the slangc -target cpp dispatch path. Verifies that     */
/* the Slang-emitted SPMV kernel (under thirdparty/avbd/spmv.cpu.cpp)     */
/* produces the same result as the reference textbook CSR-row loop on a   */
/* tridiagonal SPD matrix.                                                  */
/*                                                                          */
/* The reference loop here is a literal transcription of the math — NOT    */
/* `cassie_pcg::spmv`, which now delegates to the Slang dispatch (would be */
/* a tautology). If this test breaks, the slangc-emitted kernel is wrong; */
/* if cassie_pcg::spmv breaks separately, the dispatch wrapper layer is  */
/* wrong.                                                                  */

#pragma once

#include "../src/solver/cassie_pcg.h"
#include "../src/solver/slang_dispatch/saxpby_dispatch.h"

#include "tests/test_macros.h"

namespace TestCassieSlangDispatch {

TEST_CASE("[Cassie][SlangDispatch] spmv matches textbook reference on tridiag SPD") {
	const int n = 64;
	cassie_pcg::CSRMatrix A;
	A.rows = n;
	A.cols = n;
	A.row_ptr.resize(n + 1);
	A.row_ptr[0] = 0;
	for (int i = 0; i < n; ++i) {
		if (i > 0) {
			A.col_idx.push_back(i - 1);
			A.val.push_back(-1.0);
		}
		A.col_idx.push_back(i);
		A.val.push_back(4.0);
		if (i < n - 1) {
			A.col_idx.push_back(i + 1);
			A.val.push_back(-1.0);
		}
		A.row_ptr[i + 1] = int(A.col_idx.size());
	}

	LocalVector<double> x;
	x.resize(n);
	for (int i = 0; i < n; ++i) {
		x[i] = Math::sin(double(i) * 0.1) + 0.5 * double(i);
	}

	// Textbook reference: row-by-row scalar accumulation, double throughout.
	LocalVector<double> y_ref;
	y_ref.resize(n);
	for (int i = 0; i < n; ++i) {
		double s = 0.0;
		const int rs = A.row_ptr[i];
		const int re = A.row_ptr[i + 1];
		for (int k = rs; k < re; ++k) {
			s += A.val[k] * x[A.col_idx[k]];
		}
		y_ref[i] = s;
	}

	LocalVector<double> y_slang;
	y_slang.resize(n);
	cassie_pcg::spmv(A, x.ptr(), y_slang.ptr());

	// Float32 round-trip tolerance — magnitudes here are O(32), so 1e-3
	// absolute is comfortable. Relative would be ~1e-5 (24-bit mantissa).
	for (int i = 0; i < n; ++i) {
		const double diff = Math::abs(y_ref[i] - y_slang[i]);
		CHECK_MESSAGE(diff < 1e-3,
				vformat("spmv mismatch at row %d: ref=%f slang=%f diff=%e",
						i, y_ref[i], y_slang[i], diff));
	}
}

TEST_CASE("[Cassie][SlangDispatch] saxpby matches textbook reference fma") {
	const int n = 300; // > 256 to exercise multi-workgroup dispatch
	const float alpha = 0.7f;
	const float beta = -1.3f;

	LocalVector<float> x;
	LocalVector<float> y;
	LocalVector<float> dst_ref;
	LocalVector<float> dst_slang;
	x.resize(n);
	y.resize(n);
	dst_ref.resize(n);
	dst_slang.resize(n);

	for (int i = 0; i < n; ++i) {
		x[i] = Math::sin(double(i) * 0.07) * 5.0;
		y[i] = Math::cos(double(i) * 0.13) * 3.0;
		dst_ref[i] = alpha * x[i] + beta * y[i];
		dst_slang[i] = 0.0f; // overwritten by dispatch
	}

	cassie_slang_dispatch::saxpby(n, alpha, beta, x.ptr(), y.ptr(), dst_slang.ptr());

	for (int i = 0; i < n; ++i) {
		const float diff = Math::abs(dst_ref[i] - dst_slang[i]);
		CHECK_MESSAGE(diff < 1e-5f,
				vformat("saxpby mismatch at %d: ref=%f slang=%f diff=%e",
						i, double(dst_ref[i]), double(dst_slang[i]), double(diff)));
	}
}

} // namespace TestCassieSlangDispatch
