#pragma once


// Linear working colour space: Adam runs on x = splat_dc_encode(dc) and every
// colour step is clipped to a trust region. FPBO does this inline; the
// non-FPBO DC/SH kernels take the same inputs here so both paths agree.
struct ColorTrustState {
    bool  enabled = false;
    float eps_tr  = 1e-6f;
    // [N,3] DC and [N] pre-sigmoid opacity; only the SH kernels read them.
    const float* features_dc = nullptr;
    const float* opacities   = nullptr;

    // SH kernels only: step in the DC's encoded space, with eps_tr already
    // scaled for SH (for_sh). Off: coefficient steps, clipped by colour.
    bool sh_relative = false;

    // The SH kernels' state under sh_relative_step: their rail is the DC rail
    // times lr_sh / lr_dc, which keeps the two rates in that ratio while clipped.
    ColorTrustState for_sh(bool relative, float lr_sh, float lr_dc) const {
        ColorTrustState s = *this;
        if (!relative) return s;
        const float r = lr_sh / (lr_dc > 1e-30f ? lr_dc : 1e-30f);
        s.eps_tr = eps_tr * r * r;
        s.sh_relative = true;
        return s;
    }
};
