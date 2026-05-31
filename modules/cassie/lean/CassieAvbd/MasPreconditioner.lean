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
  , ⟨"z_output",       .rwBuf float3Ty,            Semantic.none, some 12, some 0, .qIn⟩
  -- Bind-time-populated inverted coarse map for the deferred-reduction
  -- coarsen pass. Per the plan's locked decision: no atomic float adds.
  -- coarse_offsets[s..s+1] = range of fine-vert indices belonging to
  -- supernode s in coarse_indices. Flat across ALL non-zero levels.
  -- coarse_indices is sorted by (level, supernode); the bind-time
  -- chain (Row 8 of execution order) populates both.
  , ⟨"coarse_offsets", .roBuf uintTy,              Semantic.none, some 13, some 0, .qIn⟩
  , ⟨"coarse_indices", .roBuf (.scalar .int),      Semantic.none, some 14, some 0, .qIn⟩
  -- level_sizes[l] = N_l (supernode count at level l); level 0 = Ni.
  -- Used by mas_sum_levels to advance the r_per_level / z_per_level
  -- offset between levels. Bind-time chain populates.
  , ⟨"level_sizes",    .roBuf uintTy,              Semantic.none, some 15, some 0, .qIn⟩ ]

/-- Per-domain SymMV apply — packed lower-tri + groupshared input cache.

    Paper §7.1 storage (fig. 11): σ×σ symmetric M⁻¹ as its lower
    triangle in row-major order, σ(σ+1)/2 = 528 scalars per domain.

    This step adds groupshared backing for the per-domain r slice.
    The 32 lanes cooperatively load r_input[domain*σ .. domain*σ + σ)
    into a 32-entry groupshared float3 array once per workgroup, then
    each lane's σ-column inner loop reads from shared memory instead
    of global. Bit-equal to Row 6 (`01925dbddd`) by construction — the
    matvec values are the same, only the read locality changes.

    Per-thread r (lane index) computes z[r] = Σ_j M[r,j] · s_r[j].
    For j ≤ r, M[r,j] is at packed[row_base(r) + j] (own row). For
    j > r, M[r,j] = M[j,r] by symmetry, at packed[row_base(j) + r].

    The §7.1 three-pass white/gray balanced-workload SymMV that
    halves the per-thread inner-loop work via register-held column
    accumulators is a follow-up optimization once perf measurement
    justifies the complexity. -/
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
      -- Domain's packed lower-triangle base in m_inv_packed.
      -- domain_offsets[domain] gives the start (bind-time computes
      -- the prefix sum to account for variable-sized last domains).
      , .declInit uintTy "domain_base"
          (.index (.var "domain_offsets") (.var "domain"))
      -- This lane's row starts at packed[domain_base + lane*(lane+1)/2].
      -- Triangular row offset = r * (r + 1) / 2.
      , .declInit uintTy "row_base"
          (.bin "+" (.var "domain_base")
            (.bin ">>"
              (.bin "*" (.var "lane")
                (.bin "+" (.var "lane") (.litUint 1)))
              (.litUint 1)))
      -- Cooperative load: each lane reads its own r_input element into
      -- groupshared. We stash as three scalar arrays (s_rx/ry/rz) since
      -- the DSL's groupshared decl is per-typed-array — simpler than
      -- packing float3. After the barrier all 32 lanes can read any
      -- entry without going to global memory.
      , .assign (.index (.var "s_rx") (.var "lane")) (.litFloat 0.0)
      , .assign (.index (.var "s_ry") (.var "lane")) (.litFloat 0.0)
      , .assign (.index (.var "s_rz") (.var "lane")) (.litFloat 0.0)
      -- Only load if this lane's vert is in-bounds; otherwise the
      -- groupshared slot stays zero (matches the early-return on
      -- vert >= ni for the out-of-bounds lane).
      , .declInit float3Ty "ri_local" (.index (.var "r_input") (.var "vert"))
      , .assign (.index (.var "s_rx") (.var "lane"))
          (.member (.var "ri_local") "x")
      , .assign (.index (.var "s_ry") (.var "lane"))
          (.member (.var "ri_local") "y")
      , .assign (.index (.var "s_rz") (.var "lane"))
          (.member (.var "ri_local") "z")
      , .expr (.call "GroupMemoryBarrierWithGroupSync" [])
      , .declInit floatTy "acc_x" (.litFloat 0.0)
      , .declInit floatTy "acc_y" (.litFloat 0.0)
      , .declInit floatTy "acc_z" (.litFloat 0.0)
      , .forCount "j" (.litUint 0) (.var "sigma")
          [ .declInit uintTy "addr"
              (.ternary (.bin "<=" (.var "j") (.var "lane"))
                (.bin "+" (.var "row_base") (.var "j"))
                (.bin "+"
                  (.bin "+" (.var "domain_base")
                    (.bin ">>"
                      (.bin "*" (.var "j")
                        (.bin "+" (.var "j") (.litUint 1)))
                      (.litUint 1)))
                  (.var "lane")))
          , .declInit floatTy "m" (.index (.var "m_inv_packed") (.var "addr"))
          -- Read float3 input from groupshared, not global.
          , .assign (.var "acc_x")
              (.call "fma" [.var "m", .index (.var "s_rx") (.var "j"), .var "acc_x"])
          , .assign (.var "acc_y")
              (.call "fma" [.var "m", .index (.var "s_ry") (.var "j"), .var "acc_y"])
          , .assign (.var "acc_z")
              (.call "fma" [.var "m", .index (.var "s_rz") (.var "j"), .var "acc_z"]) ]
      , .assign (.index (.var "z_output") (.var "vert"))
          (.call "float3" [.var "acc_x", .var "acc_y", .var "acc_z"])
      , .ret none ] }

