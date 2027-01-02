// Bundle adjustment kernels (sfm/ba/README.md).
//
// Parameterization (sfm/ba/Problem.h): a 6-DOF pose per frame, a 6-DOF
// cam_from_rig per rig member, intrinsics per group; the camera-side unknown
// vector u (n_dim) is [frame poses | free member extrinsics | free group
// intrinsics]. Points are Schur-eliminated: S = J_u^T J_u - A_up (App +
// lambda)^-1 A_up^T is assembled into a packed lower triangle (cholesky.slang)
// or applied matrix-free (cg.slang). The Jacobian pass stores Jc (2 x dof), Jp
// (2 x 3) and the weighted residual per observation; A_cp = Jc^T Jp is never
// materialized. Push constants: u0..u3 counts / offsets, f0..f3 damping / loss,
// u4 is the first item of a launch the host split into ranges (sfm/ba/Solver.h).

#include "common/camera.slang"
#include "common/loss.slang"

// Dof tiers of the model-agnostic kernels (register arrays sized by MD); the
// host picks the narrowest the problem fits (sfm/ba/Solver.h pickTiers).
// The rig tier is 6 + 6 + 12; must match kMaxCamDof in sfm/ba/Problem.h.
static const int kDofCompact = 12;
static const int kDofMid = 14;
static const int kDofWide = 18;
static const int kDofRig = 24;
// Preconditioner blocks never exceed the wide tier: exclusive problems have no
// rig, and a rigged problem's blocks are per frame / member / group.
static const int kPrecDof = kDofWide;
static const uint kNoMember = 0xFFFFFFFFu;

[[vk::push_constant]] cbuffer PC {
    uint u0; uint u1; uint u2; uint u3;
    float f0; float f1; float f2; float f3;
    uint u4;
};

// ---- problem data ----
[[vk::binding(0)]]  StructuredBuffer<Real> u_obs;          // (2 per obs)
[[vk::binding(1)]]  StructuredBuffer<uint> u_obs_image;    // (per obs)
[[vk::binding(2)]]  StructuredBuffer<uint> u_obs_point;    // (per obs)
[[vk::binding(3)]]  StructuredBuffer<uint4> u_image_info;  // (per image) x=frame, y=member (kNoMember: none), z=group, w=flags (bit0: frame shared)
[[vk::binding(4)]]  StructuredBuffer<uint4> u_group_info;  // (per group) x=intr param offset, y=intr column base, z=n_intr, w=model id
[[vk::binding(5)]]  RWStructuredBuffer<Real> u_poses;      // (6 per frame)
[[vk::binding(6)]]  RWStructuredBuffer<Real> u_intr;       // (flat intrinsics)
[[vk::binding(7)]]  RWStructuredBuffer<Real> u_points;     // (3 per point)
[[vk::binding(8)]]  StructuredBuffer<uint> u_obs_ranges;   // (num_points+1) obs sorted by point
[[vk::binding(9)]]  StructuredBuffer<uint> u_model_obs;    // per-model obs index lists, concatenated
[[vk::binding(10)]] StructuredBuffer<uint> u_jc_off;       // (per obs) element offset into u_Jc

// ---- work buffers (double-bound: Real view + atomic-word view) ----
[[vk::binding(11)]] RWStructuredBuffer<Real> u_Jp;         // point Jacobian, [6*o + 2*j + row]
[[vk::binding(12)]] RWStructuredBuffer<Real> u_S;          // packed lower triangle, n_dim*(n_dim+1)/2
[[vk::binding(13)]] RWStructuredBuffer<AWord> u_S_a;
[[vk::binding(14)]] RWStructuredBuffer<Real> u_g;          // gradient -> in-place solution dU
[[vk::binding(15)]] RWStructuredBuffer<AWord> u_g_a;
[[vk::binding(16)]] RWStructuredBuffer<Real> u_App;        // (9 per point)
[[vk::binding(17)]] RWStructuredBuffer<AWord> u_App_a;
[[vk::binding(18)]] RWStructuredBuffer<Real> u_Bp;         // (3 per point)
[[vk::binding(19)]] RWStructuredBuffer<AWord> u_Bp_a;
[[vk::binding(20)]] RWStructuredBuffer<Real> u_cost;       // (1)
[[vk::binding(21)]] RWStructuredBuffer<AWord> u_cost_a;

// ---- pair-aggregated Schur tables (see sfm/ba/Problem.h buildPairTables) ----
[[vk::binding(22)]] StructuredBuffer<uint2> u_pair_entries; // (obs_i, obs_j) per entry
[[vk::binding(23)]] StructuredBuffer<uint2> u_pair_chunks;  // (offset, count|atomic_flag)
[[vk::binding(71)]] StructuredBuffer<uint2> u_track_tails;  // (first, last + 1) observation, see trackTails
[[vk::binding(24)]] RWStructuredBuffer<Real> u_W;           // (9 per point) (App+l)^-1
[[vk::binding(25)]] RWStructuredBuffer<Real> u_Y;           // (Jp W)^T per obs, [6*o + 2*j + row]
[[vk::binding(26)]] RWStructuredBuffer<Real> u_y;           // (n_dim) triangular-solve scratch
[[vk::binding(27)]] RWStructuredBuffer<Real> u_Jc;          // camera Jacobian rows per obs,
                                                            // [2*a+row], offset u_jc_off
[[vk::binding(28)]] RWStructuredBuffer<Real> u_res;         // weighted residual (2 per obs)

// ---- rigs (bindings 29..44 are cg.slang's, 47..51 prior.slang's, 52..54 the gradient's) ----
[[vk::binding(45)]] StructuredBuffer<uint4> u_member_info;  // (per member) x=ext offset, y=ext column base, z=n_free, w=free-parameter mask
[[vk::binding(46)]] RWStructuredBuffer<Real> u_exts;        // (6 per member) cam_from_rig

// ---- the gradient test (sfm/ba/GradientNorm.h) ----
[[vk::binding(52)]] RWStructuredBuffer<Real> u_gcam;        // (n_dim) d cost / d column, unreduced
[[vk::binding(53)]] RWStructuredBuffer<AWord> u_gcam_a;
[[vk::binding(54)]] RWStructuredBuffer<uint> u_gpt_max;     // (1) max |Bp| as float bits

