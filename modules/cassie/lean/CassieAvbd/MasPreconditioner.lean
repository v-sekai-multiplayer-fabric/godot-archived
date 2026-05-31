import LeanSlang

/-!
# `CassieAvbd.MasPreconditioner` — multilevel additive Schwarz preconditioner

Lean port of Wu, Wang & Wang 2022, "A GPU-Based Multilevel Additive
Schwarz Preconditioner for Cloth and Deformable Body Simulation"
(ACM TOG 41(4):63, DOI 10.1145/3528223.3530085). Paper reports ~4×
PCG speedup over Jacobi on cloth meshes 76K–467K verts.

We port the paper's **full 3×3 vertex-Hessian form** — see plan
`playful-marinating-harp.md` Context constraint #4. The current
CASSIE harmonic deform's cotangent Laplacian fits as the
block-diagonal 3×3 special case (axes uncoupled); future AVBD
vertex-Hessian work consumes the same kernel with no re-port.
Multi-RHS over the three axes is free: one float3 solve replaces
today's three sequential scalar solves.

This module emits ONE Slang source covering both bind-time
(Morton + hierarchy + GJ inversion) and runtime (the §7 three-pass
apply). `slangc` emits both `.spv` (GPU) and `.cpu.cpp` (CPU
reference) per entry via the Codegen.lean dual-target ubershader
pass, so the CPU output is the verified reference implementation —
no separately written C++ reference.

## Pipeline overview

  Bind-time (paper §5, §6, runs once per CassieProfileMover.bind()):
    1. mas_morton_compute       — paper §5.1, 60-bit Morton / vert
    2. (radix sort: punted to C++ orchestrator, std::sort on n≈6k
        is faster than expressing radix sort in this DSL)
    3. mas_build_connect_mask   — paper §5.2 skipping approach
    4. mas_aggregation          — per-warp connected components
    5. mas_assemble_submatrix   — gather L_II → 96×96 vertex-Hessian
    6. mas_gj_invert            — paper §6.2 GJ + §7.1 compact pack

  Per CG iter (paper §7, replaces jacobi_z in cg_pcg3):
    7. mas_coarsen_residual     — restrict r down levels via map_l
    8. mas_per_domain_solve     — paper §7.1 three-pass SymMV
    9. mas_sum_levels           — prolongate + sum across levels

## Status

Phase C scaffold: just `mas_per_domain_solve` as a workgroup-shape
PROBE — one workgroup per domain (σ = 32 threads), `svGroupId` for
the domain index, identity transform (z = r) as the body. Validates
the dispatch shape end-to-end (Lean → Slang → SPIR-V) before the
§7.1 packed three-pass SymMV body lands.

If this probe compiles AND a follow-up bench shows reasonable
per-workgroup launch overhead (~187 workgroups for n ≈ 6k at σ = 32),
the architectural foundation is sound. Subsequent commits replace
the identity body with the §7.1 packed SymMV.

## Bindings (shared across all entries)

  0  ConstantBuffer<MasParams> { uint ni; uint num_levels; uint domain_size; }
  1  StructuredBuffer<int>      rowPtr      # L_II CSR (read by bind entries)
  2  StructuredBuffer<int>      colIdx
  3  StructuredBuffer<float>    values
  4  RWStructuredBuffer<uint>   morton      # 60-bit Morton per vertex
  5  StructuredBuffer<int>      sorted_idx  # sorted index → original L_II row
  6  StructuredBuffer<int>      map_per_level # flat: ni × num_levels
  7  StructuredBuffer<uint>     domain_offsets # per-domain start in m_inv_packed
  8  RWStructuredBuffer<float>  m_inv_packed   # all domains' M^-1 packed
  9  RWStructuredBuffer<float3> r_per_level    # flat: r at each level
  10 RWStructuredBuffer<float3> z_per_level    # flat: z at each level
  11 StructuredBuffer<float3>   r_input        # input residual
  12 RWStructuredBuffer<float3> z_output       # output z (post sum_levels)
-/

namespace CassieAvbd.MasPreconditioner

open LeanSlang

private def floatTy  : SlangType := .scalar .float
private def uintTy   : SlangType := .scalar .uint
private def float3Ty : SlangType := .vec .float 3

/-- Per-dispatch uniform params shared across all entries. Kept simple
    for the probe — `level_sizes` (an array) will join when the bind
    entries land, likely as a separate StructuredBuffer<uint> rather
    than an in-struct array. -/
private def paramsStruct : SlangStructDecl :=
  { name    := "MasParams"
  , fields  :=
      [ ⟨"ni",          uintTy, Semantic.none, none, none, .qIn⟩
      , ⟨"num_levels",  uintTy, Semantic.none, none, none, .qIn⟩
      , ⟨"domain_size", uintTy, Semantic.none, none, none, .qIn⟩ ] }

private def globals : List SlangBinding :=
  [ ⟨"params",         .const "MasParams",         Semantic.none, some 0,  some 0, .qIn⟩
  , ⟨"rowPtr",         .roBuf (.scalar .int),      Semantic.none, some 1,  some 0, .qIn⟩
  , ⟨"colIdx",         .roBuf (.scalar .int),      Semantic.none, some 2,  some 0, .qIn⟩
  , ⟨"values",         .roBuf floatTy,             Semantic.none, some 3,  some 0, .qIn⟩
  , ⟨"morton",         .rwBuf uintTy,              Semantic.none, some 4,  some 0, .qIn⟩
  , ⟨"sorted_idx",     .roBuf (.scalar .int),      Semantic.none, some 5,  some 0, .qIn⟩
  , ⟨"map_per_level",  .roBuf (.scalar .int),      Semantic.none, some 6,  some 0, .qIn⟩
  , ⟨"domain_offsets", .roBuf uintTy,              Semantic.none, some 7,  some 0, .qIn⟩
  , ⟨"m_inv_packed",   .rwBuf floatTy,             Semantic.none, some 8,  some 0, .qIn⟩
  , ⟨"r_per_level",    .rwBuf float3Ty,            Semantic.none, some 9,  some 0, .qIn⟩
  , ⟨"z_per_level",    .rwBuf float3Ty,            Semantic.none, some 10, some 0, .qIn⟩
  , ⟨"r_input",        .roBuf float3Ty,            Semantic.none, some 11, some 0, .qIn⟩
  , ⟨"z_output",       .rwBuf float3Ty,            Semantic.none, some 12, some 0, .qIn⟩ ]

