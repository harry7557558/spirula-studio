// What a re-run may pick up, and what it must not (D76).
//
// The two halves that decide correctness: a stage signature moves exactly when
// a flag that stage reads moves, and the verification journal reads back what
// it wrote -- including from a tail its writer never flushed, which is how
// every killed run leaves it.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/RelativePath.h"
#include "sfm/Pipeline.h"
#include "sfm/SfmConfig.h"
#include "sfm/core/Features.h"
#include "sfm/core/Resume.h"
#include "sfm/core/WorkspaceLock.h"
#include "sfm/feature/MatchPartition.h"
#include "sfm/tests/TestMain.h"

#ifndef _WIN32
#include <csignal>
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;
using namespace sfm;

static void check(bool condition, const char* message, int& fails) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    fails++;
}

static fs::path tempDir() {
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
#ifdef _WIN32
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = getpid();
#endif
    const fs::path d = fs::temp_directory_path() /
        ("spirula_sfm_resume_" + std::to_string(pid) + "_" + std::to_string(tick));
    if (!fs::create_directory(d)) throw std::runtime_error("test directory already exists");
    return d;
}

// ---------------------------------------------------------------------------
// Signatures
// ---------------------------------------------------------------------------

static void testSignatures(int& fails) {
    SfmConfig base;
    base.finalize(CMD_AUTO);

    const std::string ext0 = stageSignature(base, CMD_EXTRACT);
    const std::string mat0 = stageSignature(base, CMD_MATCH);

    // A flag the stage reads moves its signature.
    {
        SfmConfig c = base;
        c.sift.max_num_features = base.sift.max_num_features / 2;
        c.finalize(CMD_AUTO);
        check(stageSignature(c, CMD_EXTRACT) != ext0, "--max-features moves extraction", fails);
    }
    {
        SfmConfig c = base;
        c.twoview.min_num_inliers = base.twoview.min_num_inliers + 5;
        c.finalize(CMD_AUTO);
        check(stageSignature(c, CMD_MATCH) != mat0, "--min-inliers moves matching", fails);
        check(stageSignature(c, CMD_EXTRACT) == ext0, "--min-inliers leaves extraction", fails);
    }
    // A per-group lens is no table row and still reaches the camera setup.
    {
        SfmConfig c = base;
        parseCameraOverride("cam0=opencv-fisheye", OverrideKind::Model, c.camera.overrides);
        check(stageSignature(c, CMD_MATCH) != mat0, "a per-group lens moves matching", fails);
    }
    // A rig's mates are matched too, so the rig is part of what matching made.
    {
        SfmConfig c = base;
        RigDef d;
        parseRigArg("cam0,cam1", d);
        c.rigs.push_back(d);
        const std::string with_rig = stageSignature(c, CMD_MATCH);
        check(with_rig != mat0, "a rig moves matching", fails);
        check(stageSignature(c, CMD_EXTRACT) == ext0, "a rig leaves extraction", fails);
        parseRigArg("dual-fisheye=cam0,cam1", c.rigs[0]);
        check(stageSignature(c, CMD_MATCH) != with_rig, "which way its lenses face moves it",
              fails);
        c.rig_pairs = false;
        SfmConfig off = base;
        off.rig_pairs = false;
        check(stageSignature(c, CMD_MATCH) == stageSignature(off, CMD_MATCH),
              "without rig pairs a rig leaves matching", fails);
    }
    // How fast the stage runs is not what it produces.
    {
        SfmConfig c = base;
        c.threads = 3;
        c.decode_threads = 3;
        c.device = 1;
        c.quiet = true;
        c.finalize(CMD_AUTO);
        check(stageSignature(c, CMD_EXTRACT) == ext0, "runtime flags leave extraction", fails);
        check(stageSignature(c, CMD_MATCH) == mat0, "runtime flags leave matching", fails);
    }
    // Mapping-only flags leave both earlier stages alone, which is the whole
    // point: re-running the mapper must not cost the matching.
    {
        SfmConfig c = base;
        c.mapper.min_tri_angle_deg = 2.0;
        c.mapper_mode = "bottom-up";
        c.finalize(CMD_AUTO);
        check(stageSignature(c, CMD_EXTRACT) == ext0, "mapper flags leave extraction", fails);
        check(stageSignature(c, CMD_MATCH) == mat0, "mapper flags leave matching", fails);
    }
    // Moving a workspace keeps extraction signatures identical when masks live inside it.
    {
        check(stageSignature(base, CMD_EXTRACT, "/tmp/old/dataset") == ext0 &&
                  stageSignature(base, CMD_EXTRACT, "/mnt/nas/moved/dataset") == ext0,
              "empty masks keep extract signature invariant across moves", fails);
        SfmConfig a = base, b = base;
        a.mask_dir = "/tmp/old/dataset/masks";
        b.mask_dir = "/mnt/nas/moved/dataset/masks";
        check(stageSignature(a, CMD_EXTRACT, "/tmp/old/dataset") ==
                  stageSignature(b, CMD_EXTRACT, "/mnt/nas/moved/dataset"),
              "workspace-relative masks keep extract signature invariant across moves", fails);
        check(spirula::relative_to_dir("/tmp/old/dataset/images/", "/tmp/old/dataset") == "images",
              "relative_to_dir strips trailing slash", fails);
        check(spirula::relative_to_dir("/tmp/old/video.OSV", "/tmp/old/dataset") == "../video.OSV",
              "relative_to_dir writes sibling file with ../", fails);
        check(spirula::relative_to_dir("/tmp/old/videos/a.OSV", "/tmp/old/dataset") ==
                  "../videos/a.OSV",
              "relative_to_dir keeps a file under the dataset's parent relative", fails);
        const fs::path root = fs::temp_directory_path();
        const fs::path video = root / "videos" / "a.OSV";
        check(spirula::relative_to_dir(video.u8string(), (root / "old" / "dataset").u8string()) ==
                  fs::absolute(video).lexically_normal().u8string(),
              "relative_to_dir keeps a file further away absolute", fails);
    }
}

