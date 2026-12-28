#ifndef SS_OPTIM_RULE_SLANG
#define SS_OPTIM_RULE_SLANG
// The per-cell state update behind `lr * g1 / sqrt(g2)`: Adam's moments, or
// SERV's sums (shaders/serv.slang), which take no bias correction.
#include "shaders/serv.slang"

static const float kRuleBeta1 = 0.9f;
static const float kRuleBeta2 = 0.999f;

[ForceInline]
float optim_bias(bool serv, float beta, float step) {
    return serv ? 1.0f : 1.0f / (1.0f - pow(beta, step));
}

// Under SERV a cell that saw no data keeps its state; the caller zeroes its step.
[ForceInline]
void optim_accum1(bool serv, bool seen, float v, inout float g1,
                  inout float g2) {
    if (serv) {
        if (seen) serv_vote1(v, g1, g2);
    } else {
        g1 = kRuleBeta1 * g1 + (1.0f - kRuleBeta1) * v;
        g2 = kRuleBeta2 * g2 + (1.0f - kRuleBeta2) * v * v;
    }
}

[ForceInline]
void optim_accum3(bool serv, bool seen, float3 v, inout float g1[3],
                  inout float g2[3]) {
    [ForceUnroll]
    for (int i = 0; i < 3; i++) optim_accum1(serv, seen, v[i], g1[i], g2[i]);
}

// What the screen-size hinge scales by: the gradient size a full-rate step has.
[ForceInline]
float3 optim_hinge_denom(bool serv, float g2[3], float ibc2, float eps) {
    float3 r = sqrt(max(float3(g2[0], g2[1], g2[2]) * ibc2, float3(0.0f)));
    return (serv ? (1.0f - kServRho) * r : r) + float3(eps);
}

// serv.slang's vector updates on this backend's float[] state cells.
[ForceInline]
void serv_vote3_cells(float3 v, inout float g1[3], inout float g2[3]) {
    float3 m = float3(g1[0], g1[1], g1[2]), s = float3(g2[0], g2[1], g2[2]);
    serv_vote3(v, m, s);
    [ForceUnroll]
    for (int i = 0; i < 3; i++) { g1[i] = m[i]; g2[i] = s[i]; }
}

[ForceInline]
float3 serv_mean_step_cells(float4 quat, float3 log_scale, float3 v,
                            inout float g1[3], inout float g2[3]) {
    float3 m = float3(g1[0], g1[1], g1[2]), s = float3(g2[0], g2[1], g2[2]);
    float3 d = serv_mean_step(quat, log_scale, v, m, s);
    [ForceUnroll]
    for (int i = 0; i < 3; i++) { g1[i] = m[i]; g2[i] = s[i]; }
    return d;
}

[ForceInline]
float4 serv_rotate_cells(float4 quat, float4 v, float lr,
                         inout float g1[4], inout float g2[4]) {
    float4 m = float4(g1[0], g1[1], g1[2], g1[3]);
    float4 s = float4(g2[0], g2[1], g2[2], g2[3]);
    float4 q = serv_rotate(quat, v, lr, m, s);
    [ForceUnroll]
    for (int i = 0; i < 4; i++) { g1[i] = m[i]; g2[i] = s[i]; }
    return q;
}
#endif
