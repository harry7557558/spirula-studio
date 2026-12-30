# LiDAR SLAM: following a bag's raw scans

Written 2026-12-18, the camera and IMU placement 2026-12-20, the levelling
pass and the loops as they are now 2026-12-27. Status:
**implemented** for ROS bags (`spirula sam extract <bag>`, `spirula lidar
<dataset> --cloud <bag>`, the dataset screen). This note
is the design, what each part measured, and what is still open. Using the
scans in training beyond the depth and normal maps the alignment step already
writes is not part of it.

## 1. What it is for

A bag that holds a LiDAR's raw sweeps (`sensor_msgs/PointCloud2`, Livox
`CustomMsg`) holds no point cloud: each sweep is a few thousand to a hundred
thousand returns in the sensor's own frame, taken while it moved. Following
the sensor through them gives two things the rest of the program already
knows how to use:

- **a cloud** in metres, +Z up, which the alignment step
  ([lidar-alignment.md](lidar-alignment.md)) treats as any other laser scan:
  the reconstruction is placed in it, seeded from it, and depth and normal
  maps are rendered from it;
- **a track**, the sensor's pose at any instant, which poses the bag's own
  cameras where they rode with it.

```
bag ──► sweeps (points with their own times) ─┐
        IMU (raw gyro and accelerometer) ─────┤
                                              ▼
     the start, followed first: where the IMU sits on the LiDAR and how
     it is turned (unless the bag says), and each camera's place and lens
                                              ▼
        follow: un-skew, thin by range, fit to the map, IMU prior,
        and what the placed cameras see of the mapped surface
                                              ▼
       the cameras' places again over the whole pass; if one did not
       hold, the LiDAR is followed again without them
                                              ▼
         level (+Z up, and upright all along), close its loops
                                              ▼
        second read: every return placed by the final track ──► cloud
                                              │
     lidar/<bag>.ply  lidar/<bag>.poses.txt  lidar/<bag>.anchors.json
                                              │
   camera tracked too (--slam)?  yes ─► one rig: frames posed in metres
                                 no ──► each on its own; the model is placed
                                        in the cloud by anchors or by shape
```

Code: `src/data/rosbag/RosLidar.*` (decoding), `src/sfm/lidar/` (everything
geometric), `src/app/BagLidar.*` (a bag's pass and its files),
`src/app/BagRig.*` (the cameras that ride along),
`src/app/FrameExtract.cpp` (the pass during extraction),
`src/app/LidarDataset.cpp` (placement by shape). Test:
`src/sfm/tests/sfm_lidar_test.cpp`.

## 2. Sweeps

`decode_lidar` turns a message into points with a time each. Livox messages
carry an offset per point. A PointCloud2's fields are whatever its driver
wrote; the time field's name, type and unit (seconds, micro- or nanoseconds,
an offset or a clock reading) are settled on the topic's first messages and
then held, because a unit judged anew each sweep would flip on a short one.
A cloud that states no times gets each point's share of the turn by azimuth.
Messages shorter than a twentieth of a second (a 100 Hz Livox stream) are
joined into sweeps of about a tenth.

The LiDAR's and the IMU's stamps are compared before anything else
(`clock_shift_s`, as for cameras in [rosbag.md](rosbag.md)); the filter then
estimates what is left.

## 3. Following

`sfm/lidar/Odometry` is an iterated error-state filter in the scheme of
FAST-LIO2 (Xu et al. 2022). Its state is the pose, velocity, gyro and
accelerometer biases, gravity, the IMU's rotation and offset against the
LiDAR, and the clocks' lag.

For each sweep:

1. **Predict** through the sweep from the raw IMU. The motion samples are
   kept; they are what un-skews the points and what the cloud pass and the
   camera read poses from between sweeps.
2. **Un-skew** every point to the sweep's end by the motion at its own time.
3. **Thin** to about 2500 points (section 4).
4. **Fit**: each point finds its five nearest map points; when they lie on a
   plane, its distance to it is a residual. The filter iterates to the pose
   that best explains the residuals and the IMU's prediction together.