// Jc and Jp only through the accessors below. kJac32 (Solver.h) keeps them at fp32,
// rounded where made so every kernel assembles one Jacobian's system; kJc/JpChunk
// split them into <= 4 buffers, as NVIDIA wraps a binding past 4 GB silently.
[[vk::constant_id(0)]] const bool kJac32 = false;
[[vk::constant_id(1)]] const uint kJcChunk = 0;  // elements per chunk, 0 = one buffer
[[vk::constant_id(2)]] const uint kJpChunk = 0;
[[vk::binding(55)]] RWStructuredBuffer<float> u_Jc32;
[[vk::binding(56)]] RWStructuredBuffer<float> u_Jp32;
[[vk::binding(57)]] RWStructuredBuffer<Real> u_Jc1;
[[vk::binding(58)]] RWStructuredBuffer<Real> u_Jc2;
[[vk::binding(59)]] RWStructuredBuffer<Real> u_Jc3;
[[vk::binding(60)]] RWStructuredBuffer<float> u_Jc32_1;
[[vk::binding(61)]] RWStructuredBuffer<float> u_Jc32_2;
[[vk::binding(62)]] RWStructuredBuffer<float> u_Jc32_3;
[[vk::binding(63)]] RWStructuredBuffer<Real> u_Jp1;
[[vk::binding(64)]] RWStructuredBuffer<Real> u_Jp2;
[[vk::binding(65)]] RWStructuredBuffer<Real> u_Jp3;
[[vk::binding(66)]] RWStructuredBuffer<float> u_Jp32_1;
[[vk::binding(67)]] RWStructuredBuffer<float> u_Jp32_2;
[[vk::binding(68)]] RWStructuredBuffer<float> u_Jp32_3;

// Selects, not branches: measured faster past one chunk (cg_scatter 9.5 ms against 11.9).
Real jcAt(uint i) {
    if (kJcChunk == 0 || i < kJcChunk) return kJac32 ? Real(u_Jc32[i]) : u_Jc[i];
    const uint c = i / kJcChunk, k = i - c * kJcChunk;
    if (kJac32) return Real(c == 1 ? u_Jc32_1[k] : c == 2 ? u_Jc32_2[k] : u_Jc32_3[k]);
    return c == 1 ? u_Jc1[k] : c == 2 ? u_Jc2[k] : u_Jc3[k];
}
void jcPut(uint i, Real v) {
    const uint c = kJcChunk == 0 ? 0 : i / kJcChunk, k = i - c * kJcChunk;
    if (kJac32) {
        const float f = rToFloat(v);
        if (c == 0) u_Jc32[k] = f; else if (c == 1) u_Jc32_1[k] = f;
        else if (c == 2) u_Jc32_2[k] = f; else u_Jc32_3[k] = f;
    } else {
        if (c == 0) u_Jc[k] = v; else if (c == 1) u_Jc1[k] = v;
        else if (c == 2) u_Jc2[k] = v; else u_Jc3[k] = v;
    }
}
Real jpAt(uint i) {
    if (kJpChunk == 0 || i < kJpChunk) return kJac32 ? Real(u_Jp32[i]) : u_Jp[i];
    const uint c = i / kJpChunk, k = i - c * kJpChunk;
    if (kJac32) return Real(c == 1 ? u_Jp32_1[k] : c == 2 ? u_Jp32_2[k] : u_Jp32_3[k]);
    return c == 1 ? u_Jp1[k] : c == 2 ? u_Jp2[k] : u_Jp3[k];
}
void jpPut(uint i, Real v) {
    const uint c = kJpChunk == 0 ? 0 : i / kJpChunk, k = i - c * kJpChunk;
    if (kJac32) {
        const float f = rToFloat(v);
        if (c == 0) u_Jp32[k] = f; else if (c == 1) u_Jp32_1[k] = f;
        else if (c == 2) u_Jp32_2[k] = f; else u_Jp32_3[k] = f;
    } else {
        if (c == 0) u_Jp[k] = v; else if (c == 1) u_Jp1[k] = v;
        else if (c == 2) u_Jp2[k] = v; else u_Jp3[k] = v;
    }
}
Real jRound(Real v) { if (kJac32) return Real(rToFloat(v)); return v; }
// Three more one-time choices (Solver.h): the observations held as the fp32 they
// were measured in, when every one is (exact); model_obs left out when it is the
// identity; and under kJac32, the weighted residual at fp32 like the Jacobians.
[[vk::constant_id(3)]] const bool kObs32 = false;
[[vk::constant_id(4)]] const bool kObsIdentity = false;
[[vk::binding(69)]] StructuredBuffer<float> u_obs32;
[[vk::binding(70)]] RWStructuredBuffer<float> u_res32;
RVec2 obsAt(uint o) {
    if (kObs32) return rvec2(Real(u_obs32[2 * o]), Real(u_obs32[2 * o + 1]));
    return rvec2(u_obs[2 * o], u_obs[2 * o + 1]);
}
uint modelObs(uint i) { return kObsIdentity ? i : u_model_obs[i]; }
Real resAt(uint i) { if (kJac32) return Real(u_res32[i]); return u_res[i]; }
void resPut(uint i, Real v) {
    if (kJac32) u_res32[i] = rToFloat(v);
    else u_res[i] = v;
}

// packed lower-triangular index, row >= col
uint pidx(uint r, uint c) { return r * (r + 1) / 2 + c; }

// =====================================================================
// cost
// =====================================================================

static const uint kCostWg = 256;

// Three groupshared pools, sized to what actually uses them. The *sum* of a
// module's Workgroup variables counts against maxComputeSharedMemorySize, so
// they cannot be handed out per kernel freely -- but they must not be one pool
// either: a driver allocates each pipeline the shared memory its entry point
// reaches, and a 32-thread workgroup carrying the Cholesky pool's 16.9 kB
// (double) fits about five to an SM. That costs nothing for a kernel that
// never touches shared memory, and 2.2x for schur_pair, which lives on it
// (measured, RTX 4080 Super). The three together are ~26 kB at fp64, inside
// every device's 32 kB floor.
//
// g_chol - the Cholesky tiles: two 32x32 blocks, the second at kSh2 with row
//          pitch 33 to avoid bank conflicts, plus a vector for the solves
// g_pair - schur_pair's per-entry staging (see kPr* below)
// g_sh   - everything small: block reductions, and the CG kernels' per-obs and
//          per-chunk staging
static const uint kSh2 = 32 * 32;
static const uint kShPool = 32 * 32 + 32 * 33 + 32;
groupshared Real g_chol[kShPool];
groupshared Real g_sh[512];

