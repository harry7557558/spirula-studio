// Marigold v2: the installer's host arithmetic, the installed files against the
// reference's constants, and a prediction with its stages dumped for
// tools/marigold/reference.py. Runs what it can and SKIPs the rest.
//
//   marigold_test                           host checks; a small prediction if installed
//   marigold_test --install depth,normals   fetch and convert (~43 GB streamed)
//   marigold_test --constants <ref dir>     installed constants vs a reference run's dumps
//   marigold_test --image IMG|--rgb X.npy [--task depth|normals|both] [--tokens N]
//                 [--repeat N] [--batch N] [--out DIR]
//                                           a prediction; SS_MARIGOLD_DUMP=<dir> for stages

#include "marigold/Common.h"
#include "marigold/Marigold.h"
#include "marigold/model/Fetch.h"
#include "marigold/model/HostMath.h"
#include "marigold/model/Install.h"
#include "marigold/model/Layout.h"
#include "marigold/model/Vae.h"
#include "nn/Ops.h"
#include "nn/vk/Memory.h"
#include "nn/vk/Stream.h"
#include "nn/Device.h"
#include "nn/io/Image.h"
#include "nn/io/Safetensors.h"
#include "nn/io/StageDump.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace marigold;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}

void test_host_math() {
    std::printf("Host arithmetic\n");
    check(f32_to_bf16(1.0f) == 0x3f80 && bf16r(1.00390625f) == 1.0f &&
              bf16r(1.01171875f) == 1.015625f,
          "bf16 rounds to nearest even");
    // The one timestep: bf16(499) is 500, and 500 / 1000 is exact.
    check(bf16r(bf16r(499.0f) / 1000.0f) == 0.5f, "the timestep is 0.5");

    // NF4: each level decodes to itself times the block's absmax, and an
    // all-zero block stays zero.
    std::vector<uint16_t> w(128);
    std::mt19937 rng(7);
    std::normal_distribution<float> nd(0.0f, 0.02f);
    for (int i = 0; i < 64; ++i) w[(size_t)i] = f32_to_bf16(nd(rng));
    std::vector<uint8_t> codes(64);
    std::vector<uint16_t> absmax(2);
    nf4_quantize(w.data(), 128, codes.data(), absmax.data());
    std::vector<float> back(128);
    nf4_dequantize(codes.data(), absmax.data(), 128, back.data());
    float am = 0.0f, worst = 0.0f;
    for (int i = 0; i < 64; ++i) am = std::fmax(am, std::fabs(bf16_to_f32(w[(size_t)i])));
    for (int i = 0; i < 64; ++i)
        worst = std::fmax(worst, std::fabs(back[(size_t)i] - bf16_to_f32(w[(size_t)i])));
    check(bf16_to_f32(absmax[0]) == am, "nf4 absmax is the block's max");
    // Half the widest gap between levels (0.161 at the ends) is the worst case.
    check(worst <= 0.0811f * am + 1e-6f, "nf4 error within half a level");
    bool zero = true;
    for (int i = 64; i < 128; ++i) zero = zero && back[(size_t)i] == 0.0f;
    check(zero, "nf4 zero block");
}

// The reference's dump `name` against the installed tensor `ours`. What went
// through bitsandbytes' one-row kernel reproduces bit for bit; what went
// through cuBLAS differs by its reduced-precision reductions, a step or two.
void compare(const nn::SafetensorsFile& f, const std::string& ours, const std::string& ref_dir,
             const std::string& name, double within) {
    std::vector<float> want;
    std::vector<int64_t> shape;
    if (!nn::read_npy_f32(ref_dir + "/" + name + ".npy", want, shape)) {
        std::printf("  SKIP %s (no %s.npy)\n", ours.c_str(), name.c_str());
        return;
    }
    const nn::OnnxTensor got = f.read(ours);
    const size_t n = want.size();
    if (got.data.size() < n || want.size() < n) {
        check(false, (ours + ": size differs from the reference").c_str());
        return;
    }
    // bf16-rounded constants: count elements more than one bf16 step apart.
    size_t off = 0;
    double sq = 0, err = 0;
    for (size_t i = 0; i < n; ++i) {
        const float a = got.data[i], b = want[i];
        sq += (double)b * b;
        err += (double)(a - b) * (a - b);
        if (std::fabs(a - b) > std::fabs(b) * (1.0f / 128.0f) + 1e-6f) ++off;
    }
    char line[256];
    std::snprintf(line, sizeof line, "%-22s rel L2 %.2e, %zu of %zu past one bf16 step",
                  ours.c_str(), std::sqrt(err / std::fmax(sq, 1e-30)), off, n);
    check((double)off <= (1.0 - within) * (double)n, line);
}

