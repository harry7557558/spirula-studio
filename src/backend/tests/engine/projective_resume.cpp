#include "checkpoint/Adapt.h"
#include "checkpoint/Resume.h"
#include "core/CheckpointIO.h"
#include "engine/Engine.h"
#include "engine/EngineState.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
void seed(std::vector<float> opacity) {
    const int64_t n = (int64_t)opacity.size();
    std::vector<float> means(3*n,0), quats(4*n,0), scales(3*n,-2), color(3*n,.5f), sh(9*n,0);
    for (int64_t i = 0; i < n; i++) { means[3*i] = (float)i; means[3*i+2] = 3+(float)i; quats[4*i] = 1; }
    auto view = [n](std::vector<float>& data, int64_t width) {
        return BufferView<2>(data.data(),4,{n,width});
    };
    set_data_3dgs(n,view(means,3),view(quats,4),view(scales,3),
                  view(opacity,1),view(color,3),BufferView<3>(sh.data(),4,{n,3,3}),0);
    backend::device_synchronize();
}

void put_projective(const std::vector<float>& states, const std::vector<float>& information) {
    auto& state = engine();
    state.projective_state.resize(PoolSlot::EngProjectiveState,(int64_t)information.size());
    state.projective_information.resize(PoolSlot::EngProjectiveInformation,(int64_t)information.size());
    backend::memcpy_sync(state.projective_state.data_ptr(),states.data(),states.size()*4,backend::MemcpyKind::HostToDevice);
    backend::memcpy_sync(state.projective_information.data_ptr(),information.data(),information.size()*4,backend::MemcpyKind::HostToDevice);
}

void check_projective(const std::vector<float>& states, const std::vector<float>& information, const char* what) {
    std::vector<float> actual(states.size()), actual_information(information.size());
    backend::memcpy_sync(actual.data(),engine().projective_state.data_ptr(),actual.size()*4,backend::MemcpyKind::DeviceToHost);
    backend::memcpy_sync(actual_information.data(),engine().projective_information.data_ptr(),actual_information.size()*4,backend::MemcpyKind::DeviceToHost);
    if (actual != states || actual_information != information) throw std::runtime_error(what);
}
}

int main() {
    namespace fs = std::filesystem;
    auto root = fs::temp_directory_path()/
        ("ss-projective-resume-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        const std::vector<float> expected{1,.25f,.5f,17,2,-.25f,1,23}, information{7,11};
        engine_reset(); seed({0,0});
        put_projective(expected,information);
        engine_save_checkpoint((root/"same").string(),true,123);
        const auto legacy = root/"same"/"state.tar";
        if (ckpt::read_state_int(ckpt::read_state_json(legacy), "format_version", 2) != 1)
            throw std::runtime_error("ordinary checkpoint departs from format v1");
        ckpt::verify_checkpoint(legacy);
        engine_reset(); seed({0,0});
        if (engine_load_checkpoint((root/"same").string()) != 123)
            throw std::runtime_error("projective checkpoint lost the training step");
        check_projective(expected,information,"projective checkpoint lost anchors, moments, or bearing information");

        // Resuming under a lower cap drops the two faintest splats, rows 1 and 3.
        engine_reset(); seed({0,-3,1,-5});
        put_projective({1,.25f,.5f,17, 2,-.25f,1,23, 3,.75f,2,29, 4,-.5f,3,31},{7,11,13,19});
        CheckpointExport files{512,"named",true};
        files.verified = true;
        engine_save_checkpoint((root/"cap4").string(),true,456,files);
        ckpt::verify_checkpoint(root/"cap4"/"named.tar", true);
        engine_reset(); seed({0,0});
        ckpt::TargetLayout target;
        target.max_num_splats = engine_get_max_num_splats();
        target.num_sh = engine_get_num_sh();
        target.sb_lobes = engine_get_sb_lobes();
        if (!ckpt::adapt_checkpoint(root/"cap4"/"named.tar",target,root/"cap2"))
            throw std::runtime_error("a lower splat cap did not adapt the checkpoint");
        if (engine_load_checkpoint((root/"cap2").string()) != 456)
            throw std::runtime_error("adapted projective checkpoint lost the training step");
        check_projective({1,.25f,.5f,17, 3,.75f,2,29},{7,13},"adapted checkpoint kept the wrong projective rows");

        // A stop received before the first training step still needs Adam state.
        engine_reset(); seed({0,0});
        OptimConfig optim;
        optim.sh_value_bits = optim.sh_optim_bits = optim.non_sh_optim_bits = 32;
        optim.use_fused_proj_bwd_optim = false;
        engine_init_checkpoint_optimizer(optim);
        engine_save_checkpoint((root/"before-step").string(),true,0,files);
        const auto stopped = root/"before-step"/"named.tar";
        ckpt::verify_checkpoint(stopped, true);
        std::ifstream in(stopped, std::ios::binary);
        const auto members = ckpt::tar_index(in);
        for (const std::string_view name : {"eng.g1_means.npy", "eng.g2_means.npy"})
            if (std::none_of(members.begin(), members.end(), [&](const auto& m) { return m.name == name; }))
                throw std::runtime_error("zero-step checkpoint lost its optimizer state");
        in.close();
        engine_reset(); seed({0,0});
        if (engine_load_checkpoint(stopped.string()) != 0)
            throw std::runtime_error("zero-step checkpoint lost its training step");
        engine_reset();
    } catch (const std::exception& error) {
        std::fprintf(stderr,"%s\n",error.what()); fs::remove_all(root); return 1;
    }
    fs::remove_all(root);
    std::puts("projective_resume passed");
}
