# LiDAR SLAM: following a bag's raw scans

Written 2026-12-18. Status: **implemented** for ROS bags (`spirula sam extract
<bag>`, `spirula lidar <dataset> --cloud <bag>`, the dataset screen). This note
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
              how the IMU is turned (only when nothing says)
                                              ▼
        follow: un-skew, thin by range, fit to the map, IMU prior
                                              ▼
                 level (+Z up), close loops if the track needs it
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

The map is every point kept so far, searched through `KdForest`: static
kd-trees over consecutive runs of one growing array, merged as they fill, so
there is no voxel size to choose and a 2 m room costs what a 300 m street
does. Each map point also remembers the submap that first saw it (a new one
every 12 m or 30 s), which is what lets a closed loop move it.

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

A Livox's built-in IMU is square to it and is left alone. Anywhere else
nothing in the bag may say how the IMU is turned (no `tf` between the two
frames). Then the first stretch is followed by the LiDAR alone, and
`fitImuMount` finds the rotation that makes the gyro's turns the LiDAR's and
the clocks' offset. A rig that turned about one axis only leaves the angle
about it open; the accelerometer against the LiDAR's own changes of speed
closes it. On Oxford Spires (a Hesai with an Alphasense IMU) it finds 90.98
degrees in 9.6 s.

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

**Level.** +Z is up. Rather than taking gravity as the filter ended with it,
`upOver` solves for gravity and a constant accelerometer bias over the whole
track: between three sweeps a second apart, the IMU's change of speed is what
it read, less the bias, plus gravity's pull. A synthetic recording that
starts while accelerating (no still second to read up from) came out 0.6-0.9
degrees off level after 30 s by the filter's own gravity, and under 0.01
degrees this way.

**Loops.** Because sweeps are fitted to the whole map (section 3), the track
usually comes back already closed. `closeLoops` (`sfm/lidar/Loops.*`) checks
that, and corrects the track when it is not:

1. Keyframes (a thinned sweep every 0.5 m, 20 degrees or 2 s) make a small
   cloud per submap, with normals.
2. Candidates are submaps at least 20 m of path apart whose keyframes pass
   within 5 m plus 1.5% of the path between.
3. Each is registered: a bird's-eye search over yaw and shift when the
   drift allowed for exceeds the ICP's reach, then a point-to-plane ICP over
   all six freedoms.
4. A registration is believed only if enough is shared, it is as tight as
   the track's own fits, it is pinned in every horizontal direction (a
   corridor is not: it slides), and restarts from either side of the weak
   direction land in the same place.
5. A pose graph over the submaps (a rotation and a shift each; the path's
   own steps, the loops, and gravity holding tilt) spreads the correction,
   and each sweep takes its submap's.

**The track is left alone when the loops only confirm it**: when no believed
registration is out by more than the sweeps' own fit, applying it would add
the registrations' noise to a track that is already consistent.

| bag | path | loops believed | most out by | applied |
|---|---|---|---|---|
| church walk, Livox | 415 m | 21 of 41 | 4.6 cm | no |
| office floor, Livox | 153 m | 3 of 11 | 3.3 cm | no |
| outdoors, Livox | 355 m | 18 of 56 | 3.7 cm | no |
| corridors, Livox | 505 m | 0 of 16 | | no |
| dome interior, Livox | 667 m | 51 of 99 | 8.9 cm | yes, 8.2 cm |
| Oxford Spires new-college-01 | 226 m | 5 of 7 | 3.3 cm | no |

The corridors are the case to get right: an earlier, looser check accepted
six false loops there, one 2.9 m out, between look-alike stretches.

To see it correct a real drift, the fit was restricted to the last 30 m of
path (`SS_LIDAR_WINDOW=30`). On Oxford Spires the end of the loop then comes
back 0.67 m out; closing brings the error against the dataset's reference
trajectory from 0.203 m RMS to 0.092 m (the whole-map fit alone: 0.105 m).
On R3LIVE's hku_park the same restriction lets tilt drift by about 2 degrees;
two mid loops close and the big one is not found, because the bird's-eye
start assumes both ends are level. That limit stands; with the whole-map fit
it has not been reached.