/-- Coarsen r_input down all levels into r_per_level via the
    bind-time-inverted coarse map. Deferred-reduction layout per the
    plan's locked decision: no atomic float adds.

    One thread per supernode in the FLATTENED coarse layout (level 1's
    supernodes followed by level 2's, etc.). Each thread reads its
    member-vertex range from coarse_offsets, sums r_input[member] for
    each fine vertex in that supernode, writes the float3 sum to
    r_per_level[level_0_size + flat_supernode_idx].

    Level 0's r_per_level slice is just r_input — written by a separate
    identity-copy pass to keep the per-iter dispatch shape uniform.

    Workgroup width 256 covers 256 supernodes per dispatch; the
    orchestrator dispatches ceil(total_coarse_count / 256) workgroups. -/
private def coarsenResidualEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "mas_coarsen_residual"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "s" (.member (.var "tid") "x")
      -- params.num_levels here means "total non-zero-level coarse
      -- supernodes". The orchestrator collapses N_1 + N_2 + ... + N_L
      -- into this single bound. Out-of-range threads return.
      , .ifNoElse (.bin ">=" (.var "s") (.member (.var "params") "num_levels"))
          [ .ret none ]
      , .declInit uintTy "start" (.index (.var "coarse_offsets") (.var "s"))
      , .declInit uintTy "end"
          (.index (.var "coarse_offsets") (.bin "+" (.var "s") (.litUint 1)))
      , .declInit floatTy "acc_x" (.litFloat 0.0)
      , .declInit floatTy "acc_y" (.litFloat 0.0)
      , .declInit floatTy "acc_z" (.litFloat 0.0)
      , .forCount "k" (.var "start") (.var "end")
          [ .declInit uintTy "fine_vert"
              (.call "uint" [.index (.var "coarse_indices") (.var "k")])
          , .declInit float3Ty "ri" (.index (.var "r_input") (.var "fine_vert"))
          , .assign (.var "acc_x")
              (.bin "+" (.var "acc_x") (.member (.var "ri") "x"))
          , .assign (.var "acc_y")
              (.bin "+" (.var "acc_y") (.member (.var "ri") "y"))
          , .assign (.var "acc_z")
              (.bin "+" (.var "acc_z") (.member (.var "ri") "z")) ]
      -- r_per_level[0..Ni) holds level 0 = r_input identity (handled
      -- by a separate copy dispatch). This entry writes into the
      -- slice starting at offset Ni for supernode s.
      , .assign (.index (.var "r_per_level")
                  (.bin "+" (.member (.var "params") "ni") (.var "s")))
          (.call "float3" [.var "acc_x", .var "acc_y", .var "acc_z"])
      , .ret none ] }