void test_constants(const std::string& ref, Task t) {
    std::printf("Installed constants vs %s\n", ref.c_str());
    if (!base_installed() || !task_installed(t)) {
        std::printf("  SKIP not installed\n");
        return;
    }
    const nn::SafetensorsFile base(base_path()), task(task_path(t));
    compare(base, "temb", ref, "temb", 0.999);
    std::vector<float> mods;
    std::vector<int64_t> shape;
    for (const char* s : {"img", "txt"})
        if (nn::read_npy_f32(ref + "/mod_" + s + ".npy", mods, shape)) {
            size_t off = 0;
            for (int i = 0; i < kLayers; ++i) {
                const nn::OnnxTensor got =
                    base.read(block_tensor(i, s[0] == 'i' ? "mod_img" : "mod_txt"));
                for (size_t k = 0; k < got.data.size(); ++k) {
                    const float b = mods[(size_t)i * got.data.size() + k];
                    if (std::fabs(got.data[k] - b) > std::fabs(b) / 128.0f + 1e-6f) ++off;
                }
            }
            char line[128];
            std::snprintf(line, sizeof line, "mod_%s: %zu of %zu past one bf16 step", s, off,
                          mods.size());
            check(off <= mods.size() / 100, line);
        }
    compare(task, "txt", ref, "txt0", 0.95);
    compare(task, "norm_out", ref, "norm_out", 0.95);
}

void save_outputs(const Prediction& p, const std::string& dir) {
    if (!p.depth_log.empty()) {
        float lo = 1e9f, hi = -1e9f;
        for (float v : p.depth_log) lo = std::fmin(lo, v), hi = std::fmax(hi, v);
        nn::Image img;
        img.width = p.width;
        img.height = p.height;
        img.data.resize((size_t)p.width * p.height * 3);
        for (size_t i = 0; i < p.depth_log.size(); ++i)
            img.data[i * 3] = img.data[i * 3 + 1] = img.data[i * 3 + 2] =
                (uint8_t)std::lround(255.0f * (p.depth_log[i] - lo) / std::fmax(hi - lo, 1e-6f));
        nn::save_image(img, dir + "/depth.png", -1);
    }
    if (!p.normal.empty()) {
        nn::Image img;
        img.width = p.width;
        img.height = p.height;
        img.data.resize(p.normal.size());
        // The usual picture of OpenCV normals: x right red, y up green, z out blue.
        for (size_t i = 0; i * 3 < p.normal.size(); ++i) {
            const float v[3] = {p.normal[i * 3], -p.normal[i * 3 + 1], -p.normal[i * 3 + 2]};
            for (int c = 0; c < 3; ++c)
                img.data[i * 3 + c] = (uint8_t)std::lround(127.5f + 127.5f * v[c]);
        }
        nn::save_image(img, dir + "/normal.png", -1);
    }
}

