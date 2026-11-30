// DETR decoder support kernels.

#include "_common.slang"

[SpecializationConstant] const int kUnused = 0;

static const int WG = 256;

// ---------------------------------------------------------------------------
// gen_sineembed_for_position
// ---------------------------------------------------------------------------

struct SineEmbedParams {
    float* out;     // [nq, 512]
    uint*  boxes;   // [nq, 4] f32, (cx, cy, w, h)
    uint*  dim_t;   // [64] f32, the 2*pi / 10000^(2i/128) multipliers
    uint   nq;
    uint   groups_per_row;
};

// The reference emits the four coordinates in the order (cy, cx, w, h) -- NOT
// the storage order -- and interleaves sin/cos within each 128-wide block.
// Both details are load-bearing: the ref_point_head MLP that consumes this is
// trained against exactly that permutation.
[shader("compute")]
[numthreads(WG, 1, 1)]
void sine_embed_boxes(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                      uniform SineEmbedParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= p.nq * 512u) return;
    uint q = i / 512u;
    uint c = i % 512u;
    uint slot = c / 128u;          // which coordinate
    uint rest = c % 128u;
    uint freq = rest / 2u;
    bool is_cos = (rest & 1u) != 0u;

    // (cy, cx, w, h) from the stored (cx, cy, w, h).
    uint coord_index = (slot == 0u) ? 1u : ((slot == 1u) ? 0u : slot);
    float v = asfloat(p.boxes[q * 4u + coord_index]);
    float angle = v * asfloat(p.dim_t[freq]);
    p.out[i] = is_cos ? cos(angle) : sin(angle);
}

// ---------------------------------------------------------------------------
// Box-relative positional bias
// ---------------------------------------------------------------------------

struct RpbAxisWeights {
    uint* w0;  // [hidden, 2]
    uint* b0;  // [hidden]
    uint* w1;  // [heads, hidden]
    uint* b1;  // [heads]
};

struct RpbParams {
    float* out;     // [batch, heads, nq + 1, grid, grid]
    float* boxes;   // [batch, nq, 4] (cx, cy, w, h)
    float* coords;  // [grid] i / grid
    RpbAxisWeights x;
    RpbAxisWeights y;
    uint nq;
    uint grid;
    uint hidden;
    uint heads;
    uint half_weights;
    uint batch;
    uint groups_per_row;
};

static const uint RPB_AXIS_TILE = WG / 2;
static const uint RPB_HEAD_TILE = 8;
groupshared float rpb_axes[2 * RPB_AXIS_TILE * RPB_HEAD_TILE];

float rpb_log_delta(float coord, float edge) {
    float d = (coord - edge) * 8.0f;
    float lg = log(abs(d) + 1.0f) / log(2.0f);
    return sign(d) * lg * (1.0f / 3.0f);
}