5. **Insert** the points that are further from the map than the map's own
   spacing at their range.

The exported cloud uses only sweeps with fitted poses, plus the seed sweep.
A run with no fit after the seed or with more than half its sweeps untracked
fails instead of writing a cloud.

The map is every point kept so far, searched through `KdForest`: static
kd-trees over consecutive runs of one growing array, merged as they fill, so
there is no voxel size to choose and a 2 m room costs what a 300 m street
does. Each map point also remembers the submap that first saw it.

**Distances on the path are in depths of view**, not metres: each metre
counts for one over the median range of the returns there (`SweepState::views`).
A submap is four of them and a keyframe is kept every 0.18, or 20 degrees:
11 m and half a metre in a corridor, 360 m and 16 m from a drone 90 m up.
Everything in section 7 is measured the same way, so a room and the same room
ten times as large are closed alike (the test does both).

**Every sweep is fitted to the whole map**, not to a recent window. A place
come back to is therefore matched as soon as the gate (3 m) reaches it, and
most revisits close without any separate step. The opposite was tried
(`OdometryOptions::window`, section 7) and is worse in corridors, where the
far end wall that pins motion along the corridor is the first thing a window
drops.

**Without an IMU** the same filter runs on a constant-velocity prediction,
and the world is not levelled. It follows a slow walk; it has not been made
good on a spinning LiDAR turned quickly.

The IMU model is coarse on purpose (gyro 1e-2 rad/s/sqrt(Hz), accelerometer
0.15 m/s^2/sqrt(Hz)): vibration and stamp jitter are then the LiDAR's to
correct rather than the filter's to believe. Raw gyro and accelerometer are
used; a bag's odometry topic is not.

## 4. Thinning by range, not by a grid

A uniform voxel grid keeps one point per cell whatever the range. Indoors
that is fine. Outdoors with a long-range sensor a facade at 80 m, whose beams
land metres apart, keeps every return while the ground at 2 m is cut to a
fraction, and a cell size that suits one starves the other.

`thinByRange` (`sfm/lidar/Thin.h`) instead keeps a point when no kept point
lies within its **spacing**, and the spacing grows with the point's range as
the beams' own spacing does:

| | share of range | least | most |
|---|---|---|---|
| a sweep, for fitting | adapted to reach ~2500 points | | |
| the map | 3% | 0.25 m | 1 m |
| the written cloud | 0.5% | 2 cm | 0.5 m |

Neighbours come from a kd-tree over the sweep, and the points are visited in
a fixed scattered order so the result does not follow scan lines. The map and
the cloud use the same rule through `KdForest`. The written cloud
(`DenseCloud`) merges each return into the nearest kept point within its
spacing, so a surface is averaged over the sweeps that saw it, a return from
afar never dilutes one from nearby, and a point seen in one sweep only (a
passer-by) is dropped.

## 5. How the IMU is mounted

Nothing is assumed of where the IMU sits or how it is turned, a Livox's
built-in one included. A `tf` between the two frames is used when the bag
has one. Otherwise the recording's start is followed twice before the pass
(`followStart`, `sfm/lidar/LidarSlam.*`): at least 20 s, on until the rig has
turned a full circle's worth, two minutes at most.

1. By the LiDAR alone. `fitImuMount` then finds the rotation that makes the
   gyro's turns the LiDAR's, and the clocks' offset. A rig that turned about
   one axis only leaves the angle about it open; the accelerometer against
   the LiDAR's own changes of speed closes it.
2. With the IMU, starting from that rotation. The filter carries the
   rotation, the offset (lever arm) and the lag as states; what they settle
   at, and twice how unsure the filter still is, start the whole pass, which
   goes on refining them.

On Oxford Spires (a Hesai with an Alphasense IMU) step 1 finds 90.98
degrees. On three Livox Mid-360 bags the offset comes out at 0.6-1.5, 2.0-4.3
and -4.6 to -8.2 cm against the data sheet's 1.1, 2.3, -4.4 cm: a walk
shows the lever arm only through how sharply the rig is turned, so a few
centimetres is what it gives.