// u0 = obs count for this model, u1 = offset into u_model_obs, f0 = loss param
void cost_impl<M : ICameraModel, let RIG : int>(uint tid, uint lid) {
    Real c = Real(0.0);
    if (tid < u0) {
        uint o = modelObs(u1 + tid);
        uint img = u_obs_image[o];
        uint pt = u_obs_point[o];
        uint4 ii = u_image_info[img];
        uint4 gi = u_group_info[ii.z];

        Real pose[6];
        for (int i = 0; i < 6; i++) pose[i] = u_poses[6 * ii.x + i];
        Real intr[M.kNumIntr];
        for (int i = 0; i < M.kNumIntr; i++) intr[i] = u_intr[gi.x + i];
        RVec3 X = rvec3(u_points[3 * pt + 0], u_points[3 * pt + 1], u_points[3 * pt + 2]);
        RVec2 obs = obsAt(o);

        RVec2 r;
        if (RIG != 0) {
            uint4 mi = u_member_info[ii.y];
            Real ext[6];
            for (int i = 0; i < 6; i++) ext[i] = u_exts[mi.x + i];
            r = reprojectRig<M>(pose, ext, intr, X, obs);
        } else {
            r = reproject<M>(pose, intr, X, obs);
        }
        Real s = r.x * r.x + r.y * r.y;
        c = Real(0.5) * Loss.cost(s, f0);
    }
    g_sh[lid] = c;
    GroupMemoryBarrierWithGroupSync();
    [ForceUnroll]
    for (uint stride = kCostWg / 2; stride > 0; stride >>= 1) {
        if (lid < stride)
            g_sh[lid] = g_sh[lid] + g_sh[lid + stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if (lid == 0)
        atomicAccum(u_cost_a, 0, g_sh[0]);
}

// =====================================================================
// residual/jacobian evaluation: Jc, Jp, weighted residual, App, Bp
// =====================================================================

// The S/g accumulation is *not* done here on any path -- the Schur kernels own
// it, since a workgroup that already holds a camera's whole observation list
// can sum the J^T J block in registers instead of issuing ~dof^2 heavily
// contended atomics per observation (for the df config the CAS-loop contention
// dominated this kernel). It also makes the pass idempotent in the parameters:
// a rejected step restores them and every downstream kernel can simply re-run,
// which is why no path snapshots S.
// u0 = obs count for this model, u1 = offset into u_model_obs, f0 = loss param
void jac_impl<M : ICameraModel, let RIG : int>(uint tid) {
    if (tid >= u0) return;
    uint o = modelObs(u1 + tid);
    uint img = u_obs_image[o];
    uint pt = u_obs_point[o];
    uint4 ii = u_image_info[img];
    uint4 gi = u_group_info[ii.z];

    Real pose[6];
    for (int i = 0; i < 6; i++) pose[i] = u_poses[6 * ii.x + i];
    Real intr[M.kNumIntr];
    for (int i = 0; i < M.kNumIntr; i++) intr[i] = u_intr[gi.x + i];
    RVec3 X = rvec3(u_points[3 * pt + 0], u_points[3 * pt + 1], u_points[3 * pt + 2]);
    RVec2 obs = obsAt(o);

    // Evaluated over [frame 6 | member 6 if RIG | intrinsics kNumIntr]; stored
    // packed as [6 | mfree | gi.z], since a held parameter owns no column
    // (D50). The loops stay unrolled over the static DOF and predicate.
    const int NE = RIG != 0 ? 6 : 0;
    const int DOF = 6 + NE + M.kNumIntr;
    uint mfree = 0, mmask = 0;
    Real ext[6];
    for (int i = 0; i < 6; i++) ext[i] = Real(0.0);
    if (RIG != 0) {
        uint4 mi = u_member_info[ii.y];
        for (int i = 0; i < 6; i++) ext[i] = u_exts[mi.x + i];
        mfree = mi.z;
        mmask = mfree != 0 ? mi.w : 0;
    }

    Real Jc[2][DOF];
    Real Jp[2][3];
    RVec2 r;
    if (RIG != 0) {
        r = reprojectRig<M>(pose, ext, intr, X, obs);
    } else {
        r = reproject<M>(pose, intr, X, obs);
    }
    Real s = r.x * r.x + r.y * r.y;
    Real sw = sqrt(Loss.weight(s, f0));

    // Jacobian rows via two backward passes
    {
        var dp_pose = diffPair(pose);
        var dp_ext = diffPair(ext);
        var dp_intr = diffPair(intr);
        var dp_X = diffPair(X);
        [ForceUnroll]
        for (int row = 0; row < 2; row++) {
            RVec2 seed = rvec2(row == 0 ? Real(1.0) : Real(0.0),
                               row == 0 ? Real(0.0) : Real(1.0));
            if (RIG != 0) {
                bwd_diff(reprojectRig<M>)(dp_pose, dp_ext, dp_intr, dp_X, obs, seed);
            } else {
                bwd_diff(reproject<M>)(dp_pose, dp_intr, dp_X, obs, seed);
            }
            for (int i = 0; i < 6; i++)
                Jc[row][i] = u2 != 0 && i < 3 ? Real(0.0) : jRound(dp_pose.d[i] * sw);
            if (RIG != 0)
                for (int i = 0; i < 6; i++) Jc[row][6 + i] = jRound(dp_ext.d[i] * sw);
            for (int i = 0; i < M.kNumIntr; i++) Jc[row][6 + NE + i] = jRound(dp_intr.d[i] * sw);
            Jp[row][0] = jRound(dp_X.d.x * sw);
            Jp[row][1] = jRound(dp_X.d.y * sw);
            Jp[row][2] = jRound(dp_X.d.z * sw);
        }
    }
    r.x = jRound(r.x * sw);
    r.y = jRound(r.y * sw);

    uint jb = u_jc_off[o];
    [ForceUnroll]
    for (int a = 0; a < DOF; a++) {
        // Where column `a` of the evaluated block lands in the packed one.
        uint dst;
        bool write;
        if (a < 6) {
            dst = uint(a);
            write = true;
        } else if (a < 6 + NE) {
            uint i = uint(a - 6);
            dst = 6 + countbits(mmask & ((1u << i) - 1u));
            write = ((mmask >> i) & 1u) != 0;
        } else {
            uint i = uint(a - 6 - NE);
            dst = 6 + mfree + i;
            write = i < gi.z;
        }
        if (write) {
            jcPut(jb + 2 * dst, Jc[0][a]);
            jcPut(jb + 2 * dst + 1, Jc[1][a]);
        }
    }
    for (int j = 0; j < 3; j++) {
        jpPut(6 * o + 2 * j, Jp[0][j]);
        jpPut(6 * o + 2 * j + 1, Jp[1][j]);
    }
    resPut(2 * o, r.x);
    resPut(2 * o + 1, r.y);

    // App += Jp^T Jp (full 3x3), Bp += Jp^T r
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            Real v = Jp[0][i] * Jp[0][j] + Jp[1][i] * Jp[1][j];
            if (isfinite(v))
                atomicAccum(u_App_a, 9 * pt + 3 * i + j, v);
        }
        Real bv = Jp[0][i] * r.x + Jp[1][i] * r.y;
        if (isfinite(bv))
            atomicAccum(u_Bp_a, 3 * pt + i, bv);
    }
}