// Each group shares the axis MLP outputs across their outer sum.
// Native SAM 3 fits all coordinates and heads of a query in one tile.
[shader("compute")]
[numthreads(WG, 1, 1)]
void rpb_fused(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
               uniform RpbParams p) {
    uint tiles = (p.grid + RPB_AXIS_TILE - 1u) / RPB_AXIS_TILE;
    uint group = gid.y * p.groups_per_row + gid.x;
    uint x0 = (group % tiles) * RPB_AXIS_TILE;
    uint y0 = ((group / tiles) % tiles) * RPB_AXIS_TILE;
    uint row = group / (tiles * tiles);
    uint qi = row % (p.nq + 1u);
    uint head_tiles = (p.heads + RPB_HEAD_TILE - 1u) / RPB_HEAD_TILE;
    uint head_row = row / (p.nq + 1u);
    uint b = head_row / head_tiles;
    uint h0 = (head_row % head_tiles) * RPB_HEAD_TILE;
    if (b >= p.batch) return;

    uint width = min(RPB_AXIS_TILE, p.grid - x0);
    uint height = min(RPB_AXIS_TILE, p.grid - y0);
    uint heads = min(RPB_HEAD_TILE, p.heads - h0);

    if (qi != 0u && tid.x < width + height) {
        uint axis = uint(tid.x >= width);
        uint s = axis == 0u ? tid.x + x0 : tid.x - width + y0;
        RpbAxisWeights w = axis == 0u ? p.x : p.y;
        uint half_weights = p.half_weights >> (2u * axis);
        float coord = p.coords[s];
        uint box = (b * p.nq + qi - 1u) * 4u + axis;
        float center = p.boxes[box];
        float radius = 0.5f * p.boxes[box + 2u];
        float low = rpb_log_delta(coord, center - radius);
        float high = rpb_log_delta(coord, center + radius);

        float acc[RPB_HEAD_TILE];
        [ForceUnroll] for (uint h = 0u; h < RPB_HEAD_TILE; ++h)
            acc[h] = 0.0f;
        for (uint k = 0u; k < p.hidden; ++k) {
            float a = load_elem(w.w0, k * 2u, (half_weights & 1u) != 0u);
            float b = load_elem(w.w0, k * 2u + 1u, (half_weights & 1u) != 0u);
            float v = max(0.0f, low * a + high * b + asfloat(w.b0[k]));
            [ForceUnroll] for (uint h = 0u; h < RPB_HEAD_TILE; ++h) {
                if (h < heads) {
                    float weight = load_elem(w.w1, (h0 + h) * p.hidden + k,
                                             (half_weights & 2u) != 0u);
                    acc[h] += v * weight;
                }
            }
        }
        [ForceUnroll] for (uint h = 0u; h < RPB_HEAD_TILE; ++h) {
            if (h < heads)
                rpb_axes[h * (2u * RPB_AXIS_TILE) + tid.x] = acc[h] + asfloat(w.b1[h0 + h]);
        }
    }
    GroupMemoryBarrierWithGroupSync();

    uint area = width * height;
    for (uint i = tid.x; i < heads * area; i += uint(WG)) {
        uint h = i / area;
        uint cell = i - h * area;
        uint y = cell / width;
        uint x = cell - y * width;
        uint head = b * p.heads + h0 + h;
        uint dst = ((head * (p.nq + 1u) + qi) * p.grid + y0 + y) * p.grid + x0 + x;
        uint base = h * (2u * RPB_AXIS_TILE);
        p.out[dst] = qi == 0u ? 0.0f : rpb_axes[base + width + y] + rpb_axes[base + x];
    }
}

// ---------------------------------------------------------------------------
// Masked mean over prompt tokens (DotProductScoring)
// ---------------------------------------------------------------------------

struct PoolParams {
    float* out;      // [batch, C]
    uint*  x;        // [batch, T, C]
    uint*  weights;  // [batch, T] f32; 1/n_valid for valid tokens, 0 for padding
    uint   T;
    uint   C;
    uint   batch;
    uint   groups_per_row;
};

[shader("compute")]
[numthreads(WG, 1, 1)]
void pool_weighted(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                   uniform PoolParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= p.batch * p.C) return;
    uint c = i % p.C;
    uint base = (i / p.C) * p.T;
    float acc = 0.0f;
    for (uint t = 0; t < p.T; ++t)
        acc += asfloat(p.x[(base + t) * p.C + c]) * asfloat(p.weights[base + t]);
    p.out[i] = acc;
}

struct ScoreParams {
    float* out;
    float* queries;
    float* prompt;
    uint nq, C, rows, groups_per_row;
    float scale;
};

[shader("compute")]
[numthreads(WG, 1, 1)]
void score_queries(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                   uniform ScoreParams p) {
    uint q = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (q >= p.rows) return;
    uint prompt_base = (q / p.nq) * p.C;
    float score = 0.0f;
    for (uint c = 0; c < p.C; ++c)
        score += p.queries[q * p.C + c] * p.prompt[prompt_base + c];
    p.out[q] = score * p.scale;
}

// ---------------------------------------------------------------------------
// Iterative box refinement: boxes = sigmoid(inverse_sigmoid(boxes) + delta)
// ---------------------------------------------------------------------------

struct BoxRefineParams {
    float* boxes;   // [nq, 4], updated in place
    uint*  delta;   // [nq, 4]
    uint   n;
    uint   groups_per_row;
};

[shader("compute")]
[numthreads(WG, 1, 1)]
void box_refine(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                uniform BoxRefineParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= p.n) return;
    // eps = 1e-3 on both sides, matching the reference's inverse_sigmoid.
    float x = clamp(p.boxes[i], 1e-3f, 1.0f - 1e-3f);
    float inv = log(x) - log(1.0f - x);
    p.boxes[i] = 1.0f / (1.0f + exp(-(inv + asfloat(p.delta[i]))));
}
