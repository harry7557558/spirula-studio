# ROS bags

A robot's recording -- a ROS 1 `.bag`, an `.mcap`, or a rosbag2 folder
(`metadata.yaml` beside `.db3` or `.mcap` files) -- holds its cameras, IMU,
GNSS and transforms as timestamped messages. `spirula rosbag <bag>` lists
them; `spirula sam extract <bag>` and the GUI's dataset preparation turn the
camera topics into a dataset whose frames the reconstruction and the camera
tracker time against the IMU exactly as they time a video's. A raw LiDAR
topic is followed into a point cloud and a track, with the camera where the
two move as one rig: [lidar-slam.md](lidar-slam.md).

Code: `src/data/rosbag/` (containers, messages, the scan), `src/app/BagDecode.*`
(extraction), `src/sfm/core/SensorLog.*` (the sensor sidecar).

## The containers

| | read | not read |
|---|---|---|
| ROS 1 bag v2.0 | chunks none / bz2 / lz4, the index; a bag with no index is walked | v1.2 |
| MCAP | summary or, without one, the data section; chunks none / lz4 / zstd | attachments, metadata |
| rosbag2 | `metadata.yaml`, split files, sqlite3 (`.db3`, WAL included) or MCAP storage, MESSAGE-mode zstd | FILE-mode compression (refused with a message) |

The sqlite reader is a read-only b-tree walk of its own (`Sqlite.h`), and bz2 and
LZ4 are decoded here too (`Bzip2.cpp`, `Decompress.cpp`); zstd is the vendored
library. Chunks are decompressed by a worker pool and visited in order.
`SS_TEST_ROSBAG_DIR` points `rosbag_test` at the MCAP conformance suite: all 314
of its files read with the message counts their `.json` gives.

Messages are decoded from their bytes by type, ROS 1 (packed, little-endian, a
`seq` in the Header) or CDR (an encapsulation header, alignment counted after
it, either byte order): `sensor_msgs` Image, CompressedImage, CameraInfo, Imu,
NavSatFix; `nav_msgs/Odometry`, the Pose and Transform stamped kinds, `tf2_msgs`.
A message that does not decode is counted and left out; `foxglove` CompressedVideo
is recognised. H.264 and H.265 pictures (in CompressedImage or CompressedVideo)
and `compressedDepth` are named in the report and not read yet.

## Timing

Each topic's stamps are checked against the times the recorder wrote, in
this order (`BagScan.cpp`):

- **Unset stamps.** If more than half are 0, the record time stands for all of them.
- **Duplicates.** A stamp seen before on the topic is dropped: merged bags
  repeat messages (one test recording repeated 12 317 IMU messages and 550 frames).
- **Strays.** A stamp far from the median of its 16 neighbours -- beyond
  max(1 s, 20 x the median step) -- takes its record time plus the topic's
  usual offset. A recorder's backlog is **not** a stray: its stamps stay
  smooth while the record times bunch up, and they are kept.
- **Reordered** stamps are counted. IMU and GNSS samples are sorted.
- **Drift:** the stamp-minus-record offset moving more than 0.1 s between the
  first and last tenth of the recording is reported.
- **Gaps** longer than max(1 s, 10 periods) are reported.

**Clock domains.** A topic's offset is the median of stamp minus record time,
and its jitter that offset's spread. An IMU whose offset differs from the
camera's by more than max(1 s, 4 x the two jitters) is on another clock, and
its samples are moved onto the camera's by that difference. The threshold is
deliberately wide: an IMU that a driver publishes in batches (nuScenes:
+-0.12 s) has an offset 0.26 s from its camera's while sharing its clock. A
camera stamped on a clock that never met wall time (one capture: 2025-01-01,
recorded 2026) keeps its own stamps; the start time written for GNSS is the
recording's.

The fine offset is left to the reconstruction, which measures it (a T265
recording: "IMU clock 7.3 ms off the video, from 87 frame pairs").

## IMU units

The accelerometer's median norm says what it reads in: under 0.3, no
accelerometer (gyro only); under 4.5, g, scaled by 9.80665 (a Livox IMU);
otherwise m/s^2. A racing drone reads 14-27 m/s^2 for long stretches, so there
is no upper bound. An orientation is used only where its covariance is not -1
and the quaternion has unit length; a gyro of all zeros is not a gyro. An IMU
under 100 Hz is warned about.

## Odometry in the IMU's place