// =====================================================================
// Schur complement (model-agnostic; uses per-obs tables only)
// =====================================================================

// Global columns of image `img`: [frame | member extrinsic | intrinsics],
// the packed Jacobian's order (jac_impl).
void camCols<let MD : int>(uint img, out uint dof, out uint cols[MD]) {
    uint4 ii = u_image_info[img];
    uint4 gi = u_group_info[ii.z];
    for (int i = 0; i < 6; i++) cols[i] = 6 * ii.x + i;
    uint k = 6;
    if (ii.y != kNoMember) {
        uint4 mi = u_member_info[ii.y];
        for (uint i = 0; i < mi.z; i++) cols[k + i] = mi.y + i;
        k += mi.z;
    }
    for (uint i = 0; i < gi.z; i++) cols[k + i] = gi.y + i;
    dof = k + gi.z;
}

void obsCamCols<let MD : int>(uint o, out uint dof, out uint base, out uint cols[MD]) {
    camCols<MD>(u_obs_image[o], dof, cols);
    base = u_jc_off[o];
}

// The Schur assembly where images share columns (README.md, "Schur assembly"):
//   S += Jc^T Jc,  g += Jc^T r,  S -= A_up (App+l)^-1 A_up^T,  g -= A_up W Bp
// schur_obs adds the pose rows, schur_tail the shared member / intrinsics rows.

// Pose rows of one observation against the poses at or before it in its track,
// one thread per observation: a thread per point would be quadratic in the
// track and can outlast the GPU watchdog. u0 = num_obs, f0 = lambda
[shader("compute")] [numthreads(128, 1, 1)]
void schur_obs(uint3 t : SV_DispatchThreadID) {
    uint oi = t.x + u4;
    if (oi >= u0) return;
    uint p = u_obs_point[oi];
    uint fi = u_image_info[u_obs_image[oi]].x;
    uint jb_i = u_jc_off[oi];
    Real Jci[12];
    for (uint a = 0; a < 12; a++) Jci[a] = jcAt(jb_i + a);

    // Y = (Jp_i W)^T, 2x3 stored column-major like u_Jp
    Real Y[6];
    for (uint j = 0; j < 3; j++)
        for (uint row = 0; row < 2; row++)
            Y[2 * j + row] = jpAt(6 * oi + row) * u_W[9 * p + j]
                           + jpAt(6 * oi + 2 + row) * u_W[9 * p + 3 + j]
                           + jpAt(6 * oi + 4 + row) * u_W[9 * p + 6 + j];

    Real r0 = resAt(2 * oi) - (Y[0] * u_Bp[3 * p] + Y[2] * u_Bp[3 * p + 1] + Y[4] * u_Bp[3 * p + 2]);
    Real r1 = resAt(2 * oi + 1) - (Y[1] * u_Bp[3 * p] + Y[3] * u_Bp[3 * p + 1] + Y[5] * u_Bp[3 * p + 2]);
    for (uint a = 0; a < 6; a++) {
        for (uint b = 0; b <= a; b++) {
            Real v = Jci[2 * a] * Jci[2 * b] + Jci[2 * a + 1] * Jci[2 * b + 1];
            if (a == b) v = v * (Real(1.0) + Real(f0));
            if (isfinite(v)) atomicAccum(u_S_a, pidx(6 * fi + a, 6 * fi + b), v);
        }
        Real gv = Jci[2 * a] * r0 + Jci[2 * a + 1] * r1;
        if (isfinite(gv)) atomicAccum(u_g_a, 6 * fi + a, gv);
    }

    uint t1 = u_obs_ranges[p + 1];
    for (uint oj = u_obs_ranges[p]; oj < t1; oj++) {
        uint fj = u_image_info[u_obs_image[oj]].x;
        if (fj > fi) break;  // a track's frames ascend
        // Q = Y Jp_j^T, 2x2
        Real q00 = Real(0.0), q01 = Real(0.0), q10 = Real(0.0), q11 = Real(0.0);
        for (uint j = 0; j < 3; j++) {
            Real b0 = jpAt(6 * oj + 2 * j), b1 = jpAt(6 * oj + 2 * j + 1);
            q00 = q00 + Y[2 * j] * b0;
            q01 = q01 + Y[2 * j] * b1;
            q10 = q10 + Y[2 * j + 1] * b0;
            q11 = q11 + Y[2 * j + 1] * b1;
        }
        uint jb_j = u_jc_off[oj];
        for (uint a = 0; a < 6; a++) {
            Real z0 = Jci[2 * a] * q00 + Jci[2 * a + 1] * q10;
            Real z1 = Jci[2 * a] * q01 + Jci[2 * a + 1] * q11;
            uint at = pidx(6 * fi + a, 6 * fj);
            for (uint c = 0; c < 6; c++) {
                Real v = z0 * jcAt(jb_j + 2 * c) + z1 * jcAt(jb_j + 2 * c + 1);
                if (fj == fi && c > a) break;
                if (isfinite(v)) atomicAccum(u_S_a, at + c, -v);
            }
        }
    }
}

// The columns of image `img` past its frame's: [member extrinsic | intrinsics].
void tailCols<let MT : int>(uint img, out uint n, out uint cols[MT]) {
    uint4 ii = u_image_info[img];
    uint4 gi = u_group_info[ii.z];
    n = 0;
    if (ii.y != kNoMember) {
        uint4 mi = u_member_info[ii.y];
        for (uint i = 0; i < mi.z; i++) cols[i] = mi.y + i;
        n = mi.z;
    }
    for (uint i = 0; i < gi.z; i++) cols[n + i] = gi.y + i;
    n += gi.z;
}

// T = sum Jt^T Jp over the observations of [range.x, range.y) with img's tail.
void tailSum<let MT : int>(uint2 range, uint4 ii, uint n, out Real T[3 * MT]) {
    for (uint i = 0; i < 3 * n; i++) T[i] = Real(0.0);
    for (uint o = range.x; o < range.y; o++) {
        uint4 io = u_image_info[u_obs_image[o]];
        if (io.y != ii.y || io.z != ii.z) continue;
        uint jb = u_jc_off[o] + 12;
        Real Jp[6];
        for (uint k = 0; k < 6; k++) Jp[k] = jpAt(6 * o + k);
        for (uint a = 0; a < n; a++) {
            Real j0 = jcAt(jb + 2 * a), j1 = jcAt(jb + 2 * a + 1);
            for (uint k = 0; k < 3; k++) T[3 * a + k] = T[3 * a + k] + j0 * Jp[2 * k] + j1 * Jp[2 * k + 1];
        }
    }
}