## 6. Clock lag, drift, and what is left of the skew

Un-skewing is only as good as the IMU's clock against the LiDAR's. The
filter carries the lag as a state, seen through how a wrong lag turns the
sweep, and lets it wander (2e-4 s per sqrt(s)). Two crystals differ by tens
of parts per million, which over a ten-minute bag is tens of milliseconds;
the wandering lag follows that. A clock running much faster than that leaves
the estimate trailing, so the slope of the lag over the last two minutes is
fed forward once it exceeds 100 ppm (`clockDrift`).

Measured by running a 552 s, 667 m handheld bag (Livox, built-in IMU) with
its IMU stamps stretched (`SS_LIDAR_IMU_DRIFT_PPM`):

| IMU clock | lag at the end, true | found | fed forward | cloud thickness | track against the first row, median |
|---|---|---|---|---|---|
| as recorded | | 7.3 ms | none | 23.5 mm | |
| 50 ppm fast | 34.9 ms | 34.1 ms | none | 23.8 mm | 1.6 cm |
| 150 ppm fast | 90.1 ms | 89.7 ms | 137 ppm | 23.6 mm | 1.5 cm |
| 500 ppm fast | 283.3 ms | 283.0 ms | 486 ppm | 24.1 mm | 1.4 cm |
| 500 ppm fast, nothing fed forward | 283.3 ms | 275.7 ms | | 26.4 mm | 8.4 cm |

So drift between the two clocks is followed, and costs little even at ten
times a realistic rate. No separate correction of the residual (a smooth
field over the cloud, fitted after the fact) was added: nothing measured so
far asks for one. If a recording turns up where the sweeps stay smeared with
the lag right, that is where it would go, between the track and the cloud
pass.

**The rate as a filter state was tried and dropped.** It followed the
stretched clocks exactly (501 ppm found for 500) but on a real bag with no
drift it ran away to 2248 ppm and a lag of 0.37 s, and the cloud came out
15% thicker: on a slow walk the lag is weakly seen, and a state that
integrates whatever pushes on it has nothing to hold it.

"Thickness" here and below is the median RMS of the cloud's points about a
plane fitted to small patches of it: a wall seen from two slightly wrong
poses is two sheets.

## 7. Level, and loops

**Level** (`sfm/lidar/Level.*`). +Z is up. Rather than taking gravity as the
filter ended with it, `pullOver` solves for its direction and a constant
accelerometer bias over the whole track: between three sweeps some way apart,
the IMU's change of speed is what it read, less the bias, plus gravity's
pull. How far apart follows from the sweeps' own fit (about a second at 3 cm):
what a sweep's place is out by then reads as the same small lean. Gravity's
strength is given. Left free, a LiDAR that rides level on a track that leans
has a bias along its own z take gravity's place, for the two turn alike. A
synthetic recording that starts while accelerating (no still second to read
up from) came out 0.6-0.9 degrees off level after 30 s by the filter's own
gravity, and under 0.01 degrees this way.

That is one up for the whole recording. Sweeps are fitted to the map, and
down a corridor the map says nothing of which way is down: it leans a little
more with every metre, and the filter's gravity follows it. On the corridor
bag the floor came back 2.5 m above itself after 500 m. `leanOver` reads the
same rows again with gravity's direction free where each submap begins, one
bias throughout, a lean changing as readily as the track may turn over a
submap. `levelTrack` turns each submap upright where that lean is surer than
it is small (four sigma, 0.3 degrees) and chains them again through the graph
below, before the loops are looked for: places come back level, which is what
the bird's-eye search assumes. `SS_LIDAR_NO_LEVEL=1` leaves it out.

**The graph** (`sfm/lidar/PoseGraph.*`) has a turn and a shift for each
submap. What holds one to the next is not one stiffness every way: each sweep
keeps the information of its fit (`SweepState::info`), so a link gives along a
corridor, where hardly a surface faced the LiDAR, and holds across it. Two
constants set the scale, against Oxford Spires' reference: a fit is out by
0.25% of the depth of view for every depth travelled, and a submap's error
is half the last one's again (tilt and turn grow 1.7 times for each doubling
of the path there, not 1.4). It is solved by a sparse Cholesky in 6 x 6 blocks
(`BlockCholesky.h`), which also gives how unsure any submap is of any other,
by direction:

