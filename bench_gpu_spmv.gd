extends SceneTree

# One-shot GPU spmv dispatch benchmark.
#
# Run:   bin/godot.windows.editor.double.x86_64.console.exe --script bench_gpu_spmv.gd
#
# Prints per-call µs for both the Slang-emitted GPU spmv (via
# RenderingDevice) and the Slang-emitted CPU spmv (the same kernel,
# compiled to native C++ via slangc -target cpp). The 2700×-dispatch
# frame projection assumes a full GPU CG implementation (9 kernels per
# inner iter × ~100 iters × 3 axes). If `frame_ms` is much larger than
# the 11ms Quest-3-90Hz budget, modular dispatch is non-viable and a
# fused CG-iter ubershader becomes necessary.

func _init():
	print("=== Bench 1: GPU spmv dispatch overhead (one-shot vs batched) ===")
	var result := CassieProfileMover.benchmark_gpu_spmv(4096, 100)
	print(result)
	if result.has("available") and result["available"]:
		print("---")
		print("One-dispatch-per-submit:")
		print("  GPU per-call:    %.2f µs" % result["gpu_us"])
		print("  CPU per-call:    %.2f µs" % result["cpu_us"])
		print("  Ratio:           %.2fx (GPU/CPU)" % result["ratio"])
		print("  2700-disp frame: %.2f ms  (budget 11.1 ms)" % result["frame_ms"])
		print("")
		print("Batched-in-one-submit:")
		print("  Batched total:   %.2f µs for %d disp = %.2f µs/disp incremental"
				% [result["batched_total_us"], 100, result["batched_per_us"]])
		print("  2700-disp frame: %.2f ms (1 submit + 2700 incremental)" % result["batched_frame_ms"])
		print("")
		var per_submit_us = result["gpu_us"] - result["batched_per_us"]
		print("Inferred per-submit fixed cost: %.1f µs" % per_submit_us)
		print("Inferred per-dispatch incremental cost: %.2f µs" % result["batched_per_us"])
		print("")
		if result["batched_frame_ms"] <= 11.1:
			print("VERDICT: command batching (single submit per CG solve) fits the 90Hz budget.")
			print("         No ubershader needed; just refactor solve_sparse to build one big")
			print("         compute list and submit once.")
		elif result["batched_per_us"] < 1.0:
			print("VERDICT: per-dispatch incremental is near-zero (driver pipelines them on GPU).")
			print("         Batching helps but submit cost still dominates. Ubershader is the")
			print("         cleanest fix — folds the CG iter loop into one persistent kernel.")
		else:
			print("VERDICT: per-dispatch incremental is significant. Ubershader is mandatory.")
	else:
		print("RD unavailable — cannot benchmark. Try without --headless, or in editor mode.")
		quit()
		return

	print("")
	print("=== Bench 2: CgUbershader full Jacobi-PCG solve (one submit) ===")
	var pcg := CassieProfileMover.benchmark_gpu_pcg_solve(4096, 100)
	print(pcg)
	if pcg.has("available") and pcg["available"]:
		print("---")
		print("GPU full solve:   %.3f ms  (one submit, fixed %d iters, ||r||²=%f)"
				% [pcg["gpu_solve_ms"], pcg["max_iter"], pcg["gpu_residual"]])
		print("CPU full solve:   %.3f ms  (cassie_pcg::solve_sparse, %d iters used, residual=%f)"
				% [pcg["cpu_solve_ms"], pcg["cpu_iters"], pcg["cpu_residual"]])
		print("GPU per-iter (av):%.2f µs" % pcg["per_iter_gpu_us"])
		print("Ratio:            %.2fx (GPU/CPU)" % pcg["ratio"])
		print("")
		# Quest 3 90Hz budget per axis ≈ 11.1 / 3 = 3.7 ms (3 axes serial).
		# Or 11.1 ms / 1 = 11.1 ms total if 3 RHS run in one ubershader.
		var quest_3_budget_ms := 3.7
		if pcg["gpu_solve_ms"] <= quest_3_budget_ms:
			print("Quest 3 90Hz per-axis budget %.1f ms — within budget." % quest_3_budget_ms)
		else:
			print("Quest 3 90Hz per-axis budget %.1f ms — over by %.1f ms; either"
					% [quest_3_budget_ms, pcg["gpu_solve_ms"] - quest_3_budget_ms])
			print("multi-RHS (3 axes/dispatch) or convergence-driven early-exit needed.")
	else:
		print("Solve bench skipped (error: %s)." % str(pcg.get("error", "<none>")))
	quit()