// Shared rows, one thread per tail of a track (sfm/ba/Problem.h trackTails):
// its observations enter only through T, one add an element for all of them
// where each pair of them would cost one. u0 = num track tails, f0 = lambda
void schurTailImpl<let MT : int>(uint e) {
    if (e >= u0) return;
    uint2 range = u_track_tails[e];
    uint p = u_obs_point[range.x];
    uint4 ii = u_image_info[u_obs_image[range.x]];
    uint n;
    uint cols[MT];
    tailCols<MT>(u_obs_image[range.x], n, cols);

    Real T[3 * MT], V[3 * MT];  // V = T W
    tailSum<MT>(range, ii, n, T);
    for (uint a = 0; a < n; a++)
        for (uint k = 0; k < 3; k++)
            V[3 * a + k] = T[3 * a] * u_W[9 * p + k] + T[3 * a + 1] * u_W[9 * p + 3 + k]
                         + T[3 * a + 2] * u_W[9 * p + 6 + k];

    // Own block and gradient.
    for (uint a = 0; a < n; a++) {
        Real acc[MT];  // row a of sum Jt^T Jt - T W T^T
        for (uint b = 0; b <= a; b++)
            acc[b] = -(V[3 * a] * T[3 * b] + V[3 * a + 1] * T[3 * b + 1] + V[3 * a + 2] * T[3 * b + 2]);
        Real gv = -(V[3 * a] * u_Bp[3 * p] + V[3 * a + 1] * u_Bp[3 * p + 1] + V[3 * a + 2] * u_Bp[3 * p + 2]);
        for (uint o = range.x; o < range.y; o++) {
            uint4 io = u_image_info[u_obs_image[o]];
            if (io.y != ii.y || io.z != ii.z) continue;
            uint jb = u_jc_off[o] + 12;
            Real j0 = jcAt(jb + 2 * a), j1 = jcAt(jb + 2 * a + 1);
            gv = gv + j0 * resAt(2 * o) + j1 * resAt(2 * o + 1);
            for (uint b = 0; b <= a; b++) {
                Real v = j0 * jcAt(jb + 2 * b) + j1 * jcAt(jb + 2 * b + 1);
                acc[b] = acc[b] + (a == b ? v * (Real(1.0) + Real(f0)) : v);
            }
        }
        if (isfinite(gv)) atomicAccum(u_g_a, cols[a], gv);
        for (uint b = 0; b <= a; b++)
            if (isfinite(acc[b])) atomicAccum(u_S_a, pidx(cols[a], cols[b]), acc[b]);
    }

    // Against every pose of the track: element = d Jh, d = [own] Jt - V Jp^T.
    uint t1 = u_obs_ranges[p + 1];
    for (uint o = u_obs_ranges[p]; o < t1; o++) {
        uint4 io = u_image_info[u_obs_image[o]];
        bool own = io.y == ii.y && io.z == ii.z;
        uint jb = u_jc_off[o];
        Real Jp[6];
        for (uint k = 0; k < 6; k++) Jp[k] = jpAt(6 * o + k);
        for (uint a = 0; a < n; a++) {
            Real d0 = -(V[3 * a] * Jp[0] + V[3 * a + 1] * Jp[2] + V[3 * a + 2] * Jp[4]);
            Real d1 = -(V[3 * a] * Jp[1] + V[3 * a + 1] * Jp[3] + V[3 * a + 2] * Jp[5]);
            if (own) {
                d0 = d0 + jcAt(jb + 12 + 2 * a);
                d1 = d1 + jcAt(jb + 12 + 2 * a + 1);
            }
            uint at = pidx(cols[a], 6 * io.x);
            for (uint c = 0; c < 6; c++) {
                Real v = d0 * jcAt(jb + 2 * c) + d1 * jcAt(jb + 2 * c + 1);
                if (isfinite(v)) atomicAccum(u_S_a, at + c, v);
            }
        }
    }

    // Against the track's tails before this one: each pair is one thread's.
    for (uint q = e; q > 0 && u_obs_point[u_track_tails[q - 1].x] == p; q--) {
        uint2 other = u_track_tails[q - 1];
        uint m;
        uint ocols[MT];
        tailCols<MT>(u_obs_image[other.x], m, ocols);
        tailSum<MT>(other, u_image_info[u_obs_image[other.x]], m, T);
        for (uint a = 0; a < n; a++)
            for (uint b = 0; b < m; b++) {
                Real v = V[3 * a] * T[3 * b] + V[3 * a + 1] * T[3 * b + 1] + V[3 * a + 2] * T[3 * b + 2];
                uint R = cols[a], C = ocols[b];
                if (R == C) v = v * Real(2.0);  // both orders of the pair land here
                if (isfinite(v)) atomicAccum(u_S_a, pidx(max(R, C), min(R, C)), -v);
            }
    }
}

// Precompute per-point W = (App + l)^-1 (used by acp_prep and point_update).
// u0 = num_points, f0 = lambda_point
[shader("compute")] [numthreads(256, 1, 1)]
void point_prep(uint3 t : SV_DispatchThreadID) {
    uint p = t.x;
    if (p >= u0) return;
    Real A[9];
    for (int i = 0; i < 9; i++) A[i] = u_App[9 * p + i];
    A[0] = A[0] * (Real(1.0) + Real(f0));
    A[4] = A[4] * (Real(1.0) + Real(f0));
    A[8] = A[8] * (Real(1.0) + Real(f0));
    Real Ai[9];
    inverse3(A, Ai);
    for (int i = 0; i < 9; i++) u_W[9 * p + i] = Ai[i];
}

// Precompute Y = (Jp W)^T per observation (W depends only on the obs's point),
// so the pair-Schur kernel's per-entry 2x2 middle matrix is one small product.
// u0 = num_obs
[shader("compute")] [numthreads(256, 1, 1)]
void y_prep(uint3 t : SV_DispatchThreadID) {
    uint o = t.x + u4;
    if (o >= u0) return;
    uint p = u_obs_point[o];
    Real W[9];
    for (int i = 0; i < 9; i++) W[i] = u_W[9 * p + i];
    Real Jp[6];
    for (int i = 0; i < 6; i++) Jp[i] = jpAt(6 * o + i);
    for (int j = 0; j < 3; j++)
        for (int row = 0; row < 2; row++)
            u_Y[6 * o + 2 * j + row] =
                Jp[row] * W[j] + Jp[2 + row] * W[3 + j] + Jp[4 + row] * W[6 + j];
}