## 8. With a camera

**One rig.** When the camera is tracked too (`--slam`, "Track the camera" on
the dataset screen), `fitRig` (`sfm/lidar/RigFit.*`) compares the camera's
track with the LiDAR's: the turns of the two give the camera's rotation on
the LiDAR (hand-eye) and the clocks' offset, their paths the offset and each
chunk's size. The bag is taken as rigid and synchronized, with an offset to
find. When the two agree (a quarter of the views or more held, turns to 2
degrees), every frame the LiDAR covers is posed by it, in one chunk, in
metres, and those poses start the reconstruction
([slam-pass.md](slam-pass.md), "Staying in metres"). When only the turns
agree, the rotation is used and the positions are the LiDAR's. When they do
not agree at all, a warning says so and each is followed on its own.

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

- `lidar/<bag>.ply`: x y z intensity, metres, +Z up. Its header records the
  bag's size and time and the topics and span chosen; a rerun with the same
  ones keeps the file ("LiDAR cloud kept from an earlier run").
- `lidar/<bag>.poses.txt`: the LiDAR's pose fifty times a second.
- `lidar/<bag>.anchors.json`: the bag's own pictures as anchors.
- `spirula sam extract <bag> [--slam] [--lidar-topic T|none]
  [--lidar-imu-topic T|none]`: frames and the pass together.
- `spirula lidar <dataset> --cloud <bag> [--lidar-topic T] [--imu-topic
  T|none] [--from s --to s]`: follows the bag, then aligns as for any cloud.
  Several `--cloud` mix bags and scan files.
- Dataset screen: a bag with cameras shows a LiDAR choice in its Details; a
  bag with a LiDAR and no camera moves to the scan list ("Raw LiDAR") and is
  followed before the frames are extracted.

Dev switches (environment): `SS_LIDAR_SWEEP_LOG=<file>` (the filter sweep by
sweep, and timings to stderr), `SS_LIDAR_LOOP_LOG=1` (each registration and
why it was not believed), `SS_LIDAR_SHAPE_LOG=1`, `SS_LIDAR_RIG_LOG=1`,
`SS_LIDAR_WINDOW=<metres>`, `SS_LIDAR_NO_LOOPS=1`,
`SS_LIDAR_IMU_SHIFT_MS=<ms>`, `SS_LIDAR_IMU_DRIFT_PPM=<ppm>`,
`SS_LIDAR_RIG_SHIFT_S=<s>`.

## 10. Measured (2026-12-18, 8 cores)

| bag | sweeps | follow | cloud | points | thickness |
|---|---|---|---|---|---|
| church walk, 480 s | 4798 | 14 s | 31 s | 7.1 M | 33 mm |
| dome interior, 552 s | 5519 | 20 s | 42 s | 8.0 M | 24 mm |
| corridors, 500 s | 5002 | 16 s | 41 s | 8.8 M | 10 mm |
| Oxford Spires new-college-01, 208 s | 2083 | 68 s | 90 s | 7.2 M | 16 mm |

Oxford Spires against the dataset's reference trajectory: 0.105 m RMS over
223 m (median 0.094, worst 0.227).

One rig (a bag with a camera, a LiDAR and an IMU, 809 frames kept): all 809
registered, mapping 23 s from the LiDAR's poses; the camera placed on the
LiDAR to 0.19 degrees and 3.8 cm; the reconstruction came out at scale 1.005
of the LiDAR's metres, 0.025 m (median) from the cloud's surface.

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

- **A residual field for the skew** (section 6): not needed by anything
  measured.
- **Tilt that drifts along a long corridor.** Floors come out slightly
  sloped where nothing but the accelerometer says which way is down; the
  loop graph holds tilt but nothing corrects it.
- **Big loops after large drift** (section 7): the bird's-eye start assumes
  level ends.
- **No IMU** on a spinning LiDAR turned quickly.
- **The cloud is averaged, not cleaned**: no outlier pass, and moving things
  seen twice stay.
- **Solid-state patterns** are used as returned; nothing models a
  non-repeating pattern's coverage.
- **Static scans against each other** by shape (only followed clouds are).