// ---------------------------------------------------------------------------
// The journal
// ---------------------------------------------------------------------------

static void testJournal(const fs::path& dir, int& fails) {
    const fs::path file = dir / "matches.part";
    const std::string sig = "extract=1\nmatch=2\n";
    std::vector<ImageEntry> images = {{"a", 100}, {"b", 100}, {"c", 100}};

    // Three pairs: two kept, one that verification refused.
    const uint32_t idx1[] = {1, 4, 9}, idx2[] = {2, 5, 7};
    {
        resume::MatchJournal j;
        check(!j.open(file, sig), "journal opens", fails);
        j.record(0, 1, 3, 40, idx1, idx2, 4, 3);
        j.record(0, 2, 0, 12, nullptr, nullptr, 4, 0);
        j.record(1, 2, 2, 30, idx1 + 1, idx2 + 1, 4, 2);
        j.close();
    }

    std::unordered_map<uint64_t, TwoViewMatches> kept;
    std::vector<uint64_t> done;
    uint64_t putative = 0;
    std::error_code error;
    check(resume::readJournal(file, sig, images, kept, done, putative, error).has_value() &&
              !error,
          "journal reads", fails);
    check(done.size() == 3, "every finished pair is named", fails);
    check(kept.size() == 2, "only the kept pairs carry matches", fails);
    check(putative == 82, "the putative count survives", fails);
    const auto it = kept.find(resume::pairKey(0, 1));
    check(it != kept.end() && it->second.config == 3 && it->second.matches.size() == 3 &&
              it->second.matches[2].idx1 == 9 && it->second.matches[2].idx2 == 7,
          "a kept pair round-trips", fails);
    check(kept.count(resume::pairKey(0, 2)) == 0, "a refused pair keeps no matches", fails);

    // Other settings: the file is not this run's.
    std::unordered_map<uint64_t, TwoViewMatches> other_kept;
    std::vector<uint64_t> other_done;
    uint64_t other_putative = 0;
    check(!resume::readJournal(file, sig + "x", images, other_kept, other_done, other_putative,
                               error) && !error,
          "a signature mismatch refuses the journal", fails);

    // Tear the last record in its payload, then in its header.
    for (int missing : {6, 33}) {
        fs::resize_file(file, fs::file_size(file) - missing);
        const auto append_at = resume::readJournal(file, sig, images, kept, done, putative, error);
        check(append_at.has_value() && !error, "a torn journal reads", fails);
        check(done.size() == 2 && kept.size() == 1, "a torn record is dropped, not the file", fails);
        {
            resume::MatchJournal j;
            check(!j.open(file, sig, append_at), "journal reopens", fails);
            j.record(1, 2, 2, 30, idx1 + 1, idx2 + 1, 4, 2);
        }
        check(resume::readJournal(file, sig, images, kept, done, putative, error).has_value() &&
                  !error,
              "the appended journal reads", fails);
        check(done.size() == 3 && kept.size() == 2, "appending keeps what was there", fails);
        const auto appended = kept.find(resume::pairKey(1, 2));
        check(appended != kept.end() && appended->second.matches.size() == 2 &&
                  appended->second.matches[0].idx1 == 4 && appended->second.matches[0].idx2 == 5 &&
                  appended->second.matches[1].idx1 == 9 && appended->second.matches[1].idx2 == 7,
              "appended match indices round-trip after a torn write", fails);
    }

    {
        resume::MatchJournal j;
        check(!j.open(file, sig, fs::file_size(file)), "complete journal reopens", fails);
        j.record(0, 3, 0, 0, nullptr, nullptr, 4, 0);
    }
    check(!resume::readJournal(file, sig, images, other_kept, other_done, other_putative, error) &&
              error == std::errc::illegal_byte_sequence && other_done.empty(),
          "an invalid complete record is not repairable tail damage", fails);
}