// Pair-aggregated Schur complement: one workgroup (warp) per chunk of one
// unordered image pair {a,b}. Each element of S belongs to exactly one image
// pair (per-image intrinsics groups; checked host-side), so the accumulated
// dof_i x dof_j block is written back without atomics unless the pair was
// split across chunks (flag bit 31). Diagonal pairs (a==b; their entries are
// exactly the observations of that camera) additionally accumulate the
// deferred J^T J block and gradient J^T r - Acp W Bp from u_Jc/u_res, and
// apply the multiplicative damping (1+lambda) to the global diagonal, so
// neither the Jacobian kernel nor damp_S touches S/g on this path.
// u0 = num chunks, f0 = lambda
static const uint kPairWg = 32;
// Wide-tier element count, used by the (untiered) CG pair kernel in cg.slang.
static const uint kPairEl = (kPrecDof * kPrecDof + kPairWg - 1) / kPairWg;

// Groupshared staging for the per-entry 2x2 middle matrix Q = Y_i Jp_j^T (plus
// the 2-vector Y_i Bp the diagonal pairs' gradient wants) and the
// half-contracted Z = Q^T Jc_i, so each element of the block costs one 2-term
// dot product (see the A_cp note at the top of the file).
//
// Staged kPrB entries at a time: the cooperative steps need a barrier each, and
// at one entry per barrier the synchronization cost buried the arithmetic
// (measured 2.3x slower than the materialized-A_cp kernel it replaced, which
// had none). Batching amortizes them away while the per-element work stays at
// two multiplies instead of three.
static const uint kPrB = 8;         // entries staged per barrier round
static const uint kPrQ = 0;         // 6 per entry: Q (4) then Y_i Bp (2)
static const uint kPrZ = 6 * kPrB;  // 2*MD per entry, then Jc_j the same again
groupshared Real g_pair[6 * kPrB + 4 * kPrB * kPrecDof];

void schurPairImpl<let MD : int>(uint wgx, uint gi) {
    const uint kEl = (MD * MD + kPairWg - 1) / kPairWg;
    if (wgx >= u0) return;
    uint2 ck = u_pair_chunks[wgx];
    uint off = ck.x;
    uint count = ck.y & 0x7FFFFFFFu;
    bool useAtomic = (ck.y & 0x80000000u) != 0;

    uint2 e0 = u_pair_entries[off];
    uint dof_i, base0_i, dof_j, base0_j;
    uint cols_i[MD], cols_j[MD];
    obsCamCols<MD>(e0.x, dof_i, base0_i, cols_i);
    obsCamCols<MD>(e0.y, dof_j, base0_j, cols_j);
    bool diag = e0.x == e0.y;

    // static element ownership: element el = r*dof_j + c owned by lane el%32
    uint nel = dof_i * dof_j;
    Real acc[kEl];
    Real acc2[kEl];  // deferred J^T J (diagonal pairs only)
    uint elr[kEl], elc[kEl];
    [ForceUnroll]
    for (uint k = 0; k < kEl; k++) {
        acc[k] = Real(0.0);
        acc2[k] = Real(0.0);
        uint el = gi + kPairWg * k;
        elr[k] = el / dof_j;
        elc[k] = el - elr[k] * dof_j;
    }
    Real gacc = Real(0.0);

    const uint kZs = 2 * MD;              // per-entry stride of the staged blocks
    const uint kPrJ = kPrZ + kPrB * kZs;  // staged Jc_j
    for (uint t0 = 0; t0 < count; t0 += kPrB) {
        uint nb = min(kPrB, count - t0);
        GroupMemoryBarrierWithGroupSync();  // previous batch done being read
        for (uint i = gi; i < nb * 6; i += kPairWg) {
            uint b = i / 6, m = i - 6 * b;
            uint2 e = u_pair_entries[off + t0 + b];
            Real v;
            if (m < 4) {  // Q[qr][qs] = sum_j Y_i[j][qr] Jp_j[j][qs]
                uint qr = m >> 1, qs = m & 1;
                v = u_Y[6 * e.x + qr] * jpAt(6 * e.y + qs)
                  + u_Y[6 * e.x + 2 + qr] * jpAt(6 * e.y + 2 + qs)
                  + u_Y[6 * e.x + 4 + qr] * jpAt(6 * e.y + 4 + qs);
            } else if (diag) {  // (Y_i Bp)[row], only the gradient wants it
                uint row = m - 4;
                uint p = u_obs_point[e.x];
                v = u_Y[6 * e.x + row] * u_Bp[3 * p] + u_Y[6 * e.x + 2 + row] * u_Bp[3 * p + 1]
                  + u_Y[6 * e.x + 4 + row] * u_Bp[3 * p + 2];
            } else {
                continue;
            }
            g_pair[kPrQ + 6 * b + m] = v;
        }
        for (uint i = gi; i < nb * 2 * dof_j; i += kPairWg) {
            uint b = i / (2 * dof_j), m = i - b * 2 * dof_j;
            g_pair[kPrJ + kZs * b + m] = jcAt(u_jc_off[u_pair_entries[off + t0 + b].y] + m);
        }
        GroupMemoryBarrierWithGroupSync();
        for (uint i = gi; i < nb * 2 * dof_i; i += kPairWg) {
            uint b = i / (2 * dof_i), m = i - b * 2 * dof_i;
            uint a = m >> 1, s = m & 1;
            uint bi = u_jc_off[u_pair_entries[off + t0 + b].x];
            g_pair[kPrZ + kZs * b + m] = jcAt(bi + 2 * a) * g_pair[kPrQ + 6 * b + s]
                                       + jcAt(bi + 2 * a + 1) * g_pair[kPrQ + 6 * b + 2 + s];
        }
        GroupMemoryBarrierWithGroupSync();
        for (uint b = 0; b < nb; b++) {
            uint zb = kPrZ + kZs * b, jb = kPrJ + kZs * b;
            // Jc_i stays in global for the deferred J^T J block: a diagonal
            // pair has Jc_i == Jc_j staged right there, but taking it from
            // shared as well costs 45% -- two shared operands per product is
            // one too many, and these reads all hit L1 anyway.
            uint bi = u_jc_off[u_pair_entries[off + t0 + b].x];
            [ForceUnroll]
            for (uint k = 0; k < kEl; k++) {
                uint el = gi + kPairWg * k;
                if (el >= nel) continue;
                uint r = elr[k], c = elc[k];
                if (diag && r < c) continue;  // symmetric block: lower triangle only
                acc[k] = acc[k] + g_pair[zb + 2 * r] * g_pair[jb + 2 * c]
                                + g_pair[zb + 2 * r + 1] * g_pair[jb + 2 * c + 1];
                if (diag)
                    acc2[k] = acc2[k] + jcAt(bi + 2 * r) * jcAt(bi + 2 * c)
                                      + jcAt(bi + 2 * r + 1) * jcAt(bi + 2 * c + 1);
            }
            if (diag && gi < dof_i) {
                uint ox = u_pair_entries[off + t0 + b].x;
                gacc = gacc + jcAt(bi + 2 * gi) * (g_pair[kPrQ + 6 * b + 4] - resAt(2 * ox))
                            + jcAt(bi + 2 * gi + 1) * (g_pair[kPrQ + 6 * b + 5] - resAt(2 * ox + 1));
            }
        }
    }

    [ForceUnroll]
    for (uint k = 0; k < kEl; k++) {
        uint el = gi + kPairWg * k;
        if (el >= nel) continue;
        uint r = elr[k], c = elc[k];
        if (diag && r < c) continue;
        Real v = -acc[k];
        if (diag) {
            Real jj = acc2[k];
            if (r == c)
                jj = jj * (Real(1.0) + Real(f0));  // damp_S folded in
            v = v + jj;
        }
        if (!isfinite(v)) continue;
        uint R = cols_i[r], C = cols_j[c];
        uint idx = R >= C ? pidx(R, C) : pidx(C, R);
        if (useAtomic)
            atomicAccum(u_S_a, idx, v);
        else
            u_S[idx] = u_S[idx] + v;
    }
    if (diag && gi < dof_i && isfinite(gacc)) {
        uint col = cols_i[gi];
        if (useAtomic)
            atomicAccum(u_g_a, col, -gacc);
        else
            u_g[col] = u_g[col] - gacc;
    }
}

