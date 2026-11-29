// Spherical Voronoi skybox (Di Sario et al., CVPR 2026): over K cells,
// rgb(d) = sum_k softmax_k(tau_k * (s_k . d - shift)) c_k, s_k = normalize(raw
// site), tau_k = exp(log_tau_k). shift 0 is the paper's (format `sv`); 1
// (`sv_1`) keeps a sharper cell from outscoring its neighbours at their own
// sites. Parameters are one float array: sites [K,3], log_tau [K], colors
// [K,3]. The kernels skip cells whose logit cannot come within kSvCullLogit
// of a pixel's maximum anywhere in a tile (a bounded cone of ray directions);
// docs/notes/spherical-voronoi-skybox.md.

#include "spherical_voronoi.h"

static const float kSvCullLogit = SV_CULL_LOGIT;
static const float kSvMaxLogTau = SV_MAX_LOG_TAU;

// (tau * s_hat, tau), and 1/|raw| for the gradient. The logit is
// site.xyz . d - shift * site.w.
[CudaDeviceExport]
float4 sv_prepare_site(float3 raw, float log_tau, out float inv_norm) {
    inv_norm = rsqrt(max(dot(raw, raw), 1e-30));
    float tau = exp(min(log_tau, kSvMaxLogTau));
    return float4(raw * (tau * inv_norm), tau);
}

// Bounds of the logit over the directions within acos(cos_a) of `axis`.
[CudaDeviceExport]
float2 sv_logit_bounds(float4 site, float shift, float3 axis, float cos_a, float sin_a) {
    float tau = site.w;
    float cos_b = tau > 0.0 ? clamp(dot(site.xyz, axis) / tau, -1.0, 1.0) : 1.0;
    float sin_b = sqrt(max(1.0 - cos_b * cos_b, 0.0));
    float hi = cos_b >= cos_a ? 1.0 : cos_b * cos_a + sin_b * sin_a;
    float lo = cos_b <= -cos_a ? -1.0 : cos_b * cos_a - sin_b * sin_a;
    return float2(lo, hi) * tau - shift * tau;
}

// Cells whose upper bound is below this cannot matter where `floor_logit`
// bounds the pixel's maximum (or log-sum-exp) from below.
[CudaDeviceExport]
float sv_cull_threshold(float floor_logit) {
    return floor_logit - kSvCullLogit;
}

// Whether one reference, `ceiling`, can stand in for every pixel's maximum.
[CudaDeviceExport]
bool sv_fixed_reference(float floor_logit, float ceiling) {
    return ceiling - floor_logit <= SV_FIXED_SPAN;
}

// One term of the online softmax; m starts at -inf with z and acc at zero.
[CudaDeviceExport]
void sv_accumulate(float logit, float3 color, inout float m, inout float z,
                   inout float3 acc) {
    if (logit > m) {
        float s = exp(m - logit);
        z = z * s + 1.0;
        acc = acc * s + color;
        m = logit;
    } else {
        float e = exp(logit - m);
        z += e;
        acc += e * color;
    }
}

// A cell's parameter gradient from its sums over pixels: sum_wg = sum w*g,
// sum_vl = sum dL/dlogit and sum_vl_d = sum dL/dlogit * d, where g is
// dL/d(rgb before the +0.5 clamp).
[CudaDeviceExport]
void sv_site_grad(float4 site, float shift, float inv_norm, float log_tau, float3 sum_wg,
                  float sum_vl, float3 sum_vl_d, out float3 v_raw,
                  out float v_log_tau, out float3 v_color) {
    float tau = site.w;
    float3 s_hat = tau > 0.0 ? site.xyz / tau : float3(0.0);
    v_color = sum_wg;
    v_log_tau = log_tau < kSvMaxLogTau ? dot(site.xyz, sum_vl_d) - shift * tau * sum_vl : 0.0;
    v_raw = (tau * inv_norm) * (sum_vl_d - s_hat * dot(s_hat, sum_vl_d));
}
