import LeanSlang

/-!
# `CassieAvbd.CgUbershader3` — Jacobi-PCG ubershader, float3 variant

Floats3-per-vertex variant of `CgUbershader.lean`. Same 11 entry points,
same constant-work design, same binding layout — only `b`, `x`, `r`,
`z`, `p`, `Ap` change from `RWStructuredBuffer<float>` to
`RWStructuredBuffer<float3>`. `values` and `diag_inv` stay scalar
(cotangent Laplacian off-diagonals are scalar; AVBD future work
upgrades values to a `float3x3` per-edge matrix).

The three axes of the vector solve are the three components of the
solve, not three sequential solves. This gives natural multi-RHS for
the harmonic deform: today's 3 sequential scalar PCG calls collapse
to one float3 PCG call. Combined with the MAS preconditioner port
(`MasPreconditioner.lean`), this is the path to fit the Quest 3
90 Hz budget — see plan `playful-marinating-harp.md`.

## Status

Phase B scaffold: only `jacobi_z` initially. Validates the float3
DSL pattern end-to-end (codegen → slangc → SPIR-V) before the other
10 entries land.

Per the AttachmentForceAl reference (`Cloth/SlangCodegen/AttachmentForceAl.lean`),
vector arithmetic in the DSL is expressed component-wise via
`.call "float3" [...x, ...y, ...z]`. slangc's SPIR-V emit fuses
the three scalar ops back into a single float3 op at compile time,
so the verbosity is in the DSL, not the runtime cost.

Initial bindings declared but several entries left unimplemented
until the float3 axpy / spmv / dot patterns are validated on this
single jacobi_z probe.
-/

namespace CassieAvbd.CgUbershader3

open LeanSlang

private def floatTy  : SlangType := .scalar .float
private def uintTy   : SlangType := .scalar .uint
private def float3Ty : SlangType := .vec .float 3

private def paramsStruct : SlangStructDecl :=
  { name := "CgPcg3Params"
  , fields :=
      [ ⟨"rows", uintTy, Semantic.none, none, none, .qIn⟩ ] }

private def globals : List SlangBinding :=
  [ ⟨"params",   .const "CgPcg3Params",      Semantic.none, some 0,  some 0, .qIn⟩
  , ⟨"rowPtr",   .roBuf (.scalar .int),      Semantic.none, some 1,  some 0, .qIn⟩
  , ⟨"colIdx",   .roBuf (.scalar .int),      Semantic.none, some 2,  some 0, .qIn⟩
  , ⟨"values",   .roBuf floatTy,             Semantic.none, some 3,  some 0, .qIn⟩
  , ⟨"diag_inv", .roBuf floatTy,             Semantic.none, some 4,  some 0, .qIn⟩
  , ⟨"b",        .roBuf float3Ty,            Semantic.none, some 5,  some 0, .qIn⟩
  , ⟨"x",        .rwBuf float3Ty,            Semantic.none, some 6,  some 0, .qIn⟩
  , ⟨"r",        .rwBuf float3Ty,            Semantic.none, some 7,  some 0, .qIn⟩
  , ⟨"z",        .rwBuf float3Ty,            Semantic.none, some 8,  some 0, .qIn⟩
  , ⟨"p",        .rwBuf float3Ty,            Semantic.none, some 9,  some 0, .qIn⟩
  , ⟨"Ap",       .rwBuf float3Ty,            Semantic.none, some 10, some 0, .qIn⟩
  , ⟨"scalars",  .rwBuf floatTy,             Semantic.none, some 11, some 0, .qIn⟩ ]

/-- One thread per row: computes the initial residual r = b - A·x and
    sets z = M⁻¹·r, p = z. float3 form: each row block in A is λ_ij · I
    so the row sum becomes Σ values[k] * x[colIdx[k]] (scalar × float3
    fma3 per nnz). diag_inv is scalar; Jacobi step is scalar × float3. -/