int run_prediction(const std::string& image, const std::string& npy, const std::string& tasks,
                   int tokens, int repeat, int batch, const std::string& out,
                   bool synthetic = false) {
    std::printf("Prediction\n");
    const bool d = tasks.find("depth") != std::string::npos || tasks == "both";
    const bool n = tasks.find("normal") != std::string::npos || tasks == "both";
    if (!base_installed() || (d && !task_installed(Task::Depth)) ||
        (n && !task_installed(Task::Normals))) {
        std::printf("  SKIP not installed\n");
        return 0;
    }
    int w = 0, h = 0;
    std::vector<float> rgb;
    if (synthetic) {
        // A lit box in a corridor: enough structure for a finite, oriented answer.
        w = 256;
        h = 192;
        rgb.resize((size_t)w * h * 3);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const bool box = x > 96 && x < 160 && y > 80 && y < 150;
                const float v = box ? 0.8f : 0.2f + 0.6f * (float)y / (float)h;
                for (int c = 0; c < 3; ++c)
                    rgb[((size_t)y * w + x) * 3 + c] = v * (0.8f + 0.1f * (float)c);
            }
    } else if (!npy.empty()) {
        std::vector<int64_t> shape;
        NN_CHECK(nn::read_npy_f32(npy, rgb, shape) && shape.size() == 3 && shape[2] == 3,
                 "%s: not an [H, W, 3] float32 array", npy.c_str());
        h = (int)shape[0];
        w = (int)shape[1];
    } else {
        const nn::Image img = nn::load_image(image);
        NN_CHECK(!img.empty(), "cannot read %s", image.c_str());
        w = img.width;
        h = img.height;
        rgb.resize(img.data.size());
        for (size_t i = 0; i < rgb.size(); ++i) rgb[i] = img.data[i] / 255.0f;
    }
    Predictor pred;
    double t0 = now_ms();
    pred.load(d, n);
    std::printf("  loaded in %.1f s\n", (now_ms() - t0) / 1000.0);
    PredictOptions o;
    o.want_depth = d;
    o.want_normal = n;
    o.num_tokens = tokens;
    int pw, ph;
    Predictor::processingSize(w, h, tokens, &pw, &ph);
    std::printf("  %dx%d runs at %dx%d (%d tokens), batch capacity %d\n", w, h, pw, ph,
                (pw / kPatch) * (ph / kPatch), pred.batchCapacity(w, h, tokens));
    std::vector<Prediction> p;
    // A batch of mirror images: the same work as distinct ones, and image 0
    // must come back exactly as it does alone.
    std::vector<float> flipped(rgb.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                flipped[((size_t)y * w + x) * 3 + c] = rgb[((size_t)y * w + (w - 1 - x)) * 3 + c];
    std::vector<Predictor::Image> images{{rgb.data(), w, h}};
    for (int b = 1; b < batch; ++b) images.push_back({b % 2 ? flipped.data() : rgb.data(), w, h});
    for (int r = 0; r < repeat; ++r) {
        t0 = now_ms();
        p = pred.predict(images, o);
        std::printf("  predict %.2f s (%.2f s an image)\n", (now_ms() - t0) / 1000.0,
                    (now_ms() - t0) / 1000.0 / batch);
    }
    if (batch > 1) {
        const std::vector<Prediction> one = pred.predict({{rgb.data(), w, h}}, o);
        check(one[0].depth_log == p[0].depth_log && one[0].normal == p[0].normal &&
                  p[2 % batch].depth_log == p[0].depth_log,
              "a batch gives each image what it gets alone");
    }
    std::printf("  device %.2f GB, peak allocation %.2f GB\n", pred.deviceBytes() / 1e9,
                vk::Allocator::get().peakBytes() / 1e9);
    vk::Stream::get().report();
    if (!out.empty()) save_outputs(p[0], out);
    bool finite = true;
    for (float v : p[0].depth_log) finite = finite && std::isfinite(v);
    for (float v : p[0].normal) finite = finite && std::isfinite(v);
    check(finite, "prediction is finite");
    return 0;
}

struct VaeRowSums {
    int W, H;
    std::vector<double> latent, rgb;
};

