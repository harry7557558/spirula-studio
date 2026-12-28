// Incremental Structure-from-Motion mapper (src/sfm/README.md).
//
// MVP control flow, ported in spirit from COLMAP's IncrementalMapper:
//   seed pair -> initialize (relative pose + triangulate)
//   loop: register-next (2D-3D via the correspondence graph, PnP RANSAC)
//         -> continue tracks + triangulate new points
//         -> periodic global BA + reprojection filtering
//
// Robustness (D36) follows COLMAP: strict seed acceptance with stepwise
// relaxation, PnP inlier-count and inlier-ratio gates with nonlinear pose
// refinement, iterated global BA + filtering (reprojection and triangulation
// angle) at 10% model growth, and de-registration of images the filtering
// hollows out -- the mapper's way of undoing a registration that stopped
// agreeing with the model.
//
// Remaining simplifications (src/sfm/README.md / D10): transitive tracks
// approximated by one-hop correspondences, global BA only (no local BA), no
// retriangulation/merge pass. Points are colored by averaging the
// per-keypoint colors sampled at extraction; each has a clear upgrade path.
#pragma once

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sfm/core/Progress.h"
#include "sfm/core/Features.h"
#include "sfm/core/Model.h"
#include "sfm/core/PriorSource.h"
#include "sfm/core/Sequence.h"
#include "sfm/geometry/AbsolutePose.h"
#include "sfm/geometry/KnownRotation.h"
#include "sfm/geometry/Triangulation.h"
#include "sfm/geometry/TwoView.h"
#include "sfm/core/Cancel.h"
#include "sfm/core/Events.h"
#include "sfm/core/Log.h"
#include "sfm/map/BlockScale.h"
#include "sfm/map/Bundle.h"
#include "sfm/ba/CpuParallel.h"
#include "i18n/catalog/Sfm.h"
#include "sfm/map/CorrespondenceGraph.h"
// For alignByStructure: the similarity two models' shared points determine, and
// the pixel scoring it is judged by, are the merger's (D70). Merge.h does not
// include this header, so there is no cycle.
#include "sfm/map/LevelVote.h"
#include "sfm/map/Merge.h"
#include "sfm/map/PoseChain.h"
#include "sfm/map/Profile.h"
#include "sfm/map/TrackPolicy.h"
#include "core/Env.h"
#include "core/HardwareThreads.h"

namespace sfm {

struct MapperOptions {
    TrackPolicy tracks;
    int seed_essential = 0;
    double focal = 0;                  // 0 = COLMAP default (1.2 * max dim)
    // Every pixel threshold below is in *extraction* pixels -- the frame the
    // keypoints were measured in, not the frame they are stored in. They are
    // the same thing unless the extractor downscaled; Camera::pixel_scale is
    // the conversion, and it keeps `--max-error 4` meaning one thing across
    // quality presets and across a mixed-resolution capture (D47).
    double max_reproj_error = 3.0;     // extraction px (see above; D47)
    double min_tri_angle_deg = 1.5;
    // Seed acceptance (D36): thresholds are COLMAP's IncrementalMapper
    // defaults. If no candidate pair passes, initialize() relaxes them
    // stepwise rather than failing outright.
    double init_min_tri_angle_deg = 16.0;   // median angle over the seed points
    int init_min_inliers = 100;
    double init_max_forward_motion = 0.95;  // |baseline . viewing dir| cap
    // Registration gates: the ratio is COLMAP's abs_pose_min_inlier_ratio; it
    // rejects an image whose hundreds of 2D-3D correspondences agree only by
    // accident. The inlier count stays at 15 (COLMAP uses 30): sparse-match
    // sets live on 15-25 inlier registrations, and the transactional
    // refinement now catches the ones that turn out toxic (D36).
    int min_num_pnp_inliers = 15;
    double min_pnp_inlier_ratio = 0.25;
    // ... measured over the correspondences the pose could *possibly* explain,
    // not over every one offered (D69). A correspondence whose 3D point falls
    // behind the camera or outside the frame is not evidence against the pose;
    // it is evidence the pool contains points this view does not see, which a
    // dense capture of one room produces in bulk -- images looking at the far
    // wall match images looking back, and their points sit behind. Counting
    // those in the denominator is what makes an entirely sound registration
    // fail COLMAP's 0.25.
    //
    // It is deliberately *not* a licence to ignore competing places: a wrong
    // pose in a similar-looking room projects its rival's points in front of
    // the camera and inside the frame, so they stay in the denominator and the
    // gate still refuses. That is the distinction the raw inlier count could
    // not make -- admitting on absolute support alone recovered 48 images and 8
    // points of AUC on a 1146-image room capture and cost 20 points on a
    // 7620-image capture that is half building interior.
    bool pnp_ratio_visible_only = true;
    // Off, and measured: absolute support as a *substitute* for the ratio --
    // admit any consensus of this many correspondences however small a share of
    // the pool it is -- cannot tell the two reasons a pool is large apart. It
    // recovered 48 images and 8 points of AUC@10 on a 1146-image room capture
    // and cost 20 points on a 7620-image capture that is half building
    // interior, where it walked one incremental model from 2816 to 5379 images
    // straight through the interior and came back warped (median absolute
    // rotation error 4.1 deg against 0.6). The rival test below was added to
    // separate them and did not: it fired 91 times there and the capture got
    // worse still. What does separate them is the denominator, above.
    int strong_pnp_inliers = 0;
    // ... and that support has to be *unambiguous*, which is the other half of
    // the same observation. A pool is large for two opposite reasons. A dense
    // capture of one room offers the same place from twenty views, so the pool
    // is redundant and the ratio gate is mis-reading it. A building of similar
    // rooms offers places the image is not, so the pool is ambiguous and the
    // ratio gate is doing exactly its job. Absolute support cannot tell those
    // apart, and admitting the second is how a room ends up somewhere else:
    // measured, a 7620-image capture whose primary model grew from 2816 to 5379
    // images in one pass and came back with a median absolute rotation error of
    // 4.1 deg against 0.6, and 20 points less AUC@10.
    //
    // What tells them apart is whether a *second* pose explains the
    // correspondences the winner rejected. In a redundant pool those are noise
    // and nothing fits them; in an ambiguous one they are the other room. A
    // rival this large relative to the winner means the image has two plausible
    // places, and two plausible places is not evidence -- so the ratio gate
    // stands. 0 skips the test.
    double strong_pnp_max_rival = 0.5;
    int max_reg_trials = 3;            // per image, COLMAP's default
    // Rank the next image by how well its supported features are spread over
    // the frame (Mapper::pyramidSet) rather than by their raw count. Off is
    // the pre-existing count ranking.
    bool rank_by_visibility = true;
    // A seed retry starts somewhere no earlier attempt reached (D58). Off is
    // the pre-D58 behaviour, where retries could re-seed inside what the last
    // attempt registered and rebuild it. Exists to be turned off when
    // attributing a change: it decides which seed every model is built on, so
    // it moves results that have nothing to do with the retry loop.
    bool seed_blocking = true;
    // Focal search when a camera group registers its first image and its focal
    // is still the 1.2*max_dim guess (D18). COLMAP solves this with a P4Pf
    // minimal solver; a log-spaced sweep of P3P hypotheses is the cheaper
    // equivalent, and the ratio bounds are COLMAP's.
    int min_model_size = 10;           // COLMAP's default; smaller -> retry the seed
    // Re-decide planar-or-panoramic on a seed candidate's own inliers, rather
    // than taking verification's verdict (`config`) as it stands.
    //
    // It looks redundant -- only pairs verification labelled `Uncalibrated`
    // are ever offered as seeds (initializeAttempt filters on it) -- and it is
    // ~90% of the seed search, which was a third of the atom phase. It is not
    // redundant. Verification judges the *putative* matches; this judges the
    // inliers that survived, and the two disagree often enough to matter: over
    // five captures, turning it off cost 2.2 mean AUC@10 and saved nothing
    // overall (a 1322-image capture fell 9.3 points, an 896-image one 2.3,
    // while the atom-phase time it saved came back downstream).
    bool seed_homography = true;
    // Stop retrying seeds once a model is both >= min_model_size and covers
    // this fraction of the images. Below that the model is "a" reconstruction
    // but not "the" reconstruction, and another seed is usually worth the time.
    double min_model_fraction = 0.5;
    int max_init_trials = 8;           // seed attempts before keeping the best
    // Multiple models (D41). A capture that does not form one connected view
    // graph -- two ends of a building with nothing joining them, a sequence
    // broken by a featureless corridor -- yields several reconstructions, and
    // there is no correct way to fuse them without knowing the transform
    // between them. COLMAP's answer is to emit them all as sparse/0, sparse/1,
    // ... for a later merge step, and this matches it:
    //   * the primary model is still the best of max_init_trials seed attempts
    //     (D19) -- unchanged, so a scene that reconstructs as one model behaves
    //     exactly as before;
    //   * afterwards, seeds are searched among images no kept model registered
    //     (COLMAP FindFirstInitialImage's num_registrations == 0 rule) and each
    //     resulting model is kept if it brings min_model_size images no kept
    //     model reached;
    //   * a sub-model may re-register images an earlier model already holds --
    //     that overlap is what a later merge aligns on -- for as long as it is
    //     still finding images nothing holds (max_model_overlap and
    //     model_overlap_ratio below).
    // max_num_models 1 restores single-model output.
    int max_num_models = 50;           // COLMAP's default
    // What a growth pass may take from models already kept. COLMAP stops at an
    // absolute count because it never merges two models, so everything a second
    // model re-registers is waste. Here it is the opposite: overlap is the only
    // evidence a merge has, and a component cut off from its neighbour the
    // moment it touches it can neither cover its own territory nor align with
    // anything (D66). So the count is a floor -- what a Sim(3) needs -- and past
    // it a pass earns one shared image for every `model_overlap_ratio` images
    // it finds that nothing else holds. Ratio 0 restores COLMAP's rule.
    //
    // Measured on a 7620-image capture, where this rule fired 17 times and the
    // sub-models it stopped averaged 100 images against a region several
    // hundred wide.
    int max_model_overlap = 20;        // COLMAP's default
    double model_overlap_ratio = 1.0;
    // Total seed attempts the further-models search may spend, counting the
    // ones discarded for being under min_model_size (COLMAP's init_num_trials,
    // same role and same default). Without it a dataset whose leftovers are
    // dust keeps seeding two-image models until the candidate pair list runs
    // out, which on a 2000-image scene is tens of thousands of attempts.
    int max_model_trials = 20;  // 200
    int focal_search_samples = 15;     // 0 disables the search
    double min_focal_ratio = 0.1, max_focal_ratio = 10.0;
    // Focal bootstrap (D48), for the captures where bundle adjustment cannot
    // recover the focal from the 1.2*max_dim guess: rotation-degenerate motion
    // (a dashcam, a dolly, a rail scan) and genuinely wide lenses. See
    // bootstrapFocalLength. 0 = off; the descent usually stops after 1-2.
    int focal_trials = 5;
    // Relative gain in mutually consistent observations that justifies moving
    // the focal. The guess is at least a *consistent* place to start and a young
    // model's observation count is a noisy statistic, so a hypothesis a few
    // percent ahead of it has shown nothing. Measured separations are far
    // larger on a few real-world datasets.
    double focal_min_gain = 0.15;
    size_t focal_model_size = 20;      // images per trial model
    // Reported, not a gate: the orientation spread below which the focal is a
    // free parameter of the reconstruction, so a bad one leaves no trace in the
    // residual. A straight KITTI drive spans 8.5 deg over 114 frames; the
    // tightest ordinary capture measured (mip-NeRF 360 garden's first 20 images,
    // one corner of an object orbit) spans 32.
    double focal_max_rot_spread_deg = 15.0;
    // Global-refinement cadence and image filtering (D36; D38). COLMAP's
    // trigger ratio, kept: D37's 1.25 measured fine on easy sets but cost
    // registration + pose accuracy on a real-world dataset -- fewer refine rounds
    // means fewer retriangulation passes, exactly the machinery D36 added for
    // such sets. Speed comes from convergence-adaptive iterations + the
    // persistent solver instead (D38).
    double ba_growth_ratio = 1.1;      // COLMAP ba_global_images_ratio
    int ba_max_refinements = 5;        // final pass; growth passes use 2
    // LM cap of a final pass holding absolute centre factors: COLMAP's
    // ba_global_max_num_iterations. At 25, both final solves of a canopy drone capture under
    // --metric-gps full stopped at the cap with the damping still at its floor.
    int ba_final_prior_max_iters = 50;
    // ... and the gradient_tolerance COLMAP sets beside it (Ceres' max-norm test, in metres).
    double ba_final_prior_gradient_tol = 1.0;
    double ba_refine_change = 0.0005;  // stop when changed-obs fraction is below
    // Growth-phase BAs stop when relative cost improvement stays below
    // ba_growth_rtol for ba_growth_patience accepted steps (D38): iteration
    // count adapts to convergence -- a shaky young model keeps iterating, a
    // converged large one stops after a few -- replacing D37's fixed
    // iteration cap, which starved exactly the models that still needed work.
    // Final passes keep the solver's tight defaults. 0 = solver default.
    double ba_growth_rtol = 1e-4;
    int ba_growth_patience = 5;
    // Whether the *final* refinement is one of those tight passes. It is for a
    // mapper that owns the answer. It is not for a bottom-up atom: the model it
    // finishes is re-solved jointly the moment the atom phase ends, and again at
    // every merge level above it, so converging a forty-image model to the
    // solver's full tolerance is work thrown away three times over.
    bool ba_final_tight = true;
    // Reprojection acceptance for retriangulation/track completion, as a
    // fraction of max_reproj_error (the churn hysteresis); 0 disables the
    // retriangulation pass entirely.
    double retri_scale = 0.75;
    // Track fusion added 13 registered images and 2.4 AUC@5 on a 1146-image capture.
    // tracks.merge_max_track bounds its union length independently of seam welding.
    bool merge_tracks = true;
    // A verified pair with seam_min_matches matches, of which the finished model explains
    // fewer than this fraction by a shared 3D point, is a seam candidate; Mapper::openSeams
    // has the rest of the rule. A canopy drone capture's seam read 0.015-0.15 against a p01 of 0.43. 0 = off.
    double seam_weld_frac = 0.25;
    int seam_min_matches = 100;
    // Shared points for two images to count as neighbours in openSeams' covisibility test.
    // 10 and 20 flag the same pairs on a canopy drone capture, a power-corridor capture and the Osmo clip; 40 adds 7
    // false seams on a sparse power-corridor model.
    int seam_covis_min = 20;
    // Image ids are a capture order within a folder (what --pairs sequential assumes);
    // a declared sequence is one regardless. Without either, openSeams uses no order.
    bool seam_order_by_name = false;
    // The block scale check (map/BlockScale.h): a chain that shrinks or stretches by a few
    // percent stays inside gpsCheck's gate (a canopy drone capture's west chain, 6.7 % over 100 frames), so
    // it is read against the GPS over 60-150 m; past threshold it asks for a BA (gpsScaleCheck).
    double gps_scale_band = 1.0;
    // Auditing an assembled model (D44). An image is put back only when the
    // structure it did *not* bring supports a competing pose: one that clears
    // the registration gates, explains `audit_alternative_factor` times as
    // many of those correspondences as the current pose does, and points
    // somewhere else. The evidence floor keeps the test off images the model
    // barely sees, where a lucky RANSAC on 20 stray correspondences would
    // otherwise unseat a perfectly good pose.
    int audit_min_evidence = 40;
    int audit_min_alternative = 25;
    double audit_alternative_factor = 3.0;
    double audit_suspect_factor = 1.5;   // ... of an image its camera track calls out of place
    double audit_min_rotation_deg = 5.0;
    // ... or a camera-center shift of this fraction of the model's own scale
    // (the RMS spread of its camera centers), which is what catches an image
    // that kept its orientation and moved.
    double audit_min_shift_frac = 0.01;
    int audit_ransac_trials = 1000;
    int min_image_points = 5;          // de-register images that fall below this
    // Distortion that moves the picture by more than this RMS fraction of each
    // point's radius from where it started is reset (sanitizeCameras, lensDeviation).
    double max_lens_deviation = 0.20;
    CamModel camera_model = CamModel::Radial;  // distortion model for new cameras (D29)
    // Starting intrinsics per camera id, built by sfm/core/CameraSetup.h from
    // --camera-model / --focal / EXIF (D46). A camera with no entry here falls
    // back to Camera::defaultFor(focal, camera_model), the old behaviour, so
    // the self-tests and any library caller are unaffected.
    std::map<uint32_t, Camera> initial_cameras;
    // Cameras whose focal came from a *per-group* prior (EXIF, or a --focal
    // that named the group) rather than a guess. The registration focal sweep
    // leaves these alone; a dataset-wide --focal is not in here, deliberately,
    // because it says nothing about which group it describes (D45/D46).
    std::set<uint32_t> known_focal_cameras;
    // Cameras whose focal was *supplied* -- a per-group prior, EXIF, or a
    // dataset-wide --focal (CameraSetup::focal_given). Superset of the above.
    // The focal bootstrap only searches cameras outside it: a supplied focal may
    // be worth refining, but it is never worth replacing with a guess (D48).
    std::set<uint32_t> given_focal_cameras;
    // Cameras given as exact (CameraSetup::held): their intrinsics are held.
    std::set<uint32_t> held_cameras;
    // Cameras whose focal the two-view stage *measured* (D53's epipolar vote,
    // or the fisheye peripheral-inlier search). Not a prior in the sense above:
    // the bootstrap still builds its probe model, because the probe's bundle
    // adjustment refines the value and a refined measurement beats a raw one.
    // What it does skip is the halving ladder, which exists to escape a guess
    // that is wrong by a factor and has nothing to offer a measurement.
    std::set<uint32_t> measured_focal_cameras;
    std::string ba_loss = "huber";     // robust loss for mapping-time BA (D36)
    // Linear solver for the reduced camera system; see BundleOptions::solver.
    std::string ba_solver = "auto";
    double ba_loss_param = 2.0;        // Huber delta / Cauchy c, in extraction px
    // Let BA move each camera's principal point off the image centre. Off, as
    // in COLMAP: it is nearly the same parameter as a camera rotation, so on a
    // rig its per-group drift lands in the relative orientation of the lenses
    // (D50). See BundleOptions::refine_principal_point.
    bool refine_principal_point = false;
    // Release it for one global bundle adjustment at the very end, when the
    // model is complete -- COLMAP's documented advice, and a different question
    // from refining it *during* reconstruction (D51). `Mapper::polish` is what
    // runs it; the CLI drives that, not the mapper's own loop.
    size_t pp_min_images = 20;   // ... for groups with at least this many images
    // Let BA move the distortion coefficients during reconstruction. On, as in
    // COLMAP; off holds them at the camera setup's value -- zero, or what
    // --distortion gave them -- and leaves them to the finishing pass (D72).
    bool refine_extra_params = true;
    // Scalar the solver computes in (sfm/ba/README.md "Scalar configs"). "df"
    // is an fp32 pair with a ~49-bit significand, which on hardware whose fp64
    // rate is a small fraction of its fp32 rate -- every consumer card -- can be
    // the faster way to the same answer.
    std::string ba_real = "double";
    // Growth/merge-tree scalar: fp32 saved 25-35% mapping time but lost mean
    // AUC@10 by 2.7/1.4 points on 379/896-image captures (src/sfm/README.md).
    // fp64 reduces numerical variation; it does not make mapping deterministic.
    std::string ba_real_coarse = "double";
    int device = -1;
    // Canonical uuid:<hex>; every BA this mapper runs carries it. "" = shared
    // precedence.
    std::string device_selector;
    // Host worker threads for the passes that fan out over points
    // (filterPoints) and for a bundle adjustment that runs on the host.
    // 0 = hardware_threads().
    int threads = 0;
    bool verbose = true;
    // Whether this mapper speaks for the run: it writes the snapshot a front
    // end draws and counts its registrations towards the bar. False for an
    // atom's private mapper, which is neither (sfm/map/Atoms.h).
    bool report_progress = true;
    // Rigs (sfm/core/Rig.h). `use_rigs` off ignores the table entirely;
    // `refine_rigs` off holds every member extrinsic at its calibration.
    bool use_rigs = true;
    bool refine_rigs = true;
    // Register a rig-mate on the rig's word alone when it has too few 2D-3D
    // correspondences to be judged: a lens on the sky or the operator gets its
    // pose from the frame, which is the coverage a rig is for.
    bool rig_complete_blind = true;
    RigCalibOptions rig_calib;
    // Sequences (sfm/core/Sequence.h, D79): two images this many positions
    // apart along one are neighbours, and a neighbour's correspondences are
    // trusted before the rest of the model's. The matcher's `--overlap`.
    int sequence_window = 2;
    // Sensor priors (sfm/core/PriorSource.h): a registration turned more than
    // this (or three sigma of the prior) off what a placed neighbour and the
    // gyro predict is re-solved with the rotation fixed, or refused.
    bool use_priors = true;
    double prior_rot_tol_deg = 2.0;
    // A directory the correspondence graph may be spilled to once built
    // (CorrespondenceGraph::spill) when it passes 256 MB; "" keeps it in memory.
    std::string spill_dir;
};

class Mapper {
public:
    // `camera_ids[i]` is the (1-based) camera image i belongs to (empty = one
    // shared camera, D17). `rigs` (sfm/core/Rig.h) and `seqs` (sfm/core/Sequence.h)
    // are optional, must outlive the mapper, and number images as this database does.
    Mapper(const MatchesDatabase& db, const std::vector<FeatureSet>& feats, MapperOptions opt,
           std::vector<uint32_t> camera_ids = {}, const RigTable* rigs = nullptr,
           const SequenceTable* seqs = nullptr, PriorSource* priors = nullptr)
        : db_(db), feats_(feats), opt_(opt), cam_ids_(std::move(camera_ids)),
          rigs_(rigs && !rigs->empty() && opt.use_rigs ? rigs : nullptr),
          seq_(seqs && !seqs->empty() ? seqs : nullptr),
          priors_(priors && opt.use_priors ? priors : nullptr) {
        opt_.tracks.readExperiments();
        opt_.seed_essential = experimentInt("SFM_SEED_ESSENTIAL", opt_.seed_essential, 3);
    }

    const RigTable* rigs() const { return rigs_; }
    const SequenceTable* sequences() const { return seq_; }
    PriorSource* priors() const { return priors_; }

    // What the sensors did over the run, for the summary line.
    struct PriorStats {
        uint32_t corrected = 0;   // registrations re-solved with the gyro's rotation
        uint32_t refused = 0;     // ... refused because that found nothing
        uint32_t vouched = 0;     // audits the neighbours' rotation settled
        uint32_t seeds = 0;       // seed pairs posed with the gyro's rotation
        size_t rotations = 0, ups = 0, centres = 0;   // factors in the last solve
        uint32_t gps_checked = 0;  // registrations measured against the GPS fit
        uint32_t gps_refused = 0;  // registrations refused as far off the GPS
        uint32_t gps_out = 0;      // registrations beyond the GPS fit's radius
        uint32_t gps_ba = 0;       // global BAs a run of those asked for
        uint32_t gps_scale_ba = 0; // ... of which the block scale check asked for
        uint32_t gps_scale_end = 0; // ... of which the end-of-growth test asked for
        uint32_t gps_latched = 0;  // models that dropped their GPS frame (latchGps)
        uint32_t level_checked = 0; // registrations measured against the level frame
        uint32_t level_refused = 0; // ... refused as tilted past its tolerance
        double level_tol = 0;       // degrees, that tolerance at the last check
        bool level_latched = false; // level prior switched off for the run
        // `post` is filled only on the flat path (checkedRefine -> bssAfterBa). A request
        // growByPnP raises during assembly stays NaN: that model's BA is the caller's later
        // joint solve, not one this struct's owner ever runs.
        struct ScaleRequest {
            uint32_t check = 0, img = 0;
            bool end = false;
            int side = 0, l = 0;
            double x[3] = {NAN, NAN, NAN};      // the firing side, at the request
            double post[3] = {NAN, NAN, NAN};   // ... after the bundle adjustment that follows
        };
        std::vector<ScaleRequest> scale_requests;
        double gps_gate = 0;       // metres, the radius at the last check
    };
    PriorStats priorStats() const {
        PriorStats st = prior_stats_;
        st.vouched = prior_vouched_.load();
        st.seeds = prior_seeds_.load();
        return st;
    }

    // All reconstructions the dataset supports, largest first (by 3D point
    // count -- COLMAP's ReconstructionManager::Write ordering, so models[0] is
    // what lands in sparse/0). Never empty in practice: a dataset that seeds at
    // all yields at least one model, and one that does not yields a single
    // empty reconstruction so callers have something to report on.
    std::vector<Reconstruction> run(bool wall_budget = true) {
        const ProfClock prof_wall;
        const auto prof_begin = g_map_prof.capture();
        ensureSetup();
        std::vector<Reconstruction> models;

        // ---- phase 1: the primary model, best of max_init_trials seeds ----
        // A reconstruction is only as good as its seed: the densest verified
        // pair can sit in a small corner of the view graph, and then the model
        // stops after a handful of images with no way to notice. COLMAP's
        // answer is to discard a model smaller than `min_model_size` and start
        // again from the next candidate seed; we keep the largest attempt (D19)
        // -- and, since D41, *all* the attempts, because on a fragmented
        // capture the rejected ones are exactly the other components. They are
        // admitted below rather than rebuilt from scratch.
        // Before anything is built on it: is the focal something this capture
        // can actually determine? (D48; a no-op unless it cannot.)
        bootstrapFocalLength();

        std::vector<Reconstruction> attempts;
        size_t seed_from = 0;
        seeded_.clear();  // seed blocking is a device of this loop alone (D58)
        for (int attempt = 0; attempt < std::max(1, opt_.max_init_trials); attempt++) {
            cancel::check();
            resetModel();
            const bool seeded = initialize(seed_from);
            if (!seeded) {
                if (opt_.verbose && attempt == 0) reportInitFailure();
                break;
            }
            globalRefine(false);  // COLMAP's two-view BA before any growth
            grow();
            uint32_t reg = rec_.numRegistered();
            if (reg) {
                attempts.push_back(snapshotModel());
                if (opt_.seed_blocking) blockSeeds(attempts.back());
            }
            const uint32_t enough = (uint32_t)std::max(
                (double)opt_.min_model_size, opt_.min_model_fraction * allowedCount());
            if (reg >= enough) break;
            if (opt_.verbose)
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_model_too_small,
                         {(long long)reg, (long long)enough, (long long)seededImages()});
        }
        seeded_.clear();
        if (attempts.empty()) {
            // Nothing seeded at all. Hand back one empty reconstruction so the
            // caller has a model to report on, as before D41.
            resetModel();
            models.push_back(snapshotModel());
            return finishRun(models, prof_wall, prof_begin, wall_budget);
        }

        // Largest attempt first, so the primary model is the one D19 would have
        // returned; each further attempt is admitted only if it brings images the
        // ones before it did not. Seeds land in the same component all the time,
        // and writing three views of one component as three models would be worse
        // than useless -- but an attempt that *overlaps* one already kept and
        // still covers new ground is the other half of a capture, not a copy of
        // this one, and admitModel keeps it (D66).
        std::stable_sort(attempts.begin(), attempts.end(),
                         [](const Reconstruction& a, const Reconstruction& b) {
                             return a.numRegistered() > b.numRegistered();
                         });
        for (size_t i = 0; i < attempts.size(); i++) {
            if ((int)models.size() >= std::max(1, opt_.max_num_models)) break;
            std::string why;
            if (i > 0 && !admitModel(attempts[i], why)) {
                if (opt_.verbose)
                    slog::diag(slog::Tag::Map, "[map] seed attempt discarded: %s", why.c_str());
                continue;
            }
            claimImages(attempts[i]);
            recordCameras(attempts[i]);
            models.push_back(std::move(attempts[i]));
        }

        // ---- phase 2: further models from whatever is still unclaimed ----
        // Seeds come only from images no kept model registered, so this does
        // nothing at all when the primary model covers the dataset -- a
        // single-component capture takes the pre-D41 path exactly.
        seedFurtherModels(models);
        return finishRun(models, prof_wall, prof_begin, wall_budget);
    }

    // ---- the engine, driven from outside (D44) ----------------------------
    //
    // run() is one policy over these; the assembler (sfm/map/Assemble.h) is
    // another, and a bottom-up hierarchical mapper would be a third. They all
    // need the same three operations on an *existing* model, which is why they
    // are public: keep growing it, refine it, or look for more models beside
    // it. Every one of them starts by adopting the model into `rec_`, so the
    // mapper never has to have built it itself -- it may equally have come off
    // disk or out of a merge.

    struct GrowStats {
        uint32_t before = 0, after = 0;
        uint32_t registered = 0;   // images this pass brought in
        bool refined = false;      // whether a final refinement ran
    };

    // Adopt `m` and keep registering into it until nothing else fits. An image
    // another model holds is a legitimate target here -- the overlap it creates
    // is what lets the two models merge afterwards (D43) -- bounded by
    // `overlapBudget`, so the pass may keep taking them while it is still
    // finding images of its own. Pass the other models in `others` to get that
    // bound; with `others` empty the pass is unbounded, and on a fragmented
    // capture that means every model re-registers the whole dataset before the
    // redundant ones are dropped again, which is several full reconstructions'
    // worth of work for nothing.
    //
    // A pass that registers nothing returns `m` untouched -- not a re-refined
    // copy of it. That is what makes the manager's grow round free on a
    // dataset it cannot help: no BA runs, no numbers move.
    // `max_reg` caps the size the model may reach (0 = grow until nothing
    // registers). The overlap bound above only limits images *another model*
    // holds; images nothing covers are unbounded, so a model beside a large
    // uncovered region grows into all of it. That is a full reconstruction, and
    // a caller that wanted a bridge rather than a reconstruction needs to say
    // so.
    Reconstruction continueFrom(const Reconstruction& m, GrowStats* out = nullptr,
                                const std::vector<const Reconstruction*>& others = {},
                                uint32_t max_reg = 0) {
        ensureSetup();
        resetModel();
        adopt(m);
        fitGpsFrame();
        model_count_.clear();
        for (const Reconstruction* o : others)
            if (o != &m) claimImages(*o);
        rebuildScores();
        GrowStats st;
        st.before = rec_.numRegistered();
        st.registered = growLoop(max_reg);
        st.after = rec_.numRegistered();
        if (out) *out = st;
        if (!st.registered) return m;
        st.refined = true;
        checkedRefine(true);
        if (out) {
            out->refined = true;
            out->after = rec_.numRegistered();
        }
        return snapshotModel();
    }

    // ---- a model from poses something else supplied ------------------------

    // How far the supplied poses may have drifted: each step a random-walk
    // error of `step` of its length, plus `rate` of the path between two places.
    struct SeedDrift {
        double step = 0.03, rate = 0.004;
        // > 0: the poses are metres with +Z up, and their height wanders this
        // many metres per root metre walked, plus `up_rate` of the height climbed.
        double up_step = 0, up_rate = 0;
        // > 0: the most a tie may turn an image by, degrees. A round room is
        // the same place at every heading, and its ties turned a floor 20.
        double turn_deg = 0;
        // > 0: radians a step's rotation may be off, where a gyro held it: the
        // default lets a 3000-step path turn 12 degrees end to end for nothing.
        double step_rot = 0;
        // Images that begin a path of their own, laid beside the one before
        // (alignLevel): the step into each is free by this much, level and up.
        std::set<uint32_t> joins;
        double join_pos = 1.5, join_up = 0.7;
        // > 0: the poses' unit wanders (a camera-only track): by this share a
        // step, and freely across a join. Loops are then closed before the
        // first solve, which poses a fifth out of scale would bend.
        double scale_step = 0;
    };
    // What the last seedFromPoses() left: ties its loop closing took, and
    // those still open at the end (structure the path holds twice).
    struct SeedLoops {
        size_t closed = 0, open = 0;
        bool undone = false;
        double shift = 0;   // how far the last ties looked at asked their images to move, the median
    };
    const SeedLoops& seedLoops() const { return seed_loops_; }

    // Every image placed where a camera track (or an earlier model) says, the
    // matches between them triangulated, the whole refined -- from four times
    // the reprojection tolerance down: a tracked pose is pixels off, not a search.
    Reconstruction seedFromPoses(const std::vector<std::pair<uint32_t, Pose>>& poses) {
        return seedFromPoses(poses, SeedDrift());
    }
    // How far a seedFromPoses() call has got, 0 to 1: it places every image at
    // once and then solves for minutes, so the count of images says nothing.
    void onSeedProgress(std::function<void(double)> f) { seed_progress_ = std::move(f); }
    Reconstruction seedFromPoses(const std::vector<std::pair<uint32_t, Pose>>& poses,
                                 const SeedDrift& drift) {
        ensureSetup();
        resetModel();
        if (held_.size() != db_.images.size()) held_.assign(db_.images.size(), 0);
        closed_ties_.clear();
        seeding_ = true;
        for (const auto& p : poses) {
            Image& im = rec_.images.at(p.first);
            im.pose = p.second;
            im.registered = true;
            held_[p.first] = 1;
        }
        seedRigsFromPoses();
        fitGpsFrame();
        rebuildScores();
        // The cameras are where they will roughly stay: shown before the
        // minutes of solving that follow, in which no image is "placed".
        publishModel(true);
        seedStep(0.02);
        seed_loops_ = SeedLoops();
        const double tol = opt_.max_reproj_error;
        // Supplied poses drift: where the path came back, two passes hold the
        // same place twice. Closed before the tolerance tightens; a pass that
        // leaves as much open as it found is undone.
        auto asking = [](const std::vector<LoopTie>& ties) {
            std::vector<double> off;   // how far each tie puts its image from where it stands
            for (const LoopTie& t : ties) off.push_back(t.shift.norm());
            return medianOf(std::move(off));
        };
        auto close = [&](std::vector<LoopTie> ties, int passes, bool refine) {
            double asked = 0;
            for (int pass = 0; pass < passes && !ties.empty(); pass++) {
                Snapshot snap = takeSnapshot();
                const double off_before = asking(ties);
                const size_t closed_before = closed_ties_.size();
                if (!closeLoops(poses, ties, drift)) break;
                // Ties that ask twice what the last ones did, after those were
                // met: a path the matches cannot make sense of, and no pass
                // will. One clip turning on the spot went 26, 393, 2,234.
                if (drift.scale_step > 0 && asked > 0 && seed_loops_.shift > 2 * asked) {
                    restoreSnapshot(snap);
                    closed_ties_.resize(closed_before);
                    scale_cache_ = 0;
                    rebuildScores();
                    seed_loops_.undone = true;
                    break;
                }
                asked = seed_loops_.shift;
                completeAndRetriangulate();
                if (refine) globalRefine(false);
                publishModel(true);
                seedStep(0.35 + 0.08 * (pass + 1));
                std::vector<LoopTie> left = loopTies(tol);
                // A path in pieces closes join by join, and each one closed
                // shows the next: only a pass that leaves half as many again
                // is undone there.
                const double off_left = asking(left);
                // More ties asking less are lanes closing up, not a failure.
                const bool nearer = drift.scale_step > 0 && off_left < 0.5 * off_before;
                if (left.size() * 10 >= ties.size() * (drift.scale_step > 0 ? 15 : 7) && !nearer) {
                    if (opt_.verbose)
                        slog::diag(slog::Tag::Map, "[loop] %zu tie(s) open after relaxing %zu, %.3g off against %.3g: undone",
                                   left.size(), ties.size(), off_left, off_before);
                    restoreSnapshot(snap);
                    closed_ties_.resize(closed_before);
                    scale_cache_ = 0;
                    rebuildScores();
                    seed_loops_.undone = true;
                    break;
                }
                ties.swap(left);
            }
            seed_loops_.closed = closed_ties_.size();
        };
        try {
            // A path that wanders is solved loose alone, its loops closed
            // without a solve each: what is built on it solves it tight, and
            // 19 solves a stretch were slower than registering image by image.
            const bool quick = drift.scale_step > 0;
            for (double loosen : {4.0, 2.0, 1.0}) {
                if (quick && loosen != 4.0) continue;
                opt_.max_reproj_error = tol * loosen;
                completeAndRetriangulate();
                publishModel(true);
                seedStep(loosen == 4.0 ? 0.12 : loosen == 2.0 ? 0.62 : 0.8);
                if (quick) close(loopTies(tol), 6, false);
                globalRefine(loosen == 1.0);
                publishModel(true);
                seedStep(quick ? 0.8 : loosen == 4.0 ? 0.35 : loosen == 2.0 ? 0.75 : 1.0);
                if (loosen == 4.0 && !seed_loops_.undone) close(loopTies(tol), 3, true);
                // How much of a path that wanders is still held twice: a tenth
                // of its places, and it is refused (sfm/map/PathSeed.h).
                if (quick) seed_loops_.open = loopTies(tol).size();
            }
            seedStep(1.0);
        } catch (...) {
            opt_.max_reproj_error = tol;
            seeding_ = false;
            throw;
        }
        opt_.max_reproj_error = tol;
        seeding_ = false;
        return snapshotModel();
    }

    // An image whose unexplained matches reach structure built elsewhere in
    // the model: the pose that structure gives it, relative to the image
    // most of it was seen through.
    struct LoopTie {
        uint32_t img = 0, anchor = 0;
        Mat3 R_rel = mat3Identity();   // camera(img) <- camera(anchor)
        Vec3 step{0, 0, 0};            // img's centre in the anchor's camera frame
        Vec3 shift{0, 0, 0};           // how far that is from where img stands, world
        double depth = 0;              // median distance to the tying points
        int inliers = 0;
    };

    bool loopTie(uint32_t img, double tol_px, LoopTie& out) const {
        std::vector<Vec3> X, br;
        std::vector<uint32_t> via;
        const Image& im = rec_.images.at(img);
        for (uint32_t f = 0; f < feats_[img].count(); f++) {
            const uint64_t own = im.point3D_ids[f];
            for (const Correspondence& c : graph_.at(img, f)) {
                if (c.image_id == img) continue;
                const Image& oi = rec_.images.at(c.image_id);
                if (!oi.registered) continue;
                const uint64_t pid = oi.point3D_ids[c.feature_idx];
                if (pid == kInvalidPoint3D || pid == own) continue;
                auto pt = rec_.points3D.find(pid);
                if (pt == rec_.points3D.end()) continue;
                X.push_back(pt->second.xyz);
                br.push_back(bearing(img, f));
                via.push_back(c.image_id);
                break;
            }
        }
        const int n = (int)X.size();
        if (n < kLoopMinInliers) return false;
        const double thr = camOf(img).errRad(tol_px);
        int cur = 0;
        for (int k = 0; k < n; k++) cur += pnpResidualSq(im.pose, X[k], br[k]) < thr * thr ? 1 : 0;
        // Mostly explained where it stands: nothing is open here.
        if (2 * cur >= n) return false;
        const PnPResult r = ransacPnP(X, br, camOf(img).focal(), camOf(img).errPx(tol_px), img, 500);
        if (!r.success || r.num_inliers < kLoopMinInliers || r.num_inliers < 2 * cur) return false;
        std::unordered_map<uint32_t, int> votes;
        std::vector<double> dist;
        const Vec3 c_new = cameraCenter(r.pose);
        for (int k = 0; k < n; k++) {
            if (!r.inlier_mask[k]) continue;
            votes[via[(size_t)k]]++;
            dist.push_back((X[(size_t)k] - c_new).norm());
        }
        out.img = img;
        out.inliers = r.num_inliers;
        int best = 0;
        for (const auto& kv : votes)
            if (kv.second > best || (kv.second == best && kv.first < out.anchor)) {
                best = kv.second;
                out.anchor = kv.first;
            }
        const Pose& a = rec_.images.at(out.anchor).pose;
        out.R_rel = mul(r.pose.R, transpose(a.R));
        out.step = mul(a.R, c_new - cameraCenter(a));
        out.shift = c_new - cameraCenter(im.pose);
        out.depth = medianOf(std::move(dist));
        return true;
    }

    std::vector<LoopTie> loopTies(double tol_px) {
        std::vector<uint32_t> imgs;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) imgs.push_back(kv.first);
        std::vector<LoopTie> found(imgs.size());
        std::vector<char> ok(imgs.size(), 0);
        parallelFor(imgs.size(), 4, [&](size_t lo, size_t hi, std::vector<uint8_t>&) {
            for (size_t i = lo; i < hi; i++) ok[i] = loopTie(imgs[i], tol_px, found[i]) ? 1 : 0;
        });
        std::vector<LoopTie> out;
        for (size_t i = 0; i < imgs.size(); i++)
            if (ok[i]) out.push_back(found[i]);
        return out;
    }

    // The path relaxed onto its ties (sfm/map/PoseChain.h): `order` is the path,
    // a rig frame one node. The points go -- the poses moved under them -- and
    // the caller triangulates again. False when nothing was taken.
    bool closeLoops(const std::vector<std::pair<uint32_t, Pose>>& order,
                    const std::vector<LoopTie>& ties, const SeedDrift& drift) {
        if (ties.size() < kLoopMinTies) return false;
        std::vector<uint32_t> node_of(db_.images.size(), ~0u);
        std::vector<ChainNode> nodes;
        std::vector<uint8_t> joint;   // per step: it crosses from one path to the next
        std::pair<int64_t, int64_t> last_key{-1, -1};
        bool crossing = false;
        for (const auto& o : order) {
            crossing = crossing || drift.joins.count(o.first) > 0;
            const Image& im = rec_.images.at(o.first);
            if (!im.registered) continue;
            const RigSlot sl = rigs_ ? rigs_->slot(o.first) : RigSlot{};
            const std::pair<int64_t, int64_t> key =
                sl.valid() ? std::make_pair((int64_t)sl.rig, (int64_t)sl.frame)
                           : std::make_pair((int64_t)-2, (int64_t)o.first);
            if (nodes.empty() || key != last_key) {
                if (!nodes.empty()) joint.push_back(crossing ? 1 : 0);
                crossing = false;
                nodes.push_back({transpose(im.pose.R), cameraCenter(im.pose)});
                last_key = key;
            }
            node_of[o.first] = (uint32_t)nodes.size() - 1;
        }
        // A tie between two images, restated between their nodes.
        std::vector<ChainTie> chain;
        std::vector<uint32_t> tie_of;
        std::vector<double> shift, climb;
        size_t turned = 0;   // ties that asked for more of a turn than the poses can be out by
        for (size_t i = 0; i < ties.size(); i++) {
            const LoopTie& t = ties[i];
            const uint32_t a = node_of[t.anchor], b = node_of[t.img];
            if (a == ~0u || b == ~0u || a == b) continue;
            const Image& ia = rec_.images.at(t.anchor);
            const Image& ib = rec_.images.at(t.img);
            const Mat3 Qa = transpose(ia.pose.R), Qb = transpose(ib.pose.R);
            const Mat3 Qb_tied = mul(Qa, transpose(t.R_rel));
            const Mat3 turn = mul(Qb_tied, transpose(Qb));   // world, what b's node must turn by
            if (drift.turn_deg > 0 && so3Log(turn).norm() > drift.turn_deg * M_PI / 180.0) {
                turned++;
                continue;
            }
            const Vec3 c_tied = cameraCenter(ia.pose) + mul(Qa, t.step);
            const Vec3 node_tied = c_tied + mul(turn, nodes[b].p - cameraCenter(ib.pose));
            ChainTie ct;
            ct.a = a;
            ct.b = b;
            ct.Q_ab = mul(transpose(nodes[a].Q), mul(turn, nodes[b].Q));
            ct.step = mul(transpose(nodes[a].Q), node_tied - nodes[a].p);
            ct.sigma_rot = 0.5 * M_PI / 180.0;
            ct.sigma_pos = std::max(0.02 * t.depth, 1e-9);
            chain.push_back(ct);
            tie_of.push_back((uint32_t)i);
            shift.push_back((node_tied - nodes[b].p).norm());
            climb.push_back(std::fabs(node_tied.z - nodes[b].p.z));
        }
        if (chain.size() < kLoopMinTies) return false;
        seed_loops_.shift = medianOf(shift);
        // A tie may ask only for what drift between its two places could have
        // done: the same corridor a floor away is metres off after a short walk.
        ChainOptions co;
        co.step_pos_frac = drift.step;
        co.step_scale = drift.scale_step;
        if (drift.step_rot > 0) co.step_rot_sigma = drift.step_rot;
        std::vector<double> steps;
        for (size_t k = 0; k + 1 < nodes.size(); k++) steps.push_back((nodes[k + 1].p - nodes[k].p).norm());
        // The least a step may be off: the share `drift.step` of an ordinary one.
        co.step_pos_floor = std::min(0.05, 2.0 * drift.step) * medianOf(steps);
        std::vector<double> step_sigma;
        for (double d : steps) step_sigma.push_back(std::max(co.step_pos_frac * d, co.step_pos_floor));
        for (size_t k = 0; k < joint.size(); k++)
            if (joint[k]) step_sigma[k] = drift.join_pos;
        co.joint = &joint;
        co.joint_pos = drift.join_pos;
        if (drift.scale_step > 0) {
            // A map started again in place: its scale is anybody's, and its
            // heading only as good as a turn read off features in a blur.
            co.joint_scale = 1e3;
            co.joint_rot = 0.5;
        }
        std::vector<uint32_t> from, to;
        std::vector<std::pair<uint32_t, uint32_t>> closed;
        for (const ChainTie& ct : chain) {
            from.push_back(ct.a);
            to.push_back(ct.b);
        }
        for (const auto& c : closed_ties_)
            if (node_of[c.first] != ~0u && node_of[c.second] != ~0u)
                closed.emplace_back(node_of[c.first], node_of[c.second]);
        double tie_sigma = 0;
        for (const ChainTie& ct : chain) tie_sigma += ct.sigma_pos / (double)chain.size();
        const std::vector<double> allowed =
            chainDrift(nodes, step_sigma, closed, 2.0 * tie_sigma, drift.rate, from, to);
        // Height is held by gravity and wanders far less than the plan does:
        // what tells the same corridor a floor up from a real return.
        std::vector<double> allowed_up;
        if (drift.up_step > 0) {
            std::vector<double> up_sigma, rise;
            for (double d : steps) up_sigma.push_back(drift.up_step * std::sqrt(d));
            for (size_t k = 0; k + 1 < nodes.size(); k++)
                rise.push_back(joint[k] ? 0.0 : std::fabs(nodes[k + 1].p.z - nodes[k].p.z));
            for (size_t k = 0; k < joint.size(); k++)
                if (joint[k]) up_sigma[k] = drift.join_up;
            allowed_up = chainDrift(nodes, up_sigma, closed, 2.0 * tie_sigma, drift.up_rate, from,
                                    to, &rise);
        }
        std::vector<ChainTie> plausible;
        std::vector<uint32_t> plausible_of;
        std::vector<double> plausible_shift, refused_shift, refused_climb;
        // Joins up to each node: across one of a path whose unit wanders the
        // scale is anybody's, and no shift is too far.
        std::vector<uint32_t> joins_to(nodes.size(), 0);
        for (size_t k = 0; k < joint.size(); k++) joins_to[k + 1] = joins_to[k] + (joint[k] ? 1 : 0);
        for (size_t i = 0; i < chain.size(); i++) {
            const bool unscaled = drift.scale_step > 0 && joins_to[chain[i].a] != joins_to[chain[i].b];
            const bool far_off = !unscaled &&
                                 shift[i] > kLoopDriftSigmas * allowed[i] + 3.0 * chain[i].sigma_pos;
            const bool climbs = !allowed_up.empty() &&
                                climb[i] > kLoopDriftSigmas * allowed_up[i] + 3.0 * chain[i].sigma_pos;
            if (far_off || climbs) {
                refused_shift.push_back(shift[i]);
                refused_climb.push_back(climb[i]);
                continue;
            }
            plausible.push_back(chain[i]);
            plausible_of.push_back(tie_of[i]);
            plausible_shift.push_back(shift[i]);
        }
        const size_t refused = chain.size() - plausible.size();
        if (plausible.size() < kLoopMinTies) {
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[loop] %zu tie(s) to structure elsewhere on the path, median %.3f "
                           "off (%.3f of it height): more than drift accounts for, none taken",
                           chain.size(), medianOf(shift), medianOf(climb));
            return false;
        }
        const std::vector<ChainNode> before = nodes;
        const ChainStats st = relaxChain(nodes, plausible, co);
        const bool taken = st.held * 10 >= st.ties * 6;
        if (opt_.verbose)
            slog::diag(slog::Tag::Map,
                       "[loop] %zu image(s) tied to structure another stretch of the path built, "
                       "median %.3f off, %zu more than drift accounts for (median %.3f off, %.3f "
                       "of it height) and %zu turned too far; path relaxed over %zu frame(s): tie "
                       "error %.3f -> %.3f, %d of %d held%s",
                       plausible.size(), medianOf(plausible_shift), refused,
                       medianOf(refused_shift), medianOf(refused_climb), turned, nodes.size(),
                       st.before, st.after, st.held, st.ties, taken ? "" : " -- too few, not taken");
        if (!taken) return false;
        for (uint32_t i : plausible_of) closed_ties_.emplace_back(ties[i].anchor, ties[i].img);
        for (const auto& o : order) {
            const uint32_t k = node_of[o.first];
            if (k == ~0u) continue;
            Image& im = rec_.images.at(o.first);
            const Mat3 turn = mul(nodes[k].Q, transpose(before[k].Q));
            const Vec3 c = nodes[k].p + mul(turn, cameraCenter(im.pose) - before[k].p) * nodes[k].scale;
            im.pose.R = mul(im.pose.R, transpose(turn));
            im.pose.t = mul(im.pose.R, c) * -1.0;
        }
        rec_.points3D.clear();
        rec_.next_point3D_id = 1;
        for (auto& kv : rec_.images)
            std::fill(kv.second.point3D_ids.begin(), kv.second.point3D_ids.end(), kInvalidPoint3D);
        scale_cache_ = 0;
        rebuildScores();
        return true;
    }

    // ---- aligning two models that share no image (D70) --------------------
    //
    // A building walked room by room reconstructs as a model per room, and two
    // of them can see the same doorway without either registering a single
    // image the other did: alignReconstructions has nothing to fit, and the
    // pair is never even proposed as a merge candidate. Measured on a
    // 7620-image capture half of which is a building interior, the two largest
    // models -- 5474 and 474 images -- shared fewer than three.
    //
    // The correspondence graph knows better. Two images matched and were
    // verified long before any model existed; if one model triangulated the
    // matched feature on one side and the other model triangulated it on the
    // other, that is one 3D point expressed in two gauges. Enough of them
    // determine the similarity between the gauges, and the merge that follows
    // is the ordinary one, judged by every ordinary test.

    // Model pairs the correspondence graph joins, most evidence first, counted
    // in matched features rather than pairs: what the alignment consumes is
    // correspondences, and two images with 400 matches are worth more than ten
    // with twenty.
    struct StructureLink {
        size_t a = 0, b = 0;
        size_t matches = 0;
    };
    std::vector<StructureLink> structureLinks(const std::vector<Reconstruction>& models,
                                              size_t min_matches) const {
        std::unordered_map<uint32_t, std::vector<uint32_t>> in_model;
        for (size_t i = 0; i < models.size(); i++)
            for (const auto& kv : models[i].images)
                if (kv.second.registered) in_model[kv.first].push_back((uint32_t)i);
        std::unordered_map<uint64_t, size_t> w;
        for (const TwoViewMatches& p : db_.pairs) {
            auto ia = in_model.find(p.image1), ib = in_model.find(p.image2);
            if (ia == in_model.end() || ib == in_model.end()) continue;
            for (uint32_t x : ia->second)
                for (uint32_t y : ib->second) {
                    if (x == y) continue;
                    const uint32_t lo = std::min(x, y), hi = std::max(x, y);
                    w[((uint64_t)lo << 32) | hi] += p.matches.size();
                }
        }
        std::vector<StructureLink> out;
        for (const auto& kv : w) {
            if (kv.second < min_matches) continue;
            out.push_back({(size_t)(kv.first >> 32), (size_t)(kv.first & 0xffffffffu), kv.second});
        }
        // Deterministic: the hash order is unspecified, so a total order first.
        std::sort(out.begin(), out.end(), [](const StructureLink& x, const StructureLink& y) {
            return x.a != y.a ? x.a < y.a : x.b < y.b;
        });
        std::stable_sort(out.begin(), out.end(),
                         [](const StructureLink& x, const StructureLink& y) {
                             return x.matches > y.matches;
                         });
        return out;
    }

    // The points two models both triangulated, through the verified pairs
    // across them, voting on how one lies beside the other (map/LevelVote.h).
    LevelAlign alignLevel(const Reconstruction& dst, const Reconstruction& src, double tol,
                          size_t min_pair_matches = 0, size_t max_corr = 20000) const {
        std::vector<std::pair<Vec3, Vec3>> corr;   // dst, src
        std::set<std::pair<uint64_t, uint64_t>> seen;
        for (const TwoViewMatches& p : db_.pairs)
            for (int flip = 0; flip < 2 && p.matches.size() >= min_pair_matches; flip++) {
                auto da = dst.images.find(flip ? p.image2 : p.image1);
                auto sb = src.images.find(flip ? p.image1 : p.image2);
                if (da == dst.images.end() || sb == src.images.end()) continue;
                if (!da->second.registered || !sb->second.registered) continue;
                for (const FeatureMatch& fm : p.matches) {
                    const uint32_t fa = flip ? fm.idx2 : fm.idx1, fb = flip ? fm.idx1 : fm.idx2;
                    if (fa >= da->second.point3D_ids.size() || fb >= sb->second.point3D_ids.size())
                        continue;
                    const uint64_t pd = da->second.point3D_ids[fa], ps = sb->second.point3D_ids[fb];
                    if (pd == kInvalidPoint3D || ps == kInvalidPoint3D) continue;
                    auto itd = dst.points3D.find(pd);
                    auto its = src.points3D.find(ps);
                    if (itd == dst.points3D.end() || its == src.points3D.end()) continue;
                    if (seen.insert({pd, ps}).second) corr.push_back({itd->second.xyz, its->second.xyz});
                }
            }
        if (corr.size() > max_corr) {
            std::vector<std::pair<Vec3, Vec3>> thin;
            const double step = (double)corr.size() / (double)max_corr;
            for (size_t k = 0; k < max_corr; k++) thin.push_back(corr[(size_t)(k * step)]);
            corr.swap(thin);
        }
        return levelVote(corr, tol);
    }

    // The similarity taking `src`'s world onto `dst`'s, fitted to points both
    // triangulated. Scored in pixels like every other alignment here: the src
    // point is carried into dst's gauge and has to reproject where dst's own
    // image saw its partner, which is a test the fit itself never used.
    AlignmentResult alignByStructure(const Reconstruction& dst, const Reconstruction& src,
                                     const MergeOptions& opt, size_t max_corr = 6000,
                                     const std::vector<uint8_t>* only = nullptr) const {
        AlignmentResult r;
        struct Corr {
            Vec3 d, s;             // the point in each model's gauge
            uint32_t img, feat;    // the dst observation that scores it
        };
        std::vector<Corr> corr;
        std::set<std::pair<uint64_t, uint64_t>> seen;  // one vote per point pair
        for (const TwoViewMatches& p : db_.pairs) {
            for (int flip = 0; flip < 2; flip++) {
                const uint32_t ia = flip ? p.image2 : p.image1;
                const uint32_t ib = flip ? p.image1 : p.image2;
                auto da = dst.images.find(ia);
                auto sb = src.images.find(ib);
                if (da == dst.images.end() || sb == src.images.end()) continue;
                if (!da->second.registered || !sb->second.registered) continue;
                // `only`: through these images alone (a stretch of a path).
                if (only && !((*only)[ia] && (*only)[ib])) continue;
                for (const FeatureMatch& fm : p.matches) {
                    const uint32_t fa = flip ? fm.idx2 : fm.idx1;
                    const uint32_t fb = flip ? fm.idx1 : fm.idx2;
                    if (fa >= da->second.point3D_ids.size() ||
                        fb >= sb->second.point3D_ids.size())
                        continue;
                    const uint64_t pd = da->second.point3D_ids[fa];
                    const uint64_t ps = sb->second.point3D_ids[fb];
                    if (pd == kInvalidPoint3D || ps == kInvalidPoint3D) continue;
                    auto itd = dst.points3D.find(pd);
                    auto its = src.points3D.find(ps);
                    if (itd == dst.points3D.end() || its == src.points3D.end()) continue;
                    if (!seen.insert({pd, ps}).second) continue;
                    corr.push_back({itd->second.xyz, its->second.xyz, ia, fa});
                }
            }
        }
        r.structure_pairs = corr.size();
        r.from_structure = true;
        const size_t need = (size_t)std::max(3, opt.min_common_images);
        if (corr.size() < need) {
            r.reason = "only " + std::to_string(corr.size()) +
                       " point(s) triangulated by both models";
            return r;
        }
        // A long walk can produce hundreds of thousands of these, and RANSAC
        // scores every one of them on every trial. Thinning keeps the spread --
        // the sample is strided, not truncated, so it is not one end of the
        // seam.
        if (corr.size() > max_corr) {
            std::vector<Corr> thin;
            thin.reserve(max_corr);
            const double step = (double)corr.size() / (double)max_corr;
            for (size_t k = 0; k < max_corr; k++) thin.push_back(corr[(size_t)(k * step)]);
            corr.swap(thin);
        }

        const int n = (int)corr.size();
        auto fit = [&](const std::vector<int>& idx) {
            std::vector<Sim3> out;
            std::vector<Vec3> a, b;
            for (int i : idx) { a.push_back(corr[i].s); b.push_back(corr[i].d); }
            Sim3 t;
            if (estimateSim3(a, b, t)) out.push_back(t);
            return out;
        };
        auto res = [&](const Sim3& t, int i) {
            const Corr& c = corr[i];
            const Image& im = dst.images.at(c.img);
            auto cam = dst.cameras.find(im.camera_id);
            if (cam == dst.cameras.end()) return 1e30;
            const double e = reprojErrorAt(cam->second, im.pose, kp(c.img, c.feat),
                                           transformPoint(t, c.s));
            return e * e;
        };
        RansacOptions ro;
        ro.max_error = opt.max_reproj_error;
        ro.seed = opt.seed;
        ro.max_num_trials = opt.ransac_max_trials;
        RansacReport<Sim3> rep = loransac<Sim3>(n, 3, fit, fit, res, ro);
        if (!rep.success || rep.num_inliers < (int)need) {
            r.reason = "alignment on shared structure found only " +
                       std::to_string(rep.success ? rep.num_inliers : 0) + "/" +
                       std::to_string(n) + " consistent point(s)";
            return r;
        }
        // The same inlier-ratio bar the pose alignment applies, on the same
        // reasoning: a handful of agreeing points out of thousands is a
        // coincidence between two similar places, not a transform.
        if ((double)rep.num_inliers < opt.min_inlier_ratio * (double)n) {
            r.reason = "only " + std::to_string(rep.num_inliers) + "/" + std::to_string(n) +
                       " shared points agree";
            return r;
        }
        double sum = 0;
        for (int i = 0; i < n; i++)
            if (rep.inlier_mask[i]) sum += std::sqrt(res(rep.model, i));
        r.transform = rep.model;
        r.inliers = (size_t)rep.num_inliers;
        r.mean_error = sum / (double)rep.num_inliers;
        r.common_images = sharedImages(src, dst).size();
        r.success = true;
        return r;
    }

    // Register what this model can still take, by PnP alone (D57).
    //
    // No bundle adjustment, no refinement, and it stops as soon as one would be
    // due. The caller is expected to follow a whole round of these with one
    // joint refinement over every model (jointRefine), and that is the point: a
    // level that grows twenty models pays for one solve instead of twenty.
    // Bundle adjustments on small components were most of what a bottom-up run
    // spent -- growing 37 models through `continueFrom` cost 8000 solves,
    // because each refines on its own growth schedule and then audits, and the
    // audit refines again.
    //
    // Only what this pass registered is checked, and a contradicted image is
    // de-registered rather than repaired: the rest of the model was audited
    // when it was built or merged, and moving a pose needs exactly the
    // refinement this call exists to avoid. Dropping an image costs nothing --
    // a later pass can register it again.
    Reconstruction growByPnP(const Reconstruction& m, GrowStats* out,
                             const std::vector<const Reconstruction*>& others, uint32_t max_reg,
                             uint32_t* rejected = nullptr) {
        ensureSetup();
        resetModel();
        adopt(m);
        fitGpsFrame();
        model_count_.clear();
        for (const Reconstruction* o : others)
            if (o != &m) claimImages(*o);
        rebuildScores();
        GrowStats st;
        st.before = rec_.numRegistered();
        st.registered = growLoop(max_reg, /*stop_at_ba=*/true);
        if (st.registered) {
            modelScale();  // warm the lazy cache poseContradicted reads
            const std::vector<uint32_t> fresh = recent_regs_;
            uint32_t bad = 0;
            for (uint32_t img : fresh) {
                Pose alt;
                if (!rec_.images.at(img).registered || !poseContradicted(img, alt)) continue;
                deregisterImage(img);
                bad++;
            }
            if (rejected) *rejected = bad;
            st.registered -= std::min(st.registered, bad);
        }
        st.after = rec_.numRegistered();
        if (out) *out = st;
        if (!st.registered) return m;  // unchanged: hand back the original
        return snapshotModel();
    }

    // Global initialization needs intrinsics before it needs the correspondence graph.
    void initializeCameras() {
        cancel::check();
        if (!default_cams_.empty()) return;
        if (cam_ids_.size() != db_.images.size()) cam_ids_.assign(db_.images.size(), 1);
        for (uint32_t i = 0; i < db_.images.size(); i++) {
            const uint32_t cid = cam_ids_[i];
            if (default_cams_.count(cid)) continue;
            auto proto = opt_.initial_cameras.find(cid);
            Camera camera = proto != opt_.initial_cameras.end()
                                ? proto->second
                                : Camera::defaultFor(cid, feats_[i].width, feats_[i].height,
                                                     opt_.focal, opt_.camera_model);
            camera.id = cid;
            default_cams_[cid] = camera;
        }
    }

    // Bottom-up atoms share the focal estimated over the whole capture (D48).
    void bootstrapCameras() {
        ensureSetup();
        bootstrapFocalLength();
    }

    // Adopt and bundle-adjust, with the mapper's own filtering and
    // de-registration rules. This is what a merged model needs: two halves
    // glued along a seam that has never been optimized as one.
    //
    // `coarse` runs the growth-phase schedule instead of the final one -- two
    // refinement rounds at the loose tolerance rather than five at the tight
    // one. For a caller asking a yes/no question about the result (can this
    // seam be reconciled at all?) the last digits of convergence decide
    // nothing, and something else optimizes the model properly afterwards.
    Reconstruction refine(const Reconstruction& m, bool coarse = false,
                          // Never forwarded to globalRefine (since #223).
                          [[maybe_unused]] bool fixed_rotation_stage = false) {
        ensureSetup();
        resetModel();
        adopt(m);
        fitGpsFrame();
        rebuildScores();
        const bool tight = opt_.ba_final_tight;
        opt_.ba_final_tight = tight && !coarse;
        try {
            globalRefine(true);
        } catch (const BAOverBudget&) {
            opt_.ba_final_tight = tight;
            throw;
        } catch (const Cancelled&) {
            opt_.ba_final_tight = tight;
            throw;
        } catch (const std::exception& e) {
            opt_.ba_final_tight = tight;
            slog::err_raw(slog::Tag::Map,
                          "[map] model refinement failed: " + std::string(e.what()) +
                          "; keeping unrefined model");
            return m;
        }
        opt_.ba_final_tight = tight;
        return snapshotModel();
    }

    // The same, in place, for a caller that is asking a question rather than
    // producing an answer: false means the solve did not fit the device and
    // `m` is untouched. A single model's bundle adjustment cannot be split the
    // way a joint one can (D65) -- its points are shared across all of it --
    // so "it does not fit" is a real verdict and the caller has to have one.
    bool refineIfItFits(Reconstruction& m, bool coarse = false) {
        ba_over_budget_throws_ = true;
        try {
            m = refine(m, coarse);
        } catch (const BAOverBudget& e) {
            ba_over_budget_throws_ = false;
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map] a %u-image refinement needs %.0f MB against a %.0f MB "
                           "budget; declining it", m.numRegistered(), e.need_mb, e.budget_mb);
            return false;
        }
        ba_over_budget_throws_ = false;
        return true;
    }

    // Two registration fronts that meet without sharing structure leave every point there
    // twice, metres apart: later passes see both features assigned, and no merge test
    // accepts a union that far off. `pair` indexes db_.pairs.
    struct SeamPair {
        size_t pair = 0;
        uint32_t a = 0, b = 0;
        size_t explained = 0, matches = 0;
        // openSeams' terms; -1 = not computed, or no capture order links the two
        int nbr_common = -1, gap = -1;
        double off_depth = -1, kink_ratio = -1;
        double frac() const { return matches ? (double)explained / (double)matches : 1.0; }
    };
    struct SeamStats {
        size_t strong = 0;              // pairs judged
        size_t candidates = 0;          // ... explained under seam_weld_frac
        std::vector<SeamPair> open;     // weakest first
        std::vector<SeamPair> after;    // the same pairs in the welded model
        size_t points = 0, observations = 0;
        double reproj_before = 0, reproj_after = 0;
        int rounds = 0;                 // BA rounds the weld's refine ran
        uint32_t images_before = 0, images_after = 0;
        double held = 0;                // of the ties fusing added, the share the refine kept
        const char* undone = nullptr;   // why the weld was undone (weldFailure), else null
    };

    // A candidate (explained under seam_weld_frac) is open when its two images share at most
    // one covisible third image and either their duplicated points sit a coherent tenth of
    // the scene depth apart or, in capture order, the pair turns 10x its neighbours' rate.
    std::vector<SeamPair> openSeams(const Reconstruction& m, size_t* strong = nullptr,
                                    std::vector<SeamPair>* judged_out = nullptr) const {
        ProfTimer scan(g_map_prof.seam_scan);
        std::vector<SeamPair> cand;
        size_t judged = 0;
        const size_t min_matches = (size_t)std::max(1, opt_.seam_min_matches);
        for (size_t k = 0; k < db_.pairs.size(); k++) {
            const TwoViewMatches& p = db_.pairs[k];
            if (!p.config || p.matches.size() < min_matches) continue;
            auto ia = m.images.find(p.image1), ib = m.images.find(p.image2);
            if (ia == m.images.end() || ib == m.images.end()) continue;
            if (!ia->second.registered || !ib->second.registered) continue;
            if (rigMates(p.image1, p.image2)) continue;
            SeamPair sp{k, p.image1, p.image2, explainedMatches(m, p), p.matches.size()};
            judged++;
            if (sp.frac() < opt_.seam_weld_frac) cand.push_back(sp);
        }
        if (strong) *strong = judged;
        std::vector<SeamPair> open;
        if (!cand.empty()) {
            const SeamOrder ord = seamOrder(m);
            std::unordered_map<uint32_t, std::vector<uint32_t>> nbrs;
            for (SeamPair& sp : cand) {
                sp.nbr_common = commonNeighbours(m, sp.a, sp.b, nbrs);
                sp.off_depth = seamOffsetDepth(m, db_.pairs[sp.pair]);
                const bool ordered = ord.gap(sp.a, sp.b, sp.gap);
                if (ordered && sp.gap <= kSeamMaxGap) sp.kink_ratio = ord.kinkRatio(m, sp.a, sp.b);
                const bool offset = sp.off_depth >= kSeamMinOffset;
                bool is = sp.nbr_common <= kSeamMaxCommon && sp.off_depth <= kSeamMaxOffset;
                if (ordered)
                    is = is && sp.gap <= kSeamMaxGap && (offset || sp.kink_ratio >= kSeamMinKink);
                else
                    is = is && offset;
                if (is) open.push_back(sp);
            }
        }
        auto weakest = [](const SeamPair& x, const SeamPair& y) { return x.frac() < y.frac(); };
        std::stable_sort(open.begin(), open.end(), weakest);
        if (judged_out) {
            std::stable_sort(cand.begin(), cand.end(), weakest);
            *judged_out = std::move(cand);
        }
        return open;
    }

    // Capture order for openSeams: a declared sequence's positions, else (seam_order_by_name)
    // each folder's images in id order; `line` -1 = none. `chains` holds the registered
    // images of one (line, member) by position.
    struct SeamOrder {
        std::vector<int64_t> line, member, pos;
        std::map<std::pair<int64_t, int64_t>, std::vector<std::pair<int64_t, uint32_t>>> chains;

        bool gap(uint32_t a, uint32_t b, int& g) const {
            if (a >= line.size() || b >= line.size() || line[a] < 0 || line[a] != line[b])
                return false;
            g = (int)std::llabs(pos[a] - pos[b]);
            return true;
        }
        // The pair's rotation over gap x the median per-position rotation of the steps within
        // kSeamKinkWindow positions either side, its own steps excluded; -1 when undefined.
        double kinkRatio(const Reconstruction& m, uint32_t a, uint32_t b) const {
            if (line[a] != line[b] || member[a] != member[b]) return -1;
            auto it = chains.find({line[a], member[a]});
            if (it == chains.end()) return -1;
            const auto& c = it->second;
            auto at = [&](uint32_t img) {
                for (size_t k = 0; k < c.size(); k++)
                    if (c[k].second == img) return (int64_t)k;
                return (int64_t)-1;
            };
            int64_t ka = at(a), kb = at(b);
            if (ka < 0 || kb < 0) return -1;
            if (ka > kb) std::swap(ka, kb);
            const int64_t lo = std::max<int64_t>(0, ka - kSeamKinkWindow);
            const int64_t hi = std::min<int64_t>((int64_t)c.size() - 1, kb + kSeamKinkWindow);
            std::vector<double> rots;
            for (int64_t k = lo; k < hi; k++) {
                if (k >= ka && k < kb) continue;
                const double dp = (double)std::max<int64_t>(1, c[k + 1].first - c[k].first);
                rots.push_back(rotationAngleDeg(mul(m.images.at(c[k + 1].second).pose.R,
                                                    transpose(m.images.at(c[k].second).pose.R))) /
                               dp);
            }
            if (rots.empty()) return -1;
            const double med = medianOf(rots);
            const double rel = rotationAngleDeg(
                mul(m.images.at(b).pose.R, transpose(m.images.at(a).pose.R)));
            const double g = (double)std::max<int64_t>(1, std::llabs(pos[a] - pos[b]));
            if (med <= 1e-12) return rel > 1e-9 ? std::numeric_limits<double>::infinity() : 1.0;
            return rel / (g * med);
        }
    };

    // The mean of the middle two for an even count: a seam flank holds as few as 14 duplicated
    // points, where the upper middle alone read a canopy drone capture's offsets up to 13 % low.
    static double medianOf(std::vector<double> v) {
        if (v.empty()) return 0;
        const size_t h = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + h, v.end());
        if (v.size() % 2) return v[h];
        return 0.5 * (v[h] + *std::max_element(v.begin(), v.begin() + h));
    }

    SeamOrder seamOrder(const Reconstruction& m) const {
        SeamOrder o;
        const size_t n = db_.images.size();
        o.line.assign(n, -1);
        o.member.assign(n, 0);
        o.pos.assign(n, 0);
        if (seq_ && !seq_->empty()) {
            for (uint32_t i = 0; i < n; i++)
                if (seq_->has(i)) {
                    o.line[i] = seq_->seq[i];
                    o.member[i] = seq_->member[i];
                    o.pos[i] = seq_->pos[i];
                }
        } else if (opt_.seam_order_by_name) {
            std::map<std::string, std::pair<int64_t, int64_t>> folders;  // -> line, next position
            for (uint32_t i = 0; i < n; i++) {
                const std::string& nm = db_.images[i].name;
                const size_t slash = nm.find_last_of('/');
                auto ins = folders.emplace(slash == std::string::npos ? "" : nm.substr(0, slash),
                                           std::make_pair((int64_t)folders.size(), (int64_t)0));
                o.line[i] = ins.first->second.first;
                o.pos[i] = ins.first->second.second++;
            }
        }
        for (const auto& kv : m.images)
            if (kv.second.registered && kv.first < n && o.line[kv.first] >= 0)
                o.chains[{o.line[kv.first], o.member[kv.first]}].push_back(
                    {o.pos[kv.first], kv.first});
        for (auto& kv : o.chains) std::sort(kv.second.begin(), kv.second.end());
        return o;
    }

    // Registered images other than `img` sharing at least seam_covis_min points with it, sorted.
    std::vector<uint32_t> seamNeighbours(const Reconstruction& m, uint32_t img) const {
        std::unordered_map<uint32_t, uint32_t> shared;
        for (uint64_t id : m.images.at(img).point3D_ids) {
            if (id == kInvalidPoint3D) continue;
            auto it = m.points3D.find(id);
            if (it == m.points3D.end()) continue;
            for (const TrackElement& e : it->second.track)
                if (e.image_id != img) shared[e.image_id]++;
        }
        std::vector<uint32_t> out;
        for (const auto& kv : shared) {
            if (kv.second < (uint32_t)std::max(1, opt_.seam_covis_min)) continue;
            auto it = m.images.find(kv.first);
            if (it != m.images.end() && it->second.registered) out.push_back(kv.first);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    // Neither image is its own neighbour, so the intersection never holds a or b.
    int commonNeighbours(const Reconstruction& m, uint32_t a, uint32_t b,
                         std::unordered_map<uint32_t, std::vector<uint32_t>>& cache) const {
        auto of = [&](uint32_t img) -> const std::vector<uint32_t>& {
            auto it = cache.find(img);
            if (it == cache.end()) it = cache.emplace(img, seamNeighbours(m, img)).first;
            return it->second;
        };
        const std::vector<uint32_t>& na = of(a);
        const std::vector<uint32_t>& nb = of(b);
        int n = 0;
        for (size_t i = 0, j = 0; i < na.size() && j < nb.size();) {
            if (na[i] < nb[j]) i++;
            else if (nb[j] < na[i]) j++;
            else {
                n++;
                i++;
                j++;
            }
        }
        return n;
    }

    // |mean(X2 - X1)| over the matches holding two different points, over the median distance
    // of X1 from image1's centre. Coherence matters: a mean |d| reads junk matches as a seam.
    double seamOffsetDepth(const Reconstruction& m, const TwoViewMatches& p) const {
        const Image& ia = m.images.at(p.image1);
        const std::vector<uint64_t>& A = ia.point3D_ids;
        const std::vector<uint64_t>& B = m.images.at(p.image2).point3D_ids;
        const Vec3 ca = cameraCenter(ia.pose);
        Vec3 sum{0, 0, 0};
        std::vector<double> depth;
        for (const FeatureMatch& fm : p.matches) {
            if (fm.idx1 >= A.size() || fm.idx2 >= B.size()) continue;
            const uint64_t x = A[fm.idx1], y = B[fm.idx2];
            if (x == kInvalidPoint3D || y == kInvalidPoint3D || x == y) continue;
            auto ix = m.points3D.find(x), iy = m.points3D.find(y);
            if (ix == m.points3D.end() || iy == m.points3D.end()) continue;
            sum = sum + (iy->second.xyz - ix->second.xyz);
            depth.push_back((ix->second.xyz - ca).norm());
        }
        const size_t n = depth.size();
        if (n < 5) return -1;
        const double med = medianOf(std::move(depth));
        return med > 0 ? (sum * (1.0 / (double)n)).norm() / med : -1;
    }

    // Fuse the points an open seam holds twice, then refine: the fused points are spared the
    // filter in the first round, which is what lets them pull the two sides together. `m`
    // comes back as it was with no open seam, or when the weld does not hold (weldFailure).
    Reconstruction weldSeams(const Reconstruction& m, SeamStats* out = nullptr) {
        SeamStats st;
        std::vector<SeamPair> cand;
        st.open = openSeams(m, &st.strong, &cand);
        st.candidates = cand.size();
        if (opt_.verbose) {
            if (st.open.empty()) {
                slog::diag(slog::Tag::Map,
                           "[seam] 0 open pair(s) of %zu strong pairs (%zu explained under %.2f)",
                           st.strong, st.candidates, opt_.seam_weld_frac);
            } else {
                const SeamPair& w = st.open.front();
                slog::diag(slog::Tag::Map,
                           "[seam] %zu open pair(s) of %zu strong pairs (%zu explained under "
                           "%.2f); worst %s-%s explained %zu/%zu", st.open.size(), st.strong,
                           st.candidates, opt_.seam_weld_frac, db_.images[w.a].name.c_str(),
                           db_.images[w.b].name.c_str(), w.explained, w.matches);
            }
            if (MapProf::enabled())
                for (const SeamPair& sp : st.open)
                    slog::diag(slog::Tag::Map,
                               "[seam]   open %s-%s explained %zu/%zu, shared neighbours %d, "
                               "offset %.3f of depth, gap %d, kink ratio %.1f",
                               db_.images[sp.a].name.c_str(), db_.images[sp.b].name.c_str(),
                               sp.explained, sp.matches, sp.nbr_common, sp.off_depth, sp.gap,
                               sp.kink_ratio);
        }
        if (st.open.empty()) {
            if (out) *out = st;
            return m;
        }
        std::vector<double> turn_before;
        for (const SeamPair& sp : st.open) turn_before.push_back(pairTurnDeg(m, sp));
        ensureSetup();
        resetModel();
        adopt(m);
        rebuildScores();
        st.reproj_before = meanReprojPx();
        st.images_before = rec_.numRegistered();
        size_t ties_before = 0, ties_fused = 0, ties_after = 0;
        for (const SeamPair& sp : st.open) ties_before += sp.explained;
        fuseSeams(st);
        for (const SeamPair& sp : st.open)
            ties_fused += explainedMatches(rec_, db_.pairs[sp.pair]);
        // One round rarely closes a large kink (a canopy drone capture: 2.95->1.19 deg, 3.20->0.78 deg,
        // both over the 0.3 deg bar) before the ordinary stopping test exits it. A forced
        // second round, without retriangulation (44a78445 dropped that deliberately), pulls it.
        final_.min_rounds = 2;
        final_.no_retri = true;
        try {
            globalRefine(true);
        } catch (const Cancelled&) {
            final_ = FinalRelease{};
            throw;
        } catch (const std::exception& e) {
            final_ = FinalRelease{};
            slog::err_raw(slog::Tag::Map,
                          "[seam] weld refinement failed: " + std::string(e.what()) +
                          "; keeping unwelded model");
            return m;
        }
        final_ = FinalRelease{};
        st.rounds = refine_rounds_;
        st.reproj_after = meanReprojPx();
        st.images_after = rec_.numRegistered();
        Reconstruction r = snapshotModel();
        for (SeamPair sp : st.open) {
            sp.explained = explainedMatches(r, db_.pairs[sp.pair]);
            ties_after += sp.explained;
            st.after.push_back(sp);
        }
        if (ties_fused > ties_before)
            st.held = ((double)ties_after - (double)ties_before) / (double)(ties_fused - ties_before);
        st.undone = weldFailure(st);
        if (opt_.verbose) {
            slog::diag(slog::Tag::Map,
                       "[seam] %s%s: %zu point(s) fused (%zu observation(s)), %.0f%% of their "
                       "ties held; images %u -> %u, reprojection %.3f -> %.3f px",
                       st.undone ? "weld undone, " : "welded", st.undone ? st.undone : "",
                       st.points, st.observations, 100.0 * st.held, st.images_before,
                       st.images_after, st.reproj_before, st.reproj_after);
            if (MapProf::enabled())
                for (size_t i = 0; i < st.open.size(); i++)
                    slog::diag(slog::Tag::Map,
                               "[seam]   %s-%s explained %zu/%zu -> %zu/%zu, turn %.3f -> %.3f deg",
                               db_.images[st.open[i].a].name.c_str(),
                               db_.images[st.open[i].b].name.c_str(), st.open[i].explained,
                               st.open[i].matches, st.after[i].explained, st.after[i].matches,
                               turn_before[i], pairTurnDeg(r, st.after[i]));
        }
        if (out) *out = st;
        return st.undone ? m : r;
    }

    // A seam's duplicates are one point seen twice, so the refine keeps the ties fusing made;
    // repeated structure, junk or a misplaced image cannot, short of dragging the model. Null
    // when the weld holds: no image dropped, no open pair less tied, the reprojection no worse.
    static const char* weldFailure(const SeamStats& st) {
        if (st.images_after < st.images_before) return "an image was dropped";
        for (size_t i = 0; i < st.open.size() && i < st.after.size(); i++)
            if (st.after[i].explained < st.open[i].explained) return "an open pair lost ties";
        if (st.held < kSeamMinHeld) return "the fused points did not hold";
        if (st.reproj_after > kSeamMaxReprojGrowth * st.reproj_before)
            return "the reprojection grew";
        return nullptr;
    }

    // NaN when the refine dropped either image.
    static double pairTurnDeg(const Reconstruction& m, const SeamPair& sp) {
        auto a = m.images.find(sp.a), b = m.images.find(sp.b);
        if (a == m.images.end() || b == m.images.end()) return NAN;
        return rotationAngleDeg(mul(b->second.pose.R, transpose(a->second.pose.R)));
    }

    // 0 when either image is not in `m`: a refine can drop one, and a snapshot omits it.
    size_t explainedMatches(const Reconstruction& m, const TwoViewMatches& p) const {
        auto ia = m.images.find(p.image1), ib = m.images.find(p.image2);
        if (ia == m.images.end() || ib == m.images.end()) return 0;
        const std::vector<uint64_t>& A = ia->second.point3D_ids;
        const std::vector<uint64_t>& B = ib->second.point3D_ids;
        size_t n = 0;
        for (const FeatureMatch& fm : p.matches)
            if (fm.idx1 < A.size() && fm.idx2 < B.size() && A[fm.idx1] != kInvalidPoint3D &&
                A[fm.idx1] == B[fm.idx2])
                n++;
        return n;
    }

    // Two lenses of one rig frame overlap only at their rims: a weak pair the rig explains.
    bool rigMates(uint32_t a, uint32_t b) const {
        if (!rigs_) return false;
        const RigSlot x = rigs_->slot(a), y = rigs_->slot(b);
        return x.valid() && y.valid() && x.rig == y.rig && x.frame == y.frame;
    }

    // One more global bundle adjustment on a *finished* model, with what the
    // mapper held now released: the principal point (D51) and the distortion
    // coefficients (D72). See src/sfm/README.md, "The finishing passes".
    Reconstruction polish(const Reconstruction& m, bool free_pp = true, bool free_extra = false) {
        // This run's grouping, not the model's ids: a model read back from disk
        // carries one camera per frame size (splitCamerasBySize).
        std::set<uint32_t> groups;
        for (const auto& kv : m.images)
            if (kv.second.registered)
                groups.insert(kv.first < cam_ids_.size() ? cam_ids_[kv.first]
                                                        : kv.second.camera_id);
        // Two groups or more and each principal point drifts its own way; the
        // difference is a real error in their relative orientation, which on a
        // dual-fisheye rig cost 21 points of AUC (D51).
        const bool pp = free_pp && groups.size() == 1;
        if (free_pp && !pp && opt_.verbose)
            slog::err(slog::Tag::Map, spirula::i18n::msg::sfm::map_pp_skipped,
                      {(long long)groups.size()});
        // Releasing what mapping was already refining is a solve that ends
        // where it started.
        const bool extra = free_extra && !opt_.refine_extra_params;
        if (!pp && !extra) return m;
        ensureSetup();
        resetModel();
        adopt(m);
        rebuildScores();
        std::map<uint32_t, Vec2> before;
        for (const auto& kv : rec_.cameras) before[kv.first] = {kv.second.cx, kv.second.cy};
        final_.pp = pp;
        final_.extra = extra;
        try {
            globalRefine(true);
        } catch (const Cancelled&) {
            final_ = FinalRelease{};
            throw;
        } catch (const std::exception& e) {
            final_ = FinalRelease{};
            slog::err_raw(slog::Tag::Map,
                          "[map] polish refinement failed: " + std::string(e.what()) +
                          "; keeping unpolished model");
            return m;
        }
        final_ = FinalRelease{};
        if (opt_.verbose)
            for (const auto& kv : rec_.cameras) {
                const Vec2& b = before[kv.first];
                const double d = std::hypot(kv.second.cx - b.x, kv.second.cy - b.y);
                if (d > 1e-9)
                    slog::diag(slog::Tag::Map,
                               "[map] camera %u principal point %.1f,%.1f -> %.1f,%.1f (%.1f px)",
                               kv.first, b.x, b.y, kv.second.cx, kv.second.cy, d);
            }
        return snapshotModel();
    }

    // The same finished model with every image on its own intrinsics (D73).
    // Sharing a camera is what makes a focal observable while the model is
    // being built; only a complete one can pay for each frame to depart.
    Reconstruction perImageIntrinsics(const Reconstruction& m, bool free_extra = true) {
        if (m.numRegistered() < 2) return m;
        ensureSetup();
        resetModel();
        adopt(m);
        rebuildScores();
        try {
            const double weight = PerImageLensPrior::weightFromOverride(spirula::env("SFM_LENS_PRIOR"));
            PerImageLensPrior lens_prior(weight, default_cams_);
            {
                ProfTimer split(g_map_prof.lens_split);
                if (!splitCamerasPerImage(lens_prior)) return m;
            }
            final_.extra = free_extra;
            final_.no_sanitize = true;
            if (!lens_prior.empty()) final_.lens_prior = &lens_prior;
            if (MapProf::enabled()) lens_prior.profile("split");
            globalRefine(true);
            if (MapProf::enabled()) lens_prior.profile("final");
        } catch (const Cancelled&) {
            final_ = FinalRelease{};
            throw;
        } catch (const std::exception& e) {
            final_ = FinalRelease{};
            slog::warn(slog::Tag::Map, spirula::i18n::msg::sfm::map_per_image_failed, {e.what()});
            return m;
        }
        final_ = FinalRelease{};
        return snapshotModel();
    }

    // One tight refinement of a finished model with every image on its own
    // pose, the rig calibration set aside: a lens that fired late, or a mount
    // that flexed, gets to settle where its own observations say.
    Reconstruction releaseRigs(const Reconstruction& m) {
        if (!rigs_ || m.numRegistered() < 2) return m;
        ensureSetup();
        resetModel();
        adopt(m);
        // Per-image lenses stay as fitted: refit here, they would lack the lens prior.
        if (keepPerImageCameras(m)) {
            for (const auto& kv : rec_.cameras) final_.held.insert(kv.first);
            final_.no_sanitize = true;
        }
        rebuildScores();
        final_.no_rig = true;
        try {
            globalRefine(true);
        } catch (const Cancelled&) {
            final_ = FinalRelease{};
            throw;
        } catch (const std::exception& e) {
            final_ = FinalRelease{};
            slog::err_raw(slog::Tag::Map,
                          "[map] free-rig refinement failed: " + std::string(e.what()) +
                          "; keeping calibrated rig model");
            return m;
        }
        final_ = FinalRelease{};
        return snapshotModel();
    }

    struct AuditStats {
        uint32_t checked = 0, deregistered = 0, unsupported = 0, reregistered = 0;
    };

    // Ask the correspondence graph whether every image in `m` belongs where
    // `m` says it does, and move the ones that do not (D44).
    //
    // A model assembled from parts -- merged (D43), or stacked up by a
    // hierarchical mapper -- can place an image somewhere its own observations
    // still support, because those observations came along with it. What it
    // cannot fake is the rest of the model: if the structure the image did
    // *not* bring supports a different pose decisively better (see
    // poseContradicted), the image is in the wrong place, and no amount of
    // bundle adjustment will walk it back.
    //
    // A contradicted image is moved to the pose that won and re-triangulated
    // there, rather than deleted. Deleting was tried first and cost 60 images
    // on one a merge on a dataset: re-registration applies the full
    // registration gates, including an inlier *ratio* that a misplaced image's
    // huge junk-dominated correspondence pool cannot meet, so the ones the
    // audit unseated could not come back. The evidence that selected the new
    // pose is weaker than registration demands but decisively stronger than
    // what the old pose had, and the refinement that follows -- BA, filtering,
    // de-registration of anything hollow -- judges the result under the
    // ordinary rules.
    //
    // Measured on the same dataset: without this, merging models that have
    // each drifted along a long walk left ~7% of the rig frames (which share
    // a pose by construction) tens of degrees apart.
    // `max_reg` caps the size the repair may grow the model to (0 = uncapped).
    // The repair re-registers the images it moved, and images that could not
    // register before may be able to now -- but with nothing bounding it that
    // bonus is a full incremental growth pass hiding inside a repair, at the
    // repair's cadence rather than the caller's. Measured, one took a model
    // from 1752 to 3933 images.
    Reconstruction audit(const Reconstruction& m, AuditStats* out = nullptr, uint32_t max_reg = 0,
                         const std::vector<uint32_t>* suspects = nullptr) {
        // `suspects` are believed sooner than the rest; given any list, even an
        // empty one, a model with nothing to move comes back as it was.
        ensureSetup();
        resetModel();
        adopt(m);
        fitGpsFrame();
        // As in continueFrom: this is not a sub-model being built beside the
        // others, so the claim bookkeeping (and the overlap break it drives)
        // must not stop the re-registration loop below.
        model_count_.clear();
        rebuildScores();
        AuditStats st;
        std::vector<std::pair<uint32_t, Pose>> repairs;
        // One RANSAC per registered image at audit_ransac_trials trials is what
        // a manage round spends its time on, and the test is read-only --
        // poseContradicted() only looks at the finished model -- so it fans
        // out. Verdicts are collected by index and applied in image order, so
        // `repairs` is what the serial loop produced. The dump path stays
        // serial to keep its per-image lines in order.
        std::vector<uint32_t> ids;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) ids.push_back(kv.first);
        st.checked = (uint32_t)ids.size();
        auto audit_t0 = std::chrono::steady_clock::now();
        modelScale();  // warm the lazy cache before any worker reads it
        std::vector<char> hit(ids.size(), 0);
        std::vector<Pose> alts(ids.size());
        const unsigned hc = spirula::hardware_threads();
        int nt = opt_.threads > 0 ? opt_.threads : (hc > 0 ? (int)hc : 1);
        if (audit_dump_) nt = 1;
        nt = std::max(1, std::min<int>(nt, (int)std::max<size_t>(ids.size(), 1)));
        std::atomic<size_t> next{0};
        auto factorOf = [&](uint32_t img) {
            if (!suspects) return 0.0;
            return std::binary_search(suspects->begin(), suspects->end(), img) ? opt_.audit_suspect_factor
                                                                              : opt_.audit_alternative_factor;
        };
        auto worker = [&] {
            for (size_t i = next++; i < ids.size(); i = next++)
                hit[i] = poseContradicted(ids[i], alts[i], factorOf(ids[i])) ? 1 : 0;
        };
        if (nt == 1) {
            worker();
        } else {
            std::vector<std::thread> pool;
            pool.reserve(nt);
            for (int t = 0; t < nt; t++) pool.emplace_back(worker);
            for (std::thread& t : pool) t.join();
        }
        for (size_t i = 0; i < ids.size(); i++)
            if (hit[i]) repairs.emplace_back(ids[i], alts[i]);
        st.unsupported = (uint32_t)repairs.size();
        auto audit_t1 = std::chrono::steady_clock::now();
        g_map_prof.audit_check += std::chrono::duration<double>(audit_t1 - audit_t0).count();
        if (suspects && repairs.empty()) {
            if (out) *out = st;
            return m;
        }
        ProfTimer audit_pt(g_map_prof.audit_fix);
        if (!repairs.empty()) {
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map] audit: %u/%u image(s) sit where the rest of the model "
                           "contradicts them; moving", st.unsupported, st.checked);
            // Detach first, all of them: their old observations are evidence
            // for the old pose and must not survive it.
            for (const auto& r : repairs) deregisterImage(r.first);
            for (const auto& r : repairs) {
                Image& im = rec_.images[r.first];
                im.pose = r.second;
                im.registered = true;
            }
            rebuildScores();
            // Attach to what the new pose can see, then triangulate what
            // nothing sees yet -- registration's two steps, for a pose that
            // came from outside instead of from PnP. Without the first, a
            // repaired image owns no observations at all (everything it looks
            // at is already triangulated, so there is nothing to *create*) and
            // the next filtering pass de-registers it as hollow.
            for (const auto& r : repairs) attachExisting(r.first);
            for (const auto& r : repairs) triangulateForImage(r.first);
            rebuildScores();
            // Images that could not register before may be able to now, both
            // because the model changed and because their trial budget is
            // reset; that is a bonus, not a side effect to design around.
            reg_trials_.assign(db_.images.size(), 0);
            growLoop(max_reg);
        }
        checkedRefine(true);
        for (const auto& r : repairs)
            if (rec_.images.at(r.first).registered) st.reregistered++;
        st.deregistered = st.unsupported - st.reregistered;
        if (out) *out = st;
        return snapshotModel();
    }

    // Seed and grow further models among images that `models` does not cover,
    // appending each admitted one. `restart_relaxation` re-arms the seed
    // threshold ladder, which a later pass needs: the first pass leaves it
    // exhausted, but by then the claimed set has changed and pairs that were
    // ineligible are not any more.
    void seedFurtherModels(std::vector<Reconstruction>& models, bool restart_relaxation = false) {
        ensureSetup();
        if (restart_relaxation) init_relax_ = seed_phase_ = 0;
        int trials = 0;
        // Not `unclaimedImages() > 0`: admitModel keeps a sub-model only if at
        // least min_model_size of its images are ones no kept model covers, and
        // an unclaimed image is exactly that -- so with fewer than that many
        // left, every attempt is *guaranteed* to be discarded. Each of them is a
        // seed plus an unbounded grow plus the refinements along the way, i.e. a
        // reconstruction of the neighbourhood, thrown away. A bottom-up atom
        // ends with a handful of images its primary model missed, so it paid
        // this several times over per atom.
        const size_t need = (size_t)std::max(1, opt_.min_model_size);
        while ((int)models.size() < std::max(1, opt_.max_num_models) &&
               unclaimedImages() >= need) {
            if (++trials > std::max(1, opt_.max_model_trials)) {
                if (opt_.verbose)
                    slog::diag(slog::Tag::Map,
                               "[map] sub-model search hit its %d-attempt budget with %zu "
                               "image(s) unaccounted for", opt_.max_model_trials,
                               unclaimedImages());
                break;
            }
            resetModel();
            size_t from = 0;
            const bool seeded = initialize(from);
            if (!seeded) break;  // nothing left that can seed a model
            globalRefine(false);
            grow();
            Reconstruction sub = snapshotModel();
            std::string why;
            if (!admitModel(sub, why)) {
                // Not worth a directory of its own, and claiming its images
                // would only starve later passes. Leave them for the next seed;
                // `used_seeds_` stops this pair being tried again.
                if (opt_.verbose)
                    slog::diag(slog::Tag::Map, "[map] sub-model discarded: %s", why.c_str());
                continue;
            }
            const uint32_t reg = sub.numRegistered();
            models.push_back(std::move(sub));
            claimImages(models.back());
            recordCameras(models.back());
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map] sub-model %zu: %u images, %zu points (%zu images left)",
                           models.size() - 1, reg, models.back().points3D.size(),
                           unclaimedImages());
        }
    }

    // Record `models` as the claimed set, replacing whatever was there.
    void claimAll(const std::vector<Reconstruction>& models) {
        model_count_.assign(db_.images.size(), 0);
        for (const Reconstruction& m : models) claimImages(m);
    }

    // Images some seed attempt has already reached (D58). Distinct from the
    // claimed set on purpose: a claim also bounds *growth*, and a retry has to
    // keep growing without a bound -- the whole point of retrying is that a
    // better seed can reach further than the last one did, through the same
    // images. What must not repeat is starting in the same place, because the
    // reconstruction that follows is then the one already built.
    void blockSeeds(const Reconstruction& m) {
        if (seeded_.size() != db_.images.size()) seeded_.assign(db_.images.size(), 0);
        for (const auto& kv : m.images)
            if (kv.second.registered && kv.first < seeded_.size()) seeded_[kv.first] = 1;
    }
    bool seedBlocked(uint32_t img) const {
        return img < seeded_.size() && seeded_[img];
    }
    size_t seededImages() const {
        size_t n = 0;
        for (uint32_t i = 0; i < seeded_.size(); i++) n += (seeded_[i] && allowed(i));
        return n;
    }

    // ---- does a model agree with the two-view geometries it was built from? --
    //
    // Every acceptance test the merger can run by itself is computed from the
    // same evidence the alignment used: the images the two models share, and
    // the points they both triangulated. A capture that walks past the same
    // facade twice can satisfy all of it and still be glued together wrongly,
    // because the repeated structure is genuinely consistent -- locally.
    //
    // The correspondence graph knows something the models do not. Two images
    // were matched and verified long before any model existed, and their
    // two-view geometry does not care where a merge, or a registration, later
    // put them. So: compute the relative pose the model implies for a verified
    // pair and ask how much of that pair's own evidence it still explains. A
    // correct model reproduces those geometries; a wrong one cannot, and no
    // amount of internal self-consistency will save it.
    //
    // Bearings throughout, so this is meaningful for a fisheye (D45).

    // Fraction of a verified pair's matches the model's relative pose explains,
    // or -1 when the pair cannot be judged (an image missing, no camera).
    double pairAgreement(const Reconstruction& m, const TwoViewMatches& p, double max_error_px,
                         double model_scale) const {
        auto ia = m.images.find(p.image1);
        auto ib = m.images.find(p.image2);
        if (ia == m.images.end() || ib == m.images.end()) return -1;
        if (!ia->second.registered || !ib->second.registered || p.matches.empty()) return -1;
        auto ca = m.cameras.find(ia->second.camera_id);
        auto cb = m.cameras.find(ib->second.camera_id);
        if (ca == m.cameras.end() || cb == m.cameras.end()) return -1;
        Mat3 R = mul(ib->second.pose.R, transpose(ia->second.pose.R));
        Vec3 t = ib->second.pose.t - mul(R, ia->second.pose.t);
        // px -> rad, in the frame the keypoints were measured in (D47).
        const double thr =
            0.5 * (ca->second.errRad(max_error_px) + cb->second.errRad(max_error_px));
        const bool wide_baseline = model_scale > 0 && t.norm() > 1e-3 * model_scale;
        Mat3 E = mul(crossMatrix(t.normalized()), R);
        size_t ok = 0;
        for (const FeatureMatch& fm : p.matches) {
            Vec3 b1 = ca->second.bearing(kp(p.image1, fm.idx1));
            Vec3 b2 = cb->second.bearing(kp(p.image2, fm.idx2));
            double err2;
            if (wide_baseline) {
                err2 = sampsonSqBearing(E, b1, b2);
            } else {
                // No baseline to speak of: the epipolar constraint is vacuous,
                // so compare the rays directly through R.
                Vec3 pred = mul(R, b1);
                Vec3 c = pred.cross(b2);
                double ang = std::atan2(c.norm(), pred.dot(b2));
                err2 = ang * ang;
            }
            if (err2 < thr * thr) ok++;
        }
        return (double)ok / (double)p.matches.size();
    }

    struct SeamCheck {
        size_t cross_pairs = 0;    // verified pairs found across the seam
        size_t tested = 0;         // ... of which were actually evaluated
        size_t agree = 0;
        double median_frac = 0;    // median per-pair fraction of matches explained
    };

    // `crossing` false asks the same question of the pairs that do *not* cross
    // the seam: how well does this capture's own two-view geometry agree with a
    // reconstruction it is already part of? That is the reference the seam has
    // to be read against. It is not a constant -- a well-textured outdoor
    // capture answers 0.95 and a repetitive interior far less, because there
    // some verified pairs are themselves wrong (two corridors that look alike),
    // and a fixed bar then refuses correct merges for failing a test its
    // evidence could never pass (D68).
    SeamCheck checkSeam(const Reconstruction& m, const std::set<uint32_t>& src_side,
                        double max_error_px = 8.0, double min_pair_frac = 0.5,
                        size_t max_pairs = 600, bool crossing = true) const {
        SeamCheck sc;
        std::vector<const TwoViewMatches*> cross;
        for (const TwoViewMatches& p : db_.pairs) {
            auto ia = m.images.find(p.image1);
            auto ib = m.images.find(p.image2);
            if (ia == m.images.end() || ib == m.images.end()) continue;
            if (!ia->second.registered || !ib->second.registered) continue;
            if ((src_side.count(p.image1) == src_side.count(p.image2)) == crossing) continue;
            cross.push_back(&p);
        }
        sc.cross_pairs = cross.size();
        if (cross.empty()) return sc;
        // Prefer the pairs with the most evidence, then spread the sample over
        // them: a seam is only as good as its strongest links, and a few
        // hundred are plenty to tell a good merge from a bad one.
        std::stable_sort(cross.begin(), cross.end(), [](const TwoViewMatches* a,
                                                        const TwoViewMatches* b) {
            return a->matches.size() > b->matches.size();
        });
        if (cross.size() > max_pairs) cross.resize(max_pairs);

        const double scale = modelScaleOf(m);
        std::vector<double> fracs;
        for (const TwoViewMatches* p : cross) {
            double frac = pairAgreement(m, *p, max_error_px, scale);
            if (frac < 0) continue;
            fracs.push_back(frac);
            sc.tested++;
            if (frac >= min_pair_frac) sc.agree++;
        }
        if (!fracs.empty()) {
            std::sort(fracs.begin(), fracs.end());
            sc.median_frac = fracs[fracs.size() / 2];
        }
        return sc;
    }

    // ---- split a model along the geometries it violates (D45) --------------
    //
    // The same measurement, applied to every verified pair inside one model,
    // says more than pass/fail: it says *where* the model stops being true.
    // Keep only the pairs the model reproduces, and the images fall into
    // connected groups. One group means the model is coherent. Two large ones
    // joined by nothing means two pieces of the capture were welded at the
    // wrong relative pose -- by a merge, or by a chain of registrations through
    // repeated structure -- and no bundle adjustment will ever pull them apart,
    // because each piece is internally perfect.
    //
    // Splitting is the honest response: the pieces are real reconstructions,
    // and once separated they can be re-merged (this time against the seam
    // test) or grown independently. Images in groups too small to keep are
    // simply de-registered; growth will offer them a place again.
    struct SplitStats {
        size_t pairs_tested = 0, pairs_agree = 0;
        size_t groups = 0;          // connected groups of agreeing images
        size_t largest = 0;
        size_t dropped_images = 0;  // in groups too small to keep
        // Per-pair fraction explained, sorted. A model with a real problem has
        // a bimodal distribution -- most pairs near 1, a tail near 0 -- while a
        // threshold that is merely too tight shows a smooth spread.
        std::vector<double> fractions;
        double percentile(double q) const {
            if (fractions.empty()) return 0;
            size_t i = (size_t)(q * (double)(fractions.size() - 1));
            return fractions[i];
        }
    };

    std::vector<Reconstruction> splitInconsistent(const Reconstruction& m, double max_error_px,
                                                  double min_pair_frac, int min_matches,
                                                  size_t min_group, SplitStats* out = nullptr) const {
        SplitStats st;
        std::vector<uint32_t> ids;
        std::map<uint32_t, size_t> pos;
        for (const auto& kv : m.images)
            if (kv.second.registered) { pos[kv.first] = ids.size(); ids.push_back(kv.first); }
        if (ids.size() < 2) return {m};

        std::vector<size_t> parent(ids.size());
        for (size_t i = 0; i < parent.size(); i++) parent[i] = i;
        std::function<size_t(size_t)> find = [&](size_t x) {
            while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
            return x;
        };
        const double scale = modelScaleOf(m);
        auto score = [&](const TwoViewMatches& p) {
            return (int)p.matches.size() < min_matches ? -1.0
                : pairAgreement(m, p, max_error_px, scale);
        };
        const size_t pairs = db_.pairs.size();
        std::vector<double> scores;
        constexpr int64_t grain = 256;
        if (pairs > grain && opt_.threads != 1 && spirula::cpu_thread_limit() != 1) {
            auto& pool = bacpu::Pool::get();
            const int width = pool.width();
            const int workers = opt_.threads > 0 ? std::min(opt_.threads, width) : width;
            if (workers > 1) {
                scores.resize(pairs);
                const int tasks = bacpu::taskCount(pairs, grain, 8 * workers);
                pool.run(tasks, workers, [&](int task, int) {
                    int64_t lo, hi;
                    bacpu::taskRange(pairs, tasks, task, lo, hi);
                    for (int64_t i = lo; i < hi; i++) scores[i] = score(db_.pairs[i]);
                });
            }
        }
        std::vector<std::pair<size_t, size_t>> against;   // pairs tested that the model does not reproduce
        // Consume in database order so path disputes and union roots stay unchanged.
        for (size_t i = 0; i < pairs; i++) {
            const TwoViewMatches& p = db_.pairs[i];
            const double frac = scores.empty() ? score(p) : scores[i];
            if (frac < 0) continue;
            auto a = pos.find(p.image1);
            auto b = pos.find(p.image2);
            st.pairs_tested++;
            st.fractions.push_back(frac);
            if (frac < min_pair_frac) {
                against.emplace_back(a->second, b->second);
                continue;
            }
            st.pairs_agree++;
            size_t ra = find(a->second), rb = find(b->second);
            if (ra != rb) parent[ra] = rb;
        }
        // A path held through every solve is one walk whatever its pairs say:
        // on a bare landing they are the operator's jacket. An image the model
        // lacks is stepped over.
        if (priors_)
            for (size_t i = 0; i < ids.size(); i++) {
                if (!priors_->holds(ids[i])) continue;
                uint32_t nx = priors_->nextOnPath(ids[i]);
                while (nx != ~0u && !pos.count(nx)) nx = priors_->nextOnPath(nx);
                if (nx == ~0u || !priors_->holds(nx)) continue;
                const size_t ra = find(i), rb = find(pos[nx]);
                if (ra != rb) parent[ra] = rb;
            }
        // Any other path something followed without a break ties its next
        // image where no pair speaks against that: across a pan nothing matched
        // over, the groups either side are one walk. Where pairs speak, they stand.
        for (bool tied = priors_ != nullptr; tied;) {
            tied = false;
            std::set<std::pair<size_t, size_t>> disputed;
            for (const auto& ab : against) {
                const size_t ra = find(ab.first), rb = find(ab.second);
                if (ra != rb) disputed.insert({std::min(ra, rb), std::max(ra, rb)});
            }
            for (size_t i = 0; i < ids.size(); i++) {
                auto nx = pos.find(priors_->nextOnPath(ids[i]));
                if (nx == pos.end()) continue;
                const size_t ra = find(i), rb = find(nx->second);
                if (ra == rb || disputed.count({std::min(ra, rb), std::max(ra, rb)})) continue;
                parent[ra] = rb;
                tied = true;
                break;
            }
        }
        // A calibrated rig holds a frame's images at one relative pose, which ties
        // them as surely as an agreeing pair: back-to-back fisheyes share no
        // matches, and a 4000-image capture split into its lenses and merged back.
        if (rigs_) {
            std::map<std::pair<uint32_t, uint32_t>, size_t> frame_of;
            for (size_t i = 0; i < ids.size(); i++) {
                const RigSlot sl = rigs_->slot(ids[i]);
                if (!sl.valid() || m.rig_detached.count(ids[i]) || sl.rig >= m.rigs.size() ||
                    !m.rigs[sl.rig].usable(sl.member))
                    continue;
                auto it = frame_of.emplace(std::make_pair(sl.rig, sl.frame), i).first;
                size_t ra = find(i), rb = find(it->second);
                if (ra != rb) parent[ra] = rb;
            }
        }

        std::sort(st.fractions.begin(), st.fractions.end());
        std::map<size_t, std::vector<uint32_t>> groups;
        for (size_t i = 0; i < ids.size(); i++) groups[find(i)].push_back(ids[i]);
        std::vector<std::vector<uint32_t>> gs;
        for (auto& kv : groups) gs.push_back(std::move(kv.second));
        std::sort(gs.begin(), gs.end(),
                  [](const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
                      return a.size() > b.size();
                  });
        st.groups = gs.size();
        st.largest = gs.empty() ? 0 : gs[0].size();
        if (out) *out = st;
        if (gs.size() <= 1) return {m};

        std::vector<Reconstruction> parts;
        for (const std::vector<uint32_t>& g : gs) {
            if (g.size() < min_group) { st.dropped_images += g.size(); continue; }
            std::set<uint32_t> keep(g.begin(), g.end());
            parts.push_back(subsetModel(m, keep));
        }
        if (out) *out = st;
        if (parts.empty()) return {m};
        return parts;
    }

    // "Were these two images matched to each other with real support?" -- the
    // question findDuplicateStructure needs the correspondence graph for
    // (D45). Built once per call over the verified pair list.
    MatchedFn matchedPredicate(int min_matches = 15) const {
        auto index = std::make_shared<std::set<std::pair<uint32_t, uint32_t>>>();
        for (const TwoViewMatches& p : db_.pairs) {
            if ((int)p.matches.size() < min_matches) continue;
            uint32_t a = p.image1, b = p.image2;
            if (a > b) std::swap(a, b);
            index->insert({a, b});
        }
        return [index](uint32_t a, uint32_t b) {
            if (a > b) std::swap(a, b);
            return index->count({a, b}) > 0;
        };
    }

    // Bundle-adjust every component at once with one shared set of intrinsics
    // per camera group (D45; runJointBA). Cheaper than it sounds -- it is one
    // solve instead of N -- and it is the only place where a small component's
    // intrinsics are constrained by the big component's evidence. Each model is
    // then filtered and re-refined through the ordinary path, so the same
    // observation and image gates apply as after any other BA.
    // `coarse` runs the solve to the growth-phase tolerance instead of the
    // solver's full one. A merge tree's intermediate levels are each followed
    // by more merges, more growth and another joint solve, so converging one
    // tightly is work the next level throws away; the passes that make
    // kill-or-keep decisions (audit, refine) are tight, and they run last.
    void jointRefine(std::vector<Reconstruction>& models, bool coarse = false) {
        ensureSetup();
        size_t live = 0;
        for (const Reconstruction& m : models)
            if (m.numRegistered() >= 2) live++;
        if (live < 2) return;
        BundleOptions bo;
        bo.real = baReal(coarse);
        bo.device = opt_.device;
        bo.device_selector = opt_.device_selector;
        bo.threads = opt_.threads;
        bo.verbose = false;
        bo.loss = opt_.ba_loss;
        bo.loss_param = (float)(opt_.ba_loss_param * medianPixelScale());
        bo.refine_principal_point = opt_.refine_principal_point || final_.pp;
        bo.refine_extra_params = opt_.refine_extra_params || final_.extra;
        bo.pp_min_images = opt_.pp_min_images;
        bo.held_cameras = &opt_.held_cameras;
        bo.solver = opt_.ba_solver;
        if (coarse && opt_.ba_growth_rtol > 0) {
            bo.rtol = opt_.ba_growth_rtol;
            bo.patience = opt_.ba_growth_patience;
        }
        bo.shared_ctx = &baContext(coarse);
        bo.over_budget_throws = true;
        bo.rigs = rigs_;
        bo.refine_rigs = opt_.refine_rigs;
        for (Reconstruction& m : models) calibrateRigs(m);
        std::vector<PosePriors> pfs(models.size());
        std::vector<const PosePriors*> pp(models.size(), nullptr);
        if (priors_)
            for (size_t i = 0; i < models.size(); i++) {
                pfs[i] = priorFactors(models[i]);
                pp[i] = &pfs[i];
            }
        // One problem if it fits, and the device decides whether it does. A
        // capture cut into hundreds of atoms puts every atom's images in the
        // solve at once -- 5356 images arrive as 11564 image-instances at 2.2x
        // cover -- and on an 8 GB card that is over the budget before the tree
        // has merged anything. There is nothing below CG to fall back to, so
        // the answer has to be a smaller problem (D65).
        //
        // Splitting is sound because the models are coupled only through the
        // intrinsics: no 3D point is shared between two of them. So a batch is
        // a self-contained bundle adjustment, and the only thing that must not
        // vary between batches is what they conclude about the cameras -- see
        // below.
        for (int batches = 1;; ) {
            try {
                jointRefineBatched(models, bo, batches, pp);
                break;
            } catch (const BAOverBudget& e) {
                const int want =
                    std::max(batches + 1, (int)std::ceil(e.need_mb / e.budget_mb * batches));
                if (want > 64) {
                    slog::err_raw(slog::Tag::Map,
                                  "[map] joint solve exceeds memory budget across 64 batches; keeping unrefined models");
                    return;
                }
                if (opt_.verbose)
                    slog::diag(slog::Tag::Map,
                               "[map] the joint solve needs %.0f MB against a %.0f MB budget: "
                               "splitting it %d ways", e.need_mb, e.budget_mb, want);
                batches = want;
            } catch (const Cancelled&) {
                throw;
            } catch (const std::exception& e) {
                slog::err_raw(slog::Tag::Map,
                              "[map] joint solve failed: " + std::string(e.what()) +
                              "; keeping unrefined models");
                return;
            }
        }
        // Deliberately no per-model refine afterwards: that would re-fit each
        // component's intrinsics to its own observations and undo the sharing
        // this pass exists for. Observations the shared solution no longer
        // explains are dropped by the next audit or growth pass, which refine
        // through the ordinary gates.
        clearCameraConsensus();
        for (const Reconstruction& m : models) recordCameras(m);
    }

private:
    // `batches` solves over disjoint groups of models, dealt round-robin from
    // largest to smallest so every group is a representative sample of the
    // capture -- each one has to determine the intrinsics on its own evidence,
    // and a group of only the small models could not.
    //
    // The first group's cameras are then the answer for all of them. Letting
    // each group keep its own would reintroduce exactly what the joint solve
    // exists to prevent: components in different gauges, judged by merge tests
    // measured in pixels. The first group holds the largest models, so it has
    // the most to say; the later groups optimize their poses and points against
    // intrinsics seeded from it and differ from it by far less than the
    // tolerances downstream.
    void jointRefineBatched(std::vector<Reconstruction>& models, const BundleOptions& bo,
                            int batches, const std::vector<const PosePriors*>& pp) {
        if (batches <= 1) {
            runJointBA(models, bo, &pp);
            return;
        }
        std::vector<size_t> order(models.size());
        std::iota(order.begin(), order.end(), (size_t)0);
        std::stable_sort(order.begin(), order.end(), [&models](size_t a, size_t b) {
            return models[a].numRegistered() > models[b].numRegistered();
        });
        std::vector<std::vector<Reconstruction*>> group((size_t)batches);
        std::vector<std::vector<const PosePriors*>> gpp((size_t)batches);
        for (size_t k = 0; k < order.size(); k++) {
            group[k % (size_t)batches].push_back(&models[order[k]]);
            gpp[k % (size_t)batches].push_back(pp[order[k]]);
        }
        std::map<uint32_t, Camera> shared;
        for (size_t b = 0; b < group.size(); b++) {
            if (group[b].size() < 2) continue;
            // Seed this group with what the first one settled on, so it starts
            // where the others are rather than where its own atoms left it.
            if (b)
                for (Reconstruction* m : group[b])
                    for (auto& kv : m->cameras) {
                        auto it = shared.find(kv.first);
                        if (it != shared.end()) kv.second = it->second;
                    }
            runJointBA(group[b], bo, &gpp[b]);
            if (!b)
                for (const Reconstruction* m : group[b])
                    for (const auto& kv : m->cameras) shared.emplace(kv.first, kv.second);
        }
        for (Reconstruction& m : models)
            for (auto& kv : m.cameras) {
                auto it = shared.find(kv.first);
                if (it != shared.end()) kv.second = it->second;
            }
    }

public:

    // ---- camera consensus across sub-models (D45) -------------------------
    //
    // Physically, one camera group is one lens: the same intrinsics whichever
    // component an image ended up in. The mapper used to forget that between
    // models -- every new sub-model started its cameras from the geometric
    // default and ran its own focal search, on a handful of images with almost
    // no parallax.
    //
    // So: a model that is admitted publishes its intrinsics, weighted by how
    // many images constrain them, and every later model starts from the best
    // set published so far instead of from the default. Weight, not recency,
    // decides -- the primary model is built first and is nearly always the
    // best-constrained, and a 12-image component never overwrites it.
    void recordCameras(const Reconstruction& m) {
        std::map<uint32_t, double> weight;
        for (const auto& kv : m.images)
            if (kv.second.registered) weight[kv.second.camera_id] += 1.0;
        for (const auto& kv : weight) {
            auto it = m.cameras.find(kv.first);
            if (it == m.cameras.end()) continue;
            auto cur = cam_consensus_.find(kv.first);
            if (cur == cam_consensus_.end() || kv.second > cur->second.second)
                cam_consensus_[kv.first] = {it->second, kv.second};
        }
    }

    // Drop what earlier models published (the manager re-publishes from the
    // current set, so a model that has since been split or repaired does not
    // keep voting).
    void clearCameraConsensus() { cam_consensus_.clear(); }

    // The intrinsics a fresh model would start from, for reporting.
    const std::map<uint32_t, std::pair<Camera, double>>& cameraConsensus() const {
        return cam_consensus_;
    }

    // Does the rest of the model support a *different* pose for this image
    // than the one it has?
    //
    // Asking whether the current pose is "supported" does not work, and the
    // measurement says why: only the features that carry no 3D point of their
    // own are evidence (an image that was moved wrongly kept its own tracks,
    // which reproject perfectly wherever it went), and that pool is mostly
    // junk -- one-hop graph approximations and matches an earlier filter
    // already rejected.
    //
    // Posing it as a competition does separate. Run the ordinary PnP RANSAC on
    // exactly that pool: if the outside structure has a pose for this image
    // that clears the registration gates and is somewhere else entirely, the
    // image is in the wrong place, and no amount of bundle adjustment will
    // walk it back. If the pool is noise, RANSAC finds nothing and the image
    // is left alone -- which is the common case and costs one failed RANSAC.
    //
    // On a hit, `alternative` is the pose that won, and the caller moves the
    // image there rather than throwing it away: this evidence is by
    // construction weaker than registration demands, but it is decisively
    // better than the pose in place, and the refinement that follows filters
    // the result honestly.
    bool poseContradicted(uint32_t img, Pose& alternative, double settle_factor = 0) const {
        std::vector<Vec3> X, br;
        const Image& im = rec_.images.at(img);
        // Settling a seeded model, points of its own that two others see as well
        // are evidence too: without them one or two sound images in 200 moved.
        const bool settling = settle_factor > 0;
        const double factor = settling ? settle_factor : opt_.audit_alternative_factor;
        for (uint32_t f = 0; f < feats_[img].count(); f++) {
            if (im.point3D_ids[f] != kInvalidPoint3D) {   // evidence it brought itself
                const auto own = settling ? rec_.points3D.find(im.point3D_ids[f]) : rec_.points3D.end();
                if (own == rec_.points3D.end() || own->second.track.size() < 3) continue;
                X.push_back(own->second.xyz);
                br.push_back(bearing(img, f));
                continue;
            }
            for (const Correspondence& c : graph_.at(img, f)) {
                if (c.image_id == img) continue;
                const Image& oi = rec_.images.at(c.image_id);
                if (!oi.registered) continue;
                uint64_t pid = oi.point3D_ids[c.feature_idx];
                if (pid == kInvalidPoint3D) continue;
                auto pt = rec_.points3D.find(pid);
                if (pt == rec_.points3D.end()) continue;
                X.push_back(pt->second.xyz);
                br.push_back(bearing(img, f));
                break;
            }
        }
        const int n = (int)X.size();
        if (n < opt_.audit_min_evidence) return false;  // nothing to contradict it with

        // How well the current pose explains that pool, for comparison.
        const double thr = camOf(img).errRad(opt_.max_reproj_error);
        const double thr2 = thr * thr;
        int cur = 0;
        for (int k = 0; k < n; k++) cur += pnpResidualSq(im.pose, X[k], br[k]) < thr2 ? 1 : 0;

        // The RANSAC below can return at most `n` inliers, so once the pose in
        // place explains enough of the pool that no alternative could clear the
        // dominance bar, there is nothing to find and the search is skipped.
        // Exact, not a heuristic -- the verdict is identical either way -- and
        // it is most of the pass: an image that sits where it belongs explains
        // its own correspondences, so on a settled model almost every image
        // takes this exit. Measured on a 7620-image capture, where the audit
        // ran a RANSAC over 5107 images to move 6 of them, and was the single
        // largest line in the finishing bill on every large capture.
        if (n <= (int)(factor * cur) || n < opt_.audit_min_alternative) {
            if (audit_dump_)
                slog::diag(slog::Tag::Map,
                           "[audit] %s: pool %d, current %d -> ok (no alternative can win)",
                           db_.images[img].name.c_str(), n, cur);
            return false;
        }

        PnPResult r = ransacPnP(X, br, camOf(img).focal(), errPx(img), 0,
                                opt_.audit_ransac_trials);
        bool contradicted = false;
        double rot_deg = 0, shift = 0;
        // Note what is *not* required: a fraction of the pool. The pool of an
        // image that was placed wrongly is enormous precisely because none of
        // it was spliced, so a ratio gate hides the very case this exists for.
        // Absolute support, and dominance over the pose in place, are the honest tests.
        if (r.success && r.num_inliers >= opt_.audit_min_alternative &&
            r.num_inliers > (int)(factor * cur)) {
            // A pose is only "different" if it is different: the alternative
            // usually *is* the current pose, recovered from the same geometry,
            // and finding it again is a confirmation rather than a problem.
            //
            // Both halves have to be tested. An image put down in the wrong
            // *place* -- a repeated facade, the same corridor one floor up --
            // keeps its orientation and only moves, which is precisely the
            // failure that survived a rotation-only test on a dataset.
            Mat3 D = mul(r.pose.R, transpose(im.pose.R));
            double tr = std::max(-1.0, std::min(1.0, (D[0] + D[4] + D[8] - 1) * 0.5));
            rot_deg = std::acos(tr) * 180.0 / M_PI;
            shift = (cameraCenter(r.pose) - cameraCenter(im.pose)).norm() / modelScale();
            contradicted =
                rot_deg > opt_.audit_min_rotation_deg || shift > opt_.audit_min_shift_frac;
            // The sequence neighbours vouch for the pose in place: what a
            // duplicate elsewhere explains does not unseat what they see (D79).
            if (contradicted && seq_ && nearVouches(img, im.pose, r.pose)) contradicted = false;
            // So does the gyro: a pose that turns as the sensor says it did.
            if (contradicted && priors_ && priorVouches(img, im.pose, r.pose)) {
                contradicted = false;
                prior_vouched_++;
            }
            if (contradicted) alternative = r.pose;
        }
        if (audit_dump_)
            slog::diag(slog::Tag::Map,
                       "[audit] %s: pool %d, current %d, alternative %d, rot %.1f deg, shift %.4f "
                       "-> %s", db_.images[img].name.c_str(), n, cur,
                       r.success ? r.num_inliers : 0, rot_deg, shift,
                       contradicted ? "CONTRADICTED" : "ok");
        return contradicted;
    }

    // Whether `cur` explains at least min_num_pnp_inliers of the image's
    // correspondences to its sequence neighbours' points, and more than `alt`.
    bool nearVouches(uint32_t img, const Pose& cur, const Pose& alt) const {
        const double thr = camOf(img).errRad(opt_.max_reproj_error);
        const double thr2 = thr * thr;
        int n_cur = 0, n_alt = 0;
        for (uint32_t f = 0; f < feats_[img].count(); f++)
            for (const Correspondence& c : graph_.at(img, f)) {
                if (!nearby(img, c.image_id)) continue;
                const Image& oi = rec_.images.at(c.image_id);
                if (!oi.registered) continue;
                const uint64_t pid = oi.point3D_ids[c.feature_idx];
                if (pid == kInvalidPoint3D) continue;
                auto pt = rec_.points3D.find(pid);
                if (pt == rec_.points3D.end()) continue;
                const Vec3 b = bearing(img, f);
                n_cur += pnpResidualSq(cur, pt->second.xyz, b) < thr2 ? 1 : 0;
                n_alt += pnpResidualSq(alt, pt->second.xyz, b) < thr2 ? 1 : 0;
                break;
            }
        return n_cur >= opt_.min_num_pnp_inliers && n_cur > n_alt;
    }

    // ---- sensor priors (sfm/core/PriorSource.h) ---------------------------

    std::vector<PosedImage> posedImages(const Reconstruction& rec) const {
        std::vector<PosedImage> out;
        for (const auto& kv : rec.images) {
            if (!kv.second.registered) continue;
            PosedImage p;
            p.image = kv.first;
            p.camera = kv.first < cam_ids_.size() ? cam_ids_[kv.first] : kv.second.camera_id;
            p.pose = kv.second.pose;
            out.push_back(p);
        }
        return out;
    }

    // An adopted model registers before any solve of its own sets gps_frame_, so
    // it is checked through its own fit: a source serves several models at once.
    void fitGpsFrame() {
        const PosePriors pf = priors_ ? priors_->factors(posedImages(rec_)) : PosePriors{};
        gps_frame_ = pf.gps;
        setLevelFrame(pf.level);
    }

    // The factors a solve over `rec` takes, in rec's own gauge.
    PosePriors priorFactors(const Reconstruction& rec) {
        if (!priors_) return PosePriors{};
        PosePriors pf = priors_->factors(posedImages(rec));
        prior_stats_.rotations = pf.rotations.size();
        prior_stats_.ups = pf.ups.size();
        prior_stats_.centres = pf.centres.size();
        return pf;
    }

    // The camera rotation a placed neighbour and the gyro predict for `img`,
    // from the neighbour whose prior is tightest. False without one.
    bool priorRotation(uint32_t img, Mat3& R, double& sigma_deg) const {
        if (!priors_) return false;
        bool have = false;
        for (uint32_t j : priors_->neighbours(img)) {
            auto it = rec_.images.find(j);
            if (it == rec_.images.end() || !it->second.registered) continue;
            Mat3 Rji;
            double sig;
            if (!priors_->relativeRotation(j, img, Rji, sig)) continue;
            const double deg = sig * 180.0 / M_PI;
            if (have && deg >= sigma_deg) continue;
            R = mul(Rji, it->second.pose.R);
            sigma_deg = deg;
            have = true;
        }
        return have;
    }

    double priorTolDeg(double sigma_deg) const {
        return std::max(opt_.prior_rot_tol_deg, 3.0 * sigma_deg);
    }

    // Whether `cur` turns as the gyro says and `alt` does not.
    bool priorVouches(uint32_t img, const Pose& cur, const Pose& alt) const {
        Mat3 Rp;
        double sig;
        if (!priorRotation(img, Rp, sig)) return false;
        const double tol = priorTolDeg(sig);
        return rotationAngleDeg(mul(cur.R, transpose(Rp))) <= tol &&
               rotationAngleDeg(mul(alt.R, transpose(Rp))) > tol;
    }

    // Hold a PnP pose to the gyro's rotation: one that turned the wrong way is
    // re-solved with the rotation fixed (replacing `r`), and the registration
    // refused (false) when that finds too little.
    bool priorCheckPose(uint32_t img, const std::vector<Vec3>& X, const std::vector<Vec3>& br,
                        PnPResult& r, bool& constrained) {
        constrained = false;
        Mat3 Rp;
        double sig;
        if (!priorRotation(img, Rp, sig)) return true;
        const double tol = priorTolDeg(sig);
        if (rotationAngleDeg(mul(r.pose.R, transpose(Rp))) <= tol) return true;
        // The prediction is good to a degree, not a pixel: the translation
        // under a radius widened by the tolerance, a free refinement from
        // there kept within it, and the image's own radius to judge.
        const Camera& cam = camOf(img);
        const double loose_px = std::max(errPx(img), tol * M_PI / 180.0 * cam.focal());
        PnPResult k = ransacPnPKnownRotation(X, br, Rp, cam.focal(), loose_px);
        if (k.success && k.num_inliers >= opt_.min_num_pnp_inliers) {
            Pose refined = k.pose;
            if (refinePose(X, br, k.inlier_mask, refined) &&
                rotationAngleDeg(mul(refined.R, transpose(Rp))) <= tol)
                k.pose = refined;
            classify(img, X, br, k);
        }
        if (prior_dump_)
            slog::diag(slog::Tag::Map,
                       "[prior] %s: PnP rotation %.1f deg off the gyro's (tol %.1f); held pose "
                       "%d/%zu inliers against %d", db_.images[img].name.c_str(),
                       rotationAngleDeg(mul(r.pose.R, transpose(Rp))), tol,
                       k.success ? k.num_inliers : 0, X.size(), r.num_inliers);
        if (!k.success || k.num_inliers < opt_.min_num_pnp_inliers) {
            prior_stats_.refused++;
            return false;
        }
        r = k;
        constrained = true;
        prior_stats_.corrected++;
        return true;
    }

    void setLevelFrame(const LevelFrame& f) {
        if (!level_latched_) level_frame_ = f;
    }

    // A PnP pose of an image that declares its up, against the up the last solve's
    // level images agreed on: tilted past the tolerance, refused. Refused images
    // never vote, so past kLevelLatchFrac of the checked ones the prior is off for the run.
    bool levelCheck(uint32_t img, const Pose& pose) {
        Vec3 u;
        if (!priors_ || !level_frame_.ok || !priors_->declaredUp(img, u)) return true;
        prior_stats_.level_checked++;
        prior_stats_.level_tol = level_frame_.tol_deg;
        level_checked_imgs_.insert(img);
        const Vec3 g = mul(pose.R, level_frame_.up_w);
        const double tilt = std::atan2(g.cross(u).norm(), g.dot(u)) * 180.0 / M_PI;
        if (tilt <= level_frame_.tol_deg) return true;
        prior_stats_.level_refused++;
        level_refused_imgs_.insert(img);
        if (opt_.verbose)
            slog::diag(slog::Tag::Map, "[prior] level: %s refused, tilted %.2f deg (tol %.1f)",
                       db_.images[img].name.c_str(), tilt, level_frame_.tol_deg);
        const size_t seen = level_checked_imgs_.size(), bad = level_refused_imgs_.size();
        if (!level_frame_.measured && seen >= kLevelLatchMinImages &&
            (double)bad > kLevelLatchFrac * (double)seen) {
            level_latched_ = true;
            prior_stats_.level_latched = true;
            level_frame_ = LevelFrame{};
            priors_->disableLevel();
            slog::diag(slog::Tag::Map,
                       "[prior] level: %zu of %zu checked images tilted past %.1f deg; the level "
                       "prior is off for this run",
                       bad, seen, prior_stats_.level_tol);
        }
        return false;
    }

    // A PnP pose against the GPS, through the last solve's fit: four radii off
    // right after an in-radius registration is a wrong-place PnP and refused;
    // three in a row beyond the radius is drift, and asks for a global BA soon.
    bool gpsCheck(uint32_t img, const Pose& pose, bool* measured = nullptr) {
        double d;
        if (!priors_ || !gps_frame_.ok || !priors_->positionError(img, pose, gps_frame_, d))
            return true;
        prior_stats_.gps_checked++;
        gps_checked_imgs_.insert(img);
        if (measured) *measured = true;
        const double gate =
            gps_frame_.gateAt(mul(gps_frame_.A, cameraCenter(pose)) + gps_frame_.t);
        prior_stats_.gps_gate = gate;
        // Refused once: a second PnP there is taken, so a fix that is itself the outlier
        // (a phone's bracket 45 m off, a hover's first fit) cannot spend every trial.
        if (d > kGpsRefuseGates * gate && gps_last_in_ && gps_deferred_imgs_.insert(img).second) {
            reg_fail_.gps_far++;
            prior_stats_.gps_refused++;
            gps_refused_imgs_[img]++;
            if (opt_.verbose)
                slog::diag(slog::Tag::Map, "[prior] GPS: %s refused, %.1f m off the fit",
                           db_.images[img].name.c_str(), d);
            latchGps();
            return false;
        }
        gps_refused_imgs_.erase(img);
        gps_last_in_ = d <= gate;
        if (d <= gate) {
            gps_out_run_ = 0;
            gps_in_since_ba_ = true;
            gps_ba_backoff_ = 1;
            return true;
        }
        prior_stats_.gps_out++;
        if (++gps_out_run_ >= 3 && gpsBaDue() && !ba_requested_) {
            ba_requested_ = true;
            if (!gps_in_since_ba_) gps_ba_backoff_ = std::min(2 * gps_ba_backoff_, 1u << 10);
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[prior] GPS: %s is %.2f m off the fit, %u in a row beyond %.2f m; "
                           "bundle adjusting now",
                           db_.images[img].name.c_str(), d, gps_out_run_, gate);
        }
        return true;
    }

    // A BA the GPS asks for waits ten registrations, or 5% growth (half COLMAP's 10% schedule)
    // once that is more, doubled for each asked BA that brought no check back inside: GPS no
    // BA pulls in (a lagging or drifting fix) otherwise asks every ten, n^2/10 BA work in all.
    bool gpsBaDue() const {
        const double wait = std::max(10.0, 0.05 * rec_.numRegistered());
        return gps_regs_since_ba_ >= gps_ba_backoff_ * wait;
    }

    // A wrong-place PnP is refused once and placed later; images that stay refused
    // past kGpsLatchFrac of those checked mean the frame is wrong. The model drops it,
    // its centre factors, and the trials the refusals took, and ranks again.
    void latchGps() {
        const size_t bad = gps_refused_imgs_.size(), seen = gps_checked_imgs_.size();
        if (bad < kGpsLatchMinImages || (double)bad <= kGpsLatchFrac * (double)seen) return;
        gps_latched_ = true;
        gps_latch_rerank_ = true;
        gps_frame_ = GpsFrame{};
        prior_stats_.gps_latched++;
        for (const auto& [img, n] : gps_refused_imgs_)
            reg_trials_[img] = std::max(0, reg_trials_[img] - n);
        gps_refused_imgs_.clear();
        slog::diag(slog::Tag::Map,
                   "[prior] GPS: %zu of %zu checked images refused beyond %.0f m; this model "
                   "drops its GPS frame, and applies none of the GPS fits stated below",
                   bad, seen, kGpsRefuseGates * prior_stats_.gps_gate);
    }

    // The scale half of gpsCheck: whether growth has left the GPS's scale, over 60-150 m of
    // walked track. Detection only -- a no-op rescale and an inverted one both recover to the
    // live arm's tail (nulls b/d), so the requested BA is what sets the block's scale.
    void gpsScaleCheck(uint32_t img) {
        if (opt_.gps_scale_band <= 0 || !priors_ || !gps_frame_.ok) return;
        bss_checks_++;
        const std::vector<bss::Frame> f = bssFrames();
        const size_t k = bssIndex(f, img);
        if (k == f.size()) return;  // a rig-mate of a position already held, or no fix
        if (bss_all_ <= 0) bss_all_ = bss::globalRatio(f);
        const bss::Reading r = bss::read(f, k, bss_all_);
        if (scale_dump_) bssDump(img, r);
        bss_stored_.push_back({bss_checks_, img, r});
        if (bss_stored_.size() > bss::kEndChecks) bss_stored_.erase(bss_stored_.begin());
        bss::addReading(r, bss_hist_);
        if (ba_requested_ || gps_regs_since_ba_ < 10) return;
        if (!bss::pickOver(r, bss::kTauRun).ok) return;
        const bss::Pick p =
            bss::pickOver(bss::maskNoise(r, bss::noiseOf(bss_hist_), bss::kTauRun), bss::kTauRun);
        if (!p.ok) return;
        bssRequest(f[k].img, p, r, false);
        prior_stats_.gps_scale_ba++;
        ba_requested_ = true;
    }

    // After growth, once: the strongest of the last checks since the last BA, against lower
    // thresholds, with any seam-crossing window masked first -- it reads like a scale error and
    // would otherwise win the pick (a canopy drone capture chose a seam step, 1.046, over 0.958).
    void gpsScaleEnd() {
        if (opt_.gps_scale_band <= 0 || !priors_ || !gps_frame_.ok) return;
        const bss::Noise z = bss::noiseOf(bss_hist_);
        const std::vector<bss::Frame> f = bssFrames();
        std::vector<bss::Reading> rs;
        std::vector<uint32_t> imgs;
        for (const BssStored& st : bss_stored_)
            if (st.check > bss_last_ba_) {
                const size_t sk = bssIndex(f, st.img);
                if (sk == f.size()) continue;
                rs.push_back(bss::maskNoise(bss::maskSeamJumps(f, sk, st.r, bss::kSeamJump), z,
                                            bss::kTauEnd));
                imgs.push_back(st.img);
            }
        if (rs.empty()) return;
        if (!bss::anyReadable(z, bss::kTauEnd)) {
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[prior] GPS scale after growth: no length readable, the readings "
                           "spread %.3f/%.3f/%.3f over 60/100/150 m", z.sigma[0], z.sigma[1],
                           z.sigma[2]);
            return;
        }
        size_t w;
        const bss::Pick p = bss::pickEnd(rs, w);
        if (opt_.verbose)
            slog::diag(slog::Tag::Map,
                       "[prior] GPS scale after growth: strongest of %zu check(s) %s reads %.3f "
                       "over %.0f m (%s side), threshold %.3f%s",
                       rs.size(), db_.images[imgs[w]].name.c_str(), std::exp(p.x),
                       bss::kLength[p.l], p.side ? "later" : "earlier", bss::kTauEnd[p.l],
                       p.ok ? "; bundle adjusting" : "");
        if (!p.ok) return;
        const size_t k = bssIndex(f, imgs[w]);
        if (k == f.size()) return;
        bssRequest(f[k].img, p, rs[w], true);
        prior_stats_.gps_scale_end++;
    }

    struct BssStored {
        uint32_t check = 0, img = 0;
        bss::Reading r;
    };

    std::pair<int64_t, int64_t> bssKey(uint32_t i) const {
        const int64_t sq = seq_ ? seq_->sequenceOf(i) : 0;
        const int64_t ps = seq_ && seq_->has(i) ? seq_->pos[i] : (int64_t)i;
        return {sq, ps};
    }

    // Growth starts from a solved model: whatever is registered counts as before any BA, and
    // its frames' readings seed the noise gate, so an adopted model is judged from its first
    // registration on (a drift 20 registrations in would otherwise read before the gate opens).
    void bssStart() {
        bss_stamp_.assign(db_.images.size(), kBssUnseen);
        for (const auto& kv : rec_.images)
            if (kv.second.registered && kv.first < bss_stamp_.size()) bss_stamp_[kv.first] = 0;
        bss_checks_ = bss_last_ba_ = 0;
        bss_all_ = -1;
        bss_stored_.clear();
        for (auto& h : bss_hist_) h.clear();
        bss_pending_ = -1;
        if (!priors_) return;
        if (bss_fix_.empty())
            for (uint32_t i = 0; i < db_.images.size(); i++) {
                Vec3 p;
                if (priors_->position(i, p)) bss_fix_.emplace(bssKey(i), p);
            }
        if (opt_.gps_scale_band <= 0 || !gps_frame_.ok) return;
        const std::vector<bss::Frame> f = bssFrames();
        const double all = bss::globalRatio(f);
        for (size_t k = 0; k < f.size() && all > 0; k++)
            bss::addReading(bss::read(f, k, all), bss_hist_);
    }

    void bssStamp() {
        for (const auto& kv : rec_.images) {
            if (kv.first >= bss_stamp_.size()) continue;
            uint32_t& st = bss_stamp_[kv.first];
            if (!kv.second.registered) st = kBssUnseen;
            else if (st == kBssUnseen) st = bss_checks_;
        }
    }

    std::vector<bss::Frame> bssFrames() {
        bssStamp();
        std::vector<bss::Frame> all;
        for (const auto& kv : rec_.images) {
            Vec3 p;
            if (!kv.second.registered || kv.first >= bss_stamp_.size() ||
                !priors_->position(kv.first, p))
                continue;
            bss::Frame fr;
            fr.img = kv.first;
            const auto key = bssKey(kv.first);
            fr.seq = key.first;
            fr.pos = key.second;
            fr.stamp = bss_stamp_[kv.first];
            auto pred = bss_fix_.find({key.first, key.second - 1});
            fr.fresh = pred == bss_fix_.end() || pred->second.x != p.x ||
                       pred->second.y != p.y || pred->second.z != p.z;
            fr.c = mul(gps_frame_.A, cameraCenter(kv.second.pose)) + gps_frame_.t;
            fr.g = p;
            if (gps_frame_.flat) fr.c.z = fr.g.z = 0;
            all.push_back(fr);
        }
        return bss::collapse(std::move(all));
    }

    static size_t bssIndex(const std::vector<bss::Frame>& f, uint32_t img) {
        for (size_t i = 0; i < f.size(); i++)
            if (f[i].img == img) return i;
        return f.size();
    }

    static void bssSide(const bss::Reading& r, int side, double (&x)[3]) {
        for (int l = 0; l < bss::kLengths; l++) x[l] = r.have[side][l] ? r.x[side][l] : NAN;
    }

    // Record a scale-detection request for `img` and ask the caller for a BA: no rescale, see
    // gpsScaleCheck.
    void bssRequest(uint32_t img, const bss::Pick& p, const bss::Reading& r, bool end) {
        PriorStats::ScaleRequest q;
        q.check = bss_checks_;
        q.img = img;
        q.end = end;
        q.side = p.side;
        q.l = p.l;
        bssSide(r, p.side, q.x);
        if (opt_.verbose) {
            const auto nm = [&](uint32_t i) { return db_.images[i].name.c_str(); };
            slog::diag(slog::Tag::Map,
                       "[prior] GPS scale%s: %s reads %.3f/%.3f/%.3f over 60/100/150 m (%s "
                       "side); bundle adjusting",
                       end ? " after growth" : "", nm(q.img), std::exp(q.x[0]),
                       std::exp(q.x[1]), std::exp(q.x[2]), p.side ? "later" : "earlier");
        }
        bss_pending_ = (long)prior_stats_.scale_requests.size();
        prior_stats_.scale_requests.push_back(q);
    }

    // Every BA: what registered before it is solved; a pending request reads its window again.
    void bssAfterBa() {
        if (bss_stamp_.empty()) return;
        bssStamp();
        bss_last_ba_ = bss_checks_;
        bss_all_ = -1;
        if (bss_pending_ < 0 || !priors_ || !gps_frame_.ok) return;
        PriorStats::ScaleRequest& q = prior_stats_.scale_requests[(size_t)bss_pending_];
        bss_pending_ = -1;
        const std::vector<bss::Frame> f = bssFrames();
        const size_t k = bssIndex(f, q.img);
        if (k == f.size()) return;
        bss_all_ = bss::globalRatio(f);
        bssSide(bss::read(f, k, bss_all_), q.side, q.post);
        if (opt_.verbose)
            slog::diag(slog::Tag::Map,
                       "[prior] GPS scale: after the bundle adjustment %s reads %.3f/%.3f/%.3f "
                       "(at the request %.3f/%.3f/%.3f)",
                       db_.images[q.img].name.c_str(), std::exp(q.post[0]), std::exp(q.post[1]),
                       std::exp(q.post[2]), std::exp(q.x[0]), std::exp(q.x[1]), std::exp(q.x[2]));
    }

    // SS_SFM_SCALE_DUMP=1: check, image, registered, last BA's check, the six ratios
    // (earlier then later side, 60/100/150 m; 0 = too short) and the whole model's ratio.
    void bssDump(uint32_t img, const bss::Reading& r) const {
        double v[6];
        for (int i = 0; i < 6; i++) v[i] = r.have[i / 3][i % 3] ? std::exp(r.x[i / 3][i % 3]) : 0;
        slog::diag(slog::Tag::Map, "[scale] %u %s %u %u %.5f %.5f %.5f %.5f %.5f %.5f %.6f",
                   bss_checks_, db_.images[img].name.c_str(), rec_.numRegistered(), bss_last_ba_,
                   v[0], v[1], v[2], v[3], v[4], v[5], bss_all_);
    }

    // A length to measure pose differences against, since a reconstruction has
    // no units: the RMS distance of the registered camera centers from their
    // centroid. Cached per adopted model -- the audit asks for it once per
    // image and the model does not move underneath it.
    double modelScale() const {
        if (scale_cache_ > 0) return scale_cache_;
        Vec3 c{0, 0, 0};
        size_t n = 0;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) { c = c + cameraCenter(kv.second.pose); n++; }
        if (!n) return scale_cache_ = 1.0;
        c = c * (1.0 / (double)n);
        double s = 0;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) {
                Vec3 d = cameraCenter(kv.second.pose) - c;
                s += d.dot(d);
            }
        return scale_cache_ = std::max(1e-12, std::sqrt(s / (double)n));
    }

    // The same scale for a model the mapper has not adopted (checkSeam works
    // on a candidate merge, which is nobody's `rec_` yet).
    static double modelScaleOf(const Reconstruction& m) {
        Vec3 c{0, 0, 0};
        size_t n = 0;
        for (const auto& kv : m.images)
            if (kv.second.registered) { c = c + cameraCenter(kv.second.pose); n++; }
        if (!n) return 1.0;
        c = c * (1.0 / (double)n);
        double s = 0;
        for (const auto& kv : m.images)
            if (kv.second.registered) {
                Vec3 d = cameraCenter(kv.second.pose) - c;
                s += d.dot(d);
            }
        return std::max(1e-12, std::sqrt(s / (double)n));
    }

    // Restrict every seed and every registration to a subset of the database
    // (empty = the whole thing). This is what lets one Mapper reconstruct a
    // *cluster* without copying the graph, the features or the match database:
    // a hierarchical run partitions the images and reconstructs each part with
    // the same object and the same memoized two-view geometry.
    void restrictTo(const std::vector<uint32_t>& images) {
        ensureSetup();
        // A new subset is a new problem: the seed ladder and the used-seed set
        // belong to the last one and would otherwise carry over, starting the
        // next cluster at whatever relaxation the previous one had to reach.
        used_seeds_.clear();
        init_relax_ = seed_phase_ = 0;
        seed_pair_ = nullptr;
        seeded_.clear();
        seed_cand_valid_ = false;  // it is filtered by `allowed`
        if (images.empty()) {
            allow_.clear();
            allow_count_ = db_.images.size();
            return;
        }
        allow_.assign(db_.images.size(), 0);
        for (uint32_t i : images)
            if (i < allow_.size()) allow_[i] = 1;
        allow_count_ = images.size();
    }
    bool allowed(uint32_t img) const { return allow_.empty() || allow_[img]; }
    // Images the mapper may touch: the restriction, or the whole database.
    size_t allowedCount() const { return allow_.empty() ? db_.images.size() : allow_count_; }

    // Bundle-adjust on a context this mapper does not own. Creating a Vulkan
    // device costs far more than reconstructing one atom, so the atom workers
    // (sfm/map/Atoms.h) create a short-lived Mapper per atom over a per-atom
    // sub-database and hand every one of them the worker's own context. Must
    // be set before the first bundle adjustment; a context is not shareable
    // across threads, so one per worker, never one for all of them.
    void useBaContext(VkContext* ctx) { ext_ba_ctx_ = ctx; }

    // The per-group starting intrinsics, after any focal bootstrap. A forty-
    // image atom cannot determine its own focal and must not search for one
    // (D48), so the atom workers are handed these and told the focal is
    // measured -- which is what the shared mapper's cam_consensus_ did for
    // every atom after the first, only now it holds for the first one too.
    const std::map<uint32_t, Camera>& startingCameras() const { return default_cams_; }

    // Per image, the camera group it belongs to. Filled by setup(), so it is
    // the resolved answer rather than the constructor argument, which may be
    // empty for "one camera for everything".
    const std::vector<uint32_t>& cameraIds() const { return cam_ids_; }

    size_t unclaimed() const { return unclaimedImages(); }
    size_t numImages() const { return db_.images.size(); }
    const MapperOptions& options() const { return opt_; }
    MapperOptions& options() { return opt_; }

private:
    // mergeOne's union without its reprojection and triangulation tests: across an open
    // seam the two halves are metres apart, which is exactly what those tests refuse.
    void fuseSeams(SeamStats& st) {
        std::vector<uint8_t> on_track(db_.images.size(), 0);
        for (const SeamPair& sp : st.open) {
            const TwoViewMatches& p = db_.pairs[sp.pair];
            const Image& ia = rec_.images.at(p.image1);
            const Image& ib = rec_.images.at(p.image2);
            for (const FeatureMatch& fm : p.matches) {
                if (fm.idx1 >= ia.point3D_ids.size() || fm.idx2 >= ib.point3D_ids.size()) continue;
                const uint64_t keep = ia.point3D_ids[fm.idx1], gone = ib.point3D_ids[fm.idx2];
                if (keep == kInvalidPoint3D || gone == kInvalidPoint3D || keep == gone) continue;
                auto ik = rec_.points3D.find(keep), ig = rec_.points3D.find(gone);
                if (ik == rec_.points3D.end() || ig == rec_.points3D.end()) continue;
                Point3D& P = ik->second;
                const Point3D& Q = ig->second;
                if (P.track.size() + Q.track.size() > kSeamMergeMaxTrack) continue;
                bool clash = false;
                for (const TrackElement& a : P.track) on_track[a.image_id] = 1;
                for (const TrackElement& b : Q.track)
                    if (on_track[b.image_id]) { clash = true; break; }
                for (const TrackElement& a : P.track) on_track[a.image_id] = 0;
                if (clash) continue;
                const double wa = (double)P.track.size(), wb = (double)Q.track.size();
                P.xyz = (P.xyz * wa + Q.xyz * wb) * (1.0 / (wa + wb));
                for (const TrackElement& el : Q.track) {
                    rec_.images.at(el.image_id).point3D_ids[el.point2D_idx] = keep;
                    P.track.push_back(el);
                }
                st.points++;
                st.observations += Q.track.size();
                welded_.erase(gone);
                welded_.insert(keep);
                rec_.points3D.erase(ig);
            }
        }
    }

    // The summary's reprojection error (Pipeline.cpp reprojStats), on rec_.
    double meanReprojPx() const {
        double s = 0;
        size_t n = 0;
        for (const auto& kv : rec_.points3D)
            for (const TrackElement& t : kv.second.track) {
                const Image& im = rec_.images.at(t.image_id);
                if (!im.registered) continue;
                const Vec3 pc = mul(im.pose.R, kv.second.xyz) + im.pose.t;
                if (pc.z <= 0) continue;
                const Vec2 px = camOf(t.image_id).project(pc);
                const Vec2 o = kp(t.image_id, t.point2D_idx);
                s += std::hypot(px.x - o.x, px.y - o.y);
                n++;
            }
        return n ? s / (double)n : 0.0;
    }

    // Load an existing model into `rec_`: its poses, its cameras (whose focals
    // are then facts, not guesses), and its points re-added as fresh tracks.
    // Images the model does not hold keep the cleared state resetModel() left.
    void adopt(const Reconstruction& m) {
        ProfTimer adopt_time(g_map_prof.model_adopt);
        size_t missing = 0, name_mismatch = 0, count_mismatch = 0;
        if (rigs_) {
            rec_.rigs = m.rigs;
            rec_.rig_detached = m.rig_detached;
            initRigCalib(rec_);
        }
        // point2D_idx is an index into this run's feature arrays, so a model
        // whose image holds a different number of keypoints indexes different
        // features -- what --compact-unused-features does on one side only.
        std::set<uint32_t> reindexed;
        // The file holds one camera per frame size; this run's grouping says what
        // shares intrinsics, so the parameters land on the camera it gives the
        // image. Frame and pixel_scale stay -- cameras.bin carries neither (D47).
        std::set<uint32_t> adopted;
        for (const auto& kv : m.images) {
            if (!kv.second.registered) continue;
            auto im = rec_.images.find(kv.first);
            if (im == rec_.images.end()) continue;
            auto mc = m.cameras.find(kv.second.camera_id);
            auto cur = rec_.cameras.find(im->second.camera_id);
            if (mc == m.cameras.end() || cur == rec_.cameras.end()) continue;
            if (!adopted.insert(cur->first).second) continue;
            const int w = cur->second.width, h = cur->second.height;
            const double ps = cur->second.pixel_scale;
            cur->second = mc->second;
            cur->second.id = cur->first;
            cur->second.width = w;
            cur->second.height = h;
            cur->second.pixel_scale = ps;
            focal_known_.insert(cur->first);
        }
        for (const auto& kv : m.images) {
            if (!kv.second.registered) continue;
            auto it = rec_.images.find(kv.first);
            if (it == rec_.images.end()) { missing++; continue; }
            // Image ids are positions in this database. A model from a
            // *different* database would adopt cleanly and silently reconstruct
            // nonsense, so the names are checked (the model's carry an
            // extension, the database's do not).
            if (!kv.second.name.empty()) {
                const std::string& want = it->second.name;
                if (kv.second.name.compare(0, want.size(), want) != 0 ||
                    (kv.second.name.size() > want.size() && kv.second.name[want.size()] != '.'))
                    name_mismatch++;
            }
            if (kv.second.points2D.size() != it->second.points2D.size()) {
                count_mismatch++;
                reindexed.insert(kv.first);
            }
            it->second.pose = kv.second.pose;
            it->second.registered = true;
        }
        rec_.points3D.clear();
        rec_.next_point3D_id = 1;
        for (const auto& kv : m.points3D) {
            std::vector<TrackElement> tr;
            for (const TrackElement& e : kv.second.track) {
                auto it = rec_.images.find(e.image_id);
                if (it == rec_.images.end() || !it->second.registered) continue;
                if (reindexed.count(e.image_id)) continue;
                if (e.point2D_idx >= it->second.point3D_ids.size()) continue;
                if (it->second.point3D_ids[e.point2D_idx] != kInvalidPoint3D) continue;
                tr.push_back(e);
            }
            if (tr.size() >= 2) {
                uint64_t id = rec_.addPoint3D(kv.second.xyz, tr);
                rec_.points3D[id].rgb[0] = kv.second.rgb[0];
                rec_.points3D[id].rgb[1] = kv.second.rgb[1];
                rec_.points3D[id].rgb[2] = kv.second.rgb[2];
            }
        }
        if (name_mismatch)
            slog::diag(slog::Tag::Map,
                       "[map] WARNING: %zu adopted image(s) have a different name than "
                       "the database entry with the same id -- the model was probably "
                       "built from other matches, "
                       "and adopting it will produce nonsense", name_mismatch);
        if (count_mismatch)
            slog::diag(slog::Tag::Map,
                       "[map] WARNING: %zu adopted image(s) hold a different keypoint count than "
                       "this run's features -- their observations index other keypoints and were "
                       "dropped, poses kept. Feature compaction on one side only does this; "
                       "--compact-unused-features has to match the run that wrote the model",
                       count_mismatch);
        if (missing && opt_.verbose)
            slog::diag(slog::Tag::Map, "[map] adopted model: %zu image(s) not in this database",
                       missing);
    }


    // Sort, report and return. Split out only because run() has two exits.
    std::vector<Reconstruction> finishRun(std::vector<Reconstruction>& models,
                                          const ProfClock& prof_wall,
                                          const std::optional<MapProf>& prof_begin, bool wall_budget) {
        // COLMAP orders the written models by 3D point count, descending
        // (ReconstructionManager::Write); sparse/0 is therefore the model with
        // the most structure, not the first one found.
        std::stable_sort(models.begin(), models.end(),
                         [](const Reconstruction& a, const Reconstruction& b) {
                             return a.points3D.size() > b.points3D.size();
                         });
        if (opt_.verbose) {
            // Distinct, not the sum: models overlap by design (up to
            // max_model_overlap), so summing would double-count the joins.
            std::set<uint32_t> covered;
            for (const Reconstruction& m : models)
                for (const auto& kv : m.images)
                    if (kv.second.registered) covered.insert(kv.first);
            slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_done,
                     {(long long)models.size(), (long long)covered.size(),
                      (long long)db_.images.size()});
            for (size_t i = 0; i < models.size(); i++)
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_model_line,
                         {(long long)i, (long long)models[i].numRegistered(),
                          (long long)models[i].points3D.size()});
            // Why the rest did not come in. The four counts call for different
            // fixes -- too few 2D-3D candidates is a matching or coverage
            // problem, a low inlier *ratio* is usually the image being
            // genuinely somewhere else -- so they are worth separating.
            if (rigs_)
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_rig_summary,
                         {(long long)reg_by_rig_, (long long)reg_rig_word_});
            if (seq_)
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_sequence_summary,
                         {(long long)reg_near_won_, (long long)reg_vouched_});
            if (priors_)
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_prior_summary,
                         {(long long)prior_stats_.corrected, (long long)prior_stats_.refused,
                          (long long)prior_stats_.rotations, (long long)prior_stats_.ups,
                          (long long)prior_stats_.centres});
            if (priors_ && opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[prior] GPS check: %u registrations checked, %u registrations "
                           "refused beyond %.2f m, %u bundle adjustments triggered by %u "
                           "registrations beyond %.2f m, %u model(s) dropped the frame",
                           prior_stats_.gps_checked, prior_stats_.gps_refused,
                           kGpsRefuseGates * prior_stats_.gps_gate,
                           prior_stats_.gps_ba, prior_stats_.gps_out, prior_stats_.gps_gate,
                           prior_stats_.gps_latched);
            if (priors_ && opt_.verbose && prior_stats_.level_checked)
                slog::diag(slog::Tag::Map,
                           "[prior] level check: %u registrations checked, %u refused tilted "
                           "past %.1f deg",
                           prior_stats_.level_checked, prior_stats_.level_refused,
                           prior_stats_.level_tol);
            if (priors_ && opt_.verbose && opt_.gps_scale_band > 0)
                slog::diag(slog::Tag::Map,
                           "[prior] GPS scale: %u request(s) during growth, %u after it",
                           prior_stats_.gps_scale_ba, prior_stats_.gps_scale_end);
            if (covered.size() < db_.images.size())
                slog::diag(slog::Tag::Map,
                           "[map] registration attempts that failed: %u too few candidates, "
                           "%u too few PnP inliers, %u inlier ratio below %.2f, %u lost on refit "
                           "(%u came in on absolute support with the ratio failed, %u more were "
                           "refused for a rival pose fitting the leftovers; %u correspondence(s) "
                           "were left out of the ratio as unseeable)",
                           reg_fail_.few_corr, reg_fail_.few_inliers, reg_fail_.low_ratio,
                           opt_.min_pnp_inlier_ratio, reg_fail_.refined_out, reg_fail_.strong,
                           reg_fail_.ambiguous, reg_fail_.occluded);
        }
        g_map_prof.report(prof_wall.elapsed(), prof_begin, wall_budget);
        return models;
    }

private:
    // ---- multi-model bookkeeping (D41) ----
    // `rec_` as a standalone reconstruction: its registered images only, the
    // cameras they use, points colored. `rec_` itself keeps every image --
    // resetModel() reuses those records for the next attempt, so the pruning
    // happens on the copy.
    //
    // Pruning is what makes keeping several models affordable: `rec_.images`
    // carries a points2D / point3D_ids pair for *every* image in the dataset
    // (~200 kB each at 8192 features), so an unpruned 2000-image model costs
    // ~400 MB whether it registered 2000 images or 20.
    Reconstruction snapshotModel() const {
        ProfTimer snapshot(g_map_prof.model_snapshot);
        Reconstruction m = rec_.registeredCopy();
        // Cameras that ended with no registered image (an unused resolution
        // bucket, or a group whose images were all rejected) would be written
        // to cameras.bin with their default-guess intrinsics -- drop them.
        std::set<uint32_t> used;
        for (const auto& kv : m.images) used.insert(kv.second.camera_id);
        for (auto it = m.cameras.begin(); it != m.cameras.end();)
            it = used.count(it->first) ? std::next(it) : m.cameras.erase(it);
        assignColors(m);
        return m;
    }

    // Record the images a kept model registered. They stop being seed
    // candidates; a later model may still re-register them, within
    // overlapBudget, which is the overlap a merge step aligns on.
    void claimImages(const Reconstruction& m) {
        if (model_count_.size() != db_.images.size()) model_count_.assign(db_.images.size(), 0);
        for (const auto& kv : m.images)
            if (kv.second.registered) model_count_[kv.first]++;
    }

    size_t unclaimedImages() const {
        size_t n = 0;
        for (uint32_t i = 0; i < model_count_.size(); i++) n += (model_count_[i] == 0 && allowed(i));
        return n;
    }

    bool claimed(uint32_t img) const {
        return img < model_count_.size() && model_count_[img] > 0;
    }

    // Images another model already holds that one growth pass may take, given
    // how many it has found that nothing holds. See max_model_overlap: the
    // count is the floor and the ratio is what the pass earns on top of it, so
    // a pass still discovering territory is never cut off, and one that has run
    // out of its own stops as soon as it has a Sim(3)'s worth of overlap.
    size_t overlapBudget(size_t fresh) const {
        const double floor_v = (double)std::max(1, opt_.max_model_overlap);
        return (size_t)std::max(floor_v, opt_.model_overlap_ratio * (double)fresh);
    }

    // How many of `m`'s images some already-kept model also holds.
    size_t overlapWithKept(const Reconstruction& m) const {
        if (model_count_.empty()) return 0;
        size_t n = 0;
        for (const auto& kv : m.images)
            if (kv.second.registered && model_count_[kv.first] > 0) n++;
        return n;
    }

    // Is `m` worth a directory of its own, given what is already kept? One
    // question, and it is about what `m` *adds*: enough images no kept model
    // reached. What it re-registers is not held against it, however much of it
    // there is -- that overlap is what a merge aligns on, and a model refused
    // for having it is a model whose images have to be found again from a worse
    // seed (D66).
    //
    // It used to be refused, on COLMAP's max_model_overlap, and on a 7620-image
    // capture that discarded two attempts of 2751 and 1751 images for sharing
    // 212 and 27 with the one already kept -- 4502 images of finished
    // reconstruction, of which the search that followed recovered 1188.
    bool admitModel(const Reconstruction& m, std::string& why) const {
        const uint32_t reg = m.numRegistered();
        const size_t fresh = reg - overlapWithKept(m);
        if (fresh < (size_t)opt_.min_model_size) {
            char buf[160];
            snprintf(buf, sizeof buf, "%u images but only %zu not already covered", reg, fresh);
            why = buf;
            return false;
        }
        return true;
    }

    // Same question for the model under construction. Free during the primary
    // model (nothing is claimed yet); a linear scan afterwards, which is noise
    // next to the PnP it gates.
    size_t sharedRegistered() const {
        if (model_count_.empty()) return 0;
        size_t n = 0;
        for (const auto& kv : rec_.images)
            if (kv.second.registered && model_count_[kv.first] > 0) n++;
        return n;
    }

    // The mean of one point's observations' keypoint colors (COLMAP's
    // ExtractColorsForAllImages, but the samples were taken once at extraction
    // so no image is decoded again here). `rgb` is left alone -- the neutral
    // gray a Point3D starts with -- when no observation carries a color.
    void pointColor(const Point3D& p, uint8_t rgb[3]) const {
        uint32_t acc[3] = {0, 0, 0}, n = 0;
        for (const TrackElement& e : p.track) {
            const FeatureSet& fs = feats_[e.image_id];
            if (!fs.hasColors()) continue;
            const uint8_t* c = &fs.colors[(size_t)e.point2D_idx * 3];
            acc[0] += c[0]; acc[1] += c[1]; acc[2] += c[2]; n++;
        }
        if (!n) return;
        for (int k = 0; k < 3; k++) rgb[k] = (uint8_t)((acc[k] + n / 2) / n);
    }

    void assignColors(Reconstruction& rec) const {
        for (auto& kv : rec.points3D) pointColor(kv.second, kv.second.rgb);
    }

    // Grow the current model until nothing else registers, or until it has
    // spent its overlapBudget on images a previously-kept model already holds
    // (D41, D66). During the primary model nothing is claimed yet, so the
    // overlap test is inert and this is the pre-D41 loop exactly.
    void grow() {
        growLoop();
        checkedRefine(true);
    }

    // The registration loop alone, returning how many images it brought in.
    // Split from grow() so a continuation pass can skip the final refinement
    // when it registered nothing -- refining a model that did not change is
    // both wasted time and a silent perturbation of a finished result.
    // `max_reg` caps the model's size (0 = grow until nothing registers); the
    // focal bootstrap uses it to build a model just big enough to score.
    // `stop_at_ba` returns instead of refining when the model has grown enough
    // to trigger one. The caller is then responsible for the optimization --
    // see growByPnP, where a whole level's worth of growth is paid for by a
    // single joint bundle adjustment rather than one per model.
    uint32_t growLoop(uint32_t max_reg = 0, bool stop_at_ba = false) {
        uint32_t registered_here = 0;
        // Relative to what the model already holds, not absolute. 3 is right
        // for a two-image seed and wrong for every continuation: an adopted
        // 200-image model satisfies `>= 3` on its first registration, so it
        // refined after every single image -- and with stop_at_ba it stopped
        // after one, which is why a growth pass over 33 models registered 23
        // images between them.
        double next_ba = std::max(3.0, std::ceil(rec_.numRegistered() * opt_.ba_growth_ratio));
        recent_regs_.clear();
        gps_regs_since_ba_ = 0;
        gps_out_run_ = 0;
        gps_last_in_ = gps_in_since_ba_ = true;
        gps_ba_backoff_ = 1;
        ba_requested_ = false;
        bssStart();
        rebuildScores();
        // The overlap budget is spent by *this* pass. A continuation of a model
        // that already shares images with another (a merge just gave it some)
        // would otherwise be over budget before it registered anything.
        const size_t shared_at_entry = sharedRegistered();
        while (true) {
            cancel::check();
            if (max_reg && rec_.numRegistered() >= max_reg) break;
            // Both counts are of *this* pass, and both can be nudged by a
            // de-registration mid-pass, so neither subtraction may wrap.
            const size_t shared_now = sharedRegistered();
            const size_t shared_here = shared_now > shared_at_entry ? shared_now - shared_at_entry : 0;
            const size_t fresh_here = registered_here > shared_here ? registered_here - shared_here : 0;
            if (shared_here > overlapBudget(fresh_here)) {
                if (opt_.verbose)
                    slog::diag(slog::Tag::Map,
                               "[map] growth took %zu image(s) an earlier model holds "
                               "against %zu of its own; stopping it", shared_here, fresh_here);
                break;
            }
            // COLMAP's shape: rank all candidates, try them in order until one
            // registers, and only then recompute the ranking. A single failure
            // must not retire an image -- it usually just means not enough of
            // the scene is triangulated *yet* (see D15).
            std::vector<uint32_t> cands;
            {
                ProfTimer pt(g_map_prof.choose);
                g_map_prof.n_choose++;
                cands = chooseNextImages();
            }
            if (cands.empty()) break;
            bool registered = false;
            for (uint32_t img : cands) {
                reg_trials_[img]++;
                g_map_prof.n_reg_try++;
                bool ok;
                {
                    ProfTimer pt(g_map_prof.reg);
                    ok = registerImage(img);
                }
                if (ok) {
                    g_map_prof.n_reg_ok++;
                    registered = true;
                    registered_here++;
                    {
                        ProfTimer pt(g_map_prof.tri);
                        triangulateForImage(img);
                    }
                    recent_regs_.push_back(img);
                    gps_regs_since_ba_++;
                    gpsScaleCheck(img);
                    {
                        ProfTimer complete(g_map_prof.rig_completion);
                        registered_here += completeFrameOf(img) + frame_regs_;
                    }
                    frame_regs_ = 0;
                    break;
                }
            }
            // A GPS frame dropped mid-ranking gave back the trials it refused.
            const bool rerank = std::exchange(gps_latch_rerank_, false);
            if (!registered && rerank) continue;
            if (!registered) break;  // nothing in the ranking can be registered
            const bool due = rec_.numRegistered() >= next_ba;
            if (due || ba_requested_) {
                // Under stop_at_ba the requested BA is the caller's joint solve.
                if (ba_requested_) {
                    if (!due) prior_stats_.gps_ba++;
                    ba_requested_ = false;
                    gps_out_run_ = 0;
                    gps_regs_since_ba_ = 0;
                    gps_last_in_ = false;   // drift a BA was asked for need not be gone after it
                    gps_in_since_ba_ = false;
                }
                if (stop_at_ba) break;
                checkedRefine(false);
                // Refinement mutates observations wholesale (filtering,
                // retriangulation, de-registration, possibly a snapshot
                // restore), so the incremental score cache starts over.
                rebuildScores();
                registered_here += completeRigFrames();
                // De-registration may have shrunk the model; the next trigger
                // is always relative to what actually survived.
                next_ba = std::ceil(rec_.numRegistered() * opt_.ba_growth_ratio);
            }
        }
        if (!max_reg && !stop_at_ba) gpsScaleEnd();
        return registered_here;
    }

    // Undo state for a transactional refine (D36): registered images only, and
    // without keypoints -- unregistered ones are all-invalid by invariant, and
    // only resetModel writes points2D. 135x less for 40 images of a 5400-image run.
    struct Snapshot {
        std::map<uint32_t, Camera> cameras;
        std::map<uint64_t, Point3D> points3D;
        uint64_t next_point3D_id = 1;
        std::vector<std::pair<uint32_t, Image>> images;  // registered, no points2D
        std::set<uint32_t> focal_known;
        std::vector<RigCalib> rigs;
        std::set<uint32_t> rig_detached;
    };

    Snapshot takeSnapshot() const {
        ProfTimer copy(g_map_prof.snapshot);
        Snapshot s;
        s.cameras = rec_.cameras;
        s.points3D = rec_.points3D;
        s.next_point3D_id = rec_.next_point3D_id;
        s.focal_known = focal_known_;
        s.rigs = rec_.rigs;
        s.rig_detached = rec_.rig_detached;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) s.images.emplace_back(kv.first, kv.second.withoutPoints2D());
        return s;
    }

    void restoreSnapshot(Snapshot& s) {
        ProfTimer restore(g_map_prof.snapshot_restore);
        rec_.cameras = std::move(s.cameras);
        rec_.points3D = std::move(s.points3D);
        rec_.next_point3D_id = s.next_point3D_id;
        focal_known_ = std::move(s.focal_known);
        rec_.rigs = std::move(s.rigs);
        rec_.rig_detached = std::move(s.rig_detached);
        std::set<uint32_t> was;
        for (const auto& kv : s.images) was.insert(kv.first);
        // Refinement only ever de-registers, so this loop is normally empty;
        // it is here so the restore does not depend on that staying true.
        for (auto& kv : rec_.images) {
            if (!kv.second.registered || was.count(kv.first)) continue;
            kv.second.registered = false;
            kv.second.pose = {mat3Identity(), {0, 0, 0}};
            std::fill(kv.second.point3D_ids.begin(), kv.second.point3D_ids.end(),
                      kInvalidPoint3D);
        }
        for (auto& kv : s.images) {
            Image& im = rec_.images[kv.first];
            kv.second.points2D = std::move(im.points2D);
            im = std::move(kv.second);
        }
    }

    // Transactional global refinement (D36): one toxic registration can bend a
    // small model until the filters shred it. If refinement collapses the model,
    // restore the snapshot and de-register the images added since the last one.
    void checkedRefine(bool final_pass) {
        uint32_t reg_before = rec_.numRegistered();
        ProfTimer release(g_map_prof.snapshot_release, false);
        Snapshot snap = takeSnapshot();
        try {
            globalRefine(final_pass);
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& e) {
            slog::err_raw(slog::Tag::Map,
                          "[map] global refinement failed: " + std::string(e.what()) +
                          "; keeping current model");
            restoreSnapshot(snap);
            recent_regs_.clear();
            release.start();
            return;
        }
        // Collapse = losing half the registered images. Observation loss alone
        // is NOT a collapse: shredding most of a junk-heavy image's points
        // while every pose survives is the filters working as intended, and
        // vegetation-grade bootstraps routinely shed 2/3 of their observations.
        bool collapsed = 2 * rec_.numRegistered() < reg_before;
        if (collapsed && !recent_regs_.empty()) {
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map] refinement collapsed the model (%u -> %u images); undoing %zu "
                           "recent registration(s)", reg_before, rec_.numRegistered(),
                           recent_regs_.size());
            restoreSnapshot(snap);
            for (uint32_t img : recent_regs_) deregisterImage(img);
            resetOrphanCameras();
        }
        recent_regs_.clear();
        bssAfterBa();
        release.start();
    }

    // ---- helpers ----
    Vec2 kp(uint32_t img, uint32_t f) const {
        const Keypoint& k = feats_[img].keypoints[f];
        return {k.x, k.y};
    }
    // Images may have different intrinsics *and* different resolutions, so
    // every projection has to go through the image's own camera.
    const Camera& camOf(uint32_t img) const {
        return rec_.cameras.at(rec_.images.at(img).camera_id);
    }
    // A pixel threshold in image `img`'s own pixels. Thresholds are given in
    // extraction pixels, where feature noise lives; this is the only place that
    // knows the difference (D47, Camera::pixel_scale).
    double errPx(uint32_t img) const { return camOf(img).errPx(opt_.max_reproj_error); }
    // The same conversion for a whole-problem scalar the GPU solver can only
    // take one of: the median over the registered cameras. Exact on the common
    // case (one extraction scale for the capture) and a compromise only when a
    // dataset mixes resolutions *and* crosses --max-image-size in one run.
    double medianPixelScale() const {
        std::vector<double> v;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) v.push_back(camOf(kv.first).pixel_scale);
        if (v.empty()) {
            for (const auto& kv : rec_.cameras) v.push_back(kv.second.pixel_scale);
            if (v.empty()) return 1.0;
        }
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        return v[v.size() / 2];
    }
    // Unit viewing ray for feature f of image img (the geometry core's
    // interchange type, D31; fisheye-ready, unlike z=1 normalized coords).
    Vec3 bearing(uint32_t img, uint32_t f) const { return camOf(img).bearing(kp(img, f)); }
    // A point is "in front" of a camera if it lies along the viewing ray. For
    // the pinhole family that is p.z > 0 (kept bit-identical); a wide-FOV camera
    // sees past 90 deg, where p.z < 0 is still valid, so the test becomes the
    // sign of p . bearing (D33). `b` is the observation's unit bearing (already
    // computed by the caller for the geometry, so this adds no unprojection).
    static bool inFront(const Camera& cam, const Vec3& pc, const Vec3& b, double zmin) {
        return cam.wideFov() ? pc.dot(b) > 0 : pc.z >= zmin;
    }
    double reprojErr(uint32_t img, uint32_t f, const Vec3& X) const {
        const Pose& p = rec_.images.at(img).pose;
        const Camera& cam = camOf(img);
        const Vec2 o = kp(img, f);
        return reprojErrFor(cam, p, o, cam.wideFov() ? cam.bearing(o) : Vec3{}, X);
    }

    static double reprojErrFor(const Camera& cam, const Pose& p, const Vec2& o,
                               const Vec3& bearing, const Vec3& X) {
        Vec3 pc = mul(p.R, X) + p.t;
        if (cam.wideFov()) {
            if (pc.dot(bearing) <= 0) return 1e30;
        } else if (pc.z < 1e-8) {
            return 1e30;
        }
        Vec2 px = cam.project(pc);
        return std::hypot(px.x - o.x, px.y - o.y);
    }

    // ---- flat model index -------------------------------------------------
    //
    // rec_.images and rec_.cameras are std::maps, and the geometry helpers
    // above look up two or three of them per call -- reprojErr() alone does
    // three. That is more work than the projection itself once a pass walks
    // millions of observations, and the filter/triangulate passes do exactly
    // that on every global-refinement round. Image ids are dense positions in
    // the database, so a vector answers the same question in one load.
    //
    // Only valid while nothing is inserted into or erased from rec_.images /
    // rec_.cameras, which is why it is built by the pass that uses it and never
    // stored. Mutating an existing entry (poses, point3D_ids, intrinsics) is
    // fine: std::map never moves its nodes.
    //
    // It carries pixel_scale rather than a finished threshold so that each call
    // site can keep writing the expression it wrote before: `errPx(x)` is
    // `x * pixel_scale`, and re-associating a product of doubles can move the
    // last bit and with it a borderline accept/reject.
    struct ModelIndex {
        std::vector<Image*> img;          // by image id, null if absent
        std::vector<Camera*> cam;         // that image's camera
        std::vector<double> pixel_scale;  // Camera::pixel_scale (D47)
    };

    ModelIndex indexModel() {
        ModelIndex mi;
        const size_t n = db_.images.size();
        mi.img.assign(n, nullptr);
        mi.cam.assign(n, nullptr);
        mi.pixel_scale.assign(n, 1.0);
        for (size_t i = 0; i < n; i++) {
            auto it = rec_.images.find((uint32_t)i);
            if (it == rec_.images.end()) continue;
            mi.img[i] = &it->second;
            auto ct = rec_.cameras.find(it->second.camera_id);
            if (ct == rec_.cameras.end()) continue;
            mi.cam[i] = &ct->second;
            mi.pixel_scale[i] = ct->second.pixel_scale;
        }
        return mi;
    }

    // reprojErr() against the index. Same arithmetic, same cheirality rules.
    double reprojErrAt(const ModelIndex& mi, uint32_t img, uint32_t f, const Vec3& X) const {
        const Camera& cam = *mi.cam[img];
        return reprojErrAt(mi, img, f, X, cam.wideFov() ? cam.bearing(kp(img, f)) : Vec3{});
    }
    // ... given the feature's bearing, which only a wide lens's cheirality reads.
    // A fisheye bearing is an iterative inversion, and retriangulating an
    // every-frame video asked for the same ones millions of times a pass.
    double reprojErrAt(const ModelIndex& mi, uint32_t img, uint32_t f, const Vec3& X,
                       const Vec3& bearing) const {
        return reprojErrFor(*mi.cam[img], mi.img[img]->pose, kp(img, f), bearing, X);
    }

    struct TriangulationView {
        const Camera& camera;
        const Pose& pose;
        Mat34 projection;
        Vec3 center;
        double max_error;

        TriangulationView(const Camera& c, const Pose& p, double error)
            : camera(c), pose(p),
              projection{p.R[0], p.R[1], p.R[2], p.t.x, p.R[3], p.R[4], p.R[5], p.t.y,
                         p.R[6], p.R[7], p.R[8], p.t.z},
              center(cameraCenter(p)), max_error(error) {}
    };

    bool triangulatePair(const TriangulationView& a, const Vec2& oa, const Vec3& ba,
                         const TriangulationView& b, const Vec2& ob, const Vec3& bb,
                         Vec3& X, double& angle) const {
        X = triangulateDLT(a.projection, b.projection, ba, bb);
        Vec3 pa = mul(a.pose.R, X) + a.pose.t;
        Vec3 pb = mul(b.pose.R, X) + b.pose.t;
        if (!inFront(a.camera, pa, ba, 1e-6) || !inFront(b.camera, pb, bb, 1e-6)) return false;
        angle = triangulationAngle(X, a.center, b.center) * 180.0 / M_PI;
        if (angle < opt_.min_tri_angle_deg) return false;
        if (reprojErrFor(a.camera, a.pose, oa, ba, X) > a.max_error) return false;
        if (reprojErrFor(b.camera, b.pose, ob, bb, X) > b.max_error) return false;
        return true;
    }

    // triangulatePair() against the index.
    bool triangulatePairAt(const ModelIndex& mi, uint32_t a, uint32_t fa, uint32_t b, uint32_t fb,
                           Vec3& X, double err_scale = 1.0) const {
        return triangulatePairAt(mi, a, fa, mi.cam[a]->bearing(kp(a, fa)), b, fb,
                                 mi.cam[b]->bearing(kp(b, fb)), X, err_scale);
    }
    bool triangulatePairAt(const ModelIndex& mi, uint32_t a, uint32_t fa, const Vec3& ba,
                           uint32_t b, uint32_t fb, const Vec3& bb, Vec3& X,
                           double err_scale = 1.0) const {
        const TriangulationView va(*mi.cam[a], mi.img[a]->pose,
                                    err_scale * (opt_.max_reproj_error * mi.pixel_scale[a]));
        const TriangulationView vb(*mi.cam[b], mi.img[b]->pose,
                                    err_scale * (opt_.max_reproj_error * mi.pixel_scale[b]));
        double angle;
        return triangulatePair(va, kp(a, fa), ba, vb, kp(b, fb), bb, X, angle);
    }

    // Idempotent: every public entry point calls it, and only the first does
    // anything. The graph and the per-image records are properties of the
    // database, not of a particular model.
    void ensureSetup() {
        cancel::check();
        if (!setup_done_) {
            setup();
            setup_done_ = true;
        }
    }

    void setup() {
        ProfTimer setup_time(g_map_prof.setup);
        initializeCameras();
        rec_.cameras = default_cams_;
        // Priors survive every reset; see MapperOptions::known_focal_cameras.
        for (uint32_t cid : opt_.known_focal_cameras)
            if (rec_.cameras.count(cid)) focal_known_.insert(cid);
        for (uint32_t i = 0; i < db_.images.size(); i++) {
            cancel::check();
            Image im;
            im.id = i;
            im.camera_id = cam_ids_[i];
            im.name = db_.images[i].name;  // feature stem; CLI resolves the real filename
            im.exif_orientation = feats_[i].exif_orientation;
            im.points2D.resize(feats_[i].count());
            im.point3D_ids.assign(feats_[i].count(), kInvalidPoint3D);
            for (uint32_t f = 0; f < feats_[i].count(); f++) im.points2D[f] = kp(i, f);
            rec_.images[i] = std::move(im);
        }
        ProfTimer build(g_map_prof.graph_build);
        graph_.build(db_, [&] {
            std::vector<uint32_t> nf(db_.images.size());
            for (size_t i = 0; i < db_.images.size(); i++) nf[i] = feats_[i].count();
            return nf;
        }());
        build.stop();
        if (!opt_.spill_dir.empty()) {
            ProfTimer spill(g_map_prof.graph_spill);
            size_t entries = 0;
            for (const TwoViewMatches& p : db_.pairs) entries += 2 * p.matches.size();
            static std::atomic<uint32_t> serial{0};
            if (entries * 4 > (256ull << 20))
                graph_.spill((std::filesystem::path(opt_.spill_dir) /
                              (".spirula-graph-" + std::to_string(serial++) + ".spill"))
                                 .string());
        }
        reg_trials_.assign(db_.images.size(), 0);
        if (rigs_) initRigCalib(rec_);
        // Size the score bookkeeping now: attachObservation can run before the
        // first grow() (the post-seed globalRefine retriangulates), and must
        // never index unallocated rows. Values there are throwaway -- grow()
        // rebuilds before the first ranking.
        setup_time.stop();
        rebuildScores();
    }

    // Wipe everything a previous seed attempt built, so the next attempt starts
    // from the same state setup() left behind.
    void resetModel() {
        ProfTimer reset(g_map_prof.model_reset);
        // Reset may adopt a camera consensus newer than the cached two-view pose.
        for (auto& entry : seed_geom_) entry.second.created = -1;
        scale_cache_ = 0;
        bss_stamp_.clear();
        bss_stored_.clear();
        for (auto& h : bss_hist_) h.clear();
        bss_pending_ = -1;
        gps_frame_ = GpsFrame{};
        gps_latched_ = gps_latch_rerank_ = false;
        gps_checked_imgs_.clear();
        gps_refused_imgs_.clear();
        gps_deferred_imgs_.clear();
        level_frame_ = LevelFrame{};
        rig_refined_at_ = 0;
        rec_.points3D.clear();
        rec_.cameras.clear();
        if (rigs_) {
            rec_.rigs.clear();
            rec_.rig_detached.clear();
            initRigCalib(rec_);
        }
        focal_known_ = opt_.known_focal_cameras;
        for (uint32_t i = 0; i < db_.images.size(); i++) {
            uint32_t cid = cam_ids_[i];
            if (!rec_.cameras.count(cid)) {
                // An earlier model's refined intrinsics if there are any, and
                // then the focal search stays off: those parameters were fitted
                // on hundreds of images, and a new model's first registration
                // has no business overwriting them (D45).
                auto cons = cam_consensus_.find(cid);
                if (cons != cam_consensus_.end()) {
                    rec_.cameras[cid] = cons->second.first;
                    focal_known_.insert(cid);
                } else {
                    rec_.cameras[cid] = default_cams_.at(cid);
                }
            }
            Image& im = rec_.images[i];
            im.camera_id = cid;  // undo splitCamerasPerImage: its cameras were just cleared
            im.registered = false;
            im.pose = {mat3Identity(), {0, 0, 0}};
            im.point3D_ids.assign(feats_[i].count(), kInvalidPoint3D);
        }
        reg_trials_.assign(db_.images.size(), 0);
    }

    // ---- initialization ----
    // Why every candidate seed was turned down. "initialization failed" on its
    // own tells a user nothing they can act on, and the reasons call for
    // opposite responses: `few_inliers` means the matcher or the pair selection
    // came up short, `low_angle` means the capture has no wide baseline to
    // start from, `forward` means it is a dolly/driving shot. Printed once when
    // initialize() gives up.
    struct InitTally {
        size_t candidates = 0, no_pose = 0, config = 0, few_inliers = 0, forward = 0,
               few_points = 0, low_angle = 0;
        double best_angle = 0;      // best median angle any candidate reached
        double best_forward = 2.0;  // most sideways motion any candidate had
    };

    void reportInitFailure() const {
        const InitTally& t = init_tally_;
        slog::diag(slog::Tag::Map, "[map] initialization failed: %zu candidate pair(s) tried; "
                   "rejected %zu no pose, %zu wrong config, %zu too few inliers, "
                   "%zu forward motion, %zu too few points, %zu low angle",
                   t.candidates, t.no_pose, t.config, t.few_inliers, t.forward, t.few_points,
                   t.low_angle);
        if (t.candidates) {
            slog::diag(slog::Tag::Map, "[map]   best median triangulation angle %.2f deg, "
                       "most sideways baseline %.3f (cap %.2f)",
                       t.best_angle, t.best_forward, opt_.init_max_forward_motion);
            if (t.best_angle < opt_.init_min_tri_angle_deg / 8)
                slog::diag(slog::Tag::Map, "[map]   no pair has enough parallax to triangulate on: "
                           "the capture may be a pure rotation, or too small a sweep");
        }
    }

    // ---- focal bootstrap for rotation-degenerate captures (D48) ----
    // The largest angle between any two registered cameras' orientations. This
    // is the quantity that decides whether a self-calibrating bundle adjustment
    // can see the focal length at all: for a set of cameras that all point the
    // same way, stretching the scene along the viewing axis and scaling the
    // focal to match reproduces every image exactly, so the focal is a free
    // parameter of the reconstruction (the classical critical motion sequence
    // -- pure translation -- and it does not matter whether the translation is
    // forwards or sideways). Only the distortion terms, whose radial
    // polynomial is not scale-covariant, break the tie, and they break it
    // weakly.
    //   Measured: a straight KITTI drive spans 8.5 deg, while all 18 benchmark
    // scenes span 180 -- there is no threshold-tuning problem here.
    double rotationSpreadDeg() const {
        std::vector<const Mat3*> Rs;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) Rs.push_back(&kv.second.pose.R);
        // Sampled: this is O(n^2) in a pass that runs per focal hypothesis, and
        // the *maximum* of a 60-camera sample is within a degree of the true
        // maximum on every capture we have -- it is a yes/no question.
        const size_t kMax = 60;
        const size_t stride = std::max<size_t>(1, Rs.size() / kMax);
        double worst = 0;
        for (size_t i = 0; i < Rs.size(); i += stride)
            for (size_t j = i + stride; j < Rs.size(); j += stride) {
                const Mat3& A = *Rs[i];
                const Mat3& B = *Rs[j];
                // trace(A^T B), i.e. sum of the columnwise dot products.
                double tr = 0;
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 3; c++) tr += A[r * 3 + c] * B[r * 3 + c];
                double cs = std::min(1.0, std::max(-1.0, 0.5 * (tr - 1.0)));
                worst = std::max(worst, std::acos(cs) * 180.0 / M_PI);
            }
        return worst;
    }

    // The distortion the camera setup started this group at: zero, or whatever
    // --distortion supplied. What a focal trial resets to -- the trials must
    // discard each other's fitted coefficients, not the user's calibration.
    void resetExtraParams(Camera& c) const {
        Camera src;
        auto it = opt_.initial_cameras.find(c.id);
        if (it != opt_.initial_cameras.end()) src = it->second;
        c.k1 = src.k1; c.k2 = src.k2; c.p1 = src.p1; c.p2 = src.p2;
        c.k3 = src.k3; c.k4 = src.k4; c.k5 = src.k5; c.k6 = src.k6;
        c.sx1 = src.sx1; c.sy1 = src.sy1;
    }

    struct FocalTrial {
        bool ok = false;
        double focal = 0;
        uint32_t registered = 0;
        size_t observations = 0;
        double rot_spread = 0;
    };

    // Build a small model from `pm` with every guessed camera group set to
    // `focal`, and report how much mutually consistent structure it supports.
    // The score is the observation count, not the reprojection residual: a
    // wrong focal in a degenerate capture fits its own reconstruction just as
    // tightly (0.29 px either way on KITTI) but cannot make as many
    // correspondences agree with one another, so tracks break and the filters
    // take them out. Measured on 25 KITTI frames, 73.5k observations at the
    // right focal against 52k at 1.9x it, with the residual flat throughout.
    FocalTrial focalTrial(const TwoViewMatches& pm, const std::vector<uint32_t>& cams,
                          double focal, uint32_t cap) {
        for (uint32_t cid : cams) {
            default_cams_[cid].setFocal(focal);
            resetExtraParams(default_cams_[cid]);
        }
        resetModel();
        FocalTrial t;
        t.focal = focal;
        {
            ProfTimer seed_search(g_map_prof.init_seed);
            if (!trySeedPair(pm, 0.0, 0, true, false)) return t;
        }
        globalRefine(false);
        growLoop(cap);
        globalRefine(false);
        t.ok = rec_.numRegistered() >= 3;
        t.registered = rec_.numRegistered();
        t.observations = countObservations();
        t.rot_spread = rotationSpreadDeg();
        // The trial refined the focal itself; report where it landed, since
        // that is the value worth carrying forward.
        if (!cams.empty() && rec_.cameras.count(cams[0])) t.focal = rec_.cameras[cams[0]].focal();
        return t;
    }

    // Cameras whose focal is still the geometric guess -- nothing measured it,
    // so nothing is lost by searching it. A camera an earlier model already
    // published intrinsics for (cam_consensus_) counts as measured: those were
    // fitted over that model's images, and resetModel starts every later model
    // from them, so a trial could not depart from them anyway (D45).
    std::vector<uint32_t> guessedFocalCameras() const {
        std::vector<uint32_t> out;
        for (const auto& kv : rec_.cameras)
            if (!opt_.given_focal_cameras.count(kv.first) && !cam_consensus_.count(kv.first) &&
                !kv.second.isSpherical())  // no focal to search for (D49)
                out.push_back(kv.first);
        return out;
    }

    // Pick the starting focal by trial reconstruction whenever nothing measured
    // it. Runs before the primary model and leaves nothing behind but a focal.
    //
    // The search is a descent rather than a grid, because that is what makes it
    // cheap enough to always run: halve the focal, and keep halving only while
    // each step makes materially more of the correspondences agree. A capture
    // whose guess is already in the right basin pays one extra trial model and
    // stops. Everything is grown from the *same* seed pair, so the trials'
    // scores differ only by the focal.
    void bootstrapFocalLength() {
        ProfTimer bootstrap(g_map_prof.bootstrap);
        if (opt_.focal_trials <= 0) return;
        std::vector<uint32_t> cams = guessedFocalCameras();
        if (cams.empty()) return;
        // The trials are thrown away, but the bar counts the capture: a probe
        // registering `focal_model_size` images jumped it to 30% of a 70-image
        // capture and froze. A fifth of the stage there, hence a stage to name.
        struct SeedPhase {
            bool& report;
            const bool was;
            explicit SeedPhase(bool& f) : report(f), was(f) {
                if (was) events::stage_begin(Stage::Seed);
                f = false;
            }
            ~SeedPhase() {
                report = was;
                if (was) events::stage_end(Stage::Seed);
            }
        } phase(opt_.report_progress);
        // One camera group only. With several, a single scalar hypothesis would
        // be applied to lenses that need different answers, and the score
        // cannot say which one was wrong -- exactly the reason bootstrapFocal
        // works per group (D46). Two guessed groups means a rig or a mixed
        // collection, and there the per-group EXIF prior or the calibration is
        // the answer.
        if (cams.size() > 1) return;
        const double f0 = rec_.cameras.at(cams[0]).focal();

        // Probe: the ordinary seed, grown just far enough to have an opinion.
        const uint32_t cap = (uint32_t)std::max<size_t>(
            8, std::min<size_t>(opt_.focal_model_size, db_.images.size()));
        size_t from = 0;
        resetModel();
        if (!initialize(from) || !seed_pair_) { restoreAfterBootstrap(f0, cams, f0); return; }
        const TwoViewMatches& pm = *seed_pair_;
        globalRefine(false);
        growLoop(cap);
        globalRefine(false);
        FocalTrial base;
        base.ok = true;
        base.focal = rec_.cameras.at(cams[0]).focal();
        base.registered = rec_.numRegistered();
        base.observations = countObservations();
        base.rot_spread = rotationSpreadDeg();
        if (opt_.verbose)
            slog::diag(slog::Tag::Map,
                       "[map] focal probe at %.0f: %u image(s), %zu observation(s), "
                       "orientations span %.1f deg%s", f0, base.registered, base.observations,
                       base.rot_spread,
                       base.rot_spread <= opt_.focal_max_rot_spread_deg
                       ? " (too little to determine the focal)" : "");

        FocalTrial best = base;
        bool moved = false;
        int used = 0;
        // A measured focal has already been placed in the right basin; the
        // probe's own refinement above is the improvement, and the ladder below
        // would only be trading it for whichever trial happened to register
        // more images.
        if (opt_.measured_focal_cameras.count(cams[0])) {
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map] focal %.0f -> %.0f (probe refinement of a measured "
                           "focal)", f0, best.focal);
            restoreAfterBootstrap(best.focal, cams, f0);
            return;
        }
        // Descend. The direction is not symmetric: a too-short focal splays the
        // bearings, which leaves a model BA can walk back up (every KITTI start
        // from 0.36x to 1.0x of the truth converged on it), while a too-long one
        // flattens the model into a self-consistent pancake it cannot climb out
        // of. So the search only ever needs to look down, and overshooting down
        // costs little.
        double f = f0;
        while (used < opt_.focal_trials) {
            f *= 0.5;
            used++;
            FocalTrial t = focalTrial(pm, cams, f, cap);
            const bool better = t.ok && (double)t.observations >
                                        (1.0 + opt_.focal_min_gain) * (double)best.observations;
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map]   focal %.0f -> %.0f: %u image(s), %zu observation(s)%s",
                           f, t.focal, t.registered, t.observations,
                           !t.ok ? " (failed)" : better ? " (better)" : " (no better, stopping)");
            if (!better) break;
            best = t;
            moved = true;
        }
        // Nothing below the guess helped. Look once above it, in case the guess
        // is the short one -- a telephoto capture, where the guess is 2-4x low.
        if (!moved && used < opt_.focal_trials) {
            FocalTrial t = focalTrial(pm, cams, f0 * 1.6, cap);
            const bool better = t.ok && (double)t.observations >
                                        (1.0 + opt_.focal_min_gain) * (double)base.observations;
            if (opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map]   focal %.0f -> %.0f: %u image(s), %zu observation(s)%s",
                           f0 * 1.6, t.focal, t.registered, t.observations,
                           !t.ok ? " (failed)" : better ? " (better)" : " (no better)");
            if (better) { best = t; moved = true; }
        }
        // Either way the probe's *refined* focal is what carries forward, not the
        // raw guess: the probe is a real reconstruction of `cap` images and its
        // bundle adjustment has already had a say. That matters where the guess
        // is far out but the descent finds no decisive gain.
        if (opt_.verbose)
            slog::diag(slog::Tag::Map,
                       "[map] focal %.0f -> %.0f (%s; %zu observations vs %zu at the "
                       "guess)", f0, best.focal,
                       moved ? "trial reconstruction" : "probe refinement only",
                       best.observations, base.observations);
        restoreAfterBootstrap(best.focal, cams, f0);
    }

    // Put back everything the trials disturbed, keeping only the focal. The
    // primary model must be built exactly as it would have been with that focal
    // supplied on the command line -- no trial's seed choice, relaxation level
    // or cached geometry may leak into it.
    //
    // The one thing worth keeping is the memoized two-view geometry, and only
    // when the focal did *not* move: those RANSACs are the cost of the candidate
    // scan, and on a dataset that seeds at no level at all (where the scan is
    // exhaustive and the probe learned nothing) throwing them away would make
    // the pipeline pay for the whole ladder twice to reach the same verdict.
    // `probe_focal` is the focal the memoized geometry was computed at (the
    // trials never write the cache), so the cache survives exactly when the
    // committed focal is that same value.
    void restoreAfterBootstrap(double focal, const std::vector<uint32_t>& cams,
                               double probe_focal) {
        for (uint32_t cid : cams) {
            Camera fresh = default_cams_.at(cid);
            fresh.setFocal(focal);
            resetExtraParams(fresh);
            default_cams_[cid] = fresh;
        }
        if (std::fabs(focal - probe_focal) > 1e-9) seed_geom_.clear();
        used_seeds_.clear();
        seed_pair_ = nullptr;
        init_relax_ = seed_phase_ = 0;
        resetModel();
    }

    // `from` is an in/out cursor into the ranked candidate list, so a retry
    // resumes after the seed that just produced too small a model. COLMAP's
    // thresholds (16 deg median angle, 100 inliers) are demanding on purpose:
    // everything is built on the seed. When no pair on the dataset can meet
    // them, halving stepwise is strictly better than not reconstructing (D36).
    //
    // The ladder has two rungs (D48). The first four levels relax the angle and
    // inlier demands with the forward-motion cap in force, which is every
    // dataset that has any sideways pair at all -- they behave exactly as
    // before. The next four repeat the sequence with the cap lifted, for
    // captures where *no* pair is sideways: a dashcam, a dolly shot, a drone
    // flying down a corridor. For those, the cap is not a quality filter but a
    // veto on the whole dataset, and lifting it last means a sideways seed is
    // always preferred when one exists, however weak.
    //   Lifting it is safe only because the criterion the cap approximates --
    // is this pair well enough conditioned to build a model on? -- is measured
    // directly by the seed's median triangulation angle, which is still
    // enforced at every level. A forward pair with 16 deg of median parallax is
    // a better seed than a sideways pair with 2.
    struct InitLevel { double angle; int inliers; bool allow_forward; };

    InitLevel initLevel(int level) const {
        InitLevel l{opt_.init_min_tri_angle_deg, opt_.init_min_inliers, level >= 4};
        for (int r = level % 4; r > 0; r--) {
            l.angle = std::max(l.angle * 0.5, 2.0);
            l.inliers = std::max(l.inliers / 2, 2 * TwoViewOptions().min_num_inliers);
        }
        return l;
    }

    bool initialize(size_t& from) {
        ProfTimer seed_search(g_map_prof.init_seed);
        cancel::check();
        init_tally_ = InitTally();
        // The relaxation level and, with sequences, the phase (neighbour pairs
        // first, every pair once those are exhausted, D79) are sticky across
        // seed retries, which keeps the `from` cursor's indexing valid (D19).
        const int levels = opt_.init_max_forward_motion >= 1.0 ? 4 : 8;
        const int phases = seq_ ? 2 : 1;
        for (; seed_phase_ < phases; seed_phase_++, init_relax_ = 0, from = 0) {
            for (; init_relax_ < levels; init_relax_++, from = 0) {
                const InitLevel l = initLevel(init_relax_);
                if (init_relax_ && from == 0 && opt_.verbose)
                    slog::out(slog::Tag::Map,
                             l.allow_forward ? spirula::i18n::msg::sfm::map_seed_relax_forward
                                             : spirula::i18n::msg::sfm::map_seed_relax,
                             {(long long)l.inliers, slog::num(l.angle, 0)});
                if (initializeAttempt(from, l.angle, l.inliers, l.allow_forward)) return true;
            }
            if (seed_phase_ == 0 && seq_ && opt_.verbose)
                slog::diag(slog::Tag::Map,
                           "[map] no seed among sequence neighbours; trying every pair");
        }
        return false;
    }

    bool initializeAttempt(size_t& from, double min_ang_deg, int min_inliers,
                           bool allow_forward) {
        // Relaxation changes thresholds, never candidate order.
        if (!seed_cand_valid_) {
            seed_cand_.clear();
            seed_cand_far_.clear();
            for (const TwoViewMatches& p : db_.pairs) {
                if (p.config != (int)TwoViewConfig::Uncalibrated || !allowed(p.image1) ||
                    !allowed(p.image2))
                    continue;
                // Sequence neighbours seed first; the rest wait for phase 1.
                (!seq_ || nearby(p.image1, p.image2) ? seed_cand_ : seed_cand_far_).push_back(&p);
            }
            auto by_inliers = [](auto* a, auto* b) {
                if (a->matches.size() != b->matches.size())
                    return a->matches.size() > b->matches.size();
                return a->image1 != b->image1 ? a->image1 < b->image1 : a->image2 < b->image2;
            };
            std::sort(seed_cand_.begin(), seed_cand_.end(), by_inliers);
            std::sort(seed_cand_far_.begin(), seed_cand_far_.end(), by_inliers);
            seed_cand_valid_ = true;
        }
        const std::vector<const TwoViewMatches*>& cand = seed_phase_ ? seed_cand_far_ : seed_cand_;

        // Speculate in growing blocks without changing which passing pair wins.
        // Single-threaded atoms compute only the pair they are about to try.
        const unsigned hc = spirula::hardware_threads();
        const size_t workers =
            std::max<size_t>(1, opt_.threads > 0 ? (size_t)opt_.threads : (hc ? hc : 1));
        const size_t max_block = workers > 1 ? 4 * workers : 1;
        size_t block = 1;
        size_t prefetched = max_block > 1 ? from : cand.size();

        for (size_t ci = from; ci < cand.size(); ci++) {
            cancel::check();
            const TwoViewMatches* p = cand[ci];
            // Sorted by inlier count, so the first pair under this level's
            // threshold ends the level.
            if ((int)p->matches.size() < min_inliers) break;
            uint32_t a = p->image1, b = p->image2;
            if (used_seeds_.count({a, b})) continue;
            // Retries start outside every earlier model, including discarded attempts.
            if (claimed(a) || claimed(b) || seedBlocked(a) || seedBlocked(b)) continue;
            if (ci >= prefetched) {
                prefetched = std::min(cand.size(), ci + block);
                prefetchSeedGeometry(cand, ci, prefetched, {min_ang_deg, min_inliers, allow_forward});
                block = std::min(max_block, block * 2);
            }
            if (!trySeedPair(*p, min_ang_deg, min_inliers, allow_forward, true)) continue;
            used_seeds_.insert({a, b});
            from = ci + 1;
            return true;
        }
        return false;
    }

    struct SeedGeometry {
        TwoViewGeometry geometry;
        bool complete = false;
        int created = -1;
        double median_angle = 0;
    };

    // Homography can only veto an epipolar seed; defer it until the baseline passes.
    SeedGeometry seedGeometry(const TwoViewMatches& pm, bool complete = false) const {
        cancel::check();
        ProfTimer pt(g_map_prof.seed_geom);
        g_map_prof.n_seed_geom++;
        const uint32_t a = pm.image1, b = pm.image2;
        TwoViewOptions tvo;
        tvo.recover_pose = true;
        tvo.ransac.check_interrupt = cancel::check;
        complete = complete || !opt_.seed_homography;
        tvo.estimate_homography = complete && opt_.seed_homography;
        const Camera& ca = camOf(a);
        const Camera& cb = camOf(b);
        tvo.calibrated_essential = opt_.seed_essential == 2 ||
            (opt_.seed_essential == 1 && opt_.given_focal_cameras.count(ca.id) &&
             opt_.given_focal_cameras.count(cb.id));
        Mat3 Rp;
        double sig;
        if (priors_ && priors_->relativeRotation(a, b, Rp, sig)) {
            // The gyro fallback depends on the full free-pose verdict.
            tvo.estimate_homography = opt_.seed_homography;
            // The gyro's rotation, with the translation from the two-point
            // fit, when it explains what the free estimate did: a seed whose
            // rotation is measured rather than fitted.
            std::vector<Vec3> b1(pm.matches.size()), b2(pm.matches.size());
            for (size_t k = 0; k < pm.matches.size(); k++) {
                b1[k] = ca.bearing(kp(a, pm.matches[k].idx1));
                b2[k] = cb.bearing(kp(b, pm.matches[k].idx2));
            }
            tvo.ransac.max_error =
                0.5 * (ca.errRad(tvo.ransac.max_error) + cb.errRad(tvo.ransac.max_error));
            TwoViewGeometry g = estimateTwoViewBearing(b1, b2, tvo);
            KnownRotationOptions ko;
            ko.ransac = tvo.ransac;
            ko.min_num_inliers = tvo.min_num_inliers;
            ko.max_rotation_only_ratio = tvo.max_H_inlier_ratio;
            ko.rot_sigma = sig;
            ko.start = g.has_pose ? &g.pose : nullptr;
            const KnownRotationGeometry k = estimateTwoViewKnownRotation(b1, b2, Rp, ko);
            const int free_inl = g.config == TwoViewConfig::Uncalibrated ? g.num_inliers : 0;
            if (k.ok && !k.panoramic && k.num_inliers >= 0.7 * (double)std::max(free_inl, 1)) {
                prior_seeds_++;
                g.config = TwoViewConfig::Uncalibrated;
                g.inlier_mask = k.inlier_mask;
                g.num_inliers = k.num_inliers;
                g.pose = k.pose;
                g.has_pose = true;
            }
            return {std::move(g), true};
        }
        if (ca.wideFov() || cb.wideFov() || tvo.calibrated_essential || opt_.seed_essential == 3) {
            // Same reason verification works on bearings (D45): a pinhole seed
            // throws away every wide correspondence, and the seed is what the
            // whole model is built on. The thresholds move from pixels to
            // radians with the focal.
            std::vector<Vec3> b1(pm.matches.size()), b2(pm.matches.size());
            for (size_t k = 0; k < pm.matches.size(); k++) {
                b1[k] = ca.bearing(kp(a, pm.matches[k].idx1));
                b2[k] = cb.bearing(kp(b, pm.matches[k].idx2));
            }
            tvo.ransac.max_error =
                0.5 * (ca.errRad(tvo.ransac.max_error) + cb.errRad(tvo.ransac.max_error));
            return {estimateTwoViewBearing(b1, b2, tvo), complete};
        }
        std::vector<Vec2> q1(pm.matches.size()), q2(pm.matches.size());
        for (size_t k = 0; k < pm.matches.size(); k++) {
            q1[k] = kp(a, pm.matches[k].idx1);
            q2[k] = kp(b, pm.matches[k].idx2);
        }
        tvo.K1 = ca.K();
        tvo.K2 = cb.K();
        return {estimateTwoView(q1, q2, tvo), complete};
    }

    template <class Emit>
    void triangulateSeed(const TwoViewMatches& pm, const TwoViewGeometry& geometry, Emit emit) const {
        const uint32_t a = pm.image1, b = pm.image2;
        const Camera& ca = camOf(a);
        const Camera& cb = camOf(b);
        const Pose origin{mat3Identity(), {0, 0, 0}};
        const TriangulationView va(ca, origin, ca.errPx(opt_.max_reproj_error));
        const TriangulationView vb(cb, geometry.pose, cb.errPx(opt_.max_reproj_error));
        for (size_t k = 0; k < pm.matches.size(); k++) {
            if (k % 256 == 0) cancel::check();
            if (!geometry.inlier_mask[k]) continue;
            const uint32_t fa = pm.matches[k].idx1, fb = pm.matches[k].idx2;
            if (opt_.tracks.ignore_two_view && graph_.isolatedPair(a, fa)) continue;
            const Vec2 oa = kp(a, fa), ob = kp(b, fb);
            Vec3 X;
            double angle;
            if (triangulatePair(va, oa, ca.bearing(oa), vb, ob, cb.bearing(ob), X, angle))
                emit(fa, fb, X, angle);
        }
    }

    static double seedForwardMotion(const TwoViewGeometry& g) {
        const Vec3 c2 = cameraCenter(g.pose).normalized();
        return std::max(std::fabs(c2.z),
                        std::fabs(c2.x * g.pose.R[6] + c2.y * g.pose.R[7] + c2.z * g.pose.R[8]));
    }

    bool seedPosePasses(const TwoViewMatches& pm, const SeedGeometry& candidate,
                        const InitLevel& level) const {
        const auto& g = candidate.geometry;
        return g.has_pose && g.config == TwoViewConfig::Uncalibrated &&
               g.num_inliers >= level.inliers &&
               (level.allow_forward || (camOf(pm.image1).isSpherical() && camOf(pm.image2).isSpherical()) ||
                !(seedForwardMotion(g) > opt_.init_max_forward_motion));
    }

    static bool seedStructurePasses(const SeedGeometry& candidate, const InitLevel& level) {
        return candidate.created >= std::max(30, level.inliers / 2) &&
               candidate.median_angle >= level.angle;
    }

    bool seedNeedsEvaluation(const TwoViewMatches& pm, const SeedGeometry& candidate,
                             const InitLevel& level) const {
        return seedPosePasses(pm, candidate, level) &&
               (candidate.created < 0 || (!candidate.complete && seedStructurePasses(candidate, level)));
    }

    void evaluateSeed(const TwoViewMatches& pm, SeedGeometry& candidate, const InitLevel& level) const {
        if (!seedNeedsEvaluation(pm, candidate, level)) return;
        if (candidate.created < 0) {
            std::vector<double> angles;
            angles.reserve(candidate.geometry.num_inliers);
            triangulateSeed(pm, candidate.geometry, [&](uint32_t, uint32_t, const Vec3&, double angle) {
                angles.push_back(angle);
            });
            candidate.created = (int)angles.size();
            candidate.median_angle = 0;
            if (!angles.empty()) {
                std::sort(angles.begin(), angles.end());
                candidate.median_angle = angles[angles.size() / 2];
            }
        }
        if (!candidate.complete && seedStructurePasses(candidate, level)) {
            auto full = seedGeometry(pm, true);
            candidate.geometry = std::move(full.geometry);
            candidate.complete = full.complete;
        }
    }

    // Workers read the model; only the ordered consumer may commit a seed to it.
    void prefetchSeedGeometry(const std::vector<const TwoViewMatches*>& cand, size_t lo,
                              size_t hi, const InitLevel& level) {
        cancel::check();
        std::vector<const TwoViewMatches*> todo;
        std::vector<SeedGeometry> out;
        std::vector<uint8_t> estimate;
        for (size_t i = lo; i < hi; i++) {
            const TwoViewMatches* p = cand[i];
            const std::pair<uint32_t, uint32_t> key{p->image1, p->image2};
            if ((int)p->matches.size() < level.inliers) break;
            if (used_seeds_.count(key) || claimed(key.first) || claimed(key.second) ||
                seedBlocked(key.first) || seedBlocked(key.second)) continue;
            auto cached = seed_geom_.find(key);
            if (cached != seed_geom_.end() && !seedNeedsEvaluation(*p, cached->second, level)) continue;
            todo.push_back(p);
            estimate.push_back(cached == seed_geom_.end());
            out.push_back(cached == seed_geom_.end() ? SeedGeometry{} : cached->second);
        }
        if (todo.size() < 2) return;
        std::atomic<bool> failed{false};
        std::vector<std::exception_ptr> errors(todo.size());
        auto& pool = bacpu::Pool::get();
        const int workers = opt_.threads > 0 ? std::min(opt_.threads, pool.width()) : pool.width();
        pool.run((int)todo.size(), workers, [&](int i, int) {
            if (failed || cancel::requested()) return;
            try {
                if (estimate[i]) out[i] = seedGeometry(*todo[i]);
                evaluateSeed(*todo[i], out[i], level);
            } catch (...) {
                errors[i] = std::current_exception();
                failed = true;
            }
        });
        for (const auto& error : errors) if (error) std::rethrow_exception(error);
        cancel::check();
        for (size_t i = 0; i < todo.size(); i++)
            seed_geom_[{todo[i]->image1, todo[i]->image2}] = std::move(out[i]);
    }

    // Focal hypotheses must rebuild the same seed pair for their scores to be comparable.
    bool trySeedPair(const TwoViewMatches& pm, double min_ang_deg, int min_inliers,
                     bool allow_forward, bool memoize) {
        cancel::check();
        const uint32_t a = pm.image1, b = pm.image2;
        const InitLevel level{min_ang_deg, min_inliers, allow_forward};
        // Focal bootstrapping changes intrinsics, so it cannot reuse cached geometry (D38).
        auto cached = memoize ? seed_geom_.find({a, b}) : seed_geom_.end();
        SeedGeometry candidate = cached != seed_geom_.end() ? cached->second : seedGeometry(pm);
        evaluateSeed(pm, candidate, level);
        if (memoize) seed_geom_[{a, b}] = candidate;
        const TwoViewGeometry& g = candidate.geometry;
        init_tally_.candidates++;
        if (candidate.created >= 0 &&
            (!seedPosePasses(pm, candidate, level) || !seedStructurePasses(candidate, level)))
            rec_.next_point3D_id = 1;
        if (!g.has_pose) { init_tally_.no_pose++; return false; }
        if (g.config != TwoViewConfig::Uncalibrated) { init_tally_.config++; return false; }
        if (g.num_inliers < min_inliers) { init_tally_.few_inliers++; return false; }

        const double fwd = seedForwardMotion(g);
        init_tally_.best_forward = std::min(init_tally_.best_forward, fwd);
        if (!seedPosePasses(pm, candidate, level)) { init_tally_.forward++; return false; }
        init_tally_.best_angle = std::max(init_tally_.best_angle, candidate.median_angle);
        if (candidate.created < std::max(30, min_inliers / 2)) init_tally_.few_points++;
        else if (candidate.median_angle < min_ang_deg) init_tally_.low_angle++;
        if (!seedStructurePasses(candidate, level)) return false;

        rec_.images[a].pose = {mat3Identity(), {0, 0, 0}};
        rec_.images[a].registered = true;
        rec_.images[b].pose = g.pose;
        rec_.images[b].registered = true;
        triangulateSeed(pm, g, [&](uint32_t fa, uint32_t fb, const Vec3& X, double) {
            rec_.addPoint3D(X, {{a, fa}, {b, fb}});
        });
        // The seed cameras' first BA must not be overwritten by a later focal search.
        focal_known_.insert(rec_.images[a].camera_id);
        focal_known_.insert(rec_.images[b].camera_id);
        if (opt_.report_progress) {
            events::map_placed(a);
            events::map_placed(b);
        }
        seed_pair_ = &pm;
        seed_forward_ = fwd;
        completeFrameOf(a);
        completeFrameOf(b);
        if (opt_.verbose)
            slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_init_pair,
                     {(long long)a, (long long)b, (long long)candidate.created,
                      slog::num(candidate.median_angle, 1),
                      (fwd > 0.5 ? spirula::i18n::msg::sfm::baseline_forward
                                 : spirula::i18n::msg::sfm::baseline_sideways).get()});
        return true;
    }

    // ---- registration ----
    // Count 2D-3D correspondences an unregistered image has to the model.
    // Reference implementation: score_cache_ maintains exactly this value
    // incrementally (SS_SFM_SCORE_CHECK=1 cross-checks them on every ranking).
    int score(uint32_t img) const {
        if (rec_.images.at(img).registered) return -1;
        int n = 0;
        for (uint32_t f = 0; f < feats_[img].count(); f++)
            for (const Correspondence& c : graph_.at(img, f))
                if (rec_.images.at(c.image_id).registered &&
                    rec_.images.at(c.image_id).point3D_ids[c.feature_idx] != kInvalidPoint3D) {
                    n++;
                    break;  // count the feature once
                }
        return n;
    }

    // Incremental next-image scoring (D37). Rescoring every unregistered image
    // after every registration was 1/3 of kitchen279's map time, and almost
    // all of it recomputed unchanged values. Bookkeeping instead:
    // support_[i][f] = number of (registered image, triangulated feature)
    // correspondences of (i, f); score_cache_[i] = #features with support > 0
    // == score(i). attachObservation() updates it when a feature of a
    // registered image joins a 3D point (the only mutation on the pure growth
    // path); everything wholesale (refine, undo, reseed) triggers
    // rebuildScores() instead of being tracked piecemeal.
    void rebuildScores() {
        ProfTimer pt(g_map_prof.choose);
        if (support_.size() != db_.images.size()) {
            support_.resize(db_.images.size());
            for (size_t i = 0; i < db_.images.size(); i++)
                support_[i].assign(feats_[i].count(), 0);
            score_cache_.assign(db_.images.size(), 0);
            pyramid_.assign(db_.images.size(), std::vector<uint16_t>(kPyrCells, 0));
            pyramid_score_.assign(db_.images.size(), 0);
            if (seq_) {
                near_support_.resize(db_.images.size());
                for (size_t i = 0; i < db_.images.size(); i++)
                    near_support_[i].assign(feats_[i].count(), 0);
                near_score_.assign(db_.images.size(), 0);
            }
        } else {
            for (auto& s : support_) std::fill(s.begin(), s.end(), 0);
            std::fill(score_cache_.begin(), score_cache_.end(), 0);
            for (auto& p : pyramid_) std::fill(p.begin(), p.end(), 0);
            std::fill(pyramid_score_.begin(), pyramid_score_.end(), 0);
            for (auto& s : near_support_) std::fill(s.begin(), s.end(), 0);
            std::fill(near_score_.begin(), near_score_.end(), 0);
        }
        for (const auto& kv : rec_.images) {
            const Image& im = kv.second;
            if (!im.registered) continue;
            for (uint32_t f = 0; f < (uint32_t)im.point3D_ids.size(); f++)
                if (im.point3D_ids[f] != kInvalidPoint3D) attachObservation(kv.first, f);
        }
    }

    // Feature f of registered image img just joined a 3D point: every
    // correspondence of (img, f) gains one unit of support.
    void attachObservation(uint32_t img, uint32_t f) {
        for (const Correspondence& c : graph_.at(img, f)) {
            if (++support_[c.image_id][c.feature_idx] == 1) {
                score_cache_[c.image_id]++;
                pyramidSet(c.image_id, c.feature_idx);
            }
            if (seq_ && nearby(img, c.image_id) && ++near_support_[c.image_id][c.feature_idx] == 1)
                near_score_[c.image_id]++;
        }
    }

    // ---- sequences (D79) --------------------------------------------------
    // A duplicate verifies against the wrong copy of itself; correspondences to
    // sequence neighbours cannot, so they come first (README, "Sequences").
    bool nearby(uint32_t a, uint32_t b) const {
        return seq_ && seq_->nearby(a, b, opt_.sequence_window);
    }

    // Whether a candidate's neighbours alone could register it: the near score
    // of its frame when the rig places frames whole, else its own.
    bool nearReady(uint32_t img) const {
        if (!seq_) return false;
        return frameScoreOf(img, near_score_) >= opt_.min_num_pnp_inliers;
    }

    // ---- visibility pyramid (D52) -----------------------------------------
    //
    // A candidate image's rank is not how *many* of its features see
    // triangulated structure but how well those features are spread over the
    // frame: a hundred correspondences in one corner condition a pose far worse
    // than fifty across the whole image, and a pose that starts badly
    // conditioned is what later turns into a misplacement. COLMAP ranks by the
    // same quantity (its default MIN_UNCERTAINTY /
    // ObservationManager::Point3DVisibilityScore) over the same pyramid.
    //
    // Levels are 2x2 .. 32x32; a cell becoming occupied adds that level's cell
    // count to the score, so a coarse cell is worth as much as the whole finer
    // level under it and spread beats density at every scale. The counts are
    // maintained incrementally beside support_, from the same 0 -> 1 event.
    static constexpr int kPyrLevels = 5;
    static constexpr int kPyrDim = 1 << kPyrLevels;             // finest grid
    static constexpr int kPyrCells = (4 * ((1 << (2 * kPyrLevels)) - 1)) / 3;  // 4+16+..+1024

    void pyramidSet(uint32_t img, uint32_t f) {
        const FeatureSet& fs = feats_[img];
        if (fs.width <= 0 || fs.height <= 0) return;
        const Keypoint& k = fs.keypoints[f];
        int cx = (int)(kPyrDim * (double)k.x / fs.width);
        int cy = (int)(kPyrDim * (double)k.y / fs.height);
        cx = std::min(std::max(cx, 0), kPyrDim - 1);
        cy = std::min(std::max(cy, 0), kPyrDim - 1);
        uint16_t* level = pyramid_[img].data() + kPyrCells;  // walk levels finest first
        uint32_t score = 0;
        for (int i = kPyrLevels - 1; i >= 0; i--) {
            const int dim = 2 << i;
            level -= (size_t)dim * dim;
            if (++level[(size_t)cy * dim + cx] == 1) score += (uint32_t)dim * dim;
            cx >>= 1;
            cy >>= 1;
        }
        pyramid_score_[img] += score;
    }

    // Candidates for the next registration, best first: unregistered, still
    // within their trial budget, and seeing at least min_num_pnp_inliers
    // triangulated points. The gate is the correspondence count; the *order* is
    // the visibility-pyramid score, which prefers structure spread across the
    // frame over structure piled in one corner. Images that already failed once
    // sort behind every untried one, as in COLMAP: a retry is worth having but
    // not worth delaying a fresh candidate for.
    std::vector<uint32_t> chooseNextImages() const {
        static const bool score_check = spirula::env("SFM_SCORE_CHECK") != nullptr;
        // Registered images per sequence position, for the frontier distance.
        std::vector<std::vector<uint16_t>> at_pos;
        if (seq_) {
            at_pos.resize(seq_->length.size());
            for (size_t k = 0; k < at_pos.size(); k++) at_pos[k].assign(seq_->length[k], 0);
            for (const auto& kv : rec_.images)
                if (kv.second.registered && seq_->has(kv.first))
                    at_pos[seq_->seq[kv.first]][seq_->pos[kv.first]]++;
        }
        auto frontier = [&](uint32_t i) {
            if (!seq_->has(i)) return opt_.sequence_window + 1;  // a rig-mate outside it
            const int32_t sq = seq_->seq[i], p = seq_->pos[i];
            for (int d = 0; d <= opt_.sequence_window; d++) {
                if (p - d >= 0 && at_pos[sq][p - d]) return d;
                if (p + d < (int32_t)at_pos[sq].size() && at_pos[sq][p + d]) return d;
            }
            return opt_.sequence_window + 1;
        };
        std::vector<std::pair<uint64_t, uint32_t>> ranked;
        for (uint32_t i = 0; i < db_.images.size(); i++) {
            if (rec_.images.at(i).registered) continue;
            if (reg_trials_[i] >= opt_.max_reg_trials || !allowed(i)) continue;
            int s = score_cache_[i];
            if (score_check && s != score(i)) {
                slog::diag(slog::Tag::Map, "[map] SCORE MISMATCH image %u: cache %d, reference %d",
                           i, s, score(i));
                abort();
            }
            s = frameScore(i);
            if (s < opt_.min_num_pnp_inliers) continue;
            // Off: the raw correspondence count, every candidate in one bucket.
            // On: COLMAP's policy -- spread-based rank, and an image that has
            // already failed once sorts behind every untried one.
            uint64_t rank = opt_.rank_by_visibility ? (uint64_t)pyramid_score_[i] : (uint64_t)s;
            if (opt_.rank_by_visibility && !reg_trials_[i]) rank |= 1ull << 48;
            // The sequence frontier -- images whose neighbours alone could
            // place them -- ahead of everything, nearest to the model first,
            // so growth is a sweep and each image meets its full support (D79).
            if (nearReady(i)) {
                const uint64_t closeness = (uint64_t)std::min(
                    65535, std::max(0, opt_.sequence_window + 1 - frontier(i)));
                rank |= (1ull << 49) | (closeness << 32);
            }
            ranked.emplace_back(rank, i);
        }
        std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
            if (a.first != b.first) return a.first > b.first;
            return a.second < b.second;  // stable, index-ordered tie-break
        });
        std::vector<uint32_t> out;
        out.reserve(ranked.size());
        for (const auto& r : ranked) out.push_back(r.second);
        return out;
    }

    // Sequence-neighbor support takes precedence over more distant views.
    void gatherCorrespondences(uint32_t img, std::vector<Vec3>& X, std::vector<Vec3>& br,
                               std::vector<uint32_t>& feat, std::vector<uint64_t>& pid,
                               std::vector<char>* nearf = nullptr) const {
        std::vector<AssociationVote> votes;
        std::vector<PointAssociation> associations;
        const bool unique_before = opt_.tracks.unique_points == 1;
        const bool inspect = opt_.tracks.association || unique_before || MapProf::enabled();
        for (uint32_t f = 0; f < feats_[img].count(); f++) {
            uint64_t chosen = kInvalidPoint3D;
            bool from_near = false;
            votes.clear();
            for (const Correspondence& c : graph_.at(img, f)) {
                const Image& oi = rec_.images.at(c.image_id);
                if (!oi.registered || oi.point3D_ids[c.feature_idx] == kInvalidPoint3D) continue;
                const uint64_t candidate = oi.point3D_ids[c.feature_idx];
                const bool nearby_support = seq_ && nearby(img, c.image_id);
                if (chosen == kInvalidPoint3D || (nearby_support && !from_near)) {
                    chosen = candidate;
                    from_near = nearby_support;
                }
                if (inspect) votes.push_back({candidate, c.image_id,
                                              rec_.points3D.at(candidate).track.size(), nearby_support});
                else if (!seq_ || nearby_support) break;
            }
            if (chosen == kInvalidPoint3D) continue;
            size_t support = 0;
            if (inspect) {
                const TrackAssociation association = supportedAssociation(votes);
                if (MapProf::enabled()) {
                    ++g_map_prof.association_features;
                    if (association.alternatives > 1) ++g_map_prof.association_ambiguous;
                }
                if (opt_.tracks.association) {
                    if (opt_.tracks.association == 2 && association.tied) {
                        if (MapProf::enabled()) ++g_map_prof.association_deferred;
                        continue;
                    }
                    if (MapProf::enabled() && chosen != association.point)
                        ++g_map_prof.association_changed;
                    chosen = association.point;
                    from_near = association.nearby;
                }
                if (unique_before)
                    for (size_t k = 0; k < votes.size(); ++k)
                        if (votes[k].point == chosen &&
                            (!k || votes[k - 1].point != chosen || votes[k - 1].image != votes[k].image))
                            ++support;
            }
            X.push_back(rec_.points3D.at(chosen).xyz);
            br.push_back(bearing(img, f));
            feat.push_back(f);
            pid.push_back(chosen);
            if (nearf) nearf->push_back(from_near ? 1 : 0);
            if (unique_before) associations.push_back({chosen, f, support, from_near});
        }
        if (unique_before) {
            const auto kept = uniquePointAssociations(associations);
            if (MapProf::enabled()) g_map_prof.association_duplicates += X.size() - kept.size();
            for (size_t k = 0; k < kept.size(); ++k) {
                X[k] = X[kept[k]];
                br[k] = br[kept[k]];
                feat[k] = feat[kept[k]];
                pid[k] = pid[kept[k]];
                if (nearf) (*nearf)[k] = (*nearf)[kept[k]];
            }
            X.resize(kept.size());
            br.resize(kept.size());
            feat.resize(kept.size());
            pid.resize(kept.size());
            if (nearf) nearf->resize(kept.size());
        }
    }

    // `r` comes in as the whole pool's pose and leaves as the winner against
    // the one the near correspondences (`nearf`) support on their own, judged
    // by near inliers first (D79). True when it changed.
    bool preferNearPose(uint32_t img, const std::vector<Vec3>& X, const std::vector<Vec3>& br,
                        const std::vector<char>& nearf, PnPResult& r) {
        std::vector<Vec3> Xn, bn;
        for (size_t k = 0; k < X.size(); k++)
            if (nearf[k]) { Xn.push_back(X[k]); bn.push_back(br[k]); }
        if ((int)Xn.size() < opt_.min_num_pnp_inliers) return false;
        PnPResult n = ransacPnP(Xn, bn, camOf(img).focal(), errPx(img));
        if (!n.success || n.num_inliers < opt_.min_num_pnp_inliers) return false;
        int r_near = 0;
        if (r.success)
            for (size_t k = 0; k < X.size(); k++) r_near += (nearf[k] && r.inlier_mask[k]) ? 1 : 0;
        if (n.num_inliers <= r_near) return false;
        r.pose = n.pose;
        r.success = true;
        classify(img, X, br, r);
        reg_near_won_++;
        return true;
    }

    // Inliers of `r.pose` over the pool, at the image's own radius.
    void classify(uint32_t img, const std::vector<Vec3>& X, const std::vector<Vec3>& br,
                  PnPResult& r) const {
        double thr = camOf(img).errRad(opt_.max_reproj_error);
        thr *= thr;
        r.inlier_mask.assign(X.size(), 0);
        r.num_inliers = 0;
        for (size_t k = 0; k < X.size(); k++) {
            r.inlier_mask[k] = pnpResidualSq(r.pose, X[k], br[k]) < thr;
            r.num_inliers += r.inlier_mask[k] ? 1 : 0;
        }
    }

    // SS_SFM_SEQ_DUMP=1: one line per registration attempt under a sequence.
    void seqDump(uint32_t img, const std::vector<Vec3>& X, const std::vector<char>& nearf,
                 const PnPResult& r, const PnPResult& rival, const char* verdict) const {
        if (!seq_dump_ || !seq_) return;
        int near_pool = 0, near_inl = 0, rival_inl = 0;
        for (size_t k = 0; k < X.size(); k++) {
            near_pool += nearf[k] ? 1 : 0;
            near_inl += (nearf[k] && r.inlier_mask[k]) ? 1 : 0;
            rival_inl += (rival.success && rival.inlier_mask[k]) ? 1 : 0;
        }
        slog::diag(slog::Tag::Map, "[seq] %s: near %d/%d, whole %d/%zu, rival %d -> %s",
                   db_.images[img].name.c_str(), near_inl, near_pool, r.num_inliers, X.size(),
                   rival_inl, verdict);
    }

    // The ratio gate with a rival (the whole pool's pose the neighbours
    // overruled): what the rival explains and this pose does not is the
    // duplicate's evidence and leaves the denominator; noise stays (D79).
    bool ratioOkRival(uint32_t img, const std::vector<Vec3>& X, const std::vector<Vec3>& br,
                      const PnPResult& r, const PnPResult& rival, bool count = true) {
        std::vector<char> vis;
        const size_t pool = visibleMask(img, X, br, r.pose, vis);
        if (!rival.success) return ratioOk(r.num_inliers, pool);
        size_t excluded = 0;
        for (size_t k = 0; k < X.size(); k++)
            excluded += (vis[k] && rival.inlier_mask[k] && !r.inlier_mask[k]) ? 1 : 0;
        if (!ratioOk(r.num_inliers, pool - excluded)) return false;
        if (count && !ratioOk(r.num_inliers, pool)) reg_vouched_++;
        return true;
    }

    void commitPose(uint32_t img, const Pose& pose, const std::vector<uint32_t>& feat,
                    const std::vector<uint64_t>& pid, const std::vector<char>& inlier,
                    int num_inliers, size_t pool) {
        rec_.images[img].pose = pose;
        rec_.images[img].registered = true;
        std::vector<char> distinct;
        if (opt_.tracks.unique_points == 2) {
            std::vector<double> errors(pid.size(), std::numeric_limits<double>::infinity());
            size_t eligible = 0;
            for (size_t k = 0; k < pid.size(); ++k) {
                if (!inlier[k] || rec_.images[img].point3D_ids[feat[k]] != kInvalidPoint3D) continue;
                const double error = reprojErr(img, feat[k], rec_.points3D.at(pid[k]).xyz);
                if (std::isfinite(error) && error <= errPx(img)) { errors[k] = error; ++eligible; }
            }
            const auto kept = bestPointObservations(pid, errors);
            distinct.assign(pid.size(), 0);
            for (size_t k : kept) distinct[k] = 1;
            if (MapProf::enabled()) g_map_prof.association_duplicates += eligible - kept.size();
        }
        for (size_t k = 0; k < feat.size(); k++) {
            if (!inlier[k] || (!distinct.empty() && !distinct[k])) continue;
            uint32_t f = feat[k];
            if (rec_.images[img].point3D_ids[f] != kInvalidPoint3D) continue;
            Point3D& pt = rec_.points3D[pid[k]];
            if (opt_.tracks.unique_points &&
                std::any_of(pt.track.begin(), pt.track.end(),
                            [img](const TrackElement& t) { return t.image_id == img; })) continue;
            if (reprojErr(img, f, pt.xyz) > errPx(img)) continue;
            pt.track.push_back({img, f});
            rec_.images[img].point3D_ids[f] = pid[k];
            attachObservation(img, f);
        }
        if (opt_.verbose)
            slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_registered,
                     {(long long)img, (long long)num_inliers, (long long)pool,
                      (long long)rec_.numRegistered()});
        // Rate-limited inside, and a no-op without --progress-dir: this is the
        // one point at which the model visibly grows. The colouring is a
        // callback so it runs only over the points a snapshot writes.
        if (opt_.report_progress) {
            publishModel(false);
            // The bar, which counts the capture and not this attempt: a seed
            // retry resets the model, so `numRegistered` falls back to nothing.
            events::map_placed(img);
        }
    }

    // The model as it stands, for whoever is watching (rate-limited unless
    // forced, and nothing at all without --progress-dir).
    void publishModel(bool force) {
        if (!opt_.report_progress) return;
        progress::model(rec_, force,
                        [this](const Point3D& p, uint8_t rgb[3]) { pointColor(p, rgb); });
        Event ev;
        ev.kind = Event::Kind::ModelUpdated;
        ev.stage = Stage::Map;
        ev.registered = rec_.numRegistered();
        ev.images = (int64_t)db_.images.size();
        ev.points = (int64_t)rec_.points3D.size();
        events::emit(ev);
    }

    bool registerImage(uint32_t img) {
        // A frame another lens already placed says where this one is; a frame
        // with no lens placed yet registers as one thing.
        Pose rig_pose;
        if (rigPredictedPose(img, rig_pose)) {
            ProfTimer predicted(g_map_prof.reg_predicted);
            // The rest of the frame comes with it, and is placed on the same
            // pose rather than a lens at a time.
            const uint32_t placed = completeFrame(rigs_->slot(img), img);
            const bool self = rec_.images.at(img).registered;
            frame_regs_ += placed - (self ? 1 : 0);
            return self;
        }
        if (registerFrame(img)) return true;
        ProfTimer single(g_map_prof.reg_single);
        std::vector<Vec3> X;
        std::vector<Vec3> br;   // observed unit bearings
        std::vector<uint32_t> feat;
        std::vector<uint64_t> pid;
        std::vector<char> nearf;
        {
            ProfTimer gather(g_map_prof.gather_single);
            gatherCorrespondences(img, X, br, feat, pid, seq_ ? &nearf : nullptr);
        }
        if ((int)X.size() < opt_.min_num_pnp_inliers) { reg_fail_.few_corr++; return false; }
        ProfTimer pnp(g_map_prof.pnp_single);

        const uint32_t cid = rec_.images[img].camera_id;
        PnPResult r;
        double swept_f = 0;  // focal chosen by the search, 0 = no search ran
        // A supplied focal does *not* switch the sweep off, though the argument
        // for switching it off is tempting (it is a measurement, and a sweep on
        // one image's correspondences once took a dataset's camera
        // from 549 to 5493 px). Measured, gating on it cost that dataset 75
        // images of the primary model and 39 of total coverage: the sweep also
        // lets a second camera group depart from a focal that was measured
        // over the first. The runaway is caught by sanitizeCameras and by the
        // joint refinement (D45), so the sweep stays.
        PnPResult rival;  // the whole pool's answer, when the neighbours overruled it
        if (focal_known_.count(cid) || opt_.focal_search_samples <= 0) {
            r = ransacPnP(X, br, camOf(img).focal(), errPx(img));
            if (seq_) {
                const PnPResult whole = r;
                if (preferNearPose(img, X, br, nearf, r)) rival = whole;
            }
        } else {
            // First image of this camera: its focal is still the no-EXIF guess,
            // and P3P consumes *calibrated* bearings, so a wrong focal fails
            // outright rather than degrading. Sweep hypotheses log-uniformly
            // and keep the one with the most inliers; BA refines from there.
            const Camera& c0 = camOf(img);
            const int N = opt_.focal_search_samples;
            for (int s = 0; s < N; s++) {
                double t = N > 1 ? (double)s / (N - 1) : 0.0;
                double ratio = opt_.min_focal_ratio *
                               std::pow(opt_.max_focal_ratio / opt_.min_focal_ratio, t);
                Camera trial = c0;
                trial.setFocal(c0.focal() * ratio);
                trial.k1 = trial.k2 = trial.p1 = trial.p2 = 0;
                std::vector<Vec3> bt(feat.size());
                for (size_t k = 0; k < feat.size(); k++) bt[k] = trial.bearing(kp(img, feat[k]));
                PnPResult t_r = ransacPnP(X, bt, trial.focal(), errPx(img));
                if (t_r.success && t_r.num_inliers > r.num_inliers) { r = t_r; swept_f = trial.focal(); }
            }
        }
        // Acceptance gates (COLMAP's): enough inliers *and* enough of the
        // offered correspondences agreeing. An image whose hundreds of 2D-3D
        // candidates yield a bare-minimum consensus is a misregistration
        // waiting to bend the model (D36).
        if (!r.success || r.num_inliers < opt_.min_num_pnp_inliers) {
            reg_fail_.few_inliers++;
            return false;
        }
        bool prior_held = false;
        if (priors_ && !priorCheckPose(img, X, br, r, prior_held)) return false;
        if (!ratioOkRival(img, X, br, r, rival, false) && !strongUnambiguous(img, X, br, r)) {
            reg_fail_.low_ratio++;
            seqDump(img, X, nearf, r, rival, "refused (ratio)");
            return false;
        }

        // Commit the searched focal only after the gates pass, then refine the
        // pose on the inlier set (COLMAP refines every accepted PnP pose; the
        // raw P3P/DLT pose is what the next triangulations would build on).
        // A swept focal is only a coarse grid hypothesis, so it is refined
        // jointly with the pose -- a 20% focal error passes RANSAC fine but
        // locks bad intrinsics into the group, and BA then papers over the
        // mismatch with runaway distortion (D36).
        if (swept_f > 0) {
            const double f0 = camOf(img).focal();
            rec_.cameras[cid].setFocal(swept_f);
            for (size_t k = 0; k < feat.size(); k++) br[k] = bearing(img, feat[k]);
            double fs = 1.0;
            refinePose(X, br, r.inlier_mask, r.pose, &fs);
            double refined = swept_f * fs;
            double ratio = refined / default_cams_.at(cid).focal();
            if (fs != 1.0 && ratio > opt_.min_focal_ratio && ratio < opt_.max_focal_ratio) {
                rec_.cameras[cid].setFocal(refined);
                for (size_t k = 0; k < feat.size(); k++) br[k] = bearing(img, feat[k]);
            }
            if (opt_.verbose && std::fabs(camOf(img).focal() - f0) > 1e-6)
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_camera_focal,
                         {(long long)cid, slog::num(f0, 0),
                          slog::num(camOf(img).focal(), 0),
                          (long long)r.num_inliers});
        } else {
            const Pose held = r.pose;
            refinePose(X, br, r.inlier_mask, r.pose);
            // The free refinement may walk off the gyro's rotation again; the
            // constrained pose then stands.
            Mat3 Rp;
            double sig;
            if (prior_held && priorRotation(img, Rp, sig) &&
                rotationAngleDeg(mul(r.pose.R, transpose(Rp))) > priorTolDeg(sig))
                r.pose = held;
        }
        // Re-classify against the refined pose; the gates apply to the final
        // consensus, not the RANSAC one.
        classify(img, X, br, r);
        if (r.num_inliers < opt_.min_num_pnp_inliers) { reg_fail_.refined_out++; return false; }
        const size_t pool = visiblePool(img, X, br, r.pose);
        const uint32_t vouched_before = reg_vouched_;
        if (!ratioOkRival(img, X, br, r, rival)) {
            reg_fail_.refined_out++;
            seqDump(img, X, nearf, r, rival, "refused (ratio after refinement)");
            return false;
        }
        if (!levelCheck(img, r.pose)) return false;
        if (!gpsCheck(img, r.pose)) return false;
        if (!ratioOk(r.num_inliers, pool) && reg_vouched_ == vouched_before) reg_fail_.strong++;
        seqDump(img, X, nearf, r, rival, reg_vouched_ > vouched_before ? "placed (rival excluded)"
                                                                        : "placed");
        if (pool < X.size()) reg_fail_.occluded += (uint32_t)(X.size() - pool);
        focal_known_.insert(cid);

        pnp.stop();
        commitPose(img, r.pose, feat, pid, r.inlier_mask, r.num_inliers, X.size());
        return true;
    }

    // ---- rigs -------------------------------------------------------------

    // The calibration a model starts from: the user's extrinsics where given
    // (a translation as given when zero, from zero when only part of it is
    // free, else once the frames measure it); the rest estimated from frames.
    void initRigCalib(Reconstruction& rec) const {
        rec.rigs.resize(rigs_->rigs.size());
        for (size_t r = 0; r < rigs_->rigs.size(); r++) {
            const RigSpec& spec = rigs_->rigs[r];
            RigCalib& c = rec.rigs[r];
            if (c.cam_from_rig.size() == spec.members.size()) continue;
            c = RigCalib{};
            c.resize(spec.members.size());
            if (!spec.anyKnownExt()) continue;
            bool zero_t = true;
            for (size_t m = 0; m < spec.members.size(); m++) {
                const RigMemberDef& md = spec.members[m];
                if (!md.has_ext) continue;
                if (c.ref < 0) c.ref = (int)m;
                zero_t = zero_t && md.ext.t.norm() == 0.0;
            }
            const Pose base = invertPose(spec.members[(size_t)c.ref].ext);
            for (size_t m = 0; m < spec.members.size(); m++) {
                const RigMemberDef& md = spec.members[m];
                if (!md.has_ext) continue;
                c.cam_from_rig[m] = composePose(md.ext, base);
                const bool partial = md.dof != kRigDofAll && (md.dof & kRigDofTranslation);
                if (!zero_t) c.cam_from_rig[m].t = {0, 0, 0};
                if (zero_t || partial || (int)m == c.ref) {
                    c.established[m] = 1;
                    c.fixed[m] = md.ext_fixed || md.dof == kRigDofNone ? 1 : 0;
                }
            }
        }
    }

    // Estimate the members nothing has established yet, from the frames whose
    // images the model registered independently. Returns how many were.
    size_t calibrateRigs(Reconstruction& rec) const {
        if (!rigs_) return 0;
        ProfTimer calibration(g_map_prof.rig_calibration);
        initRigCalib(rec);
        size_t newly = 0;
        for (size_t r = 0; r < rigs_->rigs.size(); r++) {
            const RigSpec& spec = rigs_->rigs[r];
            RigCalib& c = rec.rigs[r];
            const size_t nm = spec.members.size();
            auto regd = [&](uint32_t img) {
                if (img == kNoImage || rec.rig_detached.count(img)) return false;
                auto it = rec.images.find(img);
                return it != rec.images.end() && it->second.registered;
            };
            if (c.ref < 0) {
                // The reference: the member registered in the most frames
                // alongside another member, so every other extrinsic has the
                // most frames to be estimated from.
                std::vector<size_t> co(nm, 0);
                for (const auto& fr : spec.frames) {
                    size_t n = 0;
                    for (uint32_t img : fr) n += regd(img) ? 1 : 0;
                    if (n < 2) continue;
                    for (size_t m = 0; m < nm; m++) co[m] += regd(fr[m]) ? 1 : 0;
                }
                size_t best = 0;
                for (size_t m = 1; m < nm; m++)
                    if (co[m] > co[best]) best = m;
                if ((int)co[best] < opt_.rig_calib.min_frames) continue;
                c.ref = (int)best;
                c.cam_from_rig[best] = {mat3Identity(), {0, 0, 0}};
                c.established[best] = 1;
                c.support[best] = (uint32_t)co[best];
                newly++;
            }
            const uint32_t ref = (uint32_t)c.ref;
            for (uint32_t m = 0; m < nm; m++) {
                if (m == ref || c.established[m]) continue;
                std::vector<Pose> rel;
                for (const auto& fr : spec.frames)
                    if (regd(fr[ref]) && regd(fr[m]))
                        rel.push_back(relativePose(rec.images.at(fr[ref]).pose,
                                                   rec.images.at(fr[m]).pose));
                if ((int)rel.size() < opt_.rig_calib.min_frames) continue;
                Pose avg;
                double spread = 0;
                const Mat3* fixed_R = spec.members[m].has_ext ? &c.cam_from_rig[m].R : nullptr;
                const int inl = averageRelativePoses(rel, opt_.rig_calib, avg, spread, fixed_R);
                c.support[m] = (uint32_t)inl;
                c.spread_deg[m] = spread;
                if (inl < opt_.rig_calib.min_frames ||
                    (double)inl < opt_.rig_calib.min_inlier_frac * (double)rel.size() ||
                    spread > opt_.rig_calib.max_spread_deg) {
                    // Said once, then again each time the evidence doubles.
                    if (opt_.verbose && (int)rel.size() >= opt_.rig_calib.min_frames &&
                        rel.size() >= 2 * (size_t)c.declined_at[m]) {
                        c.declined_at[m] = (uint32_t)rel.size();
                        slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_rig_declined,
                                 {spec.name, spec.members[m].prefix, (long long)inl,
                                  (long long)rel.size(), slog::num(spread, 2)});
                    }
                    continue;
                }
                c.cam_from_rig[m] = avg;
                c.established[m] = 1;
                newly++;
                if (opt_.verbose)
                    slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_rig_calibrated,
                             {spec.name, spec.members[m].prefix, spec.members[ref].prefix,
                              (long long)inl, (long long)rel.size(), slog::num(spread, 2)});
            }
        }
        return newly;
    }

    // Supplied poses carry each lens where its calibration has it, and a member
    // free to move starts there, in what it may move, not at a stated zero.
    void seedRigsFromPoses() {
        if (!rigs_) return;
        initRigCalib(rec_);
        for (size_t r = 0; r < rigs_->rigs.size(); r++) {
            const RigSpec& spec = rigs_->rigs[r];
            RigCalib& c = rec_.rigs[r];
            if (c.ref < 0) continue;
            const uint32_t ref = (uint32_t)c.ref;
            auto regd = [&](uint32_t img) {
                if (img == kNoImage) return false;
                auto it = rec_.images.find(img);
                return it != rec_.images.end() && it->second.registered;
            };
            for (uint32_t m = 0; m < spec.members.size(); m++) {
                const uint8_t dof = spec.members[m].dof;
                if (m == ref || !c.established[m] || c.fixed[m] || !(dof & kRigDofTranslation)) continue;
                std::vector<Pose> rel;
                for (const auto& fr : spec.frames)
                    if (regd(fr[ref]) && regd(fr[m]))
                        rel.push_back(relativePose(rec_.images.at(fr[ref]).pose,
                                                   rec_.images.at(fr[m]).pose));
                Pose avg;
                double spread = 0;
                const bool turns = (dof & kRigDofRotation) == kRigDofRotation;
                if ((int)rel.size() < opt_.rig_calib.min_frames ||
                    averageRelativePoses(rel, opt_.rig_calib, avg, spread,
                                         turns ? nullptr : &c.cam_from_rig[m].R) <
                        opt_.rig_calib.min_frames)
                    continue;
                if (turns) c.cam_from_rig[m].R = avg.R;
                for (int a = 0; a < 3; a++)
                    if (dof & (0x08u << a)) (&c.cam_from_rig[m].t.x)[a] = (&avg.t.x)[a];
            }
        }
    }

    // Where the rig puts the whole frame, from a registered member whose
    // extrinsic is calibrated (the one with the most points, when several are).
    bool rigPredictedFrame(const RigSlot& sl, Pose& out,
                           uint32_t exclude = UINT32_MAX) const {
        if (!rigs_ || !sl.valid() || sl.rig >= rec_.rigs.size()) return false;
        const RigCalib& c = rec_.rigs[sl.rig];
        const std::vector<uint32_t>& fr = rigs_->frameOf(sl);
        int best = -1;
        uint32_t best_pts = 0;
        for (uint32_t m = 0; m < fr.size(); m++) {
            if (m == exclude || fr[m] == kNoImage || !c.usable(m)) continue;
            if (rec_.rig_detached.count(fr[m])) continue;
            auto it = rec_.images.find(fr[m]);
            if (it == rec_.images.end() || !it->second.registered) continue;
            const uint32_t n = it->second.numPoint3D();
            if (best < 0 || n > best_pts) { best = (int)m; best_pts = n; }
        }
        if (best < 0) return false;
        out = c.rigFromWorld((uint32_t)best, rec_.images.at(fr[best]).pose);
        return true;
    }

    // ... and where that puts one of its lenses.
    bool rigPredictedPose(uint32_t img, Pose& out) const {
        if (!rigs_ || rec_.rig_detached.count(img)) return false;
        const RigSlot sl = rigs_->slot(img);
        if (!sl.valid() || sl.rig >= rec_.rigs.size()) return false;
        const RigCalib& c = rec_.rigs[sl.rig];
        if (!c.usable(sl.member)) return false;
        Pose frame;
        if (!rigPredictedFrame(sl, frame, sl.member)) return false;
        out = c.camFromWorld(sl.member, frame);
        return true;
    }

    // A frame none of whose lenses is placed yet, registered as one thing:
    // ransacRigPnP draws its sample from every member's correspondences and
    // scores it on all of them, so lenses too weak alone still place it (D78).
    bool registerFrame(uint32_t img) {
        if (!rigs_ || rec_.rig_detached.count(img)) return false;
        const RigSlot sl = rigs_->slot(img);
        if (!sl.valid() || sl.rig >= rec_.rigs.size()) return false;
        const RigCalib& c = rec_.rigs[sl.rig];
        if (!c.usable(sl.member)) return false;
        ProfTimer place(g_map_prof.reg_frame);
        struct Member {
            uint32_t img = 0, m = 0;
            std::vector<Vec3> X, br;
            std::vector<uint32_t> feat;
            std::vector<uint64_t> pid;
            std::vector<char> inl, nearf;
            std::vector<Vec3> Xn, bn;   // the sequence neighbours' share of X, br
            int n = 0;
            size_t pool = 0;
        };
        std::vector<Member> ms;
        size_t total = 0, total_near = 0;
        ProfTimer gather(g_map_prof.gather_frame);
        for (uint32_t m = 0; m < rigs_->frameOf(sl).size(); m++) {
            const uint32_t j = rigs_->frameOf(sl)[m];
            if (j == kNoImage || !c.usable(m) || rec_.rig_detached.count(j) || !allowed(j))
                continue;
            if (rec_.images.at(j).registered) return false;
            Member e;
            e.img = j;
            e.m = m;
            gatherCorrespondences(j, e.X, e.br, e.feat, e.pid, seq_ ? &e.nearf : nullptr);
            e.inl.assign(e.X.size(), 0);
            for (size_t k = 0; k < e.nearf.size(); k++)
                if (e.nearf[k]) { e.Xn.push_back(e.X[k]); e.bn.push_back(e.br[k]); }
            total += e.X.size();
            total_near += e.Xn.size();
            ms.push_back(std::move(e));
        }
        gather.stop();
        if (ms.size() < 2 || (int)total < opt_.min_num_pnp_inliers) return false;
        ProfTimer pnp(g_map_prof.pnp_frame);
        auto consensus = [&](const Pose& F) {
            int n = 0;
            for (Member& e : ms) {
                const Pose p = c.camFromWorld(e.m, F);
                const double t = camOf(e.img).errRad(opt_.max_reproj_error);
                e.n = 0;
                for (size_t k = 0; k < e.X.size(); k++)
                    e.n += (e.inl[k] = pnpResidualSq(p, e.X[k], e.br[k]) < t * t) ? 1 : 0;
                n += e.n;
            }
            return n;
        };
        auto nearInliers = [&](const Pose& F) {
            int n = 0;
            for (const Member& e : ms) {
                const Pose p = c.camFromWorld(e.m, F);
                const double t = camOf(e.img).errRad(opt_.max_reproj_error);
                for (size_t k = 0; k < e.Xn.size(); k++)
                    n += pnpResidualSq(p, e.Xn[k], e.bn[k]) < t * t ? 1 : 0;
            }
            return n;
        };
        std::vector<RigPnPMember> gm, gm_near;
        gm.reserve(ms.size());
        for (Member& e : ms) {
            const double t = camOf(e.img).errRad(opt_.max_reproj_error);
            gm.push_back({&e.X, &e.br, c.cam_from_rig[e.m], t});
            gm_near.push_back({&e.Xn, &e.bn, c.cam_from_rig[e.m], t});
        }
        const RigPnPResult r = ransacRigPnP(gm);
        bool have = r.success && r.num_inliers >= opt_.min_num_pnp_inliers;
        Pose best = r.rig_from_world;
        // The neighbours' pose against the whole pool's, as preferNearPose;
        // the whole pool's then stands as the rival, as in ratioOkRival.
        std::vector<std::vector<char>> rival;
        if (seq_ && (int)total_near >= opt_.min_num_pnp_inliers) {
            const RigPnPResult rn = ransacRigPnP(gm_near);
            if (rn.success && rn.num_inliers >= opt_.min_num_pnp_inliers &&
                rn.num_inliers > (have ? nearInliers(best) : -1)) {
                if (have) {
                    consensus(best);
                    for (const Member& e : ms) rival.push_back(e.inl);
                }
                best = rn.rig_from_world;
                have = true;
                reg_near_won_++;
            }
        }
        if (!have) return false;
        // The gyro's word on the frame: predicted through any placed
        // neighbour of any lens, checked on the lens with the tightest prior.
        if (priors_) {
            Mat3 Rp;
            double sig = 0;
            bool got = false;
            for (const Member& e : ms) {
                Mat3 Rc;
                double s2;
                if (!priorRotation(e.img, Rc, s2)) continue;
                if (got && s2 >= sig) continue;
                Rp = mul(transpose(c.cam_from_rig[e.m].R), Rc);
                sig = s2;
                got = true;
            }
            if (got && rotationAngleDeg(mul(best.R, transpose(Rp))) > priorTolDeg(sig)) {
                // As priorCheckPose: a loose radius for the held rotation, a
                // free refinement from there kept within the tolerance, and
                // the strict consensus below to judge it.
                const double tol = priorTolDeg(sig);
                std::vector<RigPnPMember> gl = gm;
                for (RigPnPMember& e : gl) e.max_error += tol * M_PI / 180.0;
                RigPnPResult k = ransacRigPnPKnownRotation(gl, Rp);
                int strict = 0;
                if (k.success && k.num_inliers >= opt_.min_num_pnp_inliers) {
                    for (Member& e : ms) {
                        const Pose p = c.camFromWorld(e.m, k.rig_from_world);
                        const double t = camOf(e.img).errRad(opt_.max_reproj_error) + tol * M_PI / 180.0;
                        for (size_t q = 0; q < e.X.size(); q++)
                            e.inl[q] = pnpResidualSq(p, e.X[q], e.br[q]) < t * t;
                    }
                    std::vector<FrameMember> fm;
                    for (Member& e : ms)
                        fm.push_back({&e.X, &e.br, &e.inl, c.cam_from_rig[e.m],
                                      1.0 / camOf(e.img).errRad(opt_.max_reproj_error)});
                    Pose refined = k.rig_from_world;
                    if (refineFramePose(fm, refined) &&
                        rotationAngleDeg(mul(refined.R, transpose(Rp))) <= tol)
                        k.rig_from_world = refined;
                    strict = consensus(k.rig_from_world);
                }
                if (prior_dump_)
                    slog::diag(slog::Tag::Map,
                               "[prior] frame of %s: rig PnP rotation %.1f deg off the gyro's "
                               "(tol %.1f); held frame %d/%zu inliers against %d",
                               db_.images[img].name.c_str(),
                               rotationAngleDeg(mul(best.R, transpose(Rp))), tol, strict, total,
                               r.num_inliers);
                if (strict < opt_.min_num_pnp_inliers) {
                    prior_stats_.refused++;
                    return false;
                }
                best = k.rig_from_world;
                rival.clear();
                prior_stats_.corrected++;
            }
        }
        const int n = consensus(best);
        size_t pool = 0, excluded = 0;
        int near_pool = 0, near_inl = 0, rival_inl = 0;
        for (size_t mi = 0; mi < ms.size(); mi++) {
            Member& e = ms[mi];
            std::vector<char> vis;
            e.pool = visibleMask(e.img, e.X, e.br, c.camFromWorld(e.m, best), vis);
            pool += e.pool;
            for (size_t k = 0; k < e.X.size(); k++) {
                if (!rival.empty() && vis[k] && rival[mi][k] && !e.inl[k]) excluded++;
                if (!rival.empty()) rival_inl += rival[mi][k] ? 1 : 0;
                if (!e.nearf.empty()) {
                    near_pool += e.nearf[k] ? 1 : 0;
                    near_inl += (e.nearf[k] && e.inl[k]) ? 1 : 0;
                }
            }
        }
        const bool ok = n >= opt_.min_num_pnp_inliers && ratioOk(n, pool - excluded);
        if (ok && !ratioOk(n, pool)) reg_vouched_++;
        if (seq_dump_ && seq_)
            slog::diag(slog::Tag::Map, "[seq] frame of %s: near %d/%d, whole %d/%zu, rival %d -> %s",
                       db_.images[img].name.c_str(), near_inl, near_pool, n, total, rival_inl,
                       ok ? (ratioOk(n, pool) ? "placed" : "placed (rival excluded)")
                          : "refused (ratio)");
        if (rig_dump_) {
            std::string per;
            for (Member& e : ms)
                per += (per.empty() ? "" : " ") + std::to_string(e.n) + "/" +
                       std::to_string(e.X.size());
            slog::diag(slog::Tag::Map,
                       "[rig] frame of %s: %zu members, %d/%zu inliers (%zu visible) [%s] -> %s",
                       db_.images[img].name.c_str(), ms.size(), n, total, pool, per.c_str(),
                       ok ? "placed together" : "REFUSED");
        }
        if (!ok) return false;
        // One check per frame, as the rate limit counts frames: the candidate's
        // lens, else the first lens with a position, each at its own camera pose.
        for (const Member& e : ms)
            if (!levelCheck(e.img, c.camFromWorld(e.m, best))) return false;
        bool measured = false;
        if (!gpsCheck(img, c.camFromWorld(sl.member, best), &measured)) return false;
        for (const Member& e : ms)
            if (!measured && e.img != img && !gpsCheck(e.img, c.camFromWorld(e.m, best), &measured))
                return false;
        pnp.stop();
        for (Member& e : ms) {
            if (e.X.empty() && !opt_.rig_complete_blind) continue;
            focal_known_.insert(rec_.images[e.img].camera_id);
            commitPose(e.img, c.camFromWorld(e.m, best), e.feat, e.pid, e.inl, e.n, e.pool);
            reg_by_rig_++;
            if (e.n == 0) reg_rig_word_++;
            if (e.img == img) continue;
            {
                ProfTimer pt(g_map_prof.reg_frame_tri);
                triangulateForImage(e.img);
            }
            recent_regs_.push_back(e.img);
            frame_regs_++;
        }
        return true;
    }

    // What a candidate is worth to try: its own correspondences, or its
    // frame's when the rig can place the frame as one thing.
    int frameScore(uint32_t img) const { return frameScoreOf(img, score_cache_); }

    int frameScoreOf(uint32_t img, const std::vector<int>& scores) const {
        const int s = scores[img];
        if (!rigs_ || rec_.rig_detached.count(img)) return s;
        const RigSlot sl = rigs_->slot(img);
        if (!sl.valid() || sl.rig >= rec_.rigs.size()) return s;
        const RigCalib& c = rec_.rigs[sl.rig];
        if (!c.usable(sl.member)) return s;
        int sum = 0;
        for (uint32_t m = 0; m < rigs_->frameOf(sl).size(); m++) {
            const uint32_t j = rigs_->frameOf(sl)[m];
            if (j == kNoImage || !c.usable(m) || rec_.rig_detached.count(j)) continue;
            if (rec_.images.at(j).registered) return s;
            sum += scores[j];
        }
        return std::max(s, sum);
    }

    // Every lens of a frame the rig reaches and nothing has placed, put down
    // together: one frame pose refined on all their correspondences at once,
    // then a bounded correction for a lens with enough of its own (D78).
    uint32_t completeFrame(const RigSlot& sl, uint32_t caller_triangulates) {
        if (!rigs_ || !sl.valid() || sl.rig >= rec_.rigs.size()) return 0;
        const RigCalib& c = rec_.rigs[sl.rig];
        Pose pred;
        if (!rigPredictedFrame(sl, pred)) return 0;

        struct Pending {
            uint32_t img = 0, m = 0;
            std::vector<Vec3> X, br;
            std::vector<uint32_t> feat;
            std::vector<uint64_t> pid;
            std::vector<char> inl;
            double thr = 0;
            int n = 0;
            size_t pool = 0;
        };
        std::vector<Pending> ps;
        size_t total = 0;
        for (uint32_t m = 0; m < rigs_->frameOf(sl).size(); m++) {
            const uint32_t j = rigs_->frameOf(sl)[m];
            if (j == kNoImage || !c.usable(m) || rec_.rig_detached.count(j) || !allowed(j))
                continue;
            if (rec_.images.at(j).registered) continue;
            Pending e;
            e.img = j;
            e.m = m;
            e.thr = camOf(j).errRad(opt_.max_reproj_error);
            gatherCorrespondences(j, e.X, e.br, e.feat, e.pid);
            if ((int)e.X.size() < opt_.min_num_pnp_inliers && !opt_.rig_complete_blind) {
                reg_fail_.few_corr++;
                continue;
            }
            e.inl.assign(e.X.size(), 0);
            total += e.X.size();
            ps.push_back(std::move(e));
        }
        if (ps.empty()) return 0;

        // `scale` widens every lens's radius by the same factor, which is how
        // the prediction is judged: it carries the placed lens's error plus the
        // calibration's, and that is more than a lens's own inlier radius.
        auto consensus = [&](const Pose& F, double scale) {
            int sum = 0;
            for (Pending& e : ps) {
                const Pose p = c.camFromWorld(e.m, F);
                const double t = scale * e.thr;
                e.n = 0;
                for (size_t k = 0; k < e.X.size(); k++)
                    e.n += (e.inl[k] = pnpResidualSq(p, e.X[k], e.br[k]) < t * t) ? 1 : 0;
                sum += e.n;
            }
            return sum;
        };
        auto visible = [&](const Pose& F) {
            size_t sum = 0;
            for (Pending& e : ps) {
                e.pool = visiblePool(e.img, e.X, e.br, c.camFromWorld(e.m, F));
                sum += e.pool;
            }
            return sum;
        };

        Pose frame = pred;
        bool own = false;
        int inl = 0;
        size_t vis = 0;
        double moved = 0;
        if (consensus(pred, 3.0) >= opt_.min_num_pnp_inliers) {
            Pose refined = pred;
            std::vector<FrameMember> fm;
            for (Pending& e : ps)
                fm.push_back({&e.X, &e.br, &e.inl, c.cam_from_rig[e.m], 1.0 / e.thr});
            if (refineFramePose(fm, refined)) {
                inl = consensus(refined, 1.0);
                vis = visible(refined);
                moved = rotationAngleDeg(mul(refined.R, transpose(pred.R)));
                double tol = 0;
                for (const Pending& e : ps) tol = std::max(tol, rigMoveTolDeg(e.img));
                own = inl >= opt_.min_num_pnp_inliers && ratioOk(inl, vis) && moved <= tol;
                if (own) frame = refined;
            }
        }
        if (!own) {
            inl = consensus(pred, 1.0);
            vis = visible(pred);
        }
        if (rig_dump_)
            slog::diag(slog::Tag::Map,
                       "[rig] frame of %s: %zu lens(es) to place, predicted pose refined by "
                       "%.2f deg, %d/%zu inliers (%zu visible) -> %s",
                       db_.images[ps.front().img].name.c_str(), ps.size(), moved, inl, total,
                       vis, own ? "refined" : "the rig's word");

        uint32_t placed = 0;
        for (Pending& e : ps) {
            Pose pose = c.camFromWorld(e.m, frame);
            // A lens with enough of its own refines on top of the frame's pose,
            // bounded by what the calibration is worth: the extrinsics are
            // estimated, and a lens that sees better than they know may say so.
            std::vector<char> mask(e.X.size(), 0);
            int wide = 0;
            for (size_t k = 0; k < e.X.size(); k++)
                wide += (mask[k] = pnpResidualSq(pose, e.X[k], e.br[k]) <
                                   9.0 * e.thr * e.thr) ? 1 : 0;
            if (wide >= opt_.min_num_pnp_inliers) {
                Pose alone = pose;
                if (refinePose(e.X, e.br, mask, alone)) {
                    int n = 0;
                    for (size_t k = 0; k < e.X.size(); k++)
                        n += (mask[k] = pnpResidualSq(alone, e.X[k], e.br[k]) <
                                        e.thr * e.thr) ? 1 : 0;
                    const size_t v = visiblePool(e.img, e.X, e.br, alone);
                    const double mv = rotationAngleDeg(mul(alone.R, transpose(pose.R)));
                    if (n > e.n && ratioOk(n, v) && mv <= rigMoveTolDeg(e.img)) {
                        pose = alone;
                        e.n = n;
                        e.pool = v;
                        e.inl.swap(mask);
                    }
                }
            }
            if (e.n == 0) reg_rig_word_++;
            focal_known_.insert(rec_.images[e.img].camera_id);
            commitPose(e.img, pose, e.feat, e.pid, e.inl, e.n, e.pool);
            reg_by_rig_++;
            placed++;
            if (e.img == caller_triangulates) continue;
            triangulateForImage(e.img);
            recent_regs_.push_back(e.img);
        }
        return placed;
    }

    // How far a refined pose may move from the rig's prediction and still be
    // the same pose: the calibration's own spread, with a floor, in degrees.
    double rigMoveTolDeg(uint32_t img) const {
        const RigSlot sl = rigs_->slot(img);
        const RigCalib& c = rec_.rigs[sl.rig];
        double spread = 0;
        if (sl.member < c.spread_deg.size()) spread = c.spread_deg[sl.member];
        return std::max(1.0, 3.0 * spread);
    }

    // Register the unregistered rig-mates of `img`'s frame. Returns how many.
    uint32_t completeFrameOf(uint32_t img) {
        return rigs_ ? completeFrame(rigs_->slot(img), kNoImage) : 0;
    }

    // ... of every registered frame, once a calibration is there to do it with.
    uint32_t completeRigFrames() {
        if (!rigs_) return 0;
        ProfTimer complete(g_map_prof.rig_completion);
        uint32_t n = 0;
        std::vector<uint32_t> regd;
        for (const auto& kv : rec_.images)
            if (kv.second.registered && rigs_->slot(kv.first).valid()) regd.push_back(kv.first);
        for (uint32_t img : regd) n += completeFrameOf(img);
        return n;
    }

    // The registered images of `img`'s frame that the rig ties to it, `img`
    // included; just `img` when nothing does.
    std::vector<uint32_t> frameMates(uint32_t img) const {
        std::vector<uint32_t> out{img};
        if (!rigs_ || rec_.rig_detached.count(img)) return out;
        const RigSlot sl = rigs_->slot(img);
        if (!sl.valid() || sl.rig >= rec_.rigs.size() || !rec_.rigs[sl.rig].usable(sl.member))
            return out;
        for (uint32_t m = 0; m < rigs_->frameOf(sl).size(); m++) {
            const uint32_t j = rigs_->frameOf(sl)[m];
            if (m == sl.member || j == kNoImage || !rec_.rigs[sl.rig].usable(m)) continue;
            if (rec_.rig_detached.count(j)) continue;
            auto it = rec_.images.find(j);
            if (it != rec_.images.end() && it->second.registered) out.push_back(j);
        }
        return out;
    }

    // Poses of the registered rig images a bundle adjustment left out (no
    // observations), from a rig-mate it solved.
    void snapRigFrames() {
        if (!rigs_) return;
        ProfTimer snap(g_map_prof.rig_snap);
        for (auto& kv : rec_.images) {
            if (!kv.second.registered || kv.second.numPoint3D() > 0) continue;
            Pose pose;
            if (rigPredictedPose(kv.first, pose)) kv.second.pose = pose;
        }
    }

    // Join this image's features to 3D points the model already has, wherever
    // its pose explains them: registerImage's track-continuation step, split
    // out so a pose set from outside (the audit's repair) can use it too.
    // Returns the number of observations attached.
    uint32_t attachExisting(uint32_t img) {
        uint32_t attached = 0;
        Image& im = rec_.images[img];
        for (uint32_t f = 0; f < feats_[img].count(); f++) {
            if (im.point3D_ids[f] != kInvalidPoint3D) continue;
            for (const Correspondence& c : graph_.at(img, f)) {
                if (c.image_id == img) continue;
                const Image& oi = rec_.images.at(c.image_id);
                if (!oi.registered) continue;
                uint64_t pid = oi.point3D_ids[c.feature_idx];
                if (pid == kInvalidPoint3D) continue;
                auto pt = rec_.points3D.find(pid);
                if (pt == rec_.points3D.end()) continue;
                if (reprojErr(img, f, pt->second.xyz) > errPx(img)) continue;
                bool dup = false;  // one observation per image on a track
                for (const TrackElement& e : pt->second.track)
                    if (e.image_id == img) { dup = true; break; }
                if (dup) continue;
                pt->second.track.push_back({img, f});
                im.point3D_ids[f] = pid;
                attachObservation(img, f);
                attached++;
                break;
            }
        }
        return attached;
    }

    // ---- triangulation of new points seen by a freshly registered image ----
    void triangulateForImage(uint32_t img, double err_scale = 1.0) {
        ModelIndex mi = indexModel();
        triangulateForImageAt(mi, img, err_scale);
    }

    using WorldRays = std::vector<std::vector<float>>;  // by image id, 3 per feature

    struct NewTrack {
        Vec3 X;
        uint32_t f = 0;  // the feature of the image it was made for
        std::vector<TrackElement> track;
    };

    // The index is a whole-model scan, so a caller that runs this over every
    // registered image (completeAndRetriangulate) builds it once.
    void triangulateForImageAt(const ModelIndex& mi, uint32_t img, double err_scale) {
        const uint32_t n = feats_[img].count();
        const size_t kBlock = 256;
        std::vector<std::vector<NewTrack>> made((n + kBlock - 1) / kBlock);
        parallelFor(n, kBlock, [&](size_t lo, size_t hi, std::vector<uint8_t>&) {
            std::vector<Correspondence> obs;
            NewTrack t;
            for (size_t f = lo; f < hi; f++)
                if (featureTrack(mi, img, (uint32_t)f, err_scale, obs, t))
                    made[lo / kBlock].push_back(t);
        });
        commitCollected(mi, img, made, err_scale);
    }

    // Commit tracks featureTrack collected against an earlier state, in order;
    // one whose elements a commit since has taken is made again from now.
    void commitCollected(const ModelIndex& mi, uint32_t img,
                         const std::vector<std::vector<NewTrack>>& made, double err_scale) {
        std::vector<Correspondence> obs;
        NewTrack again;
        for (const std::vector<NewTrack>& block : made)
            for (const NewTrack& t : block) {
                bool clash = false;
                for (const TrackElement& e : t.track)
                    clash = clash || mi.img[e.image_id]->point3D_ids[e.point2D_idx] != kInvalidPoint3D;
                if (!clash) commitNewTrack(t);
                else if (featureTrack(mi, img, t.f, err_scale, obs, again)) commitNewTrack(again);
            }
    }

    // The point triangulateForImageAt makes for feature f of img, if any. Read
    // only: a later claim changes the answer only by taking one of `out`'s
    // elements (the best pair's is among them), so a snapshot's answer checks.
    bool featureTrack(const ModelIndex& mi, uint32_t img, uint32_t f, double err_scale,
                      std::vector<Correspondence>& obs, NewTrack& out,
                      const WorldRays* rays = nullptr) const {
        const Image& me = *mi.img[img];
        if (me.point3D_ids[f] != kInvalidPoint3D) return false;
        if (opt_.tracks.ignore_two_view && graph_.isolatedPair(img, f)) return false;
        obs.clear();
        for (const Correspondence& c : graph_.at(img, f))
            if (mi.img[c.image_id]->registered &&
                mi.img[c.image_id]->point3D_ids[c.feature_idx] == kInvalidPoint3D)
                obs.push_back(c);
        if (obs.empty()) return false;
        const Vec3 bf = mi.cam[img]->bearing(kp(img, f));
        std::vector<Vec3>& bo = obs_bearing_scratch();
        bo.assign(obs.size(), Vec3{0, 0, 0});
        auto bearingOf = [&](size_t k) -> const Vec3& {
            if (bo[k].x == 0 && bo[k].y == 0 && bo[k].z == 0)
                bo[k] = mi.cam[obs[k].image_id]->bearing(kp(obs[k].image_id, obs[k].feature_idx));
            return bo[k];
        };

        // Triangulate with the correspondence of maximum parallax. Rays closer
        // than the minimum angle less both reprojection tolerances cannot:
        // 94% of a dual-fisheye video's candidates, frames 1/30 s apart.
        Vec3 ra = mul(transpose(me.pose.R), bf);
        ra = ra * (1.0 / ra.norm());
        const double tol_a = rayTolerance(mi, img, err_scale);
        Vec3 bestX;
        double bestAng = -1;
        const Correspondence* bestC = nullptr;
        std::vector<std::pair<double, Vec3>> hypotheses;
        for (size_t k = 0; k < obs.size(); k++) {
            const Correspondence& c = obs[k];
            const double lim = opt_.min_tri_angle_deg * M_PI / 180.0 - tol_a -
                               rayTolerance(mi, c.image_id, err_scale);
            if (lim > 0) {
                Vec3 rb;
                if (rays) {
                    const float* r = &(*rays)[c.image_id][3 * (size_t)c.feature_idx];
                    rb = {r[0], r[1], r[2]};
                } else {
                    rb = mul(transpose(mi.img[c.image_id]->pose.R), bearingOf(k));
                    rb = rb * (1.0 / rb.norm());
                }
                if (ra.dot(rb) > std::cos(lim)) continue;
            }
            Vec3 X;
            if (!triangulatePairAt(mi, img, f, bf, c.image_id, c.feature_idx, bearingOf(k), X,
                                   err_scale))
                continue;
            double ang = triangulationAngle(X, cameraCenter(me.pose),
                                            cameraCenter(mi.img[c.image_id]->pose));
            if (ang > bestAng) { bestAng = ang; bestX = X; bestC = &c; }
            if (opt_.tracks.refine_points) {
                hypotheses.emplace_back(ang, X);
                std::sort(hypotheses.begin(), hypotheses.end(), [](const auto& a, const auto& b) {
                    return a.first > b.first;
                });
                if (hypotheses.size() > 4) hypotheses.resize(4);
            }
        }
        if (!bestC) return false;

        if (opt_.tracks.refine_points) {
            auto bestObservations = [&](const Vec3& x) {
                std::map<uint32_t, std::pair<double, size_t>> chosen;
                for (size_t k = 0; k < obs.size(); ++k) {
                    const auto& c = obs[k];
                    const double limit = err_scale * opt_.max_reproj_error * mi.pixel_scale[c.image_id];
                    const double error = reprojErrAt(mi, c.image_id, c.feature_idx, x, bearingOf(k)) / limit;
                    auto it = chosen.find(c.image_id);
                    if (it == chosen.end() || error < it->second.first)
                        chosen[c.image_id] = {error, k};
                }
                return chosen;
            };
            double best_cost = std::numeric_limits<double>::infinity();
            for (const auto& candidate : hypotheses) {
                double cost = 0;
                for (const auto& entry : bestObservations(candidate.second)) {
                    const double r = entry.second.first;
                    cost += std::min(1.0, r * r);
                }
                if (cost < best_cost) { best_cost = cost; bestX = candidate.second; }
            }
            std::vector<PointObservation> observations;
            observations.push_back({poseToP(me.pose), bf,
                                    mi.cam[img]->errRad(err_scale * opt_.max_reproj_error)});
            for (const auto& entry : bestObservations(bestX)) {
                if (entry.second.first > 1) continue;
                const size_t k = entry.second.second;
                const auto& c = obs[k];
                observations.push_back({poseToP(mi.img[c.image_id]->pose), bearingOf(k),
                                        mi.cam[c.image_id]->errRad(err_scale * opt_.max_reproj_error)});
            }
            bestX = refineTriangulatedPoint(bestX, observations);
            if (reprojErrAt(mi, img, f, bestX, bf) >
                err_scale * opt_.max_reproj_error * mi.pixel_scale[img]) return false;
        }

        std::vector<TrackElement>& track = out.track;
        track.clear();
        track.push_back({img, f});
        for (size_t k = 0; k < obs.size(); k++) {
            const Correspondence& c = obs[k];
            if (reprojErrAt(mi, c.image_id, c.feature_idx, bestX, bearingOf(k)) <=
                err_scale * (opt_.max_reproj_error * mi.pixel_scale[c.image_id]))
                track.push_back({c.image_id, c.feature_idx});
        }
        if (track.size() < 2) return false;
        // Guard against two features from the same image on one track.
        std::sort(track.begin(), track.end(),
                  [&](const TrackElement& a, const TrackElement& b) {
                      if (a.image_id != b.image_id) return a.image_id < b.image_id;
                      if (!opt_.tracks.refine_points) return false;
                      return reprojErrAt(mi, a.image_id, a.point2D_idx, bestX) <
                             reprojErrAt(mi, b.image_id, b.point2D_idx, bestX);
                  });
        track.erase(std::unique(track.begin(), track.end(),
                                [](const TrackElement& a, const TrackElement& b) {
                                    return a.image_id == b.image_id;
                                }),
                    track.end());
        if (track.size() < 2) return false;
        if (opt_.tracks.refine_points) {
            double angle = 0;
            for (const auto& e : track)
                angle = std::max(angle, triangulationAngle(bestX, cameraCenter(me.pose),
                                                           cameraCenter(mi.img[e.image_id]->pose)));
            if (angle < opt_.min_tri_angle_deg * M_PI / 180.0) return false;
        }
        out.X = bestX;
        out.f = f;
        return true;
    }

    // Registered images' feature rays, world frame, unit, float: a fisheye bearing
    // is an iterative inversion and the filter wanted 166M a pass. Float error is
    // far inside rayTolerance's slack; what passes is decided on exact bearings.
    WorldRays worldRays(const ModelIndex& mi) {
        WorldRays out(db_.images.size());
        std::vector<uint32_t> imgs;
        for (uint32_t i = 0; i < db_.images.size(); i++)
            if (mi.img[i] && mi.img[i]->registered) imgs.push_back(i);
        parallelFor(imgs.size(), 4, [&](size_t lo, size_t hi, std::vector<uint8_t>&) {
            for (size_t j = lo; j < hi; j++) {
                const uint32_t i = imgs[j];
                const Mat3 Rt = transpose(mi.img[i]->pose.R);
                const uint32_t n = feats_[i].count();
                std::vector<float>& r = out[i];
                r.resize(3 * (size_t)n);
                for (uint32_t f = 0; f < n; f++) {
                    Vec3 w = mul(Rt, mi.cam[i]->bearing(kp(i, f)));
                    w = w * (1.0 / w.norm());
                    r[3 * (size_t)f] = (float)w.x;
                    r[3 * (size_t)f + 1] = (float)w.y;
                    r[3 * (size_t)f + 2] = (float)w.z;
                }
            }
        });
        return out;
    }

    // The angle a reprojection tolerance can move a ray by: twice the tolerance
    // over the focal, for a lens whose rim compresses the pixel scale.
    double rayTolerance(const ModelIndex& mi, uint32_t img, double err_scale) const {
        const Camera& c = *mi.cam[img];
        return 2.0 * err_scale * opt_.max_reproj_error * mi.pixel_scale[img] / std::min(c.fx, c.fy);
    }

    // featureTrack's candidate bearings; each worker thread sizes and uses its own.
    static std::vector<Vec3>& obs_bearing_scratch() {
        static thread_local std::vector<Vec3> v;
        return v;
    }

    void commitNewTrack(const NewTrack& t) {
        rec_.addPoint3D(t.X, t.track);
        if (MapProf::enabled()) g_map_prof.track_created += t.track.size();
        // Each element joins a point. Completion's direct track edits leave these
        // counts behind -- harmless: nothing ranks before rebuildScores().
        for (const TrackElement& e : t.track) attachObservation(e.image_id, e.point2D_idx);
    }


    // Completion uses a stricter threshold than filtering to avoid observation churn.
    void globalRefine(bool final_pass, bool fixed_rotation_stage = false) {
        std::unordered_set<uint64_t> welded;
        welded.swap(welded_);
        if (rec_.numRegistered() < 2 || rec_.points3D.size() < 10) return;
        const bool tight = final_pass && opt_.ba_final_tight;
        int rounds = tight ? opt_.ba_max_refinements : 2;
        refine_rounds_ = 0;
        for (int i = 0; i < rounds; i++) {
            refine_rounds_ = i + 1;
            const bool weld_round = i == 0 && !welded.empty();
            const bool complete_first = opt_.tracks.completion == 2 ||
                                        (opt_.tracks.completion == 1 && final_pass) ||
                                        (opt_.tracks.completion == 3 && final_pass &&
                                         rec_.numRegistered() >= (uint32_t)std::max(3, opt_.min_model_size));
            size_t track_changes = 0;
            if ((i > 0 || complete_first) && opt_.retri_scale > 0 && !final_.no_retri) {
                ProfTimer pt(g_map_prof.retri);
                track_changes = completeAndRetriangulate();
            }
            size_t before;
            {
                ProfTimer count(g_map_prof.observation_count);
                before = countObservations();
            }
            BundleOptions bo;
            bo.real = realCfgFromName(opt_.ba_real);
            bo.device = opt_.device;
            bo.device_selector = opt_.device_selector;
            bo.threads = opt_.threads;
            bo.verbose = false;
            bo.loss = opt_.ba_loss;
            bo.loss_param = (float)(opt_.ba_loss_param * medianPixelScale());
            bo.refine_principal_point = opt_.refine_principal_point || final_.pp;
            bo.refine_extra_params = opt_.refine_extra_params || final_.extra;
            bo.pp_min_images = opt_.pp_min_images;
            bo.lens_prior = final_.lens_prior;
            bo.lens_prior_cpu_reported = &lens_prior_cpu_reported_;
            bo.held_cameras = final_.held.empty() ? &opt_.held_cameras : &final_.held;
            // Precision follows tolerance: fp32 cannot reach the tight stopping threshold.
            // Mismatching them took finishing passes from 48 s to 260 s on 1194 images (D38).
            const bool loose = !tight && i == 0 && opt_.ba_growth_rtol > 0;
            if (loose) {
                bo.rtol = opt_.ba_growth_rtol;
                bo.patience = opt_.ba_growth_patience;
            }
            bo.solver = opt_.ba_solver;
            bo.real = baReal(loose);
            bo.shared_ctx = &baContext(loose);
            bo.over_budget_throws = ba_over_budget_throws_;
            bo.rigs = rigs_;
            bo.use_rigs = !final_.no_rig;
            // Seeding refines rigs in every solve: a baseline held is a ruler, and
            // one frozen part-way to its 30 mm shrank a model 13 %. A loose solve
            // moves the rotation only -- one threw a baseline 35 cm the wrong way.
            const bool rigs_due = rigRefineDue(tight && i == 0);
            bo.refine_rigs = opt_.refine_rigs && (rigs_due || seeding_);
            if (seeding_ && loose) bo.rig_dof = kRigDofRotation;
            if (rigs_ && !final_.no_rig) calibrateRigs(rec_);
            PosePriors pf;
            if (priors_) {
                ProfTimer factors(g_map_prof.prior_factors);
                pf = priorFactors(rec_);
                if (gps_latched_) pf.dropAbsoluteCentres();
                gps_frame_ = pf.gps;
                setLevelFrame(pf.level);
                bo.priors = &pf;
                if (tight && pf.hasAbsoluteCentres()) {
                    bo.max_iters = opt_.ba_final_prior_max_iters;
                    bo.gradient_tol = opt_.ba_final_prior_gradient_tol;
                    // A is scale times a rotation, model -> metres (gpsCentreFactors).
                    const Mat3& A = pf.gps.A;
                    if (pf.gps.ok)
                        bo.metres_per_unit = std::sqrt(A[0] * A[0] + A[3] * A[3] + A[6] * A[6]);
                }
            }
            if (fixed_rotation_stage) {
                BundleOptions fixed = bo;
                fixed.fix_rotations = true;
                runGlobalBA(rec_, fixed);
            }
            double cost = runGlobalBA(rec_, bo);
            if (rigs_ && !final_.no_rig) snapRigFrames();
            if (seeding_) publishModel(false);
            ProfTimer pt(g_map_prof.filter);
            // Unbounded distortion can flatten a model while keeping residuals low.
            // Disabling sanitization took AUC@10 from 84.3 to 0.0 on an 811-image capture.
            if (!final_.no_sanitize) sanitizeCameras();
            int removedObs = 0, removedPts = 0;
            filterPoints(removedObs, removedPts, weld_round ? &welded : nullptr);
            if (opt_.verbose) {
                char cost_s[32];
                std::snprintf(cost_s, sizeof cost_s, "%.3e", cost);
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_global_ba,
                         {cost_s, (long long)removedObs, (long long)removedPts,
                          (long long)rec_.points3D.size()});
            }
            if (MapProf::enabled()) {
                g_map_prof.track_removed += removedObs;
                slog::diag(slog::Tag::Map,
                           "[tracks] refine final %d round %d observations %zu changed %zu removed %d",
                           final_pass, i + 1, before, track_changes, removedObs);
            }
            const size_t changed = removedObs + (complete_first ? track_changes : 0);
            const bool converged = !before || (double)changed / (double)before <=
                                                   opt_.ba_refine_change;
            if (converged && refine_rounds_ >= std::max(1, final_.min_rounds)) break;
        }
        int dropped;
        {
            ProfTimer pt(g_map_prof.filter);
            dropped = filterImages();
        }
        if (dropped && opt_.verbose)
            slog::diag(slog::Tag::Map,
                       "[map] de-registered %d image(s) (few points or bogus camera), "
                       "%u remain", dropped, rec_.numRegistered());
        if (rigs_ && !final_.no_rig) completeRigFrames();
    }

    // A correspondence permits fusion only when the entire union still fits. Each
    // point's walk and checks run on every core against the pass's starting state;
    // the serial commit reuses them while neither point has fused since.
    size_t mergeTracks(const ModelIndex& mi, double err_scale) {
        const double err = err_scale * opt_.max_reproj_error;
        size_t merged = 0;
        std::vector<std::pair<uint64_t, Point3D*>> pts;
        pts.reserve(rec_.points3D.size());
        for (auto& kv : rec_.points3D) pts.emplace_back(kv.first, &kv.second);
        std::vector<Vec3> centers(db_.images.size());
        for (uint32_t i = 0; i < db_.images.size(); i++)
            if (mi.img[i] && mi.img[i]->registered) centers[i] = cameraCenter(mi.img[i]->pose);

        constexpr size_t kBlock = 256;
        fusion_blocks_.resize((pts.size() + kBlock - 1) / kBlock);
        fusion_span_.resize(pts.size());
        {
            ProfTimer pt(g_map_prof.merge_propose);
            parallelFor(pts.size(), kBlock, [&](size_t lo, size_t hi, std::vector<uint8_t>& on_track) {
                std::vector<FusionCandidate>& out = fusion_blocks_[lo / kBlock];
                out.clear();
                for (size_t i = lo; i < hi; i++) {
                    const size_t first = out.size();
                    proposeFusions(mi, pts[i].first, *pts[i].second, err, on_track, centers, out);
                    fusion_span_[i] = {first, out.size()};
                }
            });
        }
        // Point IDs occupy 32-bit halves; duplicate graph paths must not repeat a merge test.
        fusion_tried_.clear();
        KeySet& tried = fusion_tried_;
        std::vector<uint8_t> on_track(db_.images.size(), 0);
        fusion_dirty_.clear();
        fusion_replay_ = true;
        for (size_t i = 0; i < pts.size(); i++) {
            const uint64_t pid = pts[i].first;
            int hop = 0;
            if (fusion_replay_ && !fusion_dirty_.contains(pid)) {
                const FusionCandidate* block = fusion_blocks_[i / kBlock].data();
                const size_t absorbed = replayFusions(mi, pid, *pts[i].second, err, tried, on_track,
                                                      centers, block + fusion_span_[i].first,
                                                      block + fusion_span_[i].second);
                if (!absorbed) continue;
                merged += absorbed;
                hop = 1;
            }
            // A fusion may erase this point into another, so the id is re-checked
            // and the walk restarted from the survivor.
            for (; hop < 8; hop++) {
                auto pit = rec_.points3D.find(pid);
                if (pit == rec_.points3D.end()) break;
                const size_t absorbed = mergeOne(mi, pid, err, tried, on_track, centers);
                if (!absorbed) break;
                merged += absorbed;
            }
        }
        return merged;
    }

    static constexpr size_t kSeamMergeMaxTrack = 20;

    // Insert-only open-addressing set of 64-bit keys. A fusion pass inserts ~1.5M
    // keys; std::unordered_set's node per insert cost 0.4 s of that, this ~0.03 s.
    class KeySet {
    public:
        void clear() {
            std::fill(slots_.begin(), slots_.end(), kEmpty);
            n_ = 0;
            has_empty_ = false;
        }
        bool contains(uint64_t k) const {
            if (k == kEmpty) return has_empty_;
            if (slots_.empty()) return false;
            const size_t m = slots_.size() - 1;
            for (size_t i = slot(k, m);; i = (i + 1) & m)
                if (slots_[i] == k) return true;
                else if (slots_[i] == kEmpty) return false;
        }
        // True if `k` was not present.
        bool insert(uint64_t k) {
            if (k == kEmpty) return !std::exchange(has_empty_, true);
            if (2 * (n_ + 1) > slots_.size()) grow();
            const size_t m = slots_.size() - 1;
            size_t i = slot(k, m);
            for (; slots_[i] != kEmpty; i = (i + 1) & m)
                if (slots_[i] == k) return false;
            slots_[i] = k;
            n_++;
            return true;
        }

    private:
        static constexpr uint64_t kEmpty = ~0ull;
        static size_t slot(uint64_t k, size_t m) { return (size_t)((k * 0x9E3779B97F4A7C15ull) >> 20) & m; }
        void grow() {
            std::vector<uint64_t> old(std::max<size_t>(1u << 16, 2 * slots_.size()), kEmpty);
            old.swap(slots_);
            n_ = 0;
            for (uint64_t k : old)
                if (k != kEmpty) insert(k);
        }
        std::vector<uint64_t> slots_;
        size_t n_ = 0;
        bool has_empty_ = false;
    };

    // kUnknown: not checked ahead, as the serial pass meets that pair from the
    // lower id's side first. kMissing: the id names no point.
    enum class Fusion : uint8_t { kAccept, kCap, kClash, kError, kAngle, kUnknown, kMissing };

    // A point's walk reaches `q` first at track element `ti`, correspondence `ci`.
    struct FusionCandidate {
        uint64_t qid;
        const Point3D* q;
        uint32_t ti, ci;
        Fusion verdict;
        Vec3 x;
    };

    static void countFusion(Fusion v) {
        if (!MapProf::enabled()) return;
        if (v == Fusion::kCap) ++g_map_prof.fusion_cap;
        else if (v == Fusion::kClash) ++g_map_prof.fusion_clash;
        else if (v == Fusion::kError) ++g_map_prof.fusion_error;
        else if (v == Fusion::kAngle) ++g_map_prof.fusion_angle;
    }

    // Reads only the two points and the poses, so a verdict computed on another
    // thread holds while neither point changes. `x` is the fused position on accept.
    Fusion fusionVerdict(const ModelIndex& mi, const Point3D& pt, const Point3D& q, double err,
                         std::vector<uint8_t>& on_track, const std::vector<Vec3>& centers,
                         Vec3& x) const {
        // Dense Schur work grows quadratically with track length; PCG does not form it.
        if (!opt_.tracks.allowsMerge(pt.track.size(), q.track.size())) return Fusion::kCap;
        // One observation per image, or the union is not a track.
        bool clash = false;
        for (const TrackElement& a : pt.track) on_track[a.image_id] = 1;
        for (const TrackElement& b : q.track)
            if (on_track[b.image_id]) { clash = true; break; }
        for (const TrackElement& a : pt.track) on_track[a.image_id] = 0;
        if (clash) return Fusion::kClash;

        const double wa = (double)pt.track.size(), wb = (double)q.track.size();
        x = (pt.xyz * wa + q.xyz * wb) * (1.0 / (wa + wb));
        if (opt_.tracks.refine_fusion) {
            std::vector<PointObservation> observations;
            observations.reserve(pt.track.size() + q.track.size());
            for (const auto* track : {&pt.track, &q.track})
                for (const auto& el : *track)
                    observations.push_back({poseToP(mi.img[el.image_id]->pose),
                        mi.cam[el.image_id]->bearing(kp(el.image_id, el.point2D_idx)),
                        mi.cam[el.image_id]->errRad(err)});
            x = refineTriangulatedPoint(x, observations);
        }
        for (const std::vector<TrackElement>* tr : {&pt.track, &q.track})
            for (const TrackElement& el : *tr)
                if (reprojErrAt(mi, el.image_id, el.point2D_idx, x) >
                    err * mi.pixel_scale[el.image_id])
                    return Fusion::kError;
        // A union with no parallax would be filtered and rebuilt on the next round.
        if (!wellTriangulated(pt.track, q.track, x, centers)) return Fusion::kAngle;
        return Fusion::kAccept;
    }

    size_t fuse(const ModelIndex& mi, uint64_t pid, Point3D& pt,
                std::map<uint64_t, Point3D>::iterator qit, const Vec3& x) {
        ProfTimer t(g_map_prof.merge_commit);
        const size_t absorbed = qit->second.track.size();
        pt.xyz = x;
        // Whoever owned a rewritten feature is marked too: a seed can leave a
        // feature on two tracks, and walks reaching it must not trust a proposal.
        for (const TrackElement& el : qit->second.track) {
            uint64_t& owner = mi.img[el.image_id]->point3D_ids[el.point2D_idx];
            if (owner == kInvalidPoint3D) fusion_replay_ = false;
            else fusion_dirty_.insert(owner);
            owner = pid;
            pt.track.push_back(el);
        }
        fusion_dirty_.insert(pid);
        fusion_dirty_.insert(qit->first);
        rec_.points3D.erase(qit);
        return absorbed;
    }

    // mergeOne's walk and checks without the shared `tried` set: each partner once,
    // in first-reached order, up to the first accepted one. Appends to `out`.
    void proposeFusions(const ModelIndex& mi, uint64_t pid, const Point3D& pt, double err,
                        std::vector<uint8_t>& on_track, const std::vector<Vec3>& centers,
                        std::vector<FusionCandidate>& out) const {
        const size_t first = out.size();
        for (uint32_t ti = 0; ti < pt.track.size(); ti++) {
            const TrackElement e = pt.track[ti];
            uint32_t ci = 0;
            for (const Correspondence& c : graph_.at(e.image_id, e.point2D_idx)) {
                const uint32_t at = ci++;
                const Image* oi = mi.img[c.image_id];
                if (!oi || !oi->registered) continue;
                const uint64_t qid = oi->point3D_ids[c.feature_idx];
                if (qid == kInvalidPoint3D || qid == pid) continue;
                bool seen = false;  // ponytail: linear; a hash set if partners per point reach hundreds
                for (size_t k = first; k < out.size() && !seen; k++) seen = out[k].qid == qid;
                if (seen) continue;
                FusionCandidate f{qid, nullptr, ti, at, Fusion::kMissing, {}};
                auto qit = rec_.points3D.find(qid);
                if (qit != rec_.points3D.end()) {
                    f.q = &qit->second;
                    f.verdict = qid > pid ? fusionVerdict(mi, pt, *f.q, err, on_track, centers, f.x)
                                          : Fusion::kUnknown;
                }
                out.push_back(f);
                if (f.verdict == Fusion::kAccept) return;
            }
        }
    }

    // mergeOne for a point no fusion has touched this pass, from its proposals.
    // Until the walk reaches a touched partner, it meets exactly the proposals'
    // partners in their order; from there it continues live.
    size_t replayFusions(const ModelIndex& mi, uint64_t pid, Point3D& pt, double err,
                         KeySet& tried, std::vector<uint8_t>& on_track,
                         const std::vector<Vec3>& centers, const FusionCandidate* f,
                         const FusionCandidate* end) {
        for (; f != end; f++) {
            if (fusion_dirty_.contains(f->qid))
                return mergeOne(mi, pid, err, tried, on_track, centers, f->ti, f->ci);
            const uint64_t lo = std::min(pid, f->qid), hi = std::max(pid, f->qid);
            if (!tried.insert((lo << 32) ^ hi)) {
                // The proposals stop at an accept; the serial walk goes on past a skipped one.
                if (f->verdict == Fusion::kAccept)
                    return mergeOne(mi, pid, err, tried, on_track, centers, f->ti, f->ci + 1);
                continue;
            }
            if (f->verdict == Fusion::kMissing) continue;
            Fusion v = f->verdict;
            Vec3 x = f->x;
            if (v == Fusion::kUnknown) {
                ProfTimer t(g_map_prof.merge_check);
                v = fusionVerdict(mi, pt, *f->q, err, on_track, centers, x);
            }
            countFusion(v);
            if (v == Fusion::kAccept) return fuse(mi, pid, pt, rec_.points3D.find(f->qid), x);
        }
        return 0;
    }

    size_t mergeOne(const ModelIndex& mi, uint64_t pid, double err,
                    KeySet& tried, std::vector<uint8_t>& on_track,
                    const std::vector<Vec3>& centers, size_t ti0 = 0, size_t ci0 = 0) {
        Point3D& pt = rec_.points3D.at(pid);
        for (size_t ti = ti0; ti < pt.track.size(); ti++) {
            const TrackElement e = pt.track[ti];
            size_t skip = ti == ti0 ? ci0 : 0;
            for (const Correspondence& c : graph_.at(e.image_id, e.point2D_idx)) {
                if (skip) {
                    skip--;
                    continue;
                }
                const Image* oi = mi.img[c.image_id];
                if (!oi || !oi->registered) continue;
                const uint64_t qid = oi->point3D_ids[c.feature_idx];
                if (qid == kInvalidPoint3D || qid == pid) continue;
                const uint64_t lo = std::min(pid, qid), hi = std::max(pid, qid);
                if (!tried.insert((lo << 32) ^ hi)) continue;
                auto qit = rec_.points3D.find(qid);
                if (qit == rec_.points3D.end()) continue;
                Vec3 x;
                Fusion v;
                {
                    ProfTimer t(g_map_prof.merge_check);
                    v = fusionVerdict(mi, pt, qit->second, err, on_track, centers, x);
                }
                countFusion(v);
                if (v == Fusion::kAccept) return fuse(mi, pid, pt, qit, x);
            }
        }
        return 0;
    }

    // Does some pair of views of `a` + `b` see `x` from far enough apart to fix
    // its depth? Same criterion filterPoints applies, so a merge this accepts
    // is one the filter will keep.
    bool wellTriangulated(const std::vector<TrackElement>& a, const std::vector<TrackElement>& b,
                          const Vec3& x, const std::vector<Vec3>& centers) const {
        const double min_ang = opt_.min_tri_angle_deg * M_PI / 180.0;
        // A long track is the case where the pairwise scan would be quadratic
        // and where it is also least needed, so it is sampled with a stride
        // rather than truncated -- the widest baseline of a dolly capture is
        // between its two ends, and a prefix would never see it.
        constexpr size_t kMaxScan = 12;
        std::vector<uint32_t> imgs;
        imgs.reserve(2 * kMaxScan);
        for (const std::vector<TrackElement>* t : {&a, &b}) {
            const size_t stride = std::max<size_t>(1, t->size() / kMaxScan);
            for (size_t i = 0; i < t->size(); i += stride) imgs.push_back((*t)[i].image_id);
        }
        for (size_t i = 0; i + 1 < imgs.size(); i++)
            for (size_t j = i + 1; j < imgs.size(); j++)
                if (triangulationAngle(x, centers[imgs[i]], centers[imgs[j]]) >= min_ang)
                    return true;
        return false;
    }

    // Hysteresis keeps borderline observations from being removed and recreated each round.
    size_t completeAndRetriangulate() {
        const size_t before = countObservations();
        size_t completed = 0, merged = 0;
        const double err = opt_.retri_scale * opt_.max_reproj_error;  // x pixel_scale below
        ModelIndex mi = indexModel();
        std::vector<std::pair<uint64_t, Point3D*>> pts;
        pts.reserve(rec_.points3D.size());
        for (auto& kv : rec_.points3D) pts.emplace_back(kv.first, &kv.second);
        std::vector<uint32_t> imgs;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) imgs.push_back(kv.first);

        // Collected in parallel against the pass's starting state, committed in
        // the serial order; an item whose claims an earlier commit took is redone
        // then, so the result is the serial pass's (src/sfm/README.md, "Retriangulation").
        std::vector<std::vector<TrackElement>> added(pts.size());
        parallelFor(pts.size(), 256, [&](size_t lo, size_t hi, std::vector<uint8_t>& on_track) {
            for (size_t i = lo; i < hi; i++) collectCompletion(mi, *pts[i].second, err, on_track,
                                                                added[i]);
        });
        std::vector<uint8_t> on_track(db_.images.size(), 0);
        std::vector<TrackElement> redo;
        for (size_t i = 0; i < pts.size(); i++) {
            Point3D& pt = *pts[i].second;
            bool clash = false;
            for (const TrackElement& e : added[i])
                clash = clash || mi.img[e.image_id]->point3D_ids[e.point2D_idx] != kInvalidPoint3D;
            if (clash) collectCompletion(mi, pt, err, on_track, redo);
            for (const TrackElement& e : clash ? redo : added[i]) {
                pt.track.push_back(e);
                mi.img[e.image_id]->point3D_ids[e.point2D_idx] = pts[i].first;
                ++completed;
            }
        }

        std::vector<std::vector<std::vector<NewTrack>>> made(imgs.size());
        {
            const WorldRays rays = worldRays(mi);
            parallelFor(imgs.size(), 4, [&](size_t lo, size_t hi, std::vector<uint8_t>&) {
                std::vector<Correspondence> obs;
                NewTrack t;
                for (size_t i = lo; i < hi; i++) {
                    made[i].resize(1);
                    for (uint32_t f = 0; f < feats_[imgs[i]].count(); f++)
                        if (featureTrack(mi, imgs[i], f, opt_.retri_scale, obs, t, &rays))
                            made[i][0].push_back(t);
                }
            });
        }
        for (size_t i = 0; i < imgs.size(); i++)
            commitCollected(mi, imgs[i], made[i], opt_.retri_scale);
        if (opt_.merge_tracks) {
            ProfTimer pt(g_map_prof.merge);
            merged = mergeTracks(mi, opt_.retri_scale);
            g_map_prof.n_merged += merged;
        }
        if (MapProf::enabled()) g_map_prof.track_completed += completed;
        return countObservations() - before + merged;
    }

    // The observations track completion adds to `pt`: every correspondence of
    // an element, transitively, that is free, on an image the track lacks, and
    // reprojects within `err`. `on_track` is all zero on entry and on return.
    void collectCompletion(const ModelIndex& mi, const Point3D& pt, double err,
                           std::vector<uint8_t>& on_track, std::vector<TrackElement>& add) const {
        add.clear();
        for (const TrackElement& e : pt.track) on_track[e.image_id] = 1;
        const size_t n0 = pt.track.size();
        for (size_t ti = 0; ti < n0 + add.size(); ti++) {
            const TrackElement e = ti < n0 ? pt.track[ti] : add[ti - n0];
            for (const Correspondence& c : graph_.at(e.image_id, e.point2D_idx)) {
                const Image& oi = *mi.img[c.image_id];
                if (!oi.registered || on_track[c.image_id] ||
                    oi.point3D_ids[c.feature_idx] != kInvalidPoint3D)
                    continue;
                if (reprojErrAt(mi, c.image_id, c.feature_idx, pt.xyz) <=
                    err * mi.pixel_scale[c.image_id]) {
                    add.push_back({c.image_id, c.feature_idx});
                    on_track[c.image_id] = 1;
                }
            }
        }
        for (const TrackElement& e : pt.track) on_track[e.image_id] = 0;
        for (const TrackElement& e : add) on_track[e.image_id] = 0;
    }

    // fn(lo, hi, scratch) over [0, n) in blocks, on the mapper's threads; each
    // worker gets a zeroed flag buffer the size of the image table.
    template <class F>
    void parallelFor(size_t n, size_t block, F&& fn) {
        const unsigned hc = spirula::hardware_threads();
        int nt = opt_.threads > 0 ? opt_.threads : (hc > 0 ? (int)hc : 1);
        nt = std::max(1, std::min<int>(nt, (int)((n + block - 1) / block)));
        std::atomic<size_t> next{0};
        auto worker = [&] {
            std::vector<uint8_t> scratch(db_.images.size(), 0);
            for (size_t b; (b = next.fetch_add(block)) < n;) fn(b, std::min(b + block, n), scratch);
        };
        if (nt == 1) return worker();
        std::vector<std::thread> pool;
        for (int t = 0; t < nt; t++) pool.emplace_back(worker);
        for (std::thread& t : pool) t.join();
    }

    size_t countObservations() const {
        size_t n = 0;
        for (const auto& kv : rec_.points3D) n += kv.second.track.size();
        return n;
    }

    // Drop observations that reproject badly and points whose track lost its
    // parallax: a track whose best view pair subtends less than min_tri_angle
    // sits on a near-degenerate cone and feeds PnP unstable geometry (COLMAP
    // filters on both criteria; the old code only checked reprojection).
    void filterPoints(int& removedObs, int& removedPts,
                      const std::unordered_set<uint64_t>* spare = nullptr) {
        // This pass touches every observation in the model on every global
        // refinement round, so it goes through the flat index rather than
        // reprojErr()/errPx()'s five std::map lookups per observation.
        ModelIndex mi = indexModel();
        std::vector<Vec3> centers(db_.images.size());
        for (uint32_t i = 0; i < db_.images.size(); i++)
            if (mi.img[i] && mi.img[i]->registered) centers[i] = cameraCenter(mi.img[i]->pose);
        const double min_ang = opt_.min_tri_angle_deg * M_PI / 180.0;

        // Points are independent here: each one reads its own track and the
        // shared pose/camera table, and the only shared write is clearing
        // point3D_ids[image][feature], which exactly one point owns. So the
        // pass fans out over the point list. It is the mapper's largest host
        // cost on a fisheye capture -- reprojErr's cheirality test inverts the
        // distortion for every observation, and this runs after every one of
        // dozens of bundle adjustments. Results do not depend on the split:
        // each point's verdict is a pure function of its own track.
        std::vector<std::pair<uint64_t, Point3D*>> pts;
        pts.reserve(rec_.points3D.size());
        for (auto& kv : rec_.points3D) pts.emplace_back(kv.first, &kv.second);

        std::vector<uint64_t> drop;
        std::atomic<int> removed_obs_atomic{0};
        const unsigned hc = spirula::hardware_threads();
        int nt = opt_.threads > 0 ? opt_.threads : (hc > 0 ? (int)hc : 1);
        nt = std::max(1, std::min<int>(nt, (int)std::max<size_t>(pts.size() / 512, 1)));
        std::vector<std::vector<uint64_t>> drop_per_thread(nt);
        std::atomic<size_t> next{0};
        const size_t kBlock = 256;

        auto worker = [&](int t) {
            int local_removed = 0;
            std::vector<uint64_t>& local_drop = drop_per_thread[t];
            for (;;) {
                const size_t b = next.fetch_add(kBlock);
                if (b >= pts.size()) break;
                const size_t e = std::min(b + kBlock, pts.size());
                for (size_t pi = b; pi < e; pi++) {
                    if (spare && spare->count(pts[pi].first)) continue;
                    Point3D& pt = *pts[pi].second;
                    size_t keep = 0;  // compact in place; surviving order unchanged
                    for (size_t r = 0; r < pt.track.size(); r++) {
                        const TrackElement el = pt.track[r];
                        if (reprojErrAt(mi, el.image_id, el.point2D_idx, pt.xyz) <=
                            opt_.max_reproj_error * mi.pixel_scale[el.image_id]) {
                            pt.track[keep++] = el;
                        } else {
                            mi.img[el.image_id]->point3D_ids[el.point2D_idx] = kInvalidPoint3D;
                            local_removed++;
                        }
                    }
                    pt.track.resize(keep);
                    bool degenerate = pt.track.size() < 2;
                    if (!degenerate) {
                        double best = 0;
                        for (size_t i = 0; i + 1 < pt.track.size() && best < min_ang; i++)
                            for (size_t j = i + 1; j < pt.track.size() && best < min_ang; j++)
                                best = std::max(best,
                                                triangulationAngle(pt.xyz,
                                                                   centers[pt.track[i].image_id],
                                                                   centers[pt.track[j].image_id]));
                        degenerate = best < min_ang;
                    }
                    if (degenerate) {
                        for (const TrackElement& el : pt.track) {
                            mi.img[el.image_id]->point3D_ids[el.point2D_idx] = kInvalidPoint3D;
                            local_removed++;
                        }
                        local_drop.push_back(pts[pi].first);
                    }
                }
            }
            removed_obs_atomic += local_removed;
        };
        if (nt == 1) {
            worker(0);
        } else {
            std::vector<std::thread> pool;
            pool.reserve(nt);
            for (int t = 0; t < nt; t++) pool.emplace_back(worker, t);
            for (std::thread& t : pool) t.join();
        }
        removedObs += removed_obs_atomic.load();
        for (const std::vector<uint64_t>& d : drop_per_thread)
            drop.insert(drop.end(), d.begin(), d.end());
        for (uint64_t id : drop) { rec_.points3D.erase(id); removedPts++; }
    }

    // Undo a registration: detach every observation, drop tracks that fall
    // below two views, unregister. reg_trials_ already counted the attempt,
    // so the image can be retried until its budget runs out (D15's ranking
    // naturally re-offers it once more of the scene exists).
    void deregisterImage(uint32_t img) {
        Image& im = rec_.images[img];
        for (uint32_t f = 0; f < (uint32_t)im.point3D_ids.size(); f++) {
            uint64_t id = im.point3D_ids[f];
            if (id == kInvalidPoint3D) continue;
            im.point3D_ids[f] = kInvalidPoint3D;
            auto it = rec_.points3D.find(id);
            if (it == rec_.points3D.end()) continue;
            auto& tr = it->second.track;
            tr.erase(std::remove_if(tr.begin(), tr.end(),
                                    [&](const TrackElement& e) { return e.image_id == img; }),
                     tr.end());
            if (tr.size() < 2) {
                for (const TrackElement& e : tr)
                    rec_.images[e.image_id].point3D_ids[e.point2D_idx] = kInvalidPoint3D;
                rec_.points3D.erase(it);
            }
        }
        im.registered = false;
    }

    // Farthest keypoint from the image centre, in that image's pixels.
    double imageReach(uint32_t img) {
        if (img_reach_.empty()) {
            img_reach_.assign(db_.images.size(), 0.0);
            for (uint32_t i = 0; i < db_.images.size(); i++) {
                const double cx = 0.5 * feats_[i].width, cy = 0.5 * feats_[i].height;
                double m = 0;
                for (const Keypoint& k : feats_[i].keypoints)
                    m = std::max(m, (k.x - cx) * (k.x - cx) + (k.y - cy) * (k.y - cy));
                img_reach_[i] = std::sqrt(m);
            }
        }
        return img < img_reach_.size() ? img_reach_[img] : 0.0;
    }

    // A camera that left the physically plausible regime is pulled back in
    // rather than getting its images de-registered (where COLMAP kills the
    // images, fatal when a camera group covers many of them). If the wild
    // parameters were benign -- high-order distortion terms unconstrained
    // outside the data's radial support -- residuals barely move and
    // everything survives; if they were absorbing bad geometry, the very next
    // reprojection filter exposes exactly the observations that depended on
    // them, and de-registration proceeds from evidence (D36).
    void sanitizeCameras() {
        std::map<uint32_t, double> reach;  // picture radius per camera, pixels
        for (const auto& kv : rec_.images) {
            double& r = reach[kv.second.camera_id];
            r = std::max(r, imageReach(kv.first));
        }
        for (auto& kv : rec_.cameras) {
            // A held lens never moved, and a given one may start far out: a
            // maker's rational model runs k1 -6, k2 13.6 (a DJI M4E's).
            if (opt_.held_cameras.count(kv.first)) continue;
            Camera& c = kv.second;
            const Camera& d = default_cams_.at(kv.first);
            int fixed = 0;
            double ratio = c.focal() / d.focal();
            if (!(ratio > opt_.min_focal_ratio && ratio < opt_.max_focal_ratio)) {
                c.setFocal(d.focal());
                fixed++;
            }
            // Over the disc the shorter focal sees: a focal that runs long drags
            // the coefficients with it, and only the starting one still sees that.
            const double rmax = reach[kv.first] / std::max(std::min(c.focal(), d.focal()), 1e-6);
            if (lensDeviation(c, d, rmax) > opt_.max_lens_deviation)
                for (double Camera::*k : {&Camera::k1, &Camera::k2, &Camera::k3, &Camera::k4,
                                          &Camera::k5, &Camera::k6, &Camera::p1, &Camera::p2,
                                          &Camera::sx1, &Camera::sy1})
                    if (c.*k != d.*k) { c.*k = d.*k; fixed++; }
            // The mapper never has evidence to move the principal point far
            // from the center (COLMAP does not refine it at all during
            // mapping); a large excursion is BA absorbing something else.
            if (std::fabs(c.cx - d.cx) > 0.2 * c.width) { c.cx = d.cx; fixed++; }
            if (std::fabs(c.cy - d.cy) > 0.2 * c.height) { c.cy = d.cy; fixed++; }
            if (fixed && opt_.verbose)
                slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::map_runaway_params,
                         {(long long)kv.first, (long long)fixed});
        }
    }

    // A seeded frame the prior source still ties to a registered neighbour: its
    // pose stands on that tie, so it need not see a point to stay.
    bool heldByPriors(const std::vector<uint32_t>& frame) const {
        if (!priors_ || held_.empty()) return false;
        for (uint32_t img : frame) {
            if (!held_[img] || !priors_->holds(img)) continue;
            for (uint32_t n : priors_->neighbours(img)) {
                auto it = rec_.images.find(n);
                if (it != rec_.images.end() && it->second.registered &&
                    std::find(frame.begin(), frame.end(), n) == frame.end())
                    return true;
            }
        }
        return false;
    }

    // COLMAP's FilterImages, minus the bogus-camera criterion (cameras are
    // sanitized in place instead): de-register images whose observations
    // collapsed under filtering.
    int filterImages() {
        if (rec_.numRegistered() <= 2) return 0;
        // A rig frame is judged, and dropped, as one thing.
        std::vector<uint32_t> drop;
        std::set<uint32_t> seen;
        for (auto& kv : rec_.images) {
            if (!kv.second.registered || seen.count(kv.first)) continue;
            const std::vector<uint32_t> frame = frameMates(kv.first);
            size_t points = 0;
            for (uint32_t j : frame) {
                seen.insert(j);
                points += rec_.images.at(j).numPoint3D();
            }
            if ((int)points < opt_.min_image_points && !heldByPriors(frame))
                drop.insert(drop.end(), frame.begin(), frame.end());
        }
        for (uint32_t id : drop) deregisterImage(id);
        if (!drop.empty()) resetOrphanCameras();
        return (int)drop.size();
    }

    // Give every registered image its own camera, copied from the group it was
    // in. Returns how many were made; 0 when the images already have one each.
    size_t splitCamerasPerImage(PerImageLensPrior& lens_prior) {
        std::set<uint32_t> used;
        size_t registered = 0;
        uint32_t next = 0;
        for (const auto& kv : rec_.cameras) next = std::max(next, kv.first);
        for (const auto& kv : rec_.images)
            if (kv.second.registered) {
                used.insert(kv.second.camera_id);
                registered++;
            }
        if (used.size() >= registered) return 0;
        size_t made = 0;
        for (auto& kv : rec_.images) {
            if (!kv.second.registered) continue;
            Camera c = rec_.cameras.at(kv.second.camera_id);
            c.id = ++next;
            rec_.cameras[c.id] = c;
            default_cams_[c.id] = c;
            lens_prior.record(kv.second.camera_id, c);
            kv.second.camera_id = c.id;
            made++;
        }
        return made;
    }

    // adopt() puts a model on this run's camera groups, merging per-image cameras.
    // Restore them. False, changing nothing, unless every image had its own camera,
    // the groups shared some, and no group already uses one of the model's ids.
    bool keepPerImageCameras(const Reconstruction& m) {
        std::set<uint32_t> own, groups;
        size_t registered = 0;
        for (const auto& kv : m.images) {
            if (!kv.second.registered || !rec_.images.count(kv.first)) continue;
            const uint32_t cid = kv.second.camera_id;
            if (!m.cameras.count(cid) || rec_.cameras.count(cid)) return false;
            own.insert(cid);
            groups.insert(rec_.images.at(kv.first).camera_id);
            registered++;
        }
        if (own.size() < registered || groups.size() >= registered) return false;
        for (const auto& kv : m.images) {
            if (!kv.second.registered || !rec_.images.count(kv.first)) continue;
            Image& im = rec_.images.at(kv.first);
            const Camera& group = rec_.cameras.at(im.camera_id);
            Camera c = m.cameras.at(kv.second.camera_id);
            c.id = kv.second.camera_id;
            c.width = group.width;
            c.height = group.height;
            c.pixel_scale = group.pixel_scale;
            rec_.cameras[c.id] = c;
            im.camera_id = c.id;
        }
        return true;
    }

    // A camera whose registered images all went away starts over from the
    // pristine default: its focal search / BA state was fit to registrations
    // that have been rejected, and a retry must not inherit that.
    void resetOrphanCameras() {
        std::set<uint32_t> used;
        for (const auto& kv : rec_.images)
            if (kv.second.registered) used.insert(kv.second.camera_id);
        for (auto& kv : rec_.cameras)
            if (!used.count(kv.first) && focal_known_.count(kv.first)) {
                kv.second = default_cams_.at(kv.first);
                // A prior is a measurement of the lens, not of the
                // registrations that were just rejected: it stays known, and
                // default_cams_ already holds it.
                if (!opt_.known_focal_cameras.count(kv.first)) focal_known_.erase(kv.first);
            }
    }

    const MatchesDatabase& db_;
    const std::vector<FeatureSet>& feats_;
    MapperOptions opt_;
    std::vector<uint32_t> cam_ids_;   // per image, 1-based camera id
    std::set<uint32_t> focal_known_;  // cameras whose focal is no longer a guess
    // What a finishing pass frees beyond the mapping-time settings, and what it
    // skips. Set for the duration of one call; empty everywhere else.
    struct FinalRelease {
        bool pp = false;           // the principal point (D51)
        bool extra = false;        // the distortion coefficients (D72)
        bool no_sanitize = false;  // per-image intrinsics: no group to clamp to (D73)
        bool no_rig = false;       // every image on its own pose (releaseRigs)
        const PerImageLensPrior* lens_prior = nullptr;
        std::set<uint32_t> held;   // cameras BA keeps fixed; empty = opt_.held_cameras
        // weldSeams: min_rounds keeps globalRefine's own cap from exiting before round 2 has
        // run (a fuse-only round rarely converges by itself, leaving a large kink half-pulled).
        // no_retri keeps that round from reintroducing the retriangulation the weld dropped.
        int min_rounds = 0;
        bool no_retri = false;
    };
    FinalRelease final_;
    bool lens_prior_cpu_reported_ = false;
    std::map<uint32_t, Camera> default_cams_;  // pristine per-group defaults
    std::vector<double> img_reach_;            // per image, see imageReach
    // Best intrinsics any admitted model has produced for each camera group,
    // with the number of images that constrained them (D45; recordCameras).
    std::map<uint32_t, std::pair<Camera, double>> cam_consensus_;
    bool setup_done_ = false;
    // SS_SFM_AUDIT_DUMP=1 prints the support ratio of every audited image,
    // which is how the threshold above was chosen against a rig capture.
    const bool audit_dump_ = spirula::env("SFM_AUDIT_DUMP") != nullptr;
    // SS_SFM_RIG_DUMP=1 prints every rig placement's verdict and by how much
    // the refinement moved it, which is how the tolerance above was set.
    const bool rig_dump_ = spirula::env("SFM_RIG_DUMP") != nullptr;
    const bool seq_dump_ = spirula::env("SFM_SEQ_DUMP") != nullptr;  // seqDump()
    mutable double scale_cache_ = 0;  // modelScale(), reset by resetModel()
    int init_relax_ = 0;              // reached seed-threshold relaxation level
    InitTally init_tally_;            // why the last initialize() found nothing
    const TwoViewMatches* seed_pair_ = nullptr;  // pair the last seed was built on
    double seed_forward_ = 0;         // its |baseline . viewing dir|
    std::set<std::pair<uint32_t, uint32_t>> used_seeds_;  // seeds already grown
    std::map<std::pair<uint32_t, uint32_t>, SeedGeometry> seed_geom_;
    Reconstruction rec_;
    CorrespondenceGraph graph_;
    std::vector<std::vector<uint16_t>> support_;  // per (image, feature), see rebuildScores
    std::vector<int> score_cache_;                // == score(i) for every image
    std::vector<std::vector<uint16_t>> pyramid_;  // per image, kPyrCells occupancy counts
    std::vector<uint32_t> pyramid_score_;         // per image, see pyramidSet
    std::vector<int> reg_trials_;
    // Per image, how many *kept* models registered it (D41). Empty until the
    // first model is kept, which is what makes the whole multi-model path inert
    // while the primary model is being built.
    // Why registerImage() turned an attempt down, summed over the run.
    // Does this consensus clear the ratio gate, or stand on its own without it?
    // See strong_pnp_inliers. Used for the *second* look, after the pose has
    // been refined: the ambiguity test below has already run on the same image.
    bool ratioOk(int inliers, size_t pool) const {
        if ((double)inliers >= opt_.min_pnp_inlier_ratio * (double)pool) return true;
        return opt_.strong_pnp_inliers > 0 && inliers >= opt_.strong_pnp_inliers;
    }

    // How many of the offered correspondences this pose could explain at all:
    // the point in front of the camera and projecting inside the frame. See
    // pnp_ratio_visible_only -- this is the ratio's denominator.
    size_t visibleMask(uint32_t img, const std::vector<Vec3>& X, const std::vector<Vec3>& br,
                       const Pose& pose, std::vector<char>& vis) const {
        vis.assign(X.size(), 1);
        if (!opt_.pnp_ratio_visible_only) return X.size();
        const Camera& cam = camOf(img);
        const double w = cam.width > 0 ? (double)cam.width : 1e9;
        const double h = cam.height > 0 ? (double)cam.height : 1e9;
        const double mx = 0.05 * w, my = 0.05 * h;
        size_t n = 0;
        for (size_t k = 0; k < X.size(); k++) {
            vis[k] = 0;
            const Vec3 pc = mul(pose.R, X[k]) + pose.t;
            if (cam.wideFov()) {
                if (k < br.size() && pc.dot(br[k]) <= 0) continue;
            } else if (pc.z < 1e-8) {
                continue;
            }
            const Vec2 px = cam.project(pc);
            if (!std::isfinite(px.x) || !std::isfinite(px.y)) continue;
            if (px.x < -mx || px.y < -my || px.x > w + mx || px.y > h + my) continue;
            vis[k] = 1;
            n++;
        }
        return n;
    }

    size_t visiblePool(uint32_t img, const std::vector<Vec3>& X,
                       const std::vector<Vec3>& br, const Pose& pose) const {
        if (!opt_.pnp_ratio_visible_only) return X.size();
        const Camera& cam = camOf(img);
        const double w = cam.width > 0 ? (double)cam.width : 1e9;
        const double h = cam.height > 0 ? (double)cam.height : 1e9;
        // A margin, because a point just outside the frame would have been seen
        // by a pose a pixel away and the gate must not turn on that.
        const double mx = 0.05 * w, my = 0.05 * h;
        size_t n = 0;
        for (size_t k = 0; k < X.size(); k++) {
            const Vec3 pc = mul(pose.R, X[k]) + pose.t;
            // Cheirality as the rest of the mapper does it (D33): a pinhole
            // tests z, a camera that sees past 90 deg tests the sign along the
            // ray the keypoint was measured on.
            if (cam.wideFov()) {
                if (k < br.size() && pc.dot(br[k]) <= 0) continue;
            } else if (pc.z < 1e-8) {
                continue;
            }
            const Vec2 px = cam.project(pc);
            if (!std::isfinite(px.x) || !std::isfinite(px.y)) continue;
            if (px.x < -mx || px.y < -my || px.x > w + mx || px.y > h + my) continue;
            n++;
        }
        return n;
    }

    // Is a consensus that failed the ratio gate both large enough to stand
    // without it and the only one on offer? See strong_pnp_max_rival: the rival
    // is searched for among the correspondences this pose rejected, which is
    // where the other place's would be.
    bool strongUnambiguous(uint32_t img, const std::vector<Vec3>& X,
                           const std::vector<Vec3>& br, const PnPResult& r) {
        if (opt_.strong_pnp_inliers <= 0 || r.num_inliers < opt_.strong_pnp_inliers) return false;
        if (opt_.strong_pnp_max_rival <= 0) return true;
        std::vector<Vec3> X2, b2;
        X2.reserve(X.size());
        b2.reserve(X.size());
        for (size_t k = 0; k < X.size(); k++)
            if (!r.inlier_mask[k]) { X2.push_back(X[k]); b2.push_back(br[k]); }
        const int need = (int)std::ceil(opt_.strong_pnp_max_rival * (double)r.num_inliers);
        if ((int)X2.size() < need) return true;  // not enough left to host a rival
        PnPResult alt = ransacPnP(X2, b2, camOf(img).focal(), errPx(img), 0,
                                  opt_.audit_ransac_trials);
        if (!alt.success || alt.num_inliers < need) return true;
        // A rival that is the *same* pose is the inlier threshold speaking, not
        // a second place. Scale-free: the centres are compared against how far
        // the winning pose stands from what it sees.
        Mat3 D = mul(alt.pose.R, transpose(r.pose.R));
        const double tr = std::max(-1.0, std::min(1.0, (D[0] + D[4] + D[8] - 1) * 0.5));
        if (std::acos(tr) * 180.0 / M_PI > opt_.audit_min_rotation_deg) {
            reg_fail_.ambiguous++;
            return false;
        }
        const Vec3 c = cameraCenter(r.pose);
        double depth = 0;
        size_t nd = 0;
        for (size_t k = 0; k < X.size(); k++)
            if (r.inlier_mask[k]) { depth += (X[k] - c).norm(); nd++; }
        if (nd && (cameraCenter(alt.pose) - c).norm() > 0.1 * depth / (double)nd) {
            reg_fail_.ambiguous++;
            return false;
        }
        return true;
    }

    struct RegFail {
        uint32_t few_corr = 0, few_inliers = 0, low_ratio = 0, refined_out = 0;
        uint32_t strong = 0;     // admitted on absolute support with the ratio failed (D69)
        uint32_t ambiguous = 0;  // ... refused instead because a rival pose fit the leftovers
        uint32_t occluded = 0;   // correspondences the accepted pose could not see at all
        uint32_t gps_far = 0;    // refused as four GPS radii off (gpsCheck)
    } reg_fail_;
    const RigTable* rigs_ = nullptr;  // null = no rigs, or --no-use-rigs
    const SequenceTable* seq_ = nullptr;  // null = no sequences
    PriorSource* priors_ = nullptr;   // null = no sensor priors, or --no-sensor-map
    PriorStats prior_stats_;
    // A registration four fit radii off the GPS with its predecessor inside
    // one is refused; a drifting run is never refused, or its chain stalls.
    static constexpr double kGpsRefuseGates = 4.0;
    // Healthy: 9 of 2909 drone images, 0 of 755 checks on four outdoor videos. An
    // Avata clip levelled about an up 90 deg off: ~100 of 142 refused, all for good.
    static constexpr double kGpsLatchFrac = 0.2;
    static constexpr size_t kGpsLatchMinImages = 10;
    bool gps_latched_ = false;          // this model holds no GPS frame or centre factor
    bool gps_latch_rerank_ = false;     // ... newly, so a ranking that failed is retried
    std::unordered_set<uint32_t> gps_checked_imgs_;
    std::unordered_map<uint32_t, int> gps_refused_imgs_;   // standing refusals, by count
    std::unordered_set<uint32_t> gps_deferred_imgs_;       // ever refused on this model
    // openSeams' rule, set on 27 models (canopy, power-corridor, a no-GPS Osmo 360 clip, an Avata 360
    // flight): a seam link shares 0-1 covisible images (any other candidate 27+), its offset is 0.12-0.26 of depth
    // (loop pairs <= 0.033) and its kink ratio 31-138 (other pairs 3 apart or fewer <= 8.3).
    static constexpr int kSeamMaxCommon = 1;
    static constexpr double kSeamMinOffset = 0.10;
    // Seam links read 0.12-0.26 of depth; past 0.5 the duplicates are other structure (four
    // identical gates read 1-9, a phone burst around one misplaced frame 0.5-1.3).
    static constexpr double kSeamMaxOffset = 0.5;
    // weldFailure's bars.
    static constexpr double kSeamMinHeld = 0.5;
    static constexpr double kSeamMaxReprojGrowth = 1.1;
    static constexpr int kSeamMaxGap = 3;
    static constexpr double kSeamMinKink = 10.0;
    static constexpr int64_t kSeamKinkWindow = 10;
    GpsFrame gps_frame_;               // the last global solve's, on this model
    LevelFrame level_frame_;           // ... and its level images' up
    // Level captures refused 1-3 of ~1800 images; an honest tail refuses 0.2%.
    static constexpr double kLevelLatchFrac = 0.05;
    static constexpr size_t kLevelLatchMinImages = 20;
    bool level_latched_ = false;       // the level prior is off for the run
    std::unordered_set<uint32_t> level_checked_imgs_, level_refused_imgs_;
    uint32_t gps_out_run_ = 0;         // consecutive registrations beyond its radius
    bool gps_last_in_ = true;          // the last check was inside it: a far one now is refused
    bool gps_in_since_ba_ = true;      // a check came inside since the last BA gpsCheck asked for
    uint32_t gps_ba_backoff_ = 1;      // gpsBaDue's multiplier
    uint32_t gps_regs_since_ba_ = 0;   // registrations since a BA gpsCheck asked for
    static constexpr uint32_t kBssUnseen = UINT32_MAX;
    std::vector<uint32_t> bss_stamp_;  // per image, the check that first saw it registered
    uint32_t bss_checks_ = 0, bss_last_ba_ = 0;  // checks this growth; ... at the last BA
    double bss_all_ = -1;              // the whole model's chord ratio, per BA; <= 0 = stale
    std::vector<BssStored> bss_stored_;  // the last kEndChecks readings
    std::vector<double> bss_hist_[bss::kLengths];  // every reading since growth began (noiseOf)
    long bss_pending_ = -1;            // the scale request whose BA has not run yet
    std::map<std::pair<int64_t, int64_t>, Vec3> bss_fix_;  // the fix at each capture position
    const bool scale_dump_ = spirula::env("SFM_SCALE_DUMP") != nullptr;
    bool ba_requested_ = false;
    std::unordered_set<uint64_t> welded_;  // fused by fuseSeams; the next globalRefine spares them
    int refine_rounds_ = 0;                // BA rounds the last globalRefine ran
    // mergeTracks scratch, kept across passes: proposals per 256-point block, each
    // point's [first, last) in its block, and the points fused so far this pass.
    std::vector<std::vector<FusionCandidate>> fusion_blocks_;
    std::vector<std::pair<size_t, size_t>> fusion_span_;
    KeySet fusion_dirty_, fusion_tried_;
    bool fusion_replay_ = true;  // false once a fusion took an ownerless feature: walk live
    // Counted from const passes that fan out over threads (the audit, the
    // seed prefetch).
    mutable std::atomic<uint32_t> prior_vouched_{0}, prior_seeds_{0};
    // SS_SFM_PRIOR_DUMP=1 prints every registration the gyro overruled.
    const bool prior_dump_ = spirula::env("SFM_PRIOR_DUMP") != nullptr;
    std::vector<std::vector<uint16_t>> near_support_;  // support_ over sequence neighbours only
    std::vector<int> near_score_;                      // per image, features with near support
    uint32_t reg_vouched_ = 0;   // registrations the neighbours carried past the pool's ratio
    uint32_t reg_near_won_ = 0;  // ... where the neighbours' pose beat the whole pool's
    int seed_phase_ = 0;         // 0: seed among neighbour pairs, 1: among every pair
    uint32_t reg_by_rig_ = 0;         // registrations the rig placed, summed over the run
    uint32_t reg_rig_word_ = 0;       // ... of them with no inlier of their own
    uint32_t frame_regs_ = 0;         // rig-mates placed beside the candidate
    uint32_t rig_refined_at_ = 0;     // model size at the last extrinsic refinement
    bool seeding_ = false;            // inside seedFromPoses()
    SeedLoops seed_loops_;
    std::function<void(double)> seed_progress_;
    void seedStep(double done) const {
        if (seed_progress_) seed_progress_(done);
    }

    // A refined member costs every one of its observations six more columns,
    // so growth refines hold the extrinsics and let them move only each time
    // the model has doubled; a tight pass refines them in its first round.
    bool rigRefineDue(bool tight) {
        const uint32_t n = rec_.numRegistered();
        if (!tight && n < 2 * rig_refined_at_) return false;
        rig_refined_at_ = n;
        return true;
    }
    std::vector<uint8_t> allow_;      // restrictTo(); empty = every image
    std::vector<uint8_t> held_;       // seedFromPoses(): images placed by a supplied pose
    std::vector<std::pair<uint32_t, uint32_t>> closed_ties_;   // closeLoops(): taken so far
    static constexpr int kLoopMinInliers = 30;
    // A pass of loop closing needs this many ties, each within this many
    // sigmas of what drift could have done (SeedDrift).
    static constexpr size_t kLoopMinTies = 10;
    static constexpr double kLoopDriftSigmas = 3.0;
    size_t allow_count_ = 0;          // ... and how many are set
    std::vector<uint32_t> model_count_;
    std::vector<uint8_t> seeded_;     // blockSeeds(); images an attempt reached
    // Seed candidates for the current restriction, most inliers first; with
    // sequences, the neighbour pairs and then every other pair (D79).
    std::vector<const TwoViewMatches*> seed_cand_, seed_cand_far_;
    bool seed_cand_valid_ = false;
    // Persistent BA context (D38): device + pipelines survive across the
    // mapper's many global BAs; each solve only creates/frees its own
    // problem-sized buffers. Uninitialized until the first BA initializes it.
    // One per scalar configuration in use: a context holds the shader module it
    // was built from, and that module is compiled for one Real. So a coarse
    // solve in float and a tight one in double cannot share a context -- ba_ctx_[1]
    // exists only when the two differ, and a caller-supplied context serves
    // every solve when they do not (which is the atom workers' case).
    VkContext ba_ctx_[2];
    VkContext* ext_ba_ctx_ = nullptr;  // useBaContext(); null = ba_ctx_ above
    bool ba_over_budget_throws_ = false;  // refineIfItFits() only
    RealCfg baReal(bool coarse) const {
        return realCfgFromName(coarse ? opt_.ba_real_coarse : opt_.ba_real);
    }
    VkContext& baContext(bool coarse) {
        const bool second = coarse && baReal(true) != baReal(false);
        if (ext_ba_ctx_ && !second) return *ext_ba_ctx_;
        return ba_ctx_[second];
    }
    std::vector<uint32_t> recent_regs_;  // registered since the last refinement
};

}  // namespace sfm
