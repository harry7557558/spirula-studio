#include "app/EvalMetrics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void ignored_pixels() {
    constexpr int H = 24, W = 32, C = 3;
    std::vector<float> reference(H*W*C, .5f), prediction = reference;
    std::vector<uint8_t> mask(H*W, 1);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W/2; ++x) {
        mask[y*W+x] = 0;
        for (int c = 0; c < C; ++c) prediction[(y*W+x)*C+c] = 1;
    }
    require(spirula::image_l1(reference.data(), prediction.data(), reference.size(), mask.data(), C) == 0,
            "masked L1 includes invalid pixels");
    require(std::isinf(spirula::image_psnr(reference.data(), prediction.data(), reference.size(), mask.data(), C)),
            "masked PSNR includes invalid pixels");
    require(std::abs(spirula::image_ssim(reference.data(), prediction.data(), H, W, C, mask.data())-1) < 1e-6f,
            "SSIM windows include invalid pixels");
    std::fill(prediction.begin(), prediction.end(), .25f);
    require(std::abs(spirula::image_l1(reference.data(), prediction.data(), reference.size(), mask.data(), C)-.25f) < 1e-6f,
            "masked L1 is not normalized by valid support");
    require(std::abs(spirula::image_psnr(reference.data(), prediction.data(), reference.size(), mask.data(), C)
            -20*std::log10(4.0f)) < 1e-5f, "masked PSNR is not normalized by valid support");
    std::fill(mask.begin(), mask.end(), 1);
    require(spirula::image_ssim(reference.data(), prediction.data(), H, W, C)
            == spirula::image_ssim(reference.data(), prediction.data(), H, W, C, mask.data()),
            "full mask changes SSIM");
}

void masked_color_fit() {
    constexpr int N = 256;
    std::vector<float> image(N*3), reference(N*3), altered(N*3), a, b;
    std::vector<uint8_t> mask(N, 1);
    for (int p = 0; p < N; ++p) {
        mask[p] = p%3 != 0;
        for (int c = 0; c < 3; ++c) {
            float v = .1f + .8f*((p*(17+2*c)+37*c)%251)/250.0f;
            image[3*p+c] = v;
            reference[3*p+c] = .8f*v + .05f;
            altered[3*p+c] = mask[p] ? reference[3*p+c] : 1.0f-v;
        }
    }
    spirula::color_correct_into(image.data(), reference.data(), N, 3, a, 2, .01f, mask.data());
    spirula::color_correct_into(image.data(), altered.data(), N, 3, b, 2, .01f, mask.data());
    for (int i = 0; i < N*3; ++i)
        require(a[i] == b[i], "invalid pixels affect the color fit");
    require(spirula::image_l1(a.data(), reference.data(), N*3, mask.data(), 3) < 1e-5f,
            "masked color correction did not recover an affine color transform");
}

// Several predictions in one pass score exactly as each alone.
void ssim_of_many() {
    constexpr int H = 40, W = 52, C = 3;
    std::vector<float> ref(H*W*C), a(H*W*C), b(H*W*C);
    std::vector<uint8_t> mask(H*W);
    for (int i = 0; i < H*W*C; ++i) {
        ref[i] = .5f + .4f*std::sin(.37f*i);
        a[i] = std::min(1.0f, ref[i] + .1f*std::cos(1.3f*i));
        b[i] = .3f + .5f*ref[i];
    }
    for (int p = 0; p < H*W; ++p) mask[p] = (p*7)%11 > 2;
    for (const uint8_t* m : {(const uint8_t*)nullptr, (const uint8_t*)mask.data()}) {
        const std::vector<float> both = spirula::image_ssim(ref.data(), {a.data(), b.data()}, H, W, C, m);
        require(both.size() == 2 && both[0] == spirula::image_ssim(ref.data(), a.data(), H, W, C, m) &&
                both[1] == spirula::image_ssim(ref.data(), b.data(), H, W, C, m),
                "multi-prediction SSIM differs from single");
    }
}

// The fit against plain per-pixel normal equations, with saturated pixels in
// one or two channels, so the shared and per-channel sums both count.
void color_fit_matches_reference() {
    constexpr int N = 3000, iters = 3;
    constexpr float eps = .5f/255;
    std::vector<float> img(N*3), ref(N*3), out;
    for (int i = 0; i < N*3; ++i) {
        img[i] = std::min(1.0f, std::max(0.0f, .5f + .55f*std::sin(.71f*i + .3f*(i%3))));
        ref[i] = std::min(1.0f, std::max(0.0f, .9f*img[i]*img[i] + .1f*std::cos(.13f*i)));
    }
    std::vector<float> cur = img, next(N*3);
    auto live = [&](float v) { return v >= eps && v <= 1 - eps; };
    for (int it = 0; it < iters; ++it) {
        double warp[10][3];
        for (int c = 0; c < 3; ++c) {
            double M[10][10] = {}, v[10] = {};
            for (int p = 0; p < N; ++p) {
                const float* q = &cur[3*p];
                if (!live(img[3*p+c]) || !live(q[c]) || !live(ref[3*p+c])) continue;
                const double r[10] = {q[0]*(double)q[0], q[0]*(double)q[1], q[0]*(double)q[2],
                                      q[1]*(double)q[1], q[1]*(double)q[2], q[2]*(double)q[2],
                                      q[0], q[1], q[2], 1.0};
                for (int i = 0; i < 10; ++i) {
                    for (int j = 0; j < 10; ++j) M[i][j] += r[i]*r[j];
                    v[i] += r[i]*ref[3*p+c];
                }
            }
            for (int k = 0; k < 10; ++k) {               // Gauss-Jordan, partial pivoting
                int piv = k;
                for (int i = k + 1; i < 10; ++i) if (std::abs(M[i][k]) > std::abs(M[piv][k])) piv = i;
                for (int j = 0; j < 10; ++j) std::swap(M[k][j], M[piv][j]);
                std::swap(v[k], v[piv]);
                for (int i = 0; i < 10; ++i) {
                    if (i == k) continue;
                    const double f = M[i][k]/M[k][k];
                    for (int j = 0; j < 10; ++j) M[i][j] -= f*M[k][j];
                    v[i] -= f*v[k];
                }
            }
            for (int i = 0; i < 10; ++i) warp[i][c] = v[i]/M[i][i];
        }
        for (int p = 0; p < N; ++p) {
            const float* q = &cur[3*p];
            const double r[10] = {q[0]*(double)q[0], q[0]*(double)q[1], q[0]*(double)q[2],
                                  q[1]*(double)q[1], q[1]*(double)q[2], q[2]*(double)q[2],
                                  q[0], q[1], q[2], 1.0};
            for (int c = 0; c < 3; ++c) {
                double s = 0;
                for (int i = 0; i < 10; ++i) s += r[i]*warp[i][c];
                next[3*p+c] = (float)std::min(std::max(s, 0.0), 1.0);
            }
        }
        cur.swap(next);
    }
    spirula::color_correct_into(img.data(), ref.data(), N, 3, out, iters, eps);
    double worst = 0;
    for (int i = 0; i < N*3; ++i) worst = std::max(worst, (double)std::abs(out[i] - cur[i]));
    require(worst < 1e-5, "color fit differs from the per-pixel normal equations");
}
}

int main() {
    try { ignored_pixels(); masked_color_fit(); ssim_of_many(); color_fit_matches_reference(); }
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
    std::puts("masked_eval_metrics passed");
}