/-- Per-vertex sum of z slices across all levels into z_output.
    Paper §7 final pass: z[i] = z^(0)[i] + Σ_{l=1..L-1} z^(l)[map_l[i]].

    One thread per interior vertex. The thread walks the level list
    sequentially (num_levels ≤ 4 in practice) accumulating its
    contribution from each level via the forward map_per_level.

    level_sizes drives the per-level offset in the flat
    z_per_level buffer: level 0 occupies [0, ni), level 1 occupies
    [ni, ni + N_1), and so on. -/
private def sumLevelsEntry : SlangFunctionDecl :=
  { attrs  := [.shaderCompute, .numthreads 256 1 1]
  , name   := "mas_sum_levels"
  , params := [⟨"tid", .vec .uint 3, .svDispatchThreadId, none, none, .qIn⟩]
  , body   :=
      [ .declInit uintTy "i" (.member (.var "tid") "x")
      , .ifNoElse (.bin ">=" (.var "i") (.member (.var "params") "ni"))
          [ .ret none ]
      -- Start from level 0: z^(0)[i].
      , .declInit float3Ty "acc"
          (.index (.var "z_per_level") (.var "i"))
      -- Running offset into z_per_level for the current level being
      -- accumulated. Initialized to ni (start of level 1's slice).
      , .declInit uintTy "off" (.member (.var "params") "ni")
      , .declInit uintTy "L"   (.member (.var "params") "num_levels")
      , .forCount "l" (.litUint 1) (.var "L")
          [ -- map_per_level layout: level l's mapping starts at offset
            -- (l - 1) * ni (level 0 is identity, skipped).
            .declInit uintTy "map_base"
              (.bin "*" (.bin "-" (.var "l") (.litUint 1))
                        (.member (.var "params") "ni"))
          , .declInit uintTy "parent"
              (.call "uint"
                [.index (.var "map_per_level")
                  (.bin "+" (.var "map_base") (.var "i"))])
          , .declInit float3Ty "zl"
              (.index (.var "z_per_level")
                (.bin "+" (.var "off") (.var "parent")))
          , .assign (.var "acc")
              (.call "float3"
                [ .bin "+" (.member (.var "acc") "x") (.member (.var "zl") "x")
                , .bin "+" (.member (.var "acc") "y") (.member (.var "zl") "y")
                , .bin "+" (.member (.var "acc") "z") (.member (.var "zl") "z") ])
          -- Advance offset by this level's supernode count.
          , .assign (.var "off")
              (.bin "+" (.var "off")
                (.index (.var "level_sizes") (.var "l"))) ]
      , .assign (.index (.var "z_output") (.var "i")) (.var "acc")
      , .ret none ] }

def shader : SlangShaderModule :=
  { structs   := [paramsStruct]
  , groupShared :=
      -- Per-workgroup cache of the σ-vert r_input slice, split into
      -- three scalar arrays (one per component). σ = 32; sized at 32
      -- to match numthreads(32, 1, 1) of mas_per_domain_solve.
      [ { name := "s_rx", elemType := floatTy, dims := [32] }
      , { name := "s_ry", elemType := floatTy, dims := [32] }
      , { name := "s_rz", elemType := floatTy, dims := [32] } ]
  , globals   := globals
  , functions :=
      [ coarsenResidualEntry
      , perDomainSolveEntry
      , sumLevelsEntry ] }

-- CPU sibling lives in `CassieAvbd.MasPreconditionerSerial.shader`,
-- registered in Codegen as this ubershader's cpuShader. The serial
-- module's `mas_per_domain_solve` reads r_input directly from global
-- memory (no groupshared, no barriers) so slangc -target cpp can
-- lower it. coarsen_residual and sum_levels in the serial module are
-- byte-equal to this one.

example : shader.entryPointNames =
    [ "mas_coarsen_residual", "mas_per_domain_solve", "mas_sum_levels" ] := by
  native_decide
example : shader.entryPoints.length = 3 := by native_decide

end CassieAvbd.MasPreconditioner