private def initEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "init"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit uintTy "rs"
          (.call "uint" [.index (.var "rowPtr") (.var "i")])
      , .declInit uintTy "re"
          (.call "uint" [.index (.var "rowPtr") (.bin "+" (.var "i") (.litUint 1))])
      -- float3 accumulator: per-component scalars for the inner fma loop.
      , .declInit floatTy "s_x" (.litFloat 0.0)
      , .declInit floatTy "s_y" (.litFloat 0.0)
      , .declInit floatTy "s_z" (.litFloat 0.0)
      , .forCount "k" (.var "rs") (.var "re")
          [ .declInit floatTy "v" (.index (.var "values") (.var "k"))
          , .declInit float3Ty "xj"
              (.index (.var "x")
                (.call "uint" [.index (.var "colIdx") (.var "k")]))
          , .assign (.var "s_x")
              (.call "fma" [.var "v", .member (.var "xj") "x", .var "s_x"])
          , .assign (.var "s_y")
              (.call "fma" [.var "v", .member (.var "xj") "y", .var "s_y"])
          , .assign (.var "s_z")
              (.call "fma" [.var "v", .member (.var "xj") "z", .var "s_z"]) ]
      , .declInit float3Ty "bi" (.index (.var "b") (.var "i"))
      -- ri = b - A·x  (component-wise subtract)
      , .declInit float3Ty "ri"
          (.call "float3"
            [ .bin "-" (.member (.var "bi") "x") (.var "s_x")
            , .bin "-" (.member (.var "bi") "y") (.var "s_y")
            , .bin "-" (.member (.var "bi") "z") (.var "s_z") ])
      , .declInit floatTy "d" (.index (.var "diag_inv") (.var "i"))
      -- zi = d · ri  (scalar × float3)
      , .declInit float3Ty "zi"
          (.call "float3"
            [ .bin "*" (.var "d") (.member (.var "ri") "x")
            , .bin "*" (.var "d") (.member (.var "ri") "y")
            , .bin "*" (.var "d") (.member (.var "ri") "z") ])
      , .assign (.index (.var "r") (.var "i")) (.var "ri")
      , .assign (.index (.var "z") (.var "i")) (.var "zi")
      , .assign (.index (.var "p") (.var "i")) (.var "zi")
      , .ret none ] }

/-- One thread per row: Ap = A · p. float3 row sum; scalar values per
    nnz multiply the float3 p[colIdx[k]] component-wise via fma. -/
private def spmvPToApEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "spmv_p_to_ap"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit uintTy "rs"
          (.call "uint" [.index (.var "rowPtr") (.var "i")])
      , .declInit uintTy "re"
          (.call "uint" [.index (.var "rowPtr") (.bin "+" (.var "i") (.litUint 1))])
      , .declInit floatTy "s_x" (.litFloat 0.0)
      , .declInit floatTy "s_y" (.litFloat 0.0)
      , .declInit floatTy "s_z" (.litFloat 0.0)
      , .forCount "k" (.var "rs") (.var "re")
          [ .declInit floatTy "v" (.index (.var "values") (.var "k"))
          , .declInit float3Ty "pj"
              (.index (.var "p")
                (.call "uint" [.index (.var "colIdx") (.var "k")]))
          , .assign (.var "s_x")
              (.call "fma" [.var "v", .member (.var "pj") "x", .var "s_x"])
          , .assign (.var "s_y")
              (.call "fma" [.var "v", .member (.var "pj") "y", .var "s_y"])
          , .assign (.var "s_z")
              (.call "fma" [.var "v", .member (.var "pj") "z", .var "s_z"]) ]
      , .assign (.index (.var "Ap") (.var "i"))
          (.call "float3" [.var "s_x", .var "s_y", .var "s_z"])
      , .ret none ] }

/-- x[i] += alpha · p[i]. scalar alpha (from scalars[4]) times float3 p. -/
private def xAxpyPEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "x_axpy_p"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit floatTy "a" (.index (.var "scalars") (.litUint 4))
      , .declInit float3Ty "pi" (.index (.var "p") (.var "i"))
      , .declInit float3Ty "xi" (.index (.var "x") (.var "i"))
      , .assign (.index (.var "x") (.var "i"))
          (.call "float3"
            [ .call "fma" [.var "a", .member (.var "pi") "x", .member (.var "xi") "x"]
            , .call "fma" [.var "a", .member (.var "pi") "y", .member (.var "xi") "y"]
            , .call "fma" [.var "a", .member (.var "pi") "z", .member (.var "xi") "z"] ])
      , .ret none ] }

/-- r[i] -= alpha · Ap[i]. Reads -alpha from scalars[5] so fma multiplies
    the negative directly — saves one negation per thread. -/
private def rAxpyNegApEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "r_axpy_neg_ap"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit floatTy "na" (.index (.var "scalars") (.litUint 5))
      , .declInit float3Ty "Api" (.index (.var "Ap") (.var "i"))
      , .declInit float3Ty "ri"  (.index (.var "r")  (.var "i"))
      , .assign (.index (.var "r") (.var "i"))
          (.call "float3"
            [ .call "fma" [.var "na", .member (.var "Api") "x", .member (.var "ri") "x"]
            , .call "fma" [.var "na", .member (.var "Api") "y", .member (.var "ri") "y"]
            , .call "fma" [.var "na", .member (.var "Api") "z", .member (.var "ri") "z"] ])
      , .ret none ] }