| submaps | dense factorization, before | order, factor, all variances |
|---|---|---|
| 400 | 1.35 s | 3 ms |
| 1000 | | 8 ms |
| 4000 | | 55 ms |

**Loops.** `closeLoops` (`sfm/lidar/Loops.*`, `Places.*`) registers the
places the track came back to and corrects it where they disagree:

1. Keyframes make a small cloud per submap, with normals.
2. Candidates are submaps at least six depths of view of path apart that
   pass within 1.8 depths of each other, plus four sigma of what the graph is
   unsure of between them. That tightens as loops close. A tenth of a depth a
   submap is added for a slip, which no fit tells of: turning about in a
   narrow dead end the corridor bag jumps 1.4 m.
3. Each is registered from where the track has it (a point-to-plane ICP over
   all six freedoms). Unless that shares a good part, it is also looked for: a
   bird's-eye search by the upright surfaces over yaw and shift, within the
   same four sigma, with floors and ceilings saying how high one lies over
   the other. The ten best places are each fitted, and the fits, not the
   search's coarse cells, say which it is. Another as good somewhere else
   refuses it, unless they all lie on one line.
4. A registration is believed only if enough is shared, it is as tight as
   the track's own fits, and restarts from either side land in the same
   place. From the air there is hardly a wall; roofs and slopes will do when
   restarts from all four sides come back.
5. Where the walls all run one way it is kept for the five freedoms it pins.
   It is then tried again with one and two submaps more on either side, until
   the corridor's end comes into view and says where along it.
6. The graph is solved after every loop that moves the track, so the next
   place is looked for from where the last one left it; one that contradicts
   the others is undone. Then every other two that now lie over each other
   are registered once more.
7. The ones undone are heard again together. Where the track itself slipped,
   every loop past the slip contradicts it and none is believed alone; if two
   that share no submap agree, and two more are won than lost, all are taken.

**What stays loose is said.** A place come back to that may still be out
along its walls by more than a tenth of the depth of view (two sigma) is
counted in `SlamStats::loops_loose` and logged with how far. On a synthetic
corridor without an end, walked there and back, 1.1 m of error remains along
it and 1.7 m is reported.

| bag | path | submaps | levelled by | loops | most out by | moved by | takes |
|---|---|---|---|---|---|---|---|
| church walk, Livox | 413 m | 13 | 0.4 deg | 11 of 18 | 6 cm | 0.10 m | 0.5 s |
| office floor, Livox | 152 m | 13 | 0.8 deg | 6 of 15 | 4 cm | 0.10 m | 0.5 s |
| outdoors, Livox | 353 m | 18 | | 31 of 34 | 5 cm | 0.05 m | 0.7 s |
| corridors, Livox | 498 m | 50 | 2.8 deg | 32 of 106 | 5.3 m | 9.0 m | 3.7 s |
| dome interior, Livox | 663 m | 29 | 0.4 deg | 82 of 131 | 10 cm | 0.19 m | 2.8 s |
| Oxford Spires new-college-01 | 226 m | 12 | 0.9 deg | 9 of 16 | 7 cm | 0.09 m | 0.3 s |
| MARS-LVIG HKairport_GNSS03, a drone | 2094 m | 8 | 15 deg | 4 of 21 | 1.3 m | 1.7 m | 0.2 s |

The corridors are the case to get right. Registered with one stiffness every
way and limits in metres, 19 loops held and both ends of the walk lay on the
right walls, 5 m apart along them: every wall agreed, and nothing said so. The
map also had one corridor twice, 4 m apart. Now both ends and both passes of
that corridor lie on each other, and the keyframes fill 658,000 cells of 10 cm
instead of 714,000. Of that the last step, hearing the undone loops together,
is worth 2 m: eight of thirteen were right, and each had been refused alone.

What it does not do:

- The tip of the dead end there, where the track slips, is still about 1 m out.
- What is said to be loose is only what the walls leave open. A slip that no
  loop bridges is not known to be there, so the 0.25 m reported for the
  corridors does not cover that 1 m.
- A large slip is not always bridged. On a synthetic walk 5 degrees and 1.6 m
  were put right to 2 cm where they fell in one place of the corridor, and
  left the end 2.5 m out where they fell in another.
- It stands on two constants there: at `slip` 0.0018 or `jump` 0.05, down from
  0.0025 and 0.1, that corridor stays 2 m apart along itself. Above, up to
  0.0035 and 0.15, it does not.
- Tried and left out: letting go of the one link that slipped. A synthetic
  walk came out exact but for the submap with the slip in it; the corridors
  came out no sharper, no squarer, and with one submap smeared.

The drone's track is within 0.44 m RMS of its RTK over the 250 s it is in the
air (0.51 m before). Taking off and landing over bare tarmac nothing holds it
sideways, and it is up to 33 m out there with loops or without; the 15 degrees
are the filter's start on the ground.

To see it correct a real drift, the fit was restricted to the last 30 m of
path (`SS_LIDAR_WINDOW=30`). On Oxford Spires the error against the dataset's
reference trajectory is then 0.201 m RMS as the filter leaves it, and 0.059 m
levelled and closed.

## 8. With a camera

When the camera is tracked too (`--slam`, "SLAM" in the dataset screen's Frames
to keep table) the bag is taken as one rigid, synchronized rig, with each camera's
place and clock offset to find. Nothing is assumed of how a camera is
mounted except that it is near the LiDAR.

**Placing a camera, from the start** (`place_bag_camera`, `app/BagRig.*`).
The visual tracker follows the camera over the start stretch only: that
gives a lens where the bag has none, and a track. `fitRig`
(`sfm/lidar/RigFit.*`) compares that track's turns with the LiDAR's for the
rotation and the clock offset (hand-eye). `fitEye` (`sfm/lidar/EyeFit.*`)
then finds all of it: corners are followed through the frames
(`sfm/lidar/Sight.*`), each given its place where its ray meets the surface
the LiDAR mapped, and where it shows in other frames says where the camera
must be. Ten unknowns: three of rotation, three of offset, the lag, and,
unless the bag or the person gave the lens, the focal and two radial terms.

What the pictures leave open is held: the offset at none, the rest at the
hand-eye answer and the tracker's lens, each weighing as a fiftieth of the
sightings. A forward camera with a narrow view walked forward leaves a
valley open (the camera further back with a longer focal fits as well), and
the solve slides along it on whatever the stretch happens to hold. So the
answer must also be the one either half of the stretch gives: 15 cm, 1.1
degrees and 3% apart at most. Otherwise the camera is not placed.

A second camera of the same picture size whose own lens search placed
nothing is tried again with the first one's lens.

**From the whole pass** (`place_bag_camera_late`). A camera the start could
not place is followed on its own once the sweeps are, and placed the same
way against the whole track and its map: 1200 frames in six stretches spread
over the recording, where the rig has by then moved enough to say. When that
holds, the pass is given up before its cloud is built and the LiDAR is
followed again with the camera riding. `SS_LIDAR_LATE=1` skips the start's
placing, to try this one.

**A part of the bag** (`--start`, `--end`, the clip on the dataset screen).
The LiDAR's sweeps are read from a second before the first frame kept to a
second past the last. A camera that part cannot place is placed by the
recording's own start, outside it: the rig is one throughout.

**Riding along.** A placed camera's sightings join each sweep's fit
(`Rider`, `sfm/lidar/Odometry.h`): a corner already on the map, seen again,
is a residual of the sweep's pose and of the IMU's lag, beside the LiDAR's
returns. After the last sweep every camera is placed again from all it saw
(`solveEye` on the logged sightings). An answer within 3 degrees and 15 cm
of the start's replaces it. One further off means the start's place was
wrong and the sightings bent the track: the pass is given up before its
cloud is built, a warning says so, and the LiDAR is followed again alone.