/-- Per-domain SymMV apply — naive dense step.

    Paper §7.1 dispatches one warp (σ = 32 threads) per domain. Each
    workgroup processes σ verts; the domain index comes from
    `svGroupId.x`, the per-vert thread index from `svGroupThreadId.x`.

    This step replaces the previous identity probe with a NAIVE DENSE
    matrix-vector product (no symmetry exploitation, no packed
    layout). Each thread reads its row of the σ×σ scalar sub-matrix
    from m_inv_packed, does σ multiply-adds against r_input, writes
    one output element. Validates that:
      - groupshared-less matrix arithmetic works
      - per-row reads from the same flat buffer don't race
      - float3 = scalar × float3 accumulation lowers cleanly

    Storage layout (this step, matches paper's scalar-block special
    case): m_inv_packed[domain * σ * σ + row * σ + col]. Each
    thread's row is σ consecutive scalars. Pretends the 3×3 vertex-
    Hessian block is λ·I — true for our cotangent Laplacian's
    cross-axis decoupling. The full 3×3 block + §7.1 packed
    triangular layout lands in subsequent commits.

    Per-domain cost (this step): σ × σ = 1024 fmads + 1 fma3 per
    thread × σ threads = 1024 mads per workgroup. ~187 workgroups for
    n = 5,989 → ~190K mads per apply, comfortably bandwidth-bound. -/
private def perDomainSolveEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 32 1 1]
  , name   := "mas_per_domain_solve"
  , params :=
      [ ⟨"gid", .vec .uint 3, .svGroupId,       none, none, .qIn⟩
      , ⟨"tid", .vec .uint 3, .svGroupThreadId, none, none, .qIn⟩ ]
  , body   :=
      [ .declInit uintTy "domain" (.member (.var "gid") "x")
      , .declInit uintTy "lane"   (.member (.var "tid") "x")
      , .declInit uintTy "sigma"  (.member (.var "params") "domain_size")
      , .declInit uintTy "vert"
          (.bin "+" (.bin "*" (.var "domain") (.var "sigma")) (.var "lane"))
      , .ifNoElse (.bin ">=" (.var "vert") (.member (.var "params") "ni"))
          [ .ret none ]
      -- Base offset of this domain's σ×σ scalar sub-matrix in
      -- m_inv_packed. row_base advances by σ per thread row.
      , .declInit uintTy "domain_base"
          (.bin "*" (.var "domain") (.bin "*" (.var "sigma") (.var "sigma")))
      , .declInit uintTy "row_base"
          (.bin "+" (.var "domain_base") (.bin "*" (.var "lane") (.var "sigma")))
      -- Accumulator: this thread's float3 output.
      , .declInit floatTy "acc_x" (.litFloat 0.0)
      , .declInit floatTy "acc_y" (.litFloat 0.0)
      , .declInit floatTy "acc_z" (.litFloat 0.0)
      -- Inner loop over σ columns. Each iter: m × r where m is scalar,
      -- r is float3. acc_{x,y,z} += m * ri.{x,y,z}. Component-wise per
      -- the DSL convention (AttachmentForceAl pattern).
      , .forCount "j" (.litUint 0) (.var "sigma")
          [ .declInit floatTy "m"
              (.index (.var "m_inv_packed")
                (.bin "+" (.var "row_base") (.var "j")))
          , .declInit uintTy "other_vert"
              (.bin "+" (.bin "*" (.var "domain") (.var "sigma")) (.var "j"))
          , .declInit float3Ty "ri" (.index (.var "r_input") (.var "other_vert"))
          , .assign (.var "acc_x")
              (.call "fma" [.var "m", .member (.var "ri") "x", .var "acc_x"])
          , .assign (.var "acc_y")
              (.call "fma" [.var "m", .member (.var "ri") "y", .var "acc_y"])
          , .assign (.var "acc_z")
              (.call "fma" [.var "m", .member (.var "ri") "z", .var "acc_z"]) ]
      , .assign (.index (.var "z_output") (.var "vert"))
          (.call "float3" [.var "acc_x", .var "acc_y", .var "acc_z"])
      , .ret none ] }

def shader : SlangShaderModule :=
  { structs   := [paramsStruct]
  , groupShared := []  -- packed SymMV will add 96-float x/y workspace
  , globals   := globals
  , functions := [ perDomainSolveEntry ] }

/-- CPU shader variant — identity probe has no groupshared, so the
    same module compiles to both targets. When the §7.1 SymMV body
    lands the CPU variant will need a serial fallback (no
    groupshared, no barriers) — mirrors how `DotReduceSerial`
    complements `DotReduce`. -/
def cpuShader : SlangShaderModule := shader

example : shader.entryPointNames = [ "mas_per_domain_solve" ] := by native_decide
example : shader.entryPoints.length = 1 := by native_decide

end CassieAvbd.MasPreconditioner
