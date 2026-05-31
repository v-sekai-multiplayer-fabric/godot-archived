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

/-- z[i] = diag_inv[i] * r[i]. Jacobi preconditioner step, float3 form.

    diag_inv is scalar per row (cotangent Laplacian's diagonal is
    scalar; for AVBD future this becomes float3x3 per row). The
    multiplication is scalar × float3 = float3, expanded as three
    scalar muls per AttachmentForceAl pattern. -/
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

def shader : SlangShaderModule :=
  { structs   := [paramsStruct]
  , groupShared := []
  , globals   := globals
  , functions := [ jacobiZEntry ] }

example : shader.entryPointNames = [ "jacobi_z" ] := by native_decide
example : shader.entryPoints.length = 1 := by native_decide

end CassieAvbd.CgUbershader3