The frames of a camera that rode are posed straight from the pass, in one
chunk, in metres, with the fitted lens, and those poses start the
reconstruction ([slam-pass.md](slam-pass.md), "Staying in metres").

**Not placed.** The camera is followed on its own over the whole bag after
the LiDAR, and `fitRig` compares the two tracks as before: when they agree
(a quarter of the views or more held, turns to 2 degrees), every frame is
posed by the LiDAR through the hand-eye rotation, with the offset only along
the directions the motion resolved. When only the turns agree, the rotation
is used and the positions are the LiDAR's. When they do not agree at all, a
warning says so and each is followed on its own.

A visual track's heading wanders, so whole chunks do not sit in one frame
to a few degrees; the turns between views seconds apart do not carry that.
The two are one rig when three in five of those turns are the same turn. On
a bag whose two cameras ride the LiDAR, 94% and 92% are; with the camera's
clock put 20 or 35 s off (`SS_LIDAR_RIG_SHIFT_S`), 7%.

**Each on its own.** With camera tracking off the LiDAR is still followed,
and extraction warns that tracking the camera places the pictures better.
The pictures' times against the LiDAR's track, and the camera's place on the
rig once the reconstruction gives it, become anchors beside the cloud
(`<bag>.anchors.json`); the alignment step then works as for any scan with
posed images.

**No shared picture.** A LiDAR-only bag with photographs or a video taken
separately has no anchors. The model is then placed by shape
(`sfm/lidar/ShapeFit.*`): both levelled, bird's-eye occupancy in height
slabs, correlated over shift by FFT for every yaw and scale; yaw from the
walls' directions when those are distinct, and scale from `gauge.txt` when
the model is metric. The best few are settled on the surface, and the
placement stands only when one is clearly ahead: by how much of the model
lies near the surface, or, in a round or repeating place where every turn
does that equally, by how much lies closely on it. Several followed clouds are
placed against each other the same way at scale 1
([lidar-alignment.md](lidar-alignment.md), "Several scans").

## 9. Files, CLI, GUI

- `lidar/<bag>-<source-id>.ply`: x y z intensity, metres, +Z up with an IMU.
  The source ID distinguishes bags with the same filename. Passes made with
  camera frames also carry a `-frames` label. A LiDAR-only rerun keeps the file
  when the bag, topics and clip match.
- `.poses.txt`: the LiDAR's pose fifty times a second.
- `.anchors.json`: the bag's own pictures as anchors.
- `.track`, `.trackmap`: the pass as the dataset screen drew it,
  when the LiDAR was followed alone (a camera that rode has its own under
  `tracks/`).
- `spirula sam extract <bag> [--slam] [--lidar-topic T|none]
  [--lidar-imu-topic T|none]`: frames and the pass together.
- `lidar/merged.ply`, `merged.json`: scans and nothing that photographed
  them, as one cloud: each placed on the first by shape at scale 1, and
  where each was put.
- `lidar/sfm_points.ply`: the reconstruction's own points in the scan's
  frame. The aligned model holds the scan's instead, and a run may start
  from either (`--seed-pointcloud lidar/sfm_points.ply`, "SfM points" under
  Starting points in the trainer).
- `spirula lidar <dataset> --cloud <bag> [--lidar-topic T] [--imu-topic
  T|none] [--from s --to s]`: follows the bag, then aligns as for any cloud.
  Several `--cloud` mix bags and scan files; with no reconstruction in the
  folder they are merged.
- Dataset screen: a bag with cameras shows a LiDAR choice in its Details; a
  bag with a LiDAR and no camera moves to the scan list ("Raw LiDAR") and is
  followed before the frames are extracted. The pass is drawn as it goes in
  the run pane's track tab (`LidarLive`, `app/BagLidar.*`): the map coloured
  by height, or by the first riding camera's pictures; the path sweep by
  sweep, or frame by frame with the pictures. Once the loops are closed the
  path and the points are moved to where the final track has them, and a
  finished dataset shows the view again when reopened.
