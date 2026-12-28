#ifndef SS_SERV_SLANG
#define SS_SERV_SLANG
// SERV update law (juanrafaelsalas.github.io/serv, eq. 1): a decayed signed sum
// over a decayed absolute sum is a vote in [-1, 1], and a step is rate * vote.
// The sums sit in Adam's slots as (g1, g2) = (signed, absolute^2), so
// g1 / sqrt(g2) is the vote and zeroed state is a valid start.

static const float kServRho = 0.88f;
static const float kServEps = 1e-15f;

// One cell. Returns the vote.
[CudaDeviceExport]
float serv_vote1(float g, inout float g1, inout float g2) {
    float work = kServRho * sqrt(max(g2, 0.0f)) + abs(g);
    g1 = kServRho * g1 + g;
    g2 = work * work;
    return g1 / (work + kServEps);
}

// SERV's range for the opacity logit: a steady vote would run it off to where
// the sigmoid has no gradient left.
[CudaDeviceExport]
float serv_clamp_logit(float x) { return clamp(x, -7.0f, 8.0f); }

// A vector shares one absolute sum, so the vote keeps the gradient's direction.
[CudaDeviceExport]
float3 serv_vote3(float3 g, inout float3 g1, inout float3 g2) {
    float work = kServRho * sqrt(max(g2.x, 0.0f)) + sqrt(dot(g, g));
    g1 = kServRho * g1 + g;
    g2 = float3(work * work);
    return g1 / (work + kServEps);
}

// Columns of the rotation: the splat's axes in world space.
[ForceInline]
void _serv_axes(float4 q, out float3 a0, out float3 a1, out float3 a2) {
    float w = q.x, x = q.y, y = q.z, z = q.w;
    a0 = float3(1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y));
    a1 = float3(2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x));
    a2 = float3(2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y));
}

// Position: vote along the splat's axes, in units of its extent on each.
[CudaDeviceExport]
float3 serv_mean_step(float4 quat, float3 log_scale, float3 g,
                      inout float3 g1, inout float3 g2) {
    float3 a0, a1, a2;
    _serv_axes(quat, a0, a1, a2);
    float3 s = exp(log_scale);
    float3 vote = serv_vote3(s * float3(dot(a0, g), dot(a1, g), dot(a2, g)),
                             g1, g2);
    vote *= s;
    return vote.x * a0 + vote.y * a1 + vote.z * a2;
}

// Rotation: vote on the world-space torque. The fourth cell mirrors the shared
// sum, so a block's quantization bounds stay tight.
[CudaDeviceExport]
float4 serv_rotate(float4 quat, float4 g, float lr,
                   inout float4 g1, inout float4 g2) {
    float3 qv = quat.yzw, gv = g.yzw;
    float3 torque = 0.5f * (quat.x * gv - g.x * qv + cross(qv, gv));
    float3 m = g1.xyz, s = g2.xyz;
    float3 omega = -0.5f * lr * serv_vote3(torque, m, s);
    g1 = float4(m, 0.0f);
    g2 = float4(s, s.x);
    return normalize(float4(quat.x - dot(omega, qv),
                            qv + quat.x * omega + cross(omega, qv)));
}

#endif
