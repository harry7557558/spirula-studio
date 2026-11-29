# The SLAM pass: following the camera before reconstructing

Written 2026-11-27, revised 2026-11-28. Status: **implemented, off by default** ("Track the
camera (SLAM)" on the dataset screen, `spirula sam extract --slam`). This note
is the design, what each part measured, and what is still open.

## 1. What it is for

A capture walked through a large place -- every room of a building, a trail,
a tunnel -- is a long video whose frames mostly look like other frames taken
somewhere else. Reconstruction from extracted frames alone has two problems
with it:

- **Which frames.** A fixed rate keeps too many where the camera stood and
  too few where it rushed. "Adapt the rate to the motion" redistributes a
  budget, but the budget is still a rate somebody has to choose.
- **Which place.** Two frames of look-alike corridors match as well as two
  frames of one corridor, and an incremental mapper that believes the match
  folds the model. Order ("Sequential") helps only as far as neighbouring
  frames go.

Both are easier with the whole video than with a few hundred stills from it:
at 24-30 frames a second every frame looks like the last one, so the camera
can be *followed*. The pass does that first, and everything after it uses
the path:

```
video ──► track (every frame, small grey images, IMU)
            │  poses per frame, in chunks
            ├─► which frames to keep (one number: overlap)
            └─► tracks/<name>.track
                    │
frames ──► SIFT ──► pairs ──► verify ──► seed each chunk's model ──► assemble
                    ▲            ▲            from tracked poses,
        along the path,   drop a pair       close its loops
        and where it      matched to a
        came back         place the path
                          was not at
```

## 2. The tracker (`src/sfm/slam/`)

`Tracker.h` is a keyframe visual odometry over small grey frames (640 px a
side for a fisheye lens), host only:

- **Features** are corners followed frame to frame by pyramidal
  Lucas-Kanade with a forward-backward check (`Klt.h`). A window's mean is
  taken out before comparing, so an exposure step is not a loss.
- **Pose** per frame is PnP against a sparse map; **keyframes** are taken when
  the view has moved (median parallax, rotation taken out) or thinned, and a
  sliding-window bundle adjustment over the last keyframes keeps the map
  (`LocalBundle.h`). Bearings are unit vectors in the rig frame and the rig is
  one centre of projection: the 3 cm between a 360 camera's lenses is under a
  pixel past a couple of metres.
- **The gyro**, once calibrated, predicts where each feature goes (so a fast
  turn does not lose the track) and fixes the rotation the pose search must
  agree with: a two-point translation search instead of P3P. That is also the
  answer to textured clothing and equipment that move with the camera -- a
  point that stays put in the image while the gyro says the camera turned
  cannot be scenery, whatever share of the features it is.
- **The IMU-to-rig rotation is not assumed.** The first seconds are tracked
  on the images alone; their keyframe-to-keyframe rotations against the
  gyro's give the rotation by the same hand-eye fit the mapper uses
  (`map/ImuExtrinsic.h`), and the clock offset with it. On an Insta360 X5 it
  comes out within half a degree of an axis permutation.
- **When tracking fails** (too few points agree) the pose is carried on the
  gyro for up to 0.7 s; past that the **chunk** ends and a new one starts
  where tracking resumes, in a frame of its own. Nothing assumes the camera
  starts at rest.
- **Frame times are the file's own** where it stamps frames on the sensors'
  clock (`Telemetry::frame_times`). See "The clock" below: this was the
  difference between one chunk and a dozen.

### The clock

An Insta360 stamps its IMU samples on a clock that does not run at the frame
rate. Its exposure record carries one stamp per frame on that same clock, and
against `index / fps` they drift: -136, -64 and +80 ppm on three captures, a
quarter of a second by the end of a 30-minute clip. One offset fitted in the
first seconds is then 50 ms out after six minutes; the gyro's predicted
rotation stops agreeing with the images, known-rotation pose estimation
starts rejecting good points, and the accelerometer no longer lines up with
the path. A 30-minute walk through a building tracked as 12-14 chunks, most
of them unscaled, and the same stretch tracked alone was one clean chunk --
which is how it was found. With the stamps it is one chunk, 43140 of 43152
frames posed, scale to 0.4 %.

The reconstruction's own sensor priors timed frames the same way and now use
the same stamps (`SensorCapture::frameTime`): on a long clip its gyro
verification was comparing against rotations from the wrong moment.

### What the first version got wrong: scale

The window's two oldest keyframes were held fixed, one step apart. That pins
the gauge and nothing else: the scale of the whole window then hangs on a
baseline too short to measure, is re-estimated at every keyframe, and the map
inflated by 0.4 % a second -- 5.7x over a seven-minute walk. Holding a second
window's worth of older keyframes fixed, observing but not moving, took that
to 1.3x over 200 s. What is left is the drift every camera-only track has.

### The accelerometer (`InertialAlign.h`)

A finished chunk is put in metres with +Z up. Up is the consensus of every
frame's gravity vote. The scale is the velocity-free triple constraint of
`map/ImuScale.h`, with one difference: because the camera-only scale wanders,
the inverse scale is a piecewise-linear function of time (knots 8 s apart),
and the chunk is re-integrated step by step at the scale of its moment.

The knots are tied to each other as **shares of themselves**, and mostly by
their change of drift rather than by the drift. The camera-only unit does not
wander about a value: it grows, steadily, fiftyfold over half an hour. The
first version tied neighbours by a share of the chunk's one fitted scale and
called a solution sane within five times of it either way. On a 30-minute
clip that band was left, the solve was thrown away, and the one flat scale
was written over the whole clip as metres -- 0.13 m/s at its start and
6.6 m/s at its end, 138 m below the building by the last frame, a model that
would merge with nothing. A fit that fails now leaves the chunk unscaled
(and so advisory); `sfm_slam_test` walks a track whose unit grows twentyfold.

**Tilt** is treated the same way, slower. A camera-only track's up leans as
it goes (2.3 degrees over seven minutes here), and a lean of one degree is a
floor's height after 200 m. Around knots 20 s apart the mean specific force
is read again, less the acceleration the scaled track itself shows over that
window, and the chunk is turned to keep it on the consensus as it is
re-integrated. Height then wanders like a random walk, about 0.02 m per root
metre walked, instead of climbing.

On the seven-minute night walk (590 m, two floors, no loop used): the
camera-only scale had wandered 2.5x; after alignment the path agrees with an
independent reconstruction to 0.75 m RMS (0.13 % of the path; 0.48 m of it
vertical), local scale within 2 %, and gravity refits to 9.81 m/s². Before
the clock and the tilt were handled the same number was 1.5 m.

### GPS, where the accelerometer gives no scale

A chunk the accelerometer cannot scale -- none in the file, a fit looser than
3 % (a motorcycle's vibration, a 24 Hz sensor), or a gravity that does not
refit -- is fitted to the file's GPS instead, where it has one. The upright
chunk's level path is laid onto the fixes with its scale drifting by knots
(8 s apart, tied four times tighter than the accelerometer's, since a fix a
second says little about any eight of them) and one heading: linear in
`(s cos h, s sin h)` per knot. Altitude is not used; it is the worst of what
a GPS reports. Fixes are interpolated to the frames, each fix counted once
however many frames fall before the next, Huber past twice their own spread.

It is taken only when the fixes spread over 30 m and fifteen of their own
sigmas, the knots stay within 1.5x of each other and within 20 degrees of one
heading, and the mean scale comes out within 3 % (the solve's own spread,
doubled for what neighbouring fixes share). Then the chunk is metric like an
accelerometer-scaled one, and seeds the reconstruction if its lens came with
the file. A walk the accelerometer already scales is not touched.

| clip | GPS spread | path to fixes | scale | taken |
|---|---|---|---|---|
| Osmo 360 II on a motorcycle, 10 s (accelerometer: 41 %) | 127 m | 0.20 m | 0.5 % | yes |
| Antigravity A1 proxy, a drone over water (accelerometer: 3.5 %) | 286 m | 7.1 m | 10 % | no |
| Avata 360, a drone (no accelerometer; its declared up is off) | 246 m | 10.7 m | -- | no |

The GPS is used nowhere else in the pass: frames are not placed by it, and
chunks are not laid beside each other by it. The reconstruction reads it
again for itself (`--metric-gps`).

### What rides with the camera

A motorcycle's bars, its rider, an operator's arm: features on them do not
move in the picture while everything else does. They fit any motion that
does not turn, and in numbers they held the start test's median parallax
under its threshold for a whole clip -- 0 of 258 frames posed, the bike and
rider filling a third of one lens. The start test and its two-view solve
now leave out what has not moved by twice the inlier radius since the first
keyframe, once at least sixty features have: 211 of 258 posed. Once a map
exists, nothing changes: keyframes and poses already rest on triangulated
points only, and those never form on what rides along. Walks re-tracked with
the change come out within a few frames of before.

## 3. Which frames (`planByOverlap`)

One number, **overlap**: the share of its view each kept frame has in common
with the next. A frame is kept once the camera has moved `1 - overlap` of the
distance to what is near it from the last kept one; a lens that does not see
the whole sphere also counts the turn, as a share of its field of view.
"Near" is the lower quartile of the distances to the tracked points, not the
median: what is close moves first, and on a walk through corridors the
quartile is two thirds of the median. At 0.8 that walk keeps a frame every
0.4 m (3 a second at walking pace) and an open beach one every metre or so;
standing still keeps nothing; a stretch nothing could be tracked through
falls back to two frames a second, because that is where the reconstruction
most needs pictures. The sharpest frame of a short window is still the one
written.

## 4. What the reconstruction does with a track (`map/TrackPriors.h`)

The track is a `PriorSource` wrapping the one that was there (the video's IMU
and GPS, or EXIF GPS):

- **Pairs.** Each kept frame against the next six of its video -- across a
  break in the track too, since a video's frames are in order whether or not
  they were followed -- and against frames of other passes the track puts
  within sight of it, drift allowed for. The appearance shortlist still runs:
  it is what joins other videos and photographs.
- **Rotation.** Any two frames of a chunk have a relative rotation, so the
  gyro's fixed-rotation verification (`sensor-priors.md`) now covers every
  such pair, not only those a few seconds apart.
- **Place.** A pair whose matches put the second camera more than 25 degrees
  off the direction the track has it in -- when the track is sure of the
  direction -- is dropped: the same-looking place the camera was not at.
  "Sure" is the firm chunk's own accuracy: half a per cent of the path
  between the two frames on the level, and in height the walk gravity leaves
  it, so that a floor apart is ten sigma and not one.
- **Standing still.** The other way to be somewhere else. Two cameras the
  track has a good part of the scene's depth apart, whose matches did not
  move once the turn is taken out, are looking at the same corridor from
  the same spot on it one floor up -- or at the operator, who rides along,
  and whose shirt satisfies every epipolar geometry there is. Those matches
  are removed (parallax under 15 % of what the baseline would give at the
  scene's depth), and the pair goes when too few others are left. On a
  42-second corridor clip that is 22,045 of 150,000 verified matches.
- **Seeding.** `Mapper::seedFromPoses` places every image of a chunk at its
  tracked pose, triangulates and refines from four times the reprojection
  tolerance down, then hands the models to the ordinary assembly, which merges
  chunks and registers whatever no track covers. An image has a tracked pose
  only at a frame the track posed or between two it did: a kept frame just
  before a chunk began was once given the chunk's first pose, 37 degrees off
  while the camera was being raised, its far ties held it there, and the
  mapper then refused every earlier frame against the gyro.
- **Odometry factors.** Consecutive frames of a lens are tied by the step the
  track saw, re-expressed in the model's own rotation and scale before each
  solve, so a stretch the features cannot hold is held by the path. An image
  the path holds is not dropped for seeing too few points.
- **Staying in metres.** A seeded model starts at its track's size and
  should stay there: the vote that lays two of them side by side is in
  metres. Three things moved it, found on one clip whose model came out 13 %
  smaller than its track (and another 11 % larger):
  - *A held rig baseline is a ruler.* Rig extrinsics are refined only when a
    model has doubled, so a seeded model refined them once, in its first,
    loosely converged solve, and then held a baseline part-way from the
    stated 0 to its 30 mm. The tight solves that followed shrank the scene to
    fit it -- 13 % in one of them. Now a rig member starts where the supplied
    poses have its lens (`seedRigsFromPoses`: the file's calibration, for a
    track), and while poses are seeded it is refined in every solve -- its
    rotation in the loose ones, the baseline too in the tight ones. Each half
    was tried alone. Refined in loose solves, one clip's baseline was thrown
    35 cm the wrong way and settled at zero (0.60 to 0.62 px). Held at the
    file's 31.7 mm throughout, it was a ruler again, and a noisy one out of
    doors, where nothing is near: models came out 2 to 8 % larger than their
    tracks, each by a different amount.
  - *The sensor source's accelerometer factors* read the same accelerometer
    between kept frames, seconds apart, and fit a scale of their own: 0.3 % a
    solve, every solve. They are dropped where a firm chunk covers them.
  - *The scale the ties are stated in* was the median ratio of step lengths.
    A step 8 degrees off its tie is as long as the tie and still fits 1 %
    shorter, so each solve shrank the model a little (0.15 %) and the next
    restated the ties at the smaller size. It is now the scale at which the
    ties pull the model neither way: its displacements squared over their
    products with the ties'.

  With all three a seeded model settles within a per cent or two of its
  track and stays there.
- **Shape.** Steps alone do not hold a model's shape: at 0.4 degrees a step,
  turning one floor 30 degrees against the next over a stairwell's twenty
  frames costs bundle adjustment nothing, and it did -- each half-hour
  building clip's model came out with its floors fanned up to 30 degrees in
  heading and 15 in tilt against its own track, the two models fanned
  differently, and every image the one registered in the other disagreed
  about where the other was. So the same ties are also laid between frames
  8, 64 and 512 apart along a lens (a turn's sigma growing 0.004 degrees per
  second apart, a displacement's 0.4 % of the path between -- and in height,
  where gravity leaves it a walk of its own, 0.02 m per root metre plus 2 %
  of the height climbed), and each
  frame's up is held within a degree of the up the model's frames agree on:
  gravity set it, and nothing in the images outranks gravity. A frame
  registered more than five degrees off its own up is refused outright:
  every one of the 366 images the two building models had registered from
  each other sat 9 to 24 degrees off level, on structure that only looked
  like where it had been.
- **The finished model's metres.** The finishing gauge fits one accelerometer
  scale to the kept frames, seconds apart; the track scaled every frame of
  the video at its own moment. Where firm chunks cover a model its scale is
  theirs (`PriorSource::measuredFrame`: each chunk fitted onto the model's
  cameras, the chunks weighed by their frames), and only a GPS scale
  outranks it. The two agree to 0.6 % on the six-clip capture and to 2 % on
  short clips; on the first half-hour building clip the gauge read 1.7x,
  with 0.4 % claimed, a model in which the two lenses come out 30 mm apart
  -- which is what they are.

### Closing loops (`map/PoseChain.h`)

A tracked path drifts, so where it returns to a place the seeded model holds
that place twice. An image whose unexplained matches reach structure another
stretch built gets the pose that structure gives it (PnP), as a **tie** to
the image it was seen through. The path is then relaxed onto the ties: two
linear least-squares problems over the chain -- world-frame rotation
corrections, then centres -- solved by conjugate gradients preconditioned
with the chain's own tridiagonal system. Bundle adjustment alone moved a
2.4 m gap by 0.6 m in four passes; the chain closes it to 2 cm in one.

The tracker itself closes nothing and keeps no vocabulary of places. A
revisit is found afterwards, among the pairs the track's positions propose
(drift allowed for) and those the appearance shortlist proposes, by the
matcher and verifier the reconstruction runs anyway; the tracking pass stays
at a few times the cost of decoding. What an in-tracker loop closure would
add is a path already closed before frames are chosen.

**Which ties to believe** is the whole difficulty, because a look-alike
corridor one floor up produces ties as coherent as a real revisit. Three
guards:

0. A tie may not turn an image more than five degrees: the track's headings
   are a gyro's. A round room is the same place at every heading, and a third
   of one clip's ties (494 of 1,360) asked for such a turn. For the same
   reason the relaxation turns a step by 0.03 degrees at one sigma where the
   gyro held it, not the 0.23 that suits poses nothing held.
1. A tie may ask only for what drift between its two places could have done:
   a random walk over the steps between them (half a per cent of a step) plus
   a systematic share of the path (0.05 % for an accelerometer-scaled track),
   measured by the cheapest way through the chain *and through loops already
   closed*. A floor's height after a short walk is far outside it. The share
   was 0.4 % at first, and 3 % a step: after 2.4 km that lets a tie ask for
   10 m, look-alikes among them, and closing those moved one half-hour clip's
   two upper floors onto each other (3.9 m apart in the track, 1 m in the
   model). The real loops of those clips close 0.6-0.9 m off.
   Height is judged on its own where the track is gravity-aligned: it wanders
   0.02 m per root metre, plus 2 % of the height climbed between the two
   places for scale, so after 600 m a tie may ask for 1.5 m of it where the
   plan may ask for 7 -- and a floor is 4.
2. Ties are reweighted between solves, so a minority the others contradict
   loses its pull, and a pass is taken only if most of its ties hold.
3. A pass must leave fewer ties open than it found. One that does not is
   undone.

On the night walk: the first pass takes 753 ties (37 refused), 2.43 m to
2 cm; a second finds 11 that pass the first guard, relaxes, and is undone by
the third (612 ties open afterwards).

### Several walks of one place

Each firm chunk seeds a model of its own, in its own metres with +Z up. Two
of them from the same building cannot be merged the ordinary way -- by a
similarity that makes the images they share agree to a pixel -- because
neither is rigid to a pixel over a building: each sits two or three metres
from its own track once its loops are closed, in different places, and a walk
that covers the same floors as another shares images with it everywhere at
once. Every one of nine rounds refused the two half-hour clips.

So they are **joined** before the ordinary assembly (`map/LevelVote.h` over
the points `Mapper::alignLevel` collects, `joinTrackedModels` in
`Pipeline.cpp`):

1. Between two metric, upright models the only freedom is a heading and a
   shift. Points both triangulated (through a verified pair across the two)
   vote on it in metres: two correspondences make a guess, and a guess is
   scored by how many agree to 2 m.
2. The count that matters is the best **rival**'s -- and a rival is another
   place: a floor away (3 m or more up or down), a corridor over (10 m), or
   turned round. A guess a few metres or degrees off the best is the same
   placement seen through two models that each drifted that much. Counted as
   rivals, those made the vote look close (3252 against 2139); set aside, the
   two clips agree on one placement with 5039 points against 877 for the best
   other -- the same plan one floor up. And a rival is credited only with points
   the placement does not hold itself: the points of one room agree with a
   placement and with its turn by 21 degrees alike (17,310 of 20,000 "against"
   9,276 on two clips of one hall). Twice the rival joins, on 300 points, or
   on sixty that are two in five of all the two models share
   (`map/LevelVote.h`).
3. The joined poses are seeded again as **one** path with a free joint where
   one walk ends and the next begins (`SeedDrift::joins`): the loops then
   close across the walks exactly as they do within one, behind the same
   drift, height and turn gates.

The three building clips: 13,076 of 13,114 images in one model (two
fragments of 22 and 16 images beside it), 0.71 px. Its cameras stand on nine
levels 4 m apart, each clip's heights within half a metre of its own track's,
both long walks on the same corridors in the plan; mapping takes 12 minutes.
Without tracks the same frames and pairs give 14 models, the largest with
81 % of the images and its floors folded into half the height, after an hour
and fifty minutes.

## 5. Lens calibration from the file

The tracker needs intrinsics before it has a model. `video_lenses()` now
reads an Insta360 trailer's `offset_v6`/`offset_v3` string (layout after
telemetry-parser's `insta360/rig.rs`): a unified-sphere (Mei) model per lens,
its place on the body, and which track it was recorded to (reversed on an
X5). Two things the string does not say directly:

- the frame is cropped before it is scaled to a track (an X5 keeps 5312 of
  5376 px), which is 1.2 % of focal;
- the baseline is stated in the frame a nominal lens looks along, not in
  lens 0's;
- a lens's calibration frame need not be square (an X4 states 8000 x 6000
  per lens and crops a 5632 px square from its middle), so the vertical
  margin is the frame's height less the window, not the horizontal one.
  Taken as square, an X4's centres land 680 px high on a 3840 px lens; the
  tracker then took the gravity it was told from the accelerometer to be
  17 deg off what the images showed and drifted in scale until it fell apart.

With both, the focal agrees with a refined reconstruction of the same camera
to 0.2-0.3 %, the lens-to-lens rotation to the principal-point offset that
reconstruction had absorbed, and the baseline is 31.7 mm along the axis. The
same calibration reaches SfM as the starting intrinsics of an `.insv`'s lens
folders, as a DJI file's already did.

### A video that says nothing about its lens (`LensSearch.h`)

A phone clip or an action camera's de-warped MP4 carries no intrinsics, and a
tracker started on a guessed pinhole either never initialises or refines its
focal to nonsense (x3 and x12 on the two clips first tried). So before
anything is tracked the lens is **searched**: candidates of the family
`r = f tan(a theta) / a` -- rectilinear, the stereographic-like middle, and
equidistant -- over fields of view from 50 to 170 degrees, each scored on the
same eight frames of feature tracks, spread until the view has moved 3 % of
its width between them.

Two-view inlier counts cannot tell the candidates apart (every one of them
explains two views to 98 %), so the score is multi-view:

- if the frames only **turned**, a rotation per frame is fitted and the error
  is how far the tracks fall from one sphere of directions -- which a wrong
  focal bends;
- otherwise the frames are **reconstructed** with the candidate, its focal
  refined by bundle adjustment from that start, and the error is the
  reprojection in pixels at the refined focal.

The candidate with the least error among those explaining nearly all tracks
is taken, at its refined focal, and the tracker starts under it. On a phone's
ultra-wide it settles on a rectilinear lens of 773 px (of 1920) from frames
that only turned, where the reconstruction's own bundle adjustment later
agrees on 767; synthetic lenses of each family come back within 1 % of their
field of view (`sfm_slam_test`).

The tracker does not refine the focal further. It did at first, within a
fifth of the searched value over its first 200 keyframes, and on that clip
the window bundle walked the focal 16 % the wrong way: 36 chunks where
leaving it alone gives 19.

The lens found is written into the track and starts that folder's camera in
the reconstruction where no setting covers it.

### Which tracks are built on

Only a **firm** chunk seeds a model, ties steps and holds images: one
followed through the file's own lens calibration *and* put in metres by its
accelerometer, or failing that its GPS (a scale fit within 3 %). Everything else is **advisory**: it
proposes pairs (along the video, and where its drifting path says it came
back), a searched lens starts the camera, and nothing more -- no rotation or
place is verified against it. What decided it:

- A phone clip (searched lens, no IMU, a hand that pans) tracks in short
  chunks. Seeded, they became models that would not merge: a mixed capture
  (360 video, phone video, photographs) came out as 18 models with 57 % of
  the images in the largest, where the mapper alone registers 99 % in one.
- A camera-only path's unit wanders two- or threefold within minutes. The
  accelerometer takes that out where it is sampled fast enough; a DJI Osmo
  360's one reading a frame fits a scale to 5-7 % that moved by a fifth
  with the lens model, and its tracks came out 15-25 % of their span away
  from either reconstruction of the same frames.

- Vetoing alone, at three to four times the tolerance, still cost: the same
  phone clip lost 36 of its 1184 frames, the opening pan among them, that
  the mapper registers when left alone.

What the seeded models do not cover is grown into from them before anything
else is seeded, as the mapper grows any model. On that mixed capture the 360
walk's model grows from 792 to 2112 images in one piece, where seeding the
rest first took thirteen models and nine rounds of assembly to the same end.

## 6. Cost

Night walk, 434 s of dual 1920² video (10409 frames), RTX 5070 and 8 cores:

| | seconds |
|---|---|
| decode both lenses to grey, no tracking | ~12 |
| the existing motion pass (one lens, every other frame) | 20 |
| **tracking pass** | 81 |
| SIFT + matching + verification, 1774 kept images | 227 |
| seeded mapping, loops closed | 75 |
| ... the same capture mapped incrementally, 1734 images at a fixed rate | 170 |

(The frame plan has since moved to the nearer depth and keeps 2,654 images of
this walk; their seeded mapping takes 107 s.)

The sliding-window bundle is 70 % of the tracker's own time.

The building, three clips, 60 minutes of the same video in all (86,400
frames), 13,114 kept images:

| | minutes |
|---|---|
| tracking, the two 30-minute clips | 6 and 7 |
| SIFT | 4 |
| matching + verification, 631,000 pairs | 49 |
| seeding the three chunks, loops closed | 6 |
| joining them and closing loops across | 5 |
| the rest of mapping | 1.5 |
| ... the same frames and pairs without tracks | 112, for 14 models |

Verification is where a track pays for itself in a building: of 180,060
pairs it could place, 104,151 were matches to somewhere else.

## 6a. What each capture showed

No ground truth was trusted; each result was checked against its own tracks
(a windowed fit: scale, heading, tilt), against the spacing of the two lenses
in the written model (30-32 mm for this camera when the model is in metres),
across chunk breaks (consecutive video frames must sit a step apart), and by
training splats on it and rendering level views along the path.

| capture | with tracks | without |
|---|---|---|
| night walk, 7 min, two floors | all 2,654 images, one model, 0.53 px, the loop closed | 97 %, two models |
| six clips of one site, in and out of a round hall | all 5,216 in one model, 0.67 px; the hall 40 m across, as the accelerometer has it | an earlier model had the hall at an eighth of its size |
| four clips of a gallery, dozens of rooms | all 8,778 images in one model, 0.60 px, continuous across every chunk break | an earlier model: a third of the images, folded |
| three clips of an eight-storey building | 13,076 of 13,114 in one model, 0.71 px, nine levels 4 m apart | 14 models, floors folded |
| 360 walk + phone clip + photographs | 2,148 of 2,164 | 2,148 |
| 360 clips with a 24 Hz accelerometer + two plain videos + photographs | 1,128 of 1,140 | 1,130 |

The last two are the advisory cases: the tracks there only propose pairs, and
the result is the mapper's own (two images either way between runs).

Before the gauge sets a model's metres from its tracks, the model is already
within 0.2-1.1 % of them on these captures, and the sensor gauge's own scale
(the accelerometer between kept frames) within 0.3-3 % of the track's.

## 6b. Which cameras

The pass reads the lens pictures a file gives it in one of three ways
(`TrackShape`): each video track a lens; one track holding several lenses
side by side or stacked, cut apart (an `.lrv`, a `.prx`, an unstitched QooCam
`.mp4`; `--lenses 2` on the command line, the GUI's own lens count); or a 360
packing resampled into two 190-degree fisheyes back to back (a GoPro `.360`),
which is exact, since the packing is a projection the camera computed. The
dataset's views of a `.360` are then lenses of the track, at their own turns.

| file | lens | IMU | GPS | tracked | in metres |
|---|---|---|---|---|---|
| Insta360 `.insv` | the trailer's | gyro + accelerometer, 1 kHz | phone's, when paired | yes | accelerometer |
| Insta360 `.lrv`, `.prx` | the trailer's, for the packed track | the original's | the original's | yes | accelerometer, else GPS |
| GoPro MAX `.360` (cube map) | exact | gyro 800 Hz, accelerometer 200 Hz | yes | 2322 of 2330 frames | accelerometer (0.8 %) |
| GoPro MAX 2 `.360` (panoramas) | exact | gyro does not calibrate to it | yes | 2166 of 2270 | no |
| DJI Osmo 360 `.OSV` | not in the file | attitude, accelerometer 24 Hz | no | yes | no (5-7 %) |
| DJI Osmo 360 II, Avata 360 `.OSV` | the file's | Osmo II: raw 1 kHz; Avata: attitude only | yes | yes | Osmo II: GPS |
| Kandao QooCam `.mp4` | not read | gyro with a large bias | firmware 1.0.1 on | 13315 of 13369 | no (13 %) |
| phone video | searched for | none | none | in chunks | no |

A GoPro MAX 2 tracks but its gyro never calibrates to the track: its panoramas
may be levelled by the camera, which nothing here undoes. A track that is
not in metres only proposes pairs (section 5, "Which tracks are built on").

The pass picks no frame by sharpness itself. Frames are kept, as with the
motion pass, as the sharpest of a short window ending at each planned instant
(the dataset screen's sharpness window, three frames); "Skip blurry frames"
then leaves out a pick still blurred past its limit -- never two in a row --
which leaves that gap wider than the overlap asked for.

## 7. Looking at a track

- The dataset screen draws each video's pass as it runs ("Camera track"):
  the path a colour a chunk, the map it has fixed in the colours the frames
  saw, the points the current frame follows in a colour of their own, the
  frames the plan will keep (a provisional plan every 2 s, then the real
  one), and the camera, refitted to the accelerometer off the tracking
  thread every few seconds so it is drawn in metres and upright
  (`app/TrackLive.h`, `app/gui/TrackView.cpp`). A small picture of the video
  (JPEG, about five a second, from the same decode) sits in a corner, and a
  slider walks picture and path together, during the pass and after it. The
  view follows the video being tracked unless one is picked; two videos read
  side by side go in the order they are listed.
- The frames bar follows the pass, then the writing. A plan bunches its
  frames where the camera moved, so the writing bar goes by time, not by
  frames written: reads plus writes, at a cost ratio fitted as it runs
  (`WritePace` in `app/gui/DatasetPrep.cpp`). Once reconstruction starts, a
  seeded model is shown as soon as its cameras are placed, and the mapping
  bar moves with its solves.
- With the pass on, each video's rate reads "N/A fps": no rate is read, and
  the one typed comes back when it is off. The source preview's Details say
  whether the file calibrates its lens and what its track will be used for.

- `SS_SLAM_SCAN=DIR spirula sam extract VIDEO -o X` follows the camera,
  writes `DIR/track.ply` (centres and map points, chunks side by side),
  `DIR/track.txt` (one line a frame) and `DIR/scan.track`, prints a line per
  chunk, and stops before extracting anything.
- `SS_SLAM_TRACE=1` prints each lost frame, the lens search's verdict and the
  accelerometer fit per chunk; `=2` adds a line per keyframe (what was
  triangulated, and why not) and the scale along the chunk.
- `SS_SLAM_WINDOW`, `SS_SLAM_KF_DEG`, `SS_SLAM_TRI_DEG` override the bundle
  window, the keyframe parallax and the triangulation angle. The window is
  the one that moves the scale's inflation (1.64x, 1.45x and 1.35x over
  200 s at 5, 10 and 20 keyframes); the triangulation angle does not.

## 8. Open

- **A camera turned on the spot** cannot be followed by one lens with no
  gyro: nothing triangulates, the points in view run out and the chunk ends.
  A hand-held phone clip that pans between walks tracked 66 % of its frames
  in 19 chunks; the rest fall back to two frames a second. A rotation-only
  mode would keep those frames spaced by how far the view turned.
- **The camera-only scale drifts** (see "Which tracks are built on"), and it
  is a bias, not a walk: the unit grows steadily, 0.2 % a second on the night
  walk. It is the window solve itself -- each one lengthens the newest step
  (0.04 % on average) and moves the newest points out -- and it shrinks with
  the span of the window (keyframes or their spacing), not with the gyro's
  weight (x0.2 to x50) or the triangulation angle (1 to 4 degrees). The
  accelerometer removes it; without one the track stays advisory. A solve
  that did not stretch would let those tracks seed too.
- **Re-localisation.** A chunk break is final; the next chunk starts a new
  frame and the reconstruction joins them. The gyro spans the break, so two
  chunks of one video differ by a translation only -- unused so far.
- **The two lenses are treated as one centre.** 3 cm apart, that is a pixel
  at 3 m once the camera has turned 30 degrees between sightings; the
  reconstruction refines with the real rig, the tracker does not.
- **Rolling shutter** is ignored (9-21 ms on these cameras).
- **A lift, on real footage.** Inside one the camera sees a room that does not
  move, and the track stays where it was while the building goes by. The
  accelerometer sees the ride, and the alignment now reads it: where the
  view stands still for three seconds or more, the vertical velocity the
  accelerometer adds up, less the track's own and less a baseline through
  the walking either side, is integrated, and 1.5 m or more of it is added
  to the path from there on. A synthetic three-floor ride comes back as
  11.38 m of 11.4; three real clips with nobody in a lift report none. The
  building walks tested here took the stairs, so no real ride has been
  through it.
- **Frames before a chunk's first pose** (the second or two before the
  tracker has a map, often while the camera is being raised) are left to the
  mapper, which registers them by growth. A backward pass from the first
  keyframes would pose them.
- **A track's metres are good to a few per cent.** On one six-clip site the
  rig's own baseline, GPS and the accelerometer between kept frames each put
  the truth 2-4 % above the tracks' metres. Each is used alone today; held
  against each other they would be a check, and a better scale.
- **The gyro's bias** (0.3 degrees a second on these cameras) was learnt
  online in the tracker and changed nothing measurable: the images hold the
  heading and the gyro only bridges a keyframe.
- **Look-alike places after a long walk.** The drift guard cannot separate a
  floor's height from honest drift once the path between two places is a few
  hundred metres and no closed loop shortens it.
