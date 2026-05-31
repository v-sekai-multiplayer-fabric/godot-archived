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
