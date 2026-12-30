// Spirula's own kernels: the last step of a pass, where the head becomes what
// the caller writes.
//
// Every op of the forward pass is a general one from nn/. These read the head
// straight after it and resize it as nn::resize_bilinear does, sampling at
// each output pixel, so the host gets bytes it can encode, not a float map it
// would loop over first.

#include "_common.slang"

static const int WG = 256;

// The source coordinate of output index `o`: nn::resize_bilinear's
// align_corners=False mapping.
float head_coord(uint o, uint n_out, uint n_in) {
    return max((float(o) + 0.5f) * (float(n_in) / float(n_out)) - 0.5f, 0.0f);
}

// ---------------------------------------------------------------------------
// Masks: one 0/255 plane per pick, four output pixels a word
// ---------------------------------------------------------------------------

struct MaskPlanesParams {
    uint* out;     // K planes of `plane_words` words
    uint* x;       // [Hi, Wi, C] head logits, f32
    uint* picks;   // [K, 2]: the channel (bit 31: below), the logit's bits
    uint  Ho;
    uint  Wo;
    uint  Hi;
    uint  Wi;
    uint  C;
    uint  K;
    uint  plane_words;
    uint  groups_per_row;
};

// nn::resize_binarize of each pick's channel (v < logit when `below`), every
// pick in one pass over the head.
[shader("compute")]
[numthreads(WG, 1, 1)]
void mask_planes(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                 uniform MaskPlanesParams p) {
    uint w = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (w >= p.plane_words) return;
    uint total = p.Ho * p.Wo;
    for (uint k = 0; k < p.K; ++k) {
        uint pick = p.picks[k * 2u];
        float logit = asfloat(p.picks[k * 2u + 1u]);
        bool below = (pick >> 31) != 0u;
        int c = int(pick & 0x7fffffffu);
        uint packed = 0u;
        for (uint b = 0; b < 4u; ++b) {
            uint idx = w * 4u + b;
            if (idx >= total) break;
            float sy = head_coord(idx / p.Wo, p.Ho, p.Hi);
            float sx = head_coord(idx % p.Wo, p.Wo, p.Wi);
            float v = sample_bilinear(p.x, false, int(p.Hi), int(p.Wi), int(p.C), c, sy, sx);
            if (below ? v < logit : v > logit) packed |= 255u << (b * 8u);
        }
        store_u32_at(p.out, k * p.plane_words + w, packed);
    }
}

// ---------------------------------------------------------------------------
// Geometry: the trainer's 8-bit normal map, four pixels to three words
// ---------------------------------------------------------------------------

struct NormalBytesParams {
    uint* out;     // ceil(Ho*Wo/4)*3 words of RGB bytes
    uint* x;       // [Hi, Wi, C] head, f32
    uint  Ho;
    uint  Wo;
    uint  Hi;
    uint  Wi;
    uint  C;
    uint  nrm;     // the normal's three channels from here
    uint  sky;
    uint  valid;
    uint  groups_per_row;
};

float sigmoid(float v) { return 1.0f / (1.0f + exp(-v)); }

// ssnet::Predictor::geometry's mask and normal, then app's encoding: 127.5 +
// 127.5 n per channel, black where the mask is under 0.5.
uint3 normal_rgb(NormalBytesParams p, uint i) {
    float sy = head_coord(i / p.Wo, p.Ho, p.Hi);
    float sx = head_coord(i % p.Wo, p.Wo, p.Wi);
    int H = int(p.Hi), W = int(p.Wi), C = int(p.C);
    float vs = sample_bilinear(p.x, false, H, W, C, int(p.sky), sy, sx);
    float vv = sample_bilinear(p.x, false, H, W, C, int(p.valid), sy, sx);
    if (min(sigmoid(vv), 1.0f - sigmoid(vs)) < 0.5f) return uint3(0u);
    // Offsets from the forward axis, normalized as F.normalize does.
    float a = sample_bilinear(p.x, false, H, W, C, int(p.nrm), sy, sx);
    float b = sample_bilinear(p.x, false, H, W, C, int(p.nrm) + 1, sy, sx);
    float c = sample_bilinear(p.x, false, H, W, C, int(p.nrm) + 2, sy, sx) - 1.0f;
    float inv = 1.0f / max(sqrt(a * a + b * b + c * c), 1e-12f);
    float3 n = float3(a, b, c) * inv;
    if (dot(n, n) < 0.25f) return uint3(0u);
    // lround, but for the few t just under a half whose t + 0.5 rounds up.
    return uint3(floor(clamp(127.5f + 127.5f * n, 0.0f, 255.0f) + 0.5f));
}

[shader("compute")]
[numthreads(WG, 1, 1)]
void normal_bytes(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                  uniform NormalBytesParams p) {
    uint t = fold_index(gid, tid, p.groups_per_row, uint(WG));
    uint n = p.Ho * p.Wo;
    if (t * 4u >= n) return;
    uint3 q[4];
    for (uint k = 0; k < 4u; ++k) {
        uint i = t * 4u + k;
        q[k] = i < n ? normal_rgb(p, i) : uint3(0u);
    }
    store_u32_at(p.out, t * 3u + 0u, q[0].x | (q[0].y << 8) | (q[0].z << 16) | (q[1].x << 24));
    store_u32_at(p.out, t * 3u + 1u, q[1].y | (q[1].z << 8) | (q[2].x << 16) | (q[2].y << 24));
    store_u32_at(p.out, t * 3u + 2u, q[2].z | (q[3].x << 8) | (q[3].y << 16) | (q[3].z << 24));
}