const VaeRowSums kVaeRowSums[] = {
    {320, 240,
     {108.9610339, 101.9240927, 89.41820607, 77.18083213, 44.01837874, 4.525912605, -7.623997062,
      4.006233507, -0.931663136, -6.22605238, 33.87470599, 32.0801338, 45.25409315, 78.86274702,
      157.5499576, 135.3822561, 109.3969353, 78.53263321, 70.16402113, 66.22711595, 65.86877307,
      64.36116899, 74.61389649, 55.44726302, 71.46332458, 78.09114788, 84.53632296, 87.52892134,
      107.4213275, 88.59652237},
     {-435.6845415, -373.1986294, -340.7422681, -273.0629648, -166.3423786, -236.6778215,
      -137.8615446, -73.45427411, -138.5011596, -200.0041304, -102.1527464, -158.9246263,
      -138.9688815, -112.058122, -93.52169593, 161.4819331, 97.87490939, -60.92514649, 17.78764323,
      -36.38346123, 28.28859158, 227.560523, 473.0037132, 269.9245612, 371.4379805, 359.5470586,
      421.8792591, 501.5995187, 662.7434138, 688.7991987}},
    {208, 144,
     {63.03464902, 42.65616643, 27.73894433, 4.311529307, 0.1525553223, -2.161917246, 17.65616111,
      40.37933376, 84.48802688, 85.07161022, 60.48617852, 48.36396677, 42.94947369, 48.07766246,
      35.50584054, 41.58772442, 57.32517551, 65.85116633},
     {-237.945425, -194.4516233, -135.2102264, -132.27632, -48.77773691, -83.99266506,
      -89.41706842, -73.18866942, -7.80337768, 92.50983038, 37.86752751, 23.455168, 160.6787302,
      304.5383126, 204.699431, 288.0882982, 337.2553391, 421.748465}},
    {112, 368,
     {35.11964687, 33.5063248, 31.1063828, 26.89595977, 23.28983631, 25.85698005, 31.87888371,
      39.43347677, 40.34426785, 23.94313819, 8.040702646, 1.053146909, 3.002169501, 22.30203684,
      28.15540602, 28.73816927, 24.05404313, 19.35703726, 14.69397617, 18.33453495, 28.09182557,
      39.59073767, 58.75481065, 45.5963236, 33.64804818, 30.40220489, 29.5657352, 30.20114676,
      28.80548583, 26.18388438, 28.2936378, 39.67950037, 26.33760258, 21.17796778, 20.51915956,
      17.03723069, 24.06548826, 40.56250713, 30.84689433, 31.26965016, 33.02906344, 29.85492809,
      29.02164973, 30.58967749, 34.34039824, 30.01189111},
     {-145.8372366, -126.4535929, -151.5290863, -132.222286, -158.6632951, -136.4575499,
      -121.3156314, -100.4656281, -77.43279436, -63.13671923, -74.19754013, -37.8178954,
      -78.18217106, -57.6947954, -51.82979362, -51.04444813, -77.65981384, -80.04218398,
      -89.20093733, -74.12881812, -64.94447027, -7.120939992, 15.40233465, 85.22715553,
      55.01240061, 94.52434762, 113.9417523, 116.1264029, 124.1505427, 131.5008335, 127.7218483,
      117.6541338, 74.72934854, 53.46829347, 113.1533392, 79.18513653, 131.0528844, 201.1202915,
      226.0953526, 226.5203227, 242.214205, 247.9714555, 264.6801503, 289.4101335, 280.013204,
      251.4985094}},
    {704, 528,
     {248.6359311, 211.2816692, 233.3278525, 244.8142535, 227.9981579, 203.5333647, 190.2478314,
      177.6732941, 134.1567412, 79.74855752, 83.1841487, 29.30020141, 35.19610509, -22.8931661,
      -32.90238054, -23.24482232, -21.60826187, -28.56093817, -41.53845582, -38.43047641,
      2.701023211, 26.43687391, 24.51215664, 62.31650717, 98.28648622, 87.01591663, 94.1254794,
      111.6103577, 120.0242055, 144.1695002, 186.7999512, 226.7454444, 340.4741736, 301.22105,
      216.9376875, 209.8608942, 222.3282336, 182.6218935, 171.5998322, 156.7780482, 150.9536989,
      146.596316, 140.7602594, 138.7083829, 142.9070532, 140.7541391, 135.5414204, 132.9855544,
      127.6314521, 162.9888618, 125.6295983, 148.0963892, 161.8926326, 166.0264729, 172.9641717,
      175.8199528, 177.1827544, 180.2501189, 188.7805144, 201.4793645, 206.1801555, 214.190387,
      238.0604814, 231.7929941, 231.1618554, 210.08744},
     {-958.9353075, -859.9937739, -876.4976128, -965.0746464, -977.564426, -907.0147916,
      -866.1380243, -705.3165888, -576.4837871, -564.2960067, -489.5238349, -460.874762,
      -372.6610978, -530.3049693, -439.4033491, -291.3865288, -157.2294708, -257.7299392,
      -363.1561811, -425.4902943, -258.363862, -297.6908788, -317.5075443, -327.6658293,
      -297.157782, -409.4445096, -464.3836041, -501.7380316, -563.5596253, -452.4383929,
      -333.0983761, -173.0217, -152.9758172, 385.6700577, 259.8922568, -119.9497263, 160.650257,
      86.29899477, 75.27088997, 95.35774343, 114.5100003, 116.4123421, 96.26204, 78.87901651,
      45.65074079, -16.58321288, -152.4166472, 16.59060284, 563.0215991, 1108.536818, 565.7829546,
      759.6001488, 679.5050766, 684.0602707, 714.1672057, 755.0092455, 813.4492834, 879.1867621,
      944.941345, 1021.241326, 1120.197501, 1205.768713, 1424.164868, 1576.056838, 1643.605677,
      1588.751559}},
};