- What a run shows of it, so that no stage is a still picture: the start as
  it is followed; the pass, with squares on the path at the frames a run
  would keep so far (a guess twice a second, then the plan); the cloud laid
  sweep by sweep over the dimmed map; the alignment's reading and depth maps
  on the progress bar, and its placing step by step in the "Alignment" tab
  (lidar-alignment.md). A "Point cloud" tab holds the scans given,
  each bag's cloud, the merged cloud, and the cameras in the scan once
  aligned.
- The dataset record saves the scan rows, their selected sensors and clip
  range, and the scan alignment settings. Reopening the workspace restores
  those inputs for the next run.
- The input's preview plays a LiDAR's sweeps as it plays a video: each sweep
  one picture, seen from above and all round by distance. In a bag with
  cameras it is one more entry of the camera list, on the first camera's
  clock; a bag of a LiDAR alone has a LiDAR tab with the same Play, Start
  here and End here. The part kept is the cameras' and the LiDAR's alike.

Dev switches (environment): `SS_LIDAR_SWEEP_LOG=<file>` (the filter sweep by
sweep, and timings to stderr), `SS_LIDAR_LOOP_LOG=1` (each registration and
why it was not believed), `SS_LIDAR_SHAPE_LOG=1`, `SS_LIDAR_RIG_LOG=1`,
`SS_LIDAR_WINDOW=<metres>`, `SS_LIDAR_NO_LOOPS=1`, `SS_LIDAR_NO_LEVEL=1`,
`SS_LIDAR_LEVEL_LOG=1` (the lean submap by submap), `SS_LIDAR_LATE=1`,
`SS_LIDAR_IMU_SHIFT_MS=<ms>`, `SS_LIDAR_IMU_DRIFT_PPM=<ppm>`,
`SS_LIDAR_RIG_SHIFT_S=<s>`, `SS_LIDAR_NO_TF=1` (the bag's transforms are not
read), `SS_LIDAR_NO_SIGHT=1` (cameras are placed and decoded and add nothing
to the fits).

## 10. Measured (2026-12-20, 8 cores)

| bag | sweeps | follow | cloud | points | thickness |
|---|---|---|---|---|---|
| church walk, 480 s | 4798 | 14 s | 31 s | 7.1 M | 33 mm |
| dome interior, 552 s | 5519 | 20 s | 42 s | 8.1 M | 24 mm |
| corridors, 500 s | 5002 | 16 s | 41 s | 9.3 M | 16 mm |
| Oxford Spires new-college-01, 208 s | 2083 | 69 s | 90 s | 7.4 M | 18 mm |

Levelling and the loops take under 4 s on any of them. The corridors'
patches were 12 mm thick while the map was in two layers; one layer of
walls seen from both ends of a 500 m walk is 16 mm.

Oxford Spires against the dataset's reference trajectory: 0.068 m RMS over
223 m (median 0.056, worst 0.171), 0.105 m without levelling or loops. The
version of 2026-12-20 had 0.063; the difference is mostly sideways, at the
start and the end of the walk, and no constant here moves it.

One rig (a walk round a church, two fisheye cameras at 2 Hz, a Mid-360
and its IMU; 2026-12-20). The start is 80 s and takes 5 s to follow twice;
placing the two cameras takes about 12 s; the pass with both riding 19 s
(14 s alone), 129,000 sightings in its fits; 69 s in all against 48 s for
the LiDAR alone. The joint track is within 0.8 cm (median; 5.4 cm at most)
of the LiDAR's own.

| | left camera | right camera |
|---|---|---|
| offset on the LiDAR | 2.7, 3.4, -8.6 cm | 3.2, -4.9, -9.7 cm |
| against the maker's file: centre | 1.7 cm | 2.6 cm |
| ... rotation, its principal point allowed for | 0.01 deg | 0.24 deg |
| focal at 1920 px (maker: 637.0, 638.1) | 634.4 | 637.0 |
| clock offset | 0.6 ms | 0.6 ms |
| fit over the whole pass | 1.22 px | 1.32 px |