// ---------------------------------------------------------------------------
// The pair list and the feature-file probe
// ---------------------------------------------------------------------------

static void testPairsAndFeatures(const fs::path& dir, int& fails) {
    const fs::path file = dir / "pairs.bin";
    const std::vector<std::pair<uint32_t, uint32_t>> pairs = {{0, 1}, {0, 2}, {1, 2}};
    resume::writePairs(file, "sig", pairs);
    std::vector<std::pair<uint32_t, uint32_t>> back;
    check(resume::readPairs(file, "sig", back) && back == pairs, "the pair list round-trips",
          fails);
    back.clear();
    check(!resume::readPairs(file, "other", back) && back.empty(),
          "a signature mismatch refuses the pair list", fails);

    // peekFeatures is what says a feature file may be reused without reading
    // the descriptors back, so a truncated one has to fail it.
    FeatureSet fs_;
    fs_.width = fs_.extract_width = 640;
    fs_.height = fs_.extract_height = 480;
    fs_.dim = 8;
    fs_.dtype = DType::U8;
    fs_.keypoints.resize(50);
    fs_.descriptors.assign(50 * 8, 7);
    const fs::path feat = dir / "one.bin";
    writeFeatures(feat.string(), fs_);
    uint32_t count = 0;
    check(peekFeatures(feat.string(), count) && count == 50, "a whole feature file probes", fails);
    bool part_left = false;
    for (const auto& e : fs::directory_iterator(dir))
        part_left |= e.path().filename().string().rfind("one.bin.part", 0) == 0;
    check(!part_left, "the write leaves no part file", fails);
    const uintmax_t whole = fs::file_size(feat);
    std::vector<char> bytes(whole);
    std::ifstream(feat, std::ios::binary).read(bytes.data(), (std::streamsize)whole);
    std::ofstream(feat, std::ios::binary | std::ios::trunc)
        .write(bytes.data(), (std::streamsize)whole - 100);
    count = 0;
    check(!peekFeatures(feat.string(), count), "a truncated feature file is refused", fails);
    {
        std::ofstream oversize(feat, std::ios::binary | std::ios::trunc);
        oversize.write(bytes.data(), (std::streamsize)whole);
        oversize.write(bytes.data(), 100);
    }
    count = 0;
    check(!peekFeatures(feat.string(), count), "an oversize feature file is refused", fails);

    // Colors, a camera id and scores exercise every optional v6 section.
    fs_.colors.assign(50 * 3, 9);
    fs_.exif_camera = "cam";
    for (Keypoint& k : fs_.keypoints) k.response = 1.0f;
    writeFeatures(feat.string(), fs_);
    count = 0;
    check(peekFeatures(feat.string(), count) && count == 50,
          "a feature file with every optional section probes", fails);
}

static int holdWorkspace(const fs::path& workspace) {
    const resume::WorkspaceLock lock(workspace.string());
    const fs::path journal = lock.directory() / resume::kMatchJournal;
    const fs::path nested = lock.directory() / "nested";
    fs::create_directory(nested);
    if (!(std::ofstream(journal) << "journal") || !(std::ofstream(nested / "file") << "nested"))
        throw std::runtime_error("cannot write resume fixtures");
    if (const auto ec = lock.clear())
        throw fs::filesystem_error("cannot clear resume fixtures", lock.directory(), ec);
    if (fs::exists(journal) || fs::exists(nested))
        throw std::runtime_error("cleared resume fixtures are still present");
    if (!(std::ofstream(workspace / "ready") << "locked"))
        throw std::runtime_error("cannot publish lock holder readiness");
#ifdef _WIN32
    Sleep(INFINITE);
#else
    for (;;) pause();
#endif
    return 5;
}

