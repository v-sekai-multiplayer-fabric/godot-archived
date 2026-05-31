import LeanSlang

/-!
# `CassieAvbd.CgUbershader` — Jacobi-PCG ubershader

A Lean module that emits one Slang source with 10 `[shader("compute")]`
entry points covering the preconditioned-CG iteration for Ax = b
(A SPD, M = diag(A)). Every entry references the same set of bindings
(0..11), so the C++ dispatch builds the uniform set in the bind
pass and re-uses it for every entry-point dispatch — no
uniform_set_create per call.

GPU-only path for the harmonic deform. The CPU path keeps using
cassie_pcg::solve_sparse, which composes the existing 8 single-entry
Slang kernels via cassie_slang_dispatch.

## Bindings (shared across all entries)

  0  ConstantBuffer<CgPcgParams> { uint rows; }
  1  StructuredBuffer<int>       rowPtr
  2  StructuredBuffer<int>       colIdx
  3  StructuredBuffer<float>     values
  4  StructuredBuffer<float>     diag_inv     (Jacobi preconditioner)
  5  StructuredBuffer<float>     b            (RHS)
  6  RWStructuredBuffer<float>   x            (solution, in/out)
  7  RWStructuredBuffer<float>   r            (residual)
  8  RWStructuredBuffer<float>   z            (M^-1 r)
  9  RWStructuredBuffer<float>   p            (search direction)
  10 RWStructuredBuffer<float>   Ap           (A · p)
  11 RWStructuredBuffer<float>   scalars      (length 8; layout below)

`scalars[0..1]` = current rz (df32 hi/lo pair from dot_r_z)
`scalars[2..3]` = current pAp (df32 hi/lo pair from dot_p_ap)
`scalars[4]`    = alpha (from cg_alpha)
`scalars[5]`    = -alpha (from cg_alpha, for x += α·p / r -= α·Ap fused)
`scalars[6]`    = beta (from cg_beta)
`scalars[7]`    = residual_norm2 (for convergence check, optional)

## Entry points (the C++ side dispatches them in this order per CG iter)

  init           — r = b - A·x_initial; z = diag_inv · r; p = z
  spmv_p_to_ap   — Ap = A · p
  -- (dot p·Ap and dot r·z performed by separate DotReduce-style kernels
  --  TODO: fold those in)
  alpha_update   — scalars[4] = rz / pAp; scalars[5] = -alpha
  x_axpy_p       — x[i] += alpha · p[i]
  r_axpy_neg_ap  — r[i] -= alpha · Ap[i]
  jacobi_z       — z[i] = diag_inv[i] · r[i]
  beta_update    — scalars[6] = rz_new / rz_old; scalars[0..1] = rz_new
  p_update       — p[i] = z[i] + beta · p[i]

## Status

Implements `init` + `spmv_p_to_ap`. Remaining 8 entries land in
follow-up commits; until then the C++ dispatch wires them to the
existing single-kernel wrappers. This iteration confirms that
`Codegen.lean` walks `shader.entryPointNames` correctly and that
slangc accepts a multi-entry .slang.
-/

namespace CassieAvbd.CgUbershader

open LeanSlang

private def paramsStruct : SlangStructDecl :=
  { name := "CgPcgParams"
  , fields :=
      [ ⟨"rows", .scalar .uint, Semantic.none, none, none, .qIn⟩ ] }

private def globals : List SlangBinding :=
  [ ⟨"params",   .const "CgPcgParams",       Semantic.none, some 0,  some 0, .qIn⟩
  , ⟨"rowPtr",   .roBuf (.scalar .int),      Semantic.none, some 1,  some 0, .qIn⟩
  , ⟨"colIdx",   .roBuf (.scalar .int),      Semantic.none, some 2,  some 0, .qIn⟩
  , ⟨"values",   .roBuf (.scalar .float),    Semantic.none, some 3,  some 0, .qIn⟩
  , ⟨"diag_inv", .roBuf (.scalar .float),    Semantic.none, some 4,  some 0, .qIn⟩
  , ⟨"b",        .roBuf (.scalar .float),    Semantic.none, some 5,  some 0, .qIn⟩
  , ⟨"x",        .rwBuf (.scalar .float),    Semantic.none, some 6,  some 0, .qIn⟩
  , ⟨"r",        .rwBuf (.scalar .float),    Semantic.none, some 7,  some 0, .qIn⟩
  , ⟨"z",        .rwBuf (.scalar .float),    Semantic.none, some 8,  some 0, .qIn⟩
  , ⟨"p",        .rwBuf (.scalar .float),    Semantic.none, some 9,  some 0, .qIn⟩
  , ⟨"Ap",       .rwBuf (.scalar .float),    Semantic.none, some 10, some 0, .qIn⟩
  , ⟨"scalars",  .rwBuf (.scalar .float),    Semantic.none, some 11, some 0, .qIn⟩ ]

/-- One thread per row: computes the initial residual r = b - A·x and
    sets z = M⁻¹·r, p = z. -/
private def initEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "init"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit (.scalar .uint) "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit (.scalar .uint) "rs"
          (.call "uint" [.index (.var "rowPtr") (.var "i")])
      , .declInit (.scalar .uint) "re"
          (.call "uint" [.index (.var "rowPtr") (.bin "+" (.var "i") (.litUint 1))])
      , .declInit (.scalar .float) "s" (.litFloat 0.0)
      , .forCount "k" (.var "rs") (.var "re")
          [ .assign (.var "s")
              (.call "fma"
                [ .index (.var "values") (.var "k")
                , .index (.var "x")
                    (.call "uint" [.index (.var "colIdx") (.var "k")])
                , .var "s" ]) ]
      , .declInit (.scalar .float) "ri"
          (.bin "-" (.index (.var "b") (.var "i")) (.var "s"))
      , .declInit (.scalar .float) "zi"
          (.bin "*" (.index (.var "diag_inv") (.var "i")) (.var "ri"))
      , .assign (.index (.var "r") (.var "i")) (.var "ri")
      , .assign (.index (.var "z") (.var "i")) (.var "zi")
      , .assign (.index (.var "p") (.var "i")) (.var "zi")
      , .ret none ] }

/-- One thread per row: Ap = A · p. Identical algorithm to the Spmv
    kernel but operates on this module's bindings (p instead of x, Ap
    instead of y) — that's the point of bundling: shared buffer set. -/
private def spmvPToApEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "spmv_p_to_ap"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit (.scalar .uint) "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit (.scalar .uint) "rs"
          (.call "uint" [.index (.var "rowPtr") (.var "i")])
      , .declInit (.scalar .uint) "re"
          (.call "uint" [.index (.var "rowPtr") (.bin "+" (.var "i") (.litUint 1))])
      , .declInit (.scalar .float) "s" (.litFloat 0.0)
      , .forCount "k" (.var "rs") (.var "re")
          [ .assign (.var "s")
              (.call "fma"
                [ .index (.var "values") (.var "k")
                , .index (.var "p")
                    (.call "uint" [.index (.var "colIdx") (.var "k")])
                , .var "s" ]) ]
      , .assign (.index (.var "Ap") (.var "i")) (.var "s")
      , .ret none ] }

def shader : SlangShaderModule :=
  { structs   := [paramsStruct]
  , globals   := globals
  , functions := [initEntry, spmvPToApEntry] }

-- Sanity: confirms entryPoints accessor picks up both kernels.
example : shader.entryPointNames = ["init", "spmv_p_to_ap"] := by native_decide
example : shader.entryPoints.length = 2 := by native_decide

end CassieAvbd.CgUbershader