The maker's file is only checked against: nothing reads it. All 956 frames
are posed in one chunk; 527 are kept, all register (mapping 10 s, 0.73 px),
and the alignment step finds the reconstruction at scale 1.001 of the
LiDAR's metres, its cameras 0.25 degrees and 5.3 cm (median) from where the
pass had them, its points 0.026 m from the cloud's surface. Before, with the
camera tracked on its own and placed by hand-eye, the camera sat about 15 cm
off and the visual track's own scale was 0.89.

A camera the start cannot place (R3LIVE `hku_park_00`: one forward camera,
73 degrees wide, a Livox Avia; published offset 5, 4.7, -3.1 cm). The visual
tracker's focal over the 40 s start is 31% long, and the halves of the
stretch answer 7 degrees, 0.5 m and 14% apart, so the start does not place
it. Left to ride on the answer the whole stretch gives, 1.2 m out, it
lengthened the LiDAR's path from 211.6 to 224.6 m: that is what the two
checks are for. The whole pass then places it: 3.9, 9.2, 3.6 cm, focal 865.5
px (published 863), the halves 0.4 degrees and 9 cm apart, 1.51 px over the
pass. The LiDAR is followed again with it (path 210.6 m), all 3428 frames
are posed in one chunk, the 309 kept register at 0.38 px, and the alignment
finds the model at scale 1.002, 0.039 m from the cloud, its cameras 0.45
degrees and 24 cm from where the pass had them. 90 s for the frames and
the pass, against about 65 s with the hand-eye placing it replaces (rotation to 1.1 degrees, the offset
22 cm out).

A part of the bag (the church walk from 60 s to 120 s). The visual tracker
poses none of that minute's 2 Hz frames, so nothing in it places a camera.
Both are placed by the recording's first 80 s instead and ride the minute:
123 frames posed, 72 kept and all registered, the cameras 0.13 degrees and
2.9 cm from where the pass had them. 27 s for the frames and the pass.

Two bags of one office floor and no pictures (224 s and 82 s, another day):
the second is placed on the first by shape, turned 127 degrees and moved
10.4 m, and the merged cloud is 5.5 M points; where both saw a surface the
two lie 2.6 cm apart (median). 40 s in all.

By shape, no shared picture:

| model | cloud | result |
|---|---|---|
| the same bag's frames, anchors withheld, metric | its own | as with anchors, 9 s |
| the same, scale unknown | its own | the same, 24 s |
| 360 video of a dome | a LiDAR-only bag of it, another day | scale 22.66, 0.038 m after ICP, 44 s |
| phone photographs of the dome | the same bag | scale 23.36, 0.036 m after ICP, 30 s |
| photographs of an office floor | three bags of it | all three, scales 14.64-14.66 |
| the same photographs | a bag and a scan file of the floor in another frame | both placed, 1051 of 1119 images kept |
| photographs of a lab | three bags, one expected to be that room | refused, all three |

## 11. Not done yet

- **A camera the visual tracker cannot follow anywhere** is not placed:
  both placings start from the tracker's lens and turns. A 2 Hz camera
  walked past trees loses it for minutes at a time; the start, or the
  recording's start for a part of the bag, has so far been enough.
- **The reconstruction's own gauge** wanders in its first bundle adjustment
  when two lenses are a rig with a short baseline (a seeded model came out
  1.22 times the track's size; 1.000 without the rig). The orient step puts
  it back in the track's metres, so nothing downstream sees it.

- **A residual field for the skew** (section 6): not needed by anything
  measured.
- **Yaw and distance along a long corridor** drift as before where no place
  is come back to: the levelling pass corrects tilt only.
- **Places recognised in the pictures** would hold a corridor along its
  walls, by its doors and posters. None of the bags at hand can test it: of
  the five with a camera (church, Oxford, R3LIVE, FAST-LIVO, MARS-LVIG) none
  has a loop the LiDAR leaves loose, and the corridors have no camera.
- **No IMU** on a spinning LiDAR turned quickly.
- **The cloud is averaged, not cleaned**: no outlier pass, and moving things
  seen twice stay.
- **Solid-state patterns** are used as returned; nothing models a
  non-repeating pattern's coverage.
- **Static scans against each other** by shape (only followed clouds are).