/-- Single-thread entry. Reads df32 rz pair from scalars[0..1] and
    df32 pAp pair from scalars[2..3]; writes alpha = rz / pAp to
    scalars[4] and -alpha to scalars[5]. Identical to CgUbershader's
    scalar version — the dot products feeding into rz/pAp are scalar
    (float3·float3 → scalar), so alpha is scalar arithmetic. The
    ternary guards against rz/0 once CG converges past pAp=0 under
    the constant-work design. -/
private def alphaUpdateEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 1 1 1]
  , name   := "alpha_update"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit floatTy "rz"
          (.bin "+" (.index (.var "scalars") (.litUint 0))
                    (.index (.var "scalars") (.litUint 1)))
      , .declInit floatTy "pAp"
          (.bin "+" (.index (.var "scalars") (.litUint 2))
                    (.index (.var "scalars") (.litUint 3)))
      , .declInit floatTy "alpha"
          (.ternary (.bin ">" (.var "pAp") (.litFloat 0.0))
                    (.bin "/" (.var "rz") (.var "pAp"))
                    (.litFloat 0.0))
      , .assign (.index (.var "scalars") (.litUint 4)) (.var "alpha")
      , .assign (.index (.var "scalars") (.litUint 5))
          (.un "-" (.var "alpha"))
      , .ret none ] }

/-- Single-thread entry. Reads df32 rz_old from scalars[0..1] and df32
    rz_new from scalars[6..7]; writes beta = rz_new / rz_old to
    scalars[6] and rolls the rz_new pair into scalars[0..1] for the
    next iter. Identical to CgUbershader's scalar version. -/
private def betaUpdateEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 1 1 1]
  , name   := "beta_update"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit floatTy "rz_old"
          (.bin "+" (.index (.var "scalars") (.litUint 0))
                    (.index (.var "scalars") (.litUint 1)))
      , .declInit floatTy "rz_new_hi" (.index (.var "scalars") (.litUint 6))
      , .declInit floatTy "rz_new_lo" (.index (.var "scalars") (.litUint 7))
      , .declInit floatTy "rz_new"
          (.bin "+" (.var "rz_new_hi") (.var "rz_new_lo"))
      , .declInit floatTy "beta"
          (.ternary (.bin ">" (.var "rz_old") (.litFloat 0.0))
                    (.bin "/" (.var "rz_new") (.var "rz_old"))
                    (.litFloat 0.0))
      , .assign (.index (.var "scalars") (.litUint 6)) (.var "beta")
      , .assign (.index (.var "scalars") (.litUint 0)) (.var "rz_new_hi")
      , .assign (.index (.var "scalars") (.litUint 1)) (.var "rz_new_lo")
      , .ret none ] }

/-- z[i] = diag_inv[i] * r[i]. Jacobi preconditioner step, float3 form.
    diag_inv is scalar per row (cotangent Laplacian's diagonal is
    scalar; for AVBD future this becomes float3x3 per row). -/
private def jacobiZEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "jacobi_z"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit floatTy "d" (.index (.var "diag_inv") (.var "i"))
      , .declInit float3Ty "ri" (.index (.var "r") (.var "i"))
      , .assign (.index (.var "z") (.var "i"))
          (.call "float3"
            [ .bin "*" (.var "d") (.member (.var "ri") "x")
            , .bin "*" (.var "d") (.member (.var "ri") "y")
            , .bin "*" (.var "d") (.member (.var "ri") "z") ])
      , .ret none ] }

/-- p[i] = z[i] + beta · p[i]. Reads beta from scalars[6]. -/
private def pUpdateEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "p_update"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "rows"))
          [ .ret none ]
      , .declInit floatTy "b" (.index (.var "scalars") (.litUint 6))
      , .declInit float3Ty "zi" (.index (.var "z") (.var "i"))
      , .declInit float3Ty "pi" (.index (.var "p") (.var "i"))
      , .assign (.index (.var "p") (.var "i"))
          (.call "float3"
            [ .call "fma" [.var "b", .member (.var "pi") "x", .member (.var "zi") "x"]
            , .call "fma" [.var "b", .member (.var "pi") "y", .member (.var "zi") "y"]
            , .call "fma" [.var "b", .member (.var "pi") "z", .member (.var "zi") "z"] ])
      , .ret none ] }

def shader : SlangShaderModule :=
  { structs   := [paramsStruct]
  , groupShared := []
  , globals   := globals
  , functions :=
      [ initEntry
      , spmvPToApEntry
      , alphaUpdateEntry
      , xAxpyPEntry
      , rAxpyNegApEntry
      , jacobiZEntry
      , betaUpdateEntry
      , pUpdateEntry ] }

example : shader.entryPointNames =
    [ "init", "spmv_p_to_ap", "alpha_update", "x_axpy_p", "r_axpy_neg_ap"
    , "jacobi_z", "beta_update", "p_update" ] := by native_decide
example : shader.entryPoints.length = 8 := by native_decide

end CassieAvbd.CgUbershader3