With no IMU, the fastest `nav_msgs/Odometry` (then a pose topic) whose
orientation turns is taken instead (`default_imu`), and any one can be named.
Its orientation is written as an attitude: the child frame in the parent,
which REP 103 makes z-up, so the sensor log states the sense and the up
(`attitude 1`, `up 0 0 1`) that the accelerometer settles for a camera's
attitude. The reconstruction calibrates it as a gyro. On a T265 recording
(rectified fisheye, 199.5 Hz `/odom/sample`) it agreed with the model to
0.38 degrees and gave the model its up: 198 of 198 frames, as without it,
"levelled from the IMU" where it had been levelled on a ground plane.

An attitude with no accelerometer gives the tracker turns but nothing for
where the camera went, so it tracks as with images alone (seeking, map
restarts) and takes the turns once calibrated. Tracked as an IMU, that
recording fell from 2 stretches to 12.

Its positions are written too (`o` lines, metres in the attitude's world)
where they move, and give the reconstruction a scale where nothing better
does: an accelerometer, GPS, a metric camera track and `--metric-positions`
all outrank them, because a real-time track drifts and slips. The ratio of
odometry to model steps is taken over each registered frame and the next one
0.5-3 s later (skipping steps under 0.3 m, where a lens's lever arm would
show), and the mean of its logarithm within 3 MADs of the median is the
scale. One similarity fit would not do: on three T265 walks in one dome
model it left 1-2 m RMS on the two long ones, and their 10 s windows read
up to 3x small where the T265 dropped to medium confidence (covariance 0.1
in place of 0.01). The step ratio kept 297 of 333 intervals (10% spread
between them), and each walk then agreed with the model to 0.98-1.03, with
the cameras 1.2-1.5 m above the ground plane. A dataset extracted before
the positions were written has none: extract it again.

## Which cameras are a rig

A camera is in a rig with a reference camera -- of the topics chosen, the first
by name -- when their rates agree within 5% and 75% or more of their frames
pair up at one steady offset of at most 10 ms (`triggered_with`): the median
offset of the nearest pairs within min(40 ms, half a period), then pairs within
min(3 ms, a quarter period) of it (`rig_match`). The next camera no rig took
leads the next rig (`rig_groups`).

**Against the reference, not each other.** A rig frame is the reference's
instant, so it is each member's offset from it that moves the rig: 10 ms is
1.5 cm at walking pace and 0.6 degrees at 1 rad/s. nuScenes fires its six
cameras in turn as the lidar sweeps past, 7-10 ms between neighbours. Joined
neighbour by neighbour they made one rig whose members were 35 ms apart, 35 cm
at 10 m/s. Measured against a reference they are two rigs, back and front.

**A frame not at the steady offset is not written** (`--no-bag-rig` keeps the
cameras apart and writes it), and extraction says how many. One stereo rig did
exactly this: its right camera fired 6.5 ms before the left, except for 17% of
instants where it took the next of its 30 Hz sensor frames, 26.8 ms after.
Paired regardless, those frames would put two poses 33 ms apart into one rig
frame.

Two topics with one `frame_id` are not a rig when one of them is a drawn
overlay (a topic named for viz, debug, yolo, mask, depth...): that is one camera
published twice. A shared `frame_id` alone proves nothing -- a T265 driver
copies `fisheye1`'s into both eyes. tf extrinsics are written into the rig only
where every member has an optical frame of its own; otherwise the
reconstruction estimates them.

The rig's frames are named by the first topic's (by name) kept frame index; a
member's frame takes the stem of the frame it pairs with. Its sensor log
carries its own stamps under those stems.

## Calibration

A CameraInfo is read as a COLMAP camera for the pictures as published: a
`rect` topic from P (PINHOLE), zero distortion PINHOLE, `plumb_bob` OPENCV (or
FULL_OPENCV with k3), `rational_polynomial` FULL_OPENCV, equidistant /
fisheye / kannala_brandt OPENCV_FISHEYE. ROI, then binning, are applied as
image_geometry applies them, and the principal point moves by half a pixel:
ROS puts pixel centres on integers, COLMAP on halves. A picture of another size
with the same shape is scaled; another shape is not this calibration. The
camera_info is found by the topic's namespace, then by `frame_id`.

## What extraction writes

```
<dataset>/images/<topic folder>/00017.jpg     one folder per camera topic
<dataset>/sensors/images/<topic folder>.sensors
<dataset>/sensors/images/manifest.yaml        spirula sfm --manifest ...
<dataset>/tracks/images.track                 with --slam
```

A topic's folder is its path without the `image_raw` / `compressed` tail. The
sensor log (`SensorLog.h`) is text: frame times by stem, IMU and GNSS on the
camera's clock in seconds from its first frame, the lens. `telemetry_read()`
and `video_lenses()` read it as they read a video, so SfM's sensor priors and
the camera tracker need nothing new. The manifest names each topic's capture,
its camera model where it is calibrated, and the rigs.

The frame selection is a video's: one in `skip` frames, the sharpest of a
window, `--adaptive` and `--slam` plans over the group's first camera. The
pictures are read in storage order until the pending frames reach their
memory budget. Extraction then reads the remaining frames by index, reusing
recent decompressed chunks. The GUI converts its requested FPS to a stride
for each group separately. A group's timeline (`--start`/`--end`) is its first
camera's frame index over its average rate, frames over the time they span:
the median interval runs 13% slow on nuScenes' 12 Hz cameras.

## In the GUI

A dropped bag (or rosbag2 folder) is one input row, read once in the
background (`gui/BagProbe`). The preview's tabs, opening on the first:

- **Video**: the player a video file gets (`VideoBrowser` through a
  `PreviewReader`): one entry a rig (its folders joined by +) or an unwritten
  camera, the rig's pictures in as many rows as make them largest at the
  nearest stamp, each named, a strip, playback, and the part of the bag kept.
- **Sensors**: the chosen IMU and GNSS, plotted as for a video.
- **Details**: the cameras to write (the last one cannot be unticked), each
  topic's lens (its CameraInfo on hover) and rig, the calibration and rig
  switches where a written camera has either, the IMU (or odometry) and GNSS
  topics; then tables of every topic (type, count, rate, frame_id, what it
  carries), the per-topic clock offsets, the fixed tf edges, and the scan's
  notes.

Try the mask and the geometry preview read the bag too (`gui/BagFrames`), so
they need no dataset. "Which camera" lists the written topics by folder, and the
panel opens on the camera and frame the Video tab shows. Each rig keeps its own
clock: switching to a camera of another one lists that camera's frames and stays
at the same place in time. A click names its camera and frame number, and the
run seeds it on that camera's file with the nearest number (`click_seed_id`),
since a topic can lack a message where its rig's first camera has one.

Extraction is the CLI's (`app::extract_bag`). The SfM manifest takes the bag's
`sensors/<subdir|images>/manifest.yaml`: a capture per topic, its rigs and its
calibrated models.

**Each camera's model.** A camera starts as its CameraInfo's model (a
163-degree T265 fisheye under OPENCV left 44% of the frames registered, 99%
under its own OPENCV_FISHEYE). Uncalibrated, a topic or frame named fisheye,
fish_eye, t265, kannala or equidistant is OPENCV_FISHEYE (`fisheye_by_name`),
unless it says undistorted or rect; a 2:1 one named equirect, panorama,
spherical, 360 or theta is a panorama (`equirect_by_name`), unless it says
fisheye or dual (a 360 camera's two lenses side by side are 2:1 too). One that
states nothing is a plain OPENCV lens below one that states a model, and
otherwise starts as "same as above". A bag writing several cameras has a row
each under Camera / lens: the first is the input's lens, the others are kept
in `BagSelect::models` (`--topic-model` on the CLI, by topic or folder), an
empty entry being "same as above", which follows the camera above it. The row
below the bag follows its last camera; until the bag is read that is unknown,
so a row matching the bag's first is not folded into "same as above" then. A
topic switched off or on leaves each camera its lens. The fisheye border is cut
on the fisheyes alone. The Mapping table shows each
topic's CameraInfo as a factory calibration: as stated for its own model,
refitted for another; a panorama has no row. The choices are kept in the
dataset record. A camera's model change rebuilds the reconstruction, and
re-extracts the frames where that camera is followed (the first of each
rig), as does any switch above. A bag without CameraInfo (the drone-race T265
recordings) leaves the focal at 0: the track finds it, and Exact can hold one
only once typed. The match log says where each camera's focal came from
(EXIF, factory calibration, held or not, the camera track, given).

A row's Factory switch sets one topic's CameraInfo aside without turning the
bag's calibration off. The manifest camera says `factory: false`, so SfM
starts that lens from the camera track or its own search. The camera track
follows the first row: off there, the tracker searches for the lens and does
not read the rig's calibration. A bag of several tracked groups follows each
in its first camera's own model (a panorama as the sphere, as a 360 video),
not the first row's focal. On the CLI the first group takes its own model too,
unless `--slam-fisheye` or `--slam-equirect` says otherwise. On
the T265 recording with its first fisheye off, the tracker posed 1206 of 1332 frames in 2
chunks at a 317.8 px fisheye. SfM refined that lens to 286.1/285.5 px, against
285.9 in the CameraInfo, and registered 252 of 252 at 0.75 px.

The matching stage's gyro check rejects the T265 recording's flight-controller
gyro under `--slam` ("the gyro and the poses disagree"). Its stamps, scale and
handedness are right: 0.54 degrees against the finished model at zero offset.
The residual follows the turn rate (0.6 degrees below 150 deg/s, 3 above), and
neither respacing its burst-stamped samples by `seq` (800 Hz, 15% missing)
nor trapezoid integration lowers it. The orientation stage still calibrates
it from posed frames.

## Tracking a bag without CameraInfo

Without a calibration the tracker searches for the lens, as for a phone
video, and the gyro is only used once the rotations it measures agree with
it (0.6 degrees). Two faults kept that from happening on fisheye bags. A
fisheye was never tried from a long first guess: `shapeFits` admits one only
below 0.67 of the frame, and the lens checks stopped at the first scale that
failed rather than trying the next. And gyro pairs measured under the
replaced lens stayed in the fit. On UZH-FPV (a 640x480 fisheye at 30 Hz,
true focal 278 px) the lens went from rectilinear 724 px to fisheye 268 px,
the gyro from never to 0.50 degrees at the first fit, and 7 tracked
stretches to 2 (as many as with the lens given). TUM VI room1 calibrates at
the first fit (0.20 degrees, was 0.51 after 181 pairs). 15 phone clips track
exactly as before.

Not faults: a USB camera stamped on arrival leaves a 1.3-1.7 degree gyro
residual whatever the lens (a USB fisheye flown in laps), so it is tracked
without the gyro; a still start (a drone before take-off) gives the lens
search nothing, and waiting for motion instead lost more than it found. Stating the lens
(the Mapping table, or `--slam-focal`/`--slam-fisheye`) is the remedy.

A fisheye stated without a focal (`--slam-fisheye`, or a fisheye lens model,
which a fisheye-named topic starts as) limits the search and the later
lens checks to fisheye shapes. If nothing is found in 3 s, the search starts
from an equidistant lens at 0.4 of the long side. With the flag, the posed
frames and the first gyro fit changed as follows:

| Recording | Posed, with flag | Posed, without | Gyro, with | Gyro, without |
|---|---|---|---|---|
| UZH-FPV | 2251 | 2241 | 0.44 deg | 0.50 deg |
| TUM VI room1 | 2676 | 2673 | 0.20 deg | 0.20 deg |
| USB fisheye laps | 1531 | 1520 | 1.35 deg | 1.65 deg |

A rectified T265 picture (848x800, true focal 287 px) is searched to 391 px
with k1 at its 0.15 bound, and the camera track hands SfM that lens in place
of its own focal search: 189 of 198 frames against 198 without the track.
The odometry sees it (2.7-3.9 degrees against 0.41 at the true focal), but
weighing each lens trial by its misfit did not separate them over the
search's 40 keyframes (2-3 degrees at every scale).

## Cameras of different kinds

A test bag rendered from 22 s of a 360 drone clip (15 Hz, one clock): the
2:1 panorama named as one, a 90-degree pinhole with CameraInfo looking ahead,
and an uncalibrated 200-degree equidistant fisheye named as one, looking left
and 20 degrees down. Each started as its own model (OPENCV_FISHEYE, PINHOLE,
equirectangular) and the three made one rig. Extracted with `--slam` and
reconstructed: 177 of 177 registered at 0.58 px, the fisheye's focal 227.6
px against 229.2, the rig's rotations within 0.15 degrees (panorama) and 0.69
(fisheye) of how they were rendered. Fitted with the first camera's fisheye
model instead, as the panorama was before it was recognised, it placed 16 of
its 59 frames (67% in all). With the rig off each camera was followed in its
own model, the panorama as the sphere (326 of 330 frames), and the three
tracks joined: 182 of 182 at 0.54 px. From the GUI, 174 of 174 at 0.55 px,
the border cut on the fisheye alone.

## Measured

A full read, every message (Ryzen 7800X3D):

| recording | size | read |
|---|---|---|
| Oxford Spires, ROS 1 bz2 | 2.86 GB | 12.7 s |
| the same as rosbag2 sqlite | | 0.46 s (6.6 s to open) |
| TUM VI room1, ROS 1 | 2.97 GB | 0.63 s |
| MARS-LVIG, MCAP | 10 GB | 22.7 s |

A T265 drone recording (two fisheyes at 30 Hz, a 461 Hz flight-controller
IMU), extracted with `--slam` and reconstructed: 1206 of 1332 frames followed,
90 instants kept, 100% registered at 0.57 px, the rig's second lens placed to
0.06 degrees, the IMU-to-lens rotation agreeing to 0.49 degrees, and the model
in metres.

The same recording from the GUI at 2 fps without tracking: 174 of 176
registered at 0.44 px, the gyro calibrated while matching (1.66 degrees) and
the model in metres from the accelerometer (0.13%). nuScenes scene 0061 from
the GUI: two rigs of three, 261 of 261 registered, in metres from GNSS (RMS
0.67 m).