// =====================================================================
// parameter updates (after cholesky solve leaves dU in u_g)
// =====================================================================

// Bp -= Acp^T dU = Jp^T (Jc dU), one thread per observation; u0 = num_obs
void dpAccumImpl<let MD : int>(uint o) {
    if (o >= u0) return;
    uint dof, base;
    uint cols[MD];
    obsCamCols<MD>(o, dof, base, cols);
    uint pt = u_obs_point[o];
    Real d0 = Real(0.0), d1 = Real(0.0);
    for (uint a = 0; a < dof; a++) {
        Real x = u_g[cols[a]];
        d0 = d0 + jcAt(base + 2 * a) * x;
        d1 = d1 + jcAt(base + 2 * a + 1) * x;
    }
    for (int j = 0; j < 3; j++) {
        Real v = jpAt(6 * o + 2 * j) * d0 + jpAt(6 * o + 2 * j + 1) * d1;
        if (isfinite(v))
            atomicAccum(u_Bp_a, 3 * pt + j, -v);
    }
}

// u_gcam += Jc^T r, one thread per observation; u0 = num_obs
void gradCamImpl<let MD : int>(uint o) {
    if (o >= u0) return;
    uint dof, base;
    uint cols[MD];
    obsCamCols<MD>(o, dof, base, cols);
    Real r0 = resAt(2 * o), r1 = resAt(2 * o + 1);
    for (uint a = 0; a < dof; a++) {
        Real v = jcAt(base + 2 * a) * r0 + jcAt(base + 2 * a + 1) * r1;
        if (isfinite(v))
            atomicAccum(u_gcam_a, cols[a], v);
    }
}

// max |Bp| over every point, before the back-substitution rewrites Bp: a
// non-negative float orders as its bits. u0 = num_points
[shader("compute")] [numthreads(256, 1, 1)]
void grad_point_max(uint3 t : SV_DispatchThreadID) {
    uint p = t.x;
    if (p >= u0) return;
    float m = 0.0f;
    for (int i = 0; i < 3; i++) {
        float a = abs(rToFloat(u_Bp[3 * p + i]));
        m = max(m, isfinite(a) ? a : asfloat(0x7f800000u));
    }
    InterlockedMax(u_gpt_max[0], asuint(m));
}

// dP = (App+l)^-1 Bp; points -= dP.  W was precomputed by point_prep with the
// same lambda; Bp has since been updated in place by dp_accum.  u0 = num_points
[shader("compute")] [numthreads(256, 1, 1)]
void point_update(uint3 t : SV_DispatchThreadID) {
    uint p = t.x;
    if (p >= u0) return;
    for (int i = 0; i < 3; i++) {
        Real d = u_W[9 * p + 3 * i] * u_Bp[3 * p] + u_W[9 * p + 3 * i + 1] * u_Bp[3 * p + 1]
               + u_W[9 * p + 3 * i + 2] * u_Bp[3 * p + 2];
        if (isfinite(d))
            u_points[3 * p + i] = u_points[3 * p + i] - d;
    }
}

// frame poses -= dU.  u0 = pose_dim
[shader("compute")] [numthreads(256, 1, 1)]
void cam_update(uint3 t : SV_DispatchThreadID) {
    uint i = t.x;
    if (i >= u0) return;
    Real d = u_g[i];
    if (!isfinite(d)) return;
    u_poses[i] = u_poses[i] - d;
}

// member extrinsics -= dU, one thread per member; a held member has no
// columns and is skipped.  u0 = num members
[shader("compute")] [numthreads(64, 1, 1)]
void ext_update(uint3 t : SV_DispatchThreadID) {
    uint m = t.x;
    if (m >= u0) return;
    uint4 mi = u_member_info[m];
    if (mi.z == 0) return;
    uint j = 0;
    for (uint i = 0; i < 6; i++) {
        if (((mi.w >> i) & 1u) == 0) continue;
        Real d = u_g[mi.y + j];
        j++;
        if (isfinite(d)) u_exts[mi.x + i] = u_exts[mi.x + i] - d;
    }
}

// Apply the intrinsics half of the step: one thread per camera group, walking
// its free parameters. Column j of a group maps to its slot j -- but only
// within the group, since a group's stored parameters are contiguous while its
// *columns* are packed against the other groups' (a group whose principal point
// is held owns fewer columns than it stores). Going through the group table is
// what keeps those two layouts independent (D50).  u0 = num groups
[shader("compute")] [numthreads(64, 1, 1)]
void intr_update(uint3 t : SV_DispatchThreadID) {
    uint g = t.x;
    if (g >= u0) return;
    uint4 gi = u_group_info[g];
    for (uint j = 0; j < gi.z; j++) {
        Real d = u_g[gi.y + j];
        if (isfinite(d)) u_intr[gi.x + j] = u_intr[gi.x + j] - d;
    }
}

// =====================================================================
// Schur entry points, two dof tiers (compact / wide); the host dispatches
// the tier that fits the problem's max camera dof (sfm/ba/Solver.h).
// =====================================================================