class LockChild {
public:
    LockChild(const char* executable, const fs::path& workspace) {
#ifdef _WIN32
        const auto exe = fs::absolute(executable);
        auto cmd = L"\"" + exe.native() + L"\" --hold-lock \"" + workspace.native() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0,
                            nullptr, nullptr, &startup, &process))
            throw std::runtime_error("cannot start lock holder");
        CloseHandle(process.hThread);
        _child = process.hProcess;
#else
        (void)executable;
        _child = fork();
        if (_child < 0) throw std::runtime_error("cannot fork lock holder");
        if (_child == 0) {
            try { _exit(holdWorkspace(workspace)); }
            catch (const std::exception& e) {
                std::fprintf(stderr, "lock holder: %s\n", e.what());
                _exit(6);
            }
        }
#endif
    }
    LockChild(const LockChild&) = delete;
    LockChild& operator=(const LockChild&) = delete;
    ~LockChild() { stop(); }

    bool stop() {
#ifdef _WIN32
        if (!_child) return false;
        const bool killed = TerminateProcess(_child, 99) != 0;
        const bool exited = WaitForSingleObject(_child, 5000) == WAIT_OBJECT_0;
        CloseHandle(_child);
        _child = nullptr;
        return killed && exited;
#else
        if (_child <= 0) return false;
        const bool killed = kill(_child, SIGKILL) == 0;
        int status = 0;
        pid_t reaped;
        do { reaped = waitpid(_child, &status, 0); } while (reaped < 0 && errno == EINTR);
        const bool exited = reaped == _child && WIFSIGNALED(status);
        _child = -1;
        return killed && exited;
#endif
    }

private:
#ifdef _WIN32
    HANDLE _child = nullptr;
#else
    pid_t _child = -1;
#endif
};

static void expectLockError(const std::string& workspace, const spirula::i18n::Msg& msg,
                            const char* description, int& fails) {
    bool matched = false;
    try {
        const resume::WorkspaceLock lock(workspace);
    } catch (const resume::WorkspaceLockError& e) {
        matched = e.what() == spirula::i18n::format(msg, {workspace});
        if (!matched) std::fprintf(stderr, "unexpected lock error: %s\n", e.what());
    }
    check(matched, description, fails);
}

static void testWorkspaceLock(const char* executable, const fs::path& dir, int& fails) {
    using namespace std::chrono_literals;
    namespace M = spirula::i18n::msg::sfm;
    const fs::path workspace = dir / "workspace";
    LockChild child(executable, workspace);
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!fs::exists(workspace / "ready") && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(10ms);
    if (!fs::exists(workspace / "ready")) {
        check(false, "child acquired the lock and cleared resume artifacts", fails);
        return;
    }
    expectLockError(workspace.string(), M::run_workspace_busy,
                    "another process gets the exact busy diagnostic", fails);
    check(child.stop(), "terminate the lock holder before reacquiring", fails);
    const resume::WorkspaceLock next(workspace.string());
    check(fs::is_regular_file(next.directory() / resume::kRunLock), "lock file persists", fails);

    const fs::path bad = dir / "bad";
    fs::create_directory(bad);
    std::ofstream(bad / resume::kDir).close();
    expectLockError(bad.string(), M::run_workspace_lock_failed,
                    "setup error is distinct from contention", fails);
#ifndef _WIN32
    fs::remove(bad / resume::kDir);
    fs::create_directory(bad / resume::kDir);
    const fs::path target = dir / "untouched";
    fs::create_symlink(target, bad / resume::kDir / resume::kRunLock);
    expectLockError(bad.string(), M::run_workspace_lock_failed,
                    "redirected lock file is rejected", fails);
    check(!fs::exists(target), "redirected target is not created", fails);
#endif
}