std::vector<float> vae_pattern(int W, int H) {
    std::vector<float> v((size_t)W * H * 3);
    const float k = 3.14159265f / (float)W;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float* p = &v[((size_t)y * W + x) * 3];
            const bool right = 2 * x >= W, low = 2 * y >= H;
            float c[3] = {0.15f + 0.7f * x / W, 0.15f + 0.7f * y / H, 0.5f};
            if (right && !low) {
                const float dx = x - 0.75f * W, dy = y - 0.25f * H;
                c[0] = c[1] = c[2] = 0.5f + 0.45f * std::cos(k * (dx * dx + dy * dy));
            } else if (!right && low) {
                const int s = 4 * y >= 3 * H ? 0 : 1;
                c[0] = c[1] = c[2] = (((x >> s) + (y >> s)) & 1) ? 0.9f : 0.1f;
            } else if (right && low) {
                const float dx = x - 0.75f * W, dy = y - 0.75f * H, r = 0.2f * std::min(W, H);
                if (dx * dx + dy * dy < r * r) c[0] = 0.95f, c[1] = 0.3f, c[2] = 0.05f;
            }
            uint32_t s = (uint32_t)y * 73856093u ^ (uint32_t)x * 19349663u;
            for (int i = 0; i < 3; ++i) {
                s = s * 1664525u + 1013904223u;
                const float noise = 0.04f * ((float)(s >> 8) / 16777216.0f - 0.5f);
                p[i] = std::clamp(c[i] + noise, 0.0f, 1.0f);
            }
        }
    return v;
}

bool row_sums_match(const std::vector<float>& v, const std::vector<double>& want) {
    const size_t n = v.size() / want.size();
    for (size_t i = 0; i < want.size(); ++i) {
        double sum = 0, mag = 0;
        for (size_t k = i * n; k < (i + 1) * n; ++k) {
            sum += v[k];
            mag += std::fabs(v[k]);
        }
        if (!std::isfinite(mag) || !(std::fabs(sum - want[i]) <= 2e-4 * mag + 1e-6)) return false;
    }
    return true;
}