[shader("compute")] [numthreads(64, 1, 1)]
void schur_tail_c(uint3 t : SV_DispatchThreadID) { schurTailImpl<kDofCompact - 6>(t.x + u4); }
[shader("compute")] [numthreads(64, 1, 1)]
void schur_tail_m(uint3 t : SV_DispatchThreadID) { schurTailImpl<kDofMid - 6>(t.x + u4); }
[shader("compute")] [numthreads(64, 1, 1)]
void schur_tail_w(uint3 t : SV_DispatchThreadID) { schurTailImpl<kDofWide - 6>(t.x + u4); }
[shader("compute")] [numthreads(64, 1, 1)]
void schur_tail_x(uint3 t : SV_DispatchThreadID) { schurTailImpl<kDofRig - 6>(t.x + u4); }

[shader("compute")] [numthreads(kPairWg, 1, 1)]
void schur_pair_c(uint3 wg : SV_GroupID, uint gi : SV_GroupIndex) { schurPairImpl<kDofCompact>(wg.x + u4, gi); }
[shader("compute")] [numthreads(kPairWg, 1, 1)]
void schur_pair_m(uint3 wg : SV_GroupID, uint gi : SV_GroupIndex) { schurPairImpl<kDofMid>(wg.x + u4, gi); }
[shader("compute")] [numthreads(kPairWg, 1, 1)]
void schur_pair_w(uint3 wg : SV_GroupID, uint gi : SV_GroupIndex) { schurPairImpl<kDofWide>(wg.x + u4, gi); }

[shader("compute")] [numthreads(256, 1, 1)]
void dp_accum_c(uint3 t : SV_DispatchThreadID) { dpAccumImpl<kDofCompact>(t.x + u4); }
[shader("compute")] [numthreads(256, 1, 1)]
void dp_accum_m(uint3 t : SV_DispatchThreadID) { dpAccumImpl<kDofMid>(t.x + u4); }
[shader("compute")] [numthreads(256, 1, 1)]
void dp_accum_w(uint3 t : SV_DispatchThreadID) { dpAccumImpl<kDofWide>(t.x + u4); }
[shader("compute")] [numthreads(256, 1, 1)]
void dp_accum_x(uint3 t : SV_DispatchThreadID) { dpAccumImpl<kDofRig>(t.x + u4); }

[shader("compute")] [numthreads(256, 1, 1)]
void grad_cam_c(uint3 t : SV_DispatchThreadID) { gradCamImpl<kDofCompact>(t.x + u4); }
[shader("compute")] [numthreads(256, 1, 1)]
void grad_cam_m(uint3 t : SV_DispatchThreadID) { gradCamImpl<kDofMid>(t.x + u4); }
[shader("compute")] [numthreads(256, 1, 1)]
void grad_cam_w(uint3 t : SV_DispatchThreadID) { gradCamImpl<kDofWide>(t.x + u4); }
[shader("compute")] [numthreads(256, 1, 1)]
void grad_cam_x(uint3 t : SV_DispatchThreadID) { gradCamImpl<kDofRig>(t.x + u4); }

// =====================================================================
// per-model entry points -- four lines per camera model: cost and Jacobian,
// plain and through a rig (sfm/ba/Problem.h buckets observations by both)
// =====================================================================

[shader("compute")] [numthreads(256, 1, 1)]
void cost_snavely(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<SnavelyModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_snavely(uint3 t : SV_DispatchThreadID) { jac_impl<SnavelyModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_snavely_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<SnavelyModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_snavely_rig(uint3 t : SV_DispatchThreadID) { jac_impl<SnavelyModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_snavely_f(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<SnavelyFModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_snavely_f(uint3 t : SV_DispatchThreadID) { jac_impl<SnavelyFModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_snavely_f_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<SnavelyFModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_snavely_f_rig(uint3 t : SV_DispatchThreadID) { jac_impl<SnavelyFModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_pinhole_radial(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<PinholeRadialModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_pinhole_radial(uint3 t : SV_DispatchThreadID) { jac_impl<PinholeRadialModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_pinhole_radial_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<PinholeRadialModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_pinhole_radial_rig(uint3 t : SV_DispatchThreadID) { jac_impl<PinholeRadialModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_opencv(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<OpenCVModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_opencv(uint3 t : SV_DispatchThreadID) { jac_impl<OpenCVModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_opencv_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<OpenCVModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_opencv_rig(uint3 t : SV_DispatchThreadID) { jac_impl<OpenCVModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_simple_pinhole(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<SimplePinholeModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_simple_pinhole(uint3 t : SV_DispatchThreadID) { jac_impl<SimplePinholeModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_simple_pinhole_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<SimplePinholeModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_simple_pinhole_rig(uint3 t : SV_DispatchThreadID) { jac_impl<SimplePinholeModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_pinhole(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<PinholeModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_pinhole(uint3 t : SV_DispatchThreadID) { jac_impl<PinholeModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_pinhole_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<PinholeModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_pinhole_rig(uint3 t : SV_DispatchThreadID) { jac_impl<PinholeModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_opencv_fisheye(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<FisheyeModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_opencv_fisheye(uint3 t : SV_DispatchThreadID) { jac_impl<FisheyeModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_opencv_fisheye_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<FisheyeModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_opencv_fisheye_rig(uint3 t : SV_DispatchThreadID) { jac_impl<FisheyeModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_full_opencv(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<FullOpenCVModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_full_opencv(uint3 t : SV_DispatchThreadID) { jac_impl<FullOpenCVModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_full_opencv_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<FullOpenCVModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_full_opencv_rig(uint3 t : SV_DispatchThreadID) { jac_impl<FullOpenCVModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_equirect(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<EquirectModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_equirect(uint3 t : SV_DispatchThreadID) { jac_impl<EquirectModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_equirect_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<EquirectModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_equirect_rig(uint3 t : SV_DispatchThreadID) { jac_impl<EquirectModel, 1>(t.x); }

[shader("compute")] [numthreads(256, 1, 1)]
void cost_thin_prism_fisheye(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<ThinPrismFisheyeModel, 0>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_thin_prism_fisheye(uint3 t : SV_DispatchThreadID) { jac_impl<ThinPrismFisheyeModel, 0>(t.x); }
[shader("compute")] [numthreads(256, 1, 1)]
void cost_thin_prism_fisheye_rig(uint3 t : SV_DispatchThreadID, uint gi : SV_GroupIndex) { cost_impl<ThinPrismFisheyeModel, 1>(t.x, gi); }
[shader("compute")] [numthreads(128, 1, 1)]
void jac_thin_prism_fisheye_rig(uint3 t : SV_DispatchThreadID) { jac_impl<ThinPrismFisheyeModel, 1>(t.x); }

#include "cholesky.slang"
#include "cg.slang"
#include "prior.slang"