static void testMatchPartitions(const fs::path& dir, int& fails) {
    const auto features = dir / "features", parts = dir / "parts";
    FeatureSet f;
    f.width = 640;
    f.height = 480;
    f.keypoints.resize(32);
    f.descriptors.assign(f.dim * f.count(), 7);
    for (const char* camera : {"a", "b", "c"}) {
        fs::create_directories(features / camera);
        writeFeatures((features / camera / "same.bin").string(), f);
    }
    SfmConfig cfg;
    cfg.pairs = "exhaustive";
    cfg.threads = 1;
    cfg.quiet = true;
    check(cfg.finalize(CMD_MATCH).empty(), "matching settings", fails);
    auto run = [&](const MatchPartition& part, MatchesDatabase& db) {
        std::vector<FeatureSet> feats;
        MatchStats stats;
        return matchFeatureDir(features.string(), cfg, PairMode::Exhaustive, true, feats, db,
                               stats, nullptr, nullptr, &part);
    };
    MatchPartition plan;
    plan.plan = dir / "pairs.plan";
    plan.count = 8;
    MatchesDatabase prepared;
    if (run(plan, prepared)) {
        check(false, "plan all three image pairs without requesting calibration", fails);
        return;
    }
    // Feed known verifier outputs to the join. The middle pair was rejected;
    // five workers get empty ranges and must still send distinct receipts.
    const auto bytes = resume::recorded(plan.plan);
    const auto identity = bytes.substr(bytes.size() - 64);
    std::vector<FeatureMatch> inliers;
    for (uint32_t i = 0; i < 20; ++i) inliers.push_back({i, 31 - i});
    const int config = (int)TwoViewConfig::Uncalibrated;
    match_parts::writeShard(parts / "0.part", identity, 0, {{0, 1}},
                            {{0, 1, config, inliers}}, 24);
    match_parts::writeShard(parts / "1.part", identity, 1, {{0, 2}}, {}, 3);
    match_parts::writeShard(parts / "2.part", identity, 2, {{1, 2}},
                            {{1, 2, config, inliers}}, 21);
    MatchPartition shard;
    shard.plan = plan.plan;
    for (int i = 3; i < 8; ++i) {
        shard.index = i;
        shard.shard = parts / (std::to_string(i) + ".part");
        MatchesDatabase empty;
        check(run(shard, empty) == 0 && empty.pairs.empty(), "emit an empty shard", fails);
    }
    MatchPartition join;
    join.plan = plan.plan;
    join.join_dir = parts;
    MatchesDatabase db;
    check(run(join, db) == 0 && db.images.size() == 3 && db.images[0].name == "a/same" &&
              db.images[2].name == "c/same" && db.pairs.size() == 2 &&
              db.pairs[0].image1 == 0 && db.pairs[0].image2 == 1 &&
              db.pairs[1].image1 == 1 && db.pairs[1].image2 == 2 &&
              db.pairs[1].config == config && db.pairs[1].matches.size() == 20 &&
              db.pairs[1].matches[19].idx2 == 12,
          "join retains global IDs, pair order, verification and feature indices", fails);
    auto rejects = [&](const char* reason) {
        MatchesDatabase bad;
        check(run(join, bad) != 0 && bad.pairs.empty(), reason, fails);
    };
    fs::copy_file(parts / "0.part", parts / "extra.part");
    rejects("extra shard rejected");
    fs::remove(parts / "extra.part");
    fs::remove(parts / "7.part");
    rejects("missing empty shard rejected");
    fs::copy_file(parts / "6.part", parts / "7.part");
    rejects("duplicate empty shard rejected");
    match_parts::writeShard(parts / "7.part", std::string(64, 'a'), 7, {}, {}, 0);
    rejects("shard from a different plan rejected");
    match_parts::writeShard(parts / "7.part", identity, 7, {}, {}, 0);
    match_parts::writeShard(parts / "1.part", identity, 1, {{1, 2}}, {}, 3);
    rejects("wrong rejected pair ID rejected");
    match_parts::writeShard(parts / "1.part", identity, 1, {{0, 2}}, {}, 3);
    fs::resize_file(parts / "1.part", fs::file_size(parts / "1.part") - 1);
    rejects("torn shard rejected");
    match_parts::writeShard(parts / "1.part", identity, 1, {{0, 2}}, {}, 3);
    cfg.twoview.ransac.seed++;
    rejects("different verification seed rejected");
    cfg.twoview.ransac.seed--;
    f.descriptors.front()++;
    writeFeatures((features / "a/same.bin").string(), f);
    rejects("changed descriptor with the same name and feature count rejected");
}

static int cmdResumeTest(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--hold-lock") return holdWorkspace(argv[2]);
    int fails = 0;
    const fs::path dir = tempDir();
    testSignatures(fails);
    testJournal(dir, fails);
    testWorkspaceLock(argv[0], dir, fails);
    testPairsAndFeatures(dir, fails);
    testMatchPartitions(dir, fails);
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s\n", fails == 0 ? "PASS" : "FAIL");
    return fails == 0 ? 0 : 1;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, cmdResumeTest); }