void test_vae() {
    std::printf("VAE\n");
    if (!base_installed() || !task_installed(Task::Depth)) {
        std::printf("  SKIP not installed\n");
        return;
    }
    const nn::SafetensorsFile base(base_path()), depth(task_path(Task::Depth));
    Vae enc, dec;
    enc.load(base, true, "marigold.encoder");
    dec.load(depth, false, "marigold.decoder");
    const bool coop = nn::coop_matrix_enabled(), metal = nn::metal_enabled();
    nn::set_coop_matrix_enabled(false);
    nn::set_metal_enabled(false);
    for (const VaeRowSums& r : kVaeRowSums) {
        const int h = r.H / 8, w = r.W / 8;
        std::vector<float> rgb = vae_pattern(r.W, r.H), latent((size_t)h * w * kLatent);
        const uint64_t budget = Vae::arenaBytes(r.H, r.W) + latent.size() * 4 + (1ull << 20);
        uint64_t used = 0;
        bool ran = true;
        try {
            vk::Arena a{"vae test"};
            a.reserve(budget);
            nn::Tensor x = nn::arena_tensor(a, nn::DType::F32, r.H, r.W, 3);
            nn::Tensor mu = nn::arena_tensor(a, nn::DType::F32, h, w, kLatent);
            nn::tensor_from_host(x, rgb.data(), x.numel());
            nn::unary(x, x, nn::Act::None, 2.0f, -1.0f);
            enc.encode(a, x, mu);
            nn::tensor_to_host(mu, latent.data(), mu.numel());
            dec.decode(a, mu, x);
            nn::tensor_to_host(x, rgb.data(), x.numel());
            used = a.highWater();
        } catch (const std::exception& e) {
            std::printf("  %s\n", e.what());
            ran = false;
        }
        char what[96];
        std::snprintf(what, sizeof what, "%dx%d runs within Vae::arenaBytes", r.W, r.H);
        check(ran && used <= budget, what);
        std::snprintf(what, sizeof what, "%dx%d latent and image match the reference row sums",
                      r.W, r.H);
        check(ran && row_sums_match(latent, r.latent) && row_sums_match(rgb, r.rgb), what);
    }
    nn::set_coop_matrix_enabled(coop);
    nn::set_metal_enabled(metal);
}

}  // namespace

int main(int argc, char** argv) {
    nn::set_log_level(2);
    std::string to_install, constants, image, npy, tasks = "both", out;
    int tokens = 3600, repeat = 1, batch = 1;
    Task task = Task::Depth;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--install" && i + 1 < argc) to_install = argv[++i];
        else if (a == "--constants" && i + 1 < argc) constants = argv[++i];
        else if (a == "--task" && i + 1 < argc) {
            tasks = argv[++i];
            task = tasks == "normals" ? Task::Normals : Task::Depth;
        }
        else if (a == "--image" && i + 1 < argc) image = argv[++i];
        else if (a == "--rgb" && i + 1 < argc) npy = argv[++i];
        else if (a == "--tokens" && i + 1 < argc) tokens = std::atoi(argv[++i]);
        else if (a == "--repeat" && i + 1 < argc) repeat = std::atoi(argv[++i]);
        else if (a == "--batch" && i + 1 < argc) batch = std::max(1, std::atoi(argv[++i]));
        else if (a == "--out" && i + 1 < argc) out = argv[++i];
    }
    try {
        if (!to_install.empty()) {
            const bool d = to_install.find("depth") != std::string::npos;
            const bool n = to_install.find("normal") != std::string::npos;
            const InstallNeeds need = install_needs(d, n);
            std::printf("to stream %.2f GB, to write %.2f GB, %.1f GB free\n",
                        need.download / 1e9, need.disk / 1e9, need.free / 1e9);
            const double t0 = now_ms();
            install(d, n, [&](uint64_t done, uint64_t total) {
                static double last = 0;
                const double now = now_ms();
                if (now - last < 2000 && done < total) return;
                last = now;
                std::printf("\r  %.2f / %.2f GB  %.1f MB/s   ", done / 1e9, total / 1e9,
                            done / 1e3 / std::fmax(now - t0, 1.0));
                std::fflush(stdout);
            }, nullptr);
            std::printf("\ninstalled in %.0f s\n", (now_ms() - t0) / 1000.0);
            return 0;
        }
        test_host_math();
        if (!constants.empty()) test_constants(constants, task);
        if (!image.empty() || !npy.empty())
            run_prediction(image, npy, tasks, tokens, repeat, batch, out);
        else if (constants.empty()) {
            test_vae();
            run_prediction("", "", "both", 192, 1, 2, "", true);
        }
    } catch (const std::exception& e) {
        std::printf("EXCEPTION: %s\n", e.what());
        nn::shutdown();
        return 1;
    }
    nn::shutdown();
    std::printf("%s\n", g_failures ? "FAILURES" : "all passed");
    return g_failures ? 1 : 0;
}
