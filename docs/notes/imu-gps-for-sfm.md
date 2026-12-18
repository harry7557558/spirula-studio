# IMU and GPS for SfM: what the cameras record, and how to use it

Written 2026-09-08. Status: **section 5 is implemented** (same day):
`src/sfm/core/Telemetry.h` reads what a video file carries and checks that
the readings look like a working sensor; `sfm_telemetry_test FILE` prints the
result; `src/sfm/map/SensorGauge.h` consumes it through `--telemetry` and the
manifest's `captures:` list, and section 5.6 records what it does and what it
measured. This note records what was found in the captures on hand and lays
out how the readings give a reconstruction its metric scale and its
orientation, and, further off, make the reconstruction itself more robust.

The reader has a background in computer vision but not necessarily in inertial
navigation, so section 3 spells out the sensor facts the later sections rely
on. Skip it if you know what a gyro bias is.

## 1. Summary

- **Every Insta360 X5 capture carries a 1 kHz gyro+accelerometer log** with a
  clean gravity norm (9.80-9.89 m/s^2 over 43 files). Its GPS log is the
  phone's position pushed over Bluetooth: 10 Hz samples, updated about once a
  second outdoors, and simply the last known fix repeated for an entire
  indoor capture. Of the 44 files with a GPS log, 12 never move, 10 more
  hold one position for minutes at a time or barely spread, and 22 pass the
  checks: all five GoPro files and 17 X5 walks of up to 2.2 km. Two files
  that were trimmed or re-muxed lost the log entirely, and eight were
  recorded with no phone connected.
- **GoPro MAX `.360` files carry the full GPMF set**: 800 Hz gyro, 200 Hz
  accelerometer, an 18 Hz GPS with a fix flag and DOP, a per-frame gravity
  vector and a per-frame fused attitude. The GPS is real and moves; one of
  five files has a single wild fix (a 50 km jump) that the DOP does not flag
  and speed-gating removes.
- **DJI Osmo 360 `.OSV` files carry a 1 kHz fused attitude quaternion and one
  accelerometer reading per frame**, plus the lens intrinsics. No raw gyro is
  written and there is no GPS.
- **The Osmo 360 II declares a new schema name (`dvtm_OQ102.proto`) but
  writes the Avata 360's `eagle4_wa530` format** — DJI picks the wire format by
  product, not by the declared name. It adds what the Osmo 360 lacks: a raw
  1 kHz gyro and accelerometer stamped on the frame clock. One of three clips
  also has a GPS log that moves (section 2.3).
- **A Kandao QooCam 3 Ultra `.mp4` carries a 0.83 to 1 kHz gyro+accelerometer
  log** and a timestamp per frame on the same clock, and from firmware 1.0.1 a
  1 Hz GPS log that moves (section 2.4, seven clips).
- **A DJI drone writes its position per frame into a `.SRT` beside the
  video**: position, both altitudes and the exposure, no IMU. Five dialects
  since 2016; the reader takes the file when the video has no GPS of its own
  (section 2.7).
- **A phone video carries no IMU, but three Android capture apps log one
  beside it** on the same clock as the frames: OpenCamera Sensors,
  VideoIMUCapture and AI Capture, the last with GPS and per-frame exposure
  (section 2.8).
- The three makers put the sensor axes in three different frames, and GoPro
  puts two of its own streams in different frames from a third. None of them
  documents the rotation from the IMU to the lens. That rotation is the one
  calibration this work needs, and section 5.1 says how to get it from the
  reconstruction itself.
- **What to build first** (section 5): gravity alignment, because it needs no
  time synchronisation and fixes the one thing `--orient` guesses; then
  metric scale from the accelerometer, which needs synchronisation and a
  moving camera; then GPS scale through the existing `--metric-gps` path,
  which needs nothing new except a way to hand it a position per frame.

## 2. What is in the files

Numbers from `sfm_telemetry_test` over every `.insv`, `.OSV` and `.360` under
the local data directory (57 files). The reader is compared against
[telemetry-parser](https://github.com/AdrianEddy/telemetry-parser) (the
Rust library behind Gyroflow) on one file of each kind: sample counts and
timestamps agree exactly; the Insta360 values agree once its rotation into
the lens frame is undone (it applies the `offset_v3` roll of 90.7 degrees to
the IMU, this reader does not); exiftool's Insta360 accelerometer values are
2.4% larger because it scales by 1000 counts per g where the file's own
`gyro_cfg_info` says 32 g over 15 bits, i.e. 1024.

### 2.1 Insta360 X5 (`.insv`)

| stream | rate | span | notes |
|---|---|---|---|
| gyro | 1000 Hz | starts ~1 s before the first frame, ends with the video | raw int16 at 2000 deg/s full scale |
| accel | 1000 Hz | same record | raw int16 at 32 g full scale; norm median 9.80-9.89 |
| GPS | 10 Hz log | wall clock | position and speed update at ~1 Hz outdoors; stale indoors |
| lens | once | | `offset_v3`: per-lens fx, fy, cx, cy, yaw, pitch, roll, k1..k3, p1, p2 |
| rolling shutter | once | | 11.9 ms readout at 4K |

The trailer sits after the MP4's last box and starts with an offsets table;
ffprobe and the demuxer never see it, which is why an edited file loses it.
The camera has no GPS receiver of its own: the log is what the phone app or
a GPS remote pushed, which explains both the 1 Hz update and the 100 percent
stale indoor logs (one file holds a single fix for 26 minutes, another two
fixes 430 m apart). The stale fix's timestamp is also stale, so on those
files the GPS clock does not even overlap the video.

**Frame:** the gyro and accelerometer are in the IMU's own frame. On the
files here gravity at rest sits along -Z with a large +X component when the
camera stands upright, which is not the lens frame. The `offset_v3` string
carries a yaw/pitch/roll per lens that telemetry-parser applies to the IMU
as the IMU-to-lens rotation; it is recorded but not applied, pending the
calibration in section 5.1.

**Time:** samples are stamped in microseconds on the camera clock, and the
metadata carries `first_frame_timestamp` on the same clock, so IMU time
relative to the first frame is a subtraction. The clip's absolute start is
the MP4 movie header's creation time, which on the X5 matches the first GPS
fix to the second; the metadata's own `creation_time` is a decimal
YYYYMMDDHHMMSS in local time and is not usable as an epoch.

**Antigravity A1** (`VID_*.insv`, one file, both lenses as two 3840² tracks)
writes the same records as an X5 at the same rates (raw int16, 2000 deg/s and
32 g full scale; GPS from the drone's own receiver, ~0.6 Hz, 100 % fix on a
119 s flight), but lays the trailer out differently: each record starts a
256 KiB slot and nothing follows it, so the offsets table is the only index
and the X5's per-record descriptors cannot be checked against it. The
`PRX_*.prx` proxy beside it (2560x1280, both circles side by side) carries the
metadata and a thumbnail but no IMU or GPS; it shares the VID file's
`first_frame_timestamp`, so `telemetry_read(path)` takes the records from
`VID_<same stamp>.insv` when that file has the same serial and first frame.
Counts and times agree with telemetry-parser on both files.

### 2.2 GoPro MAX (`.360`) and any GoPro `.mp4`

| stream | rate | frame | notes |
|---|---|---|---|
| GYRO | 800 Hz | ORIN | rad/s; the spec's HERO frame after the `ORIN` permutation |
| ACCL | 200 Hz | ORIN | m/s^2; norm median 9.80-9.91 after a 0.5 s average |
| GRAV | 30 Hz | ORIN with Y and Z swapped | unit vector, per frame |
| CORI | 30 Hz | acts on (X, Z, Y) | per-frame attitude; `conj(q)` maps sensor to world |
| GPS5 | 18 Hz | | lat, lon, alt, 2D and 3D speed; fix and DOP once per second |
| MAGN | 25 Hz | raw columns | no ORIN written |

Each 1 s payload carries its own microsecond timestamp per stream (`STMP`);
the payload's place on the video clock comes from the sample table and
`STMP` spaces the readings inside it, which is what gpmf-parser does. The
different streams' first `STMP` values differ by up to 30 ms, which is a
real offset between sensors that this anchoring discards; section 5.2 is
where it would be recovered.

**The frame finding.** GoPro's spec says `ORIN`/`MTRX` take the raw columns
into the camera frame, and the reader applies it to ACCL and GYRO. GRAV and
CORI do not live in that frame. Searching every signed axis permutation for
the one that makes GRAV agree with the averaged accelerometer gives the same
answer on three files: GRAV = (X, Z, Y) of the ORIN frame, at 3-4 degrees
median disagreement (60-97 degrees before). CORI is the same: rotating the
(X, Z, Y)-ordered accelerometer by the conjugate of CORI gives a world vector
that holds to 2-8 degrees over a whole file, and no other combination does.
A swap of two axes is a reflection, so one of the two conventions is
left-handed with respect to the image; which one is not decidable from the
sensors alone and falls to the calibration in 5.1. The reader swaps GRAV into
the ORIN frame and marks the CORI order in `Telemetry::orientation_axes`.

A fourth file agreed on both counts with no swap, which looked like a
counter-example until its gravity vector turned out to lie on the Y = Z
diagonal for the whole ride: the mount made the swap invisible.

**GPS.** Real receiver, 18 Hz, DOP typically 1.5-2.5. One file
has a single fix 50 km away with the fix flag set and DOP under 10; the
reader's implied-speed gate (over 50 m/s from where the previous position was
first reported) drops it, leaving a 1.16 km path where the raw numbers said
8866 km. Another reports an altitude below -500 m for a while. Neither stops
the file from being usable; both say the DOP is not enough of a gate on its
own.

### 2.3 DJI Osmo 360, Osmo 360 II and Avata 360 (`.OSV`), Xtra 360 (`.XTV`)

| stream | rate | notes |
|---|---|---|
| attitude | 1000 Hz | `IMU_attitude_after_fusion`, ~33 quaternions per frame, each frame also carrying the previous frame's |
| accel | 30 Hz | one reading per frame, in g (the schema says "degree"); norm median 9.80-9.85 |
| lens | once | `PanoDewarpParams` at StreamMeta `2.6` (below); the clip header's fx = 1061.6 px at 3840 is a nominal focal; 24.0 ms readout |

The `djmd` track is protobuf (`dvtm_oq101.proto`, in the telemetry-parser
tree); the second `djmd` track carries the same clip header with empty
sensor fields, and the two `dbgi` tracks are an undocumented per-frame
register dump (protobuf, `dbginfo_oq101.proto`, 2 Mbit/s) that was not
pursued. There is no raw gyro anywhere in the file; the attitude is the
camera's own fusion output. Rotating the per-frame accelerometer by the
quaternion gives a world vector steady to 2.8 degrees over a 146 s handheld
clip, so the quaternion maps sensor to world and the accelerometer shares its
frame. No GPS.

**DJI Avata 360** (`dvtm_AVATA360`) writes the same message tree with its own
field numbers; `read_dji` picks the numbers from the clip header's proto name.
Field paths below are from the djmd sample root. The GPS, altitude and
exposure rows were checked frame by frame against the SRT of a 139 s flight
(8354 frames, packet p = SRT `FrameCnt` p+1): lat/lon within 5e-7 deg,
altitudes within 1 mm, ISO and colour temperature exact, shutter within the
SRT's 1/3-stop rounding. The rate matches the sample count (557781 attitude
samples over 139.4 s is 4000 Hz).

| quantity | Osmo (`dvtm_oq101`) | Avata (`dvtm_AVATA360`) | wire, unit |
|---|---|---|---|
| IMU fusion rate | `1.10.1` | `1.8.1` | varint Hz (4000) |
| sensor fps | `1.11.1` | `1.9.1` | f32 (59.909) |
| focal | `1.8.1` | none (`1.6` is empty) | f32 px |
| accel per frame | `3.2.10.{2,3,4}` | none (`3.2.10.1` is a constant 4-byte pair) | f32 g |
| attitude | `3.3.2.1.{1,2,3,4}` | same, no offset field 4; 66-67 quaternions per frame | f32 w,x,y,z |
| GPS lat/lon | `3.4.2.1.{1 unit,2,3}` | `3.4.4.1.{2,3}`, no unit field | f64 degrees |
| abs altitude | `3.4.2.2` | `3.4.4.2` | varint mm |
| rel altitude | none | `3.4.5.1` | f32 mm, above take-off |
| GPS status | `3.4.2.3` | not known (`3.4.4.4` = 1 always); every fix is kept, so the fix fraction says nothing here | |
| ISO | none | `3.2.3.1` | f32 |
| shutter | none | `3.2.4.1` | bytes holding two varints n, d: n/d s |
| colour temperature | none | `3.2.6.1` | varint K |

`1.10.1` (int64 -555) and `1.11.1` (4207) mean something else on the Avata
and are not read. Aperture and EV are not read: both flights' SRTs carry one
constant value (f/1.9, EV 0), so no field can be told apart. No accelerometer
is written, so the report says `IMU absent` and the attitude alone gives
rotation but not up; a hover also reads `GPS not usable` (no spread), which is
the right answer. The `.LRF` proxy carries the same metadata at 30 fps; its
second attitude batch (`3.3.2.2`) is not read.

**DJI Osmo 360 II** declares `dvtm_OQ102.proto` but writes the Avata's field
numbers: DJI picks the wire format by product, not by the declared name
(telemetry-parser's `Schema::detect` routes "Osmo 360 II" and the Air to Wa530
the same way), so `read_dji` maps the declared name onto the Avata 360 layout.
Read on three clips: two handheld (25 fps, 313 frames; 59.94 fps, 121 s) and
one motorcycle-mounted (25 fps, 258 frames). The header gives IMU rate 1000
at `1.8.1` and fps at `1.9.1`; `1.10.1` (int64-328) and `1.11.1` (4810)
are not the Osmo 360's rate and fps. Additions to the Avata table:

| quantity | path | wire, unit |
|---|---|---|
| attitude batch stamp | `3.3.2.1.1`; `3.3.2.1.2` is a frame counter | varint us |
| raw batch stamp | `3.3.5.1`, equal to the attitude batch's | varint us |
| raw IMU | `3.3.5.2.{1..6}`, one row per attitude quaternion (40-41 at 25 fps) | f32 gyro rad/s x,y,z, then accel g x,y,z |

Both stamps are on the frame header's microsecond clock (`3.1.2`), 760-900 us
before the frame, so the raw rows and the quaternions share one time base.
telemetry-parser treats the stamp as the low 32 bits of that clock and unwraps
it per frame; `read_dji` does the same, though the motorcycle clip's clock
(2.47e9 us) does not reach the wrap. Rows come every 995 us, not the stated
1000 (206 frames of 40 rows and 52 of 41 on the motorcycle clip), so the
reader spaces each batch by the gap to the next stamp and falls back to the
stated rate across a missing batch. The 59.94 fps clip's 29.97 fps `.LRF`
keeps alternate batches, leaving gaps of up to 18.5 ms.

The gyro is in the attitude's body frame: a linear fit onto the body rate of
consecutive quaternions is close to identity, determinant positive. The
accelerometer rotated by the quaternion sits at -1.00 g on world z on the
motorcycle clip and -0.996 g (sigma 0.077) on the 25 fps handheld clip, so the
attitude world is z-down, as on the Avata. Lens calibration is in the same
`PanoDewarpParams` entries 3 and 4 with lens_model 8. GPS at `3.4.4.1` is
empty on both handheld clips and moves on the motorcycle clip (104 distinct
positions over a 128 m path in 10.3 s). ISO and colour temperature parse at
the Avata's fields; `3.2.4.1` is not the two-varint shutter fraction.

With the raw gyro read, the IMU-to-lens rotation comes from the gyro fit
instead of the attitude. On the motorcycle clip (static masks over the bike
and rider, eight `sfm auto` runs each) the gyro fit agrees to 0.23-0.39 deg
where it succeeds, against 1.04-1.13 deg from the attitude, but succeeds in
4 of 8 runs against 8 of 8. The handheld 25 fps clip failed the gyro fit on
both lenses. Registration and the GPS fit vary as much from run to run on one
build as between builds on this clip.

With no accelerometer nothing in the file says which way the attitude
quaternion maps, or which way is up in its world. The hand-eye fit therefore
tries both senses (the quaternion and its conjugate) and keeps the one that
agrees with the poses. The vertical is declared by the reader: for
`dvtm_AVATA360` the attitude world is z-down. That rests on one flight, where
the up it gives came out 0.23 deg from the GPS-levelled model. A carrier with
an accelerometer never takes either path, and an accelerometer-less attitude
with no declared vertical gives no up vote.

**Avata 360 lens calibration.** Sample 0's StreamMeta carries `PanoDewarpParams`
at `2.5`: 24 `DewarpParams` entries, of which only `2.5.3`
(`native_refine_far_slave`) and `2.5.4` (`native_refine_far_master`) are
filled on every clip read (entries 1-2 hold a temperature, the rest nothing).
Both djmd tracks carry the same pair. Per entry, all f32:

| field | meaning |
|---|---|
| 1, 2, 3, 4 | fx, fy, cx, cy in pixels of the 3840 x 3840 frame (fx = fy to 0.02%) |
| 5, 6, 7, 8, 15 | k1..k5: theta_d = theta (1 + k1 theta^2 + ... + k5 theta^10), r = f theta_d |
| 20 (packed, 2) | p1, p2, on the equidistant coordinates as THIN_PRISM_FISHEYE's |
| 10, 11 | width, height (3840, 3840) |
| 12, 13, 14 | yaw, pitch, roll in degrees; 26, 28 quaternions (not read) |
| 24 | lens_model, 8 on every clip read; telemetry-parser reads the slot whatever it says |
| 9 | xi: 0 here; a unified-sphere lens would state one, so the reader refuses a slot that does |
| 22, 23 | the camera body's outline, an open contour across the bottom of the frame |
| 25, 31 | temperature (C), temperature-compensation k |

k1..k5 and p are identical across the five clips read; fx, cx, cy (and the
slave's yaw) move by up to 1 px and 3 px from clip to clip, so each clip's own
header is used. Measured, on real frames:

- **k5 is a fifth radial term.** Without it the polynomial turns over at 86.9
  (master) and 90.1 deg (slave), short of the image circle; with it r(100 deg)
  = 1917 and 1920 px, the frame's half width.
- **Master is video track 0 (cam0), slave is track 1.** Against DJI Studio's
  equirect export of the same frame (one hover clip, 2200 SIFT matches per lens,
  one rotation fitted per candidate): master on track 0 0.55 px median, the
  slave's set 2.2 px; slave on track 1 1.07 px, the master's set 4.6 px. Lens
  to lens with no stitch involved (a flight at 37 m, rim overlap, 2500 and
  1700 matches): 0.88 and 0.90 px, swapped 6.2 and 8.4 px.
- **p is tangential, in that order and sign**: without it 2.0-2.2 px lens to
  lens, swapped 1.4-1.7x worse, negated 2-3x worse. A 0.5 px shift of the
  principal point is not resolved (0.55 against 0.57 px), so the pixel-centre
  convention is taken from the code: keypoints put pixel i's centre at i.

**Osmo 360 lens calibration** (added 2026-12-04). The Osmo 360 writes the
same `PanoDewarpParams` at StreamMeta `2.6`, not `2.5`: the schema goes by
product, as telemetry-parser's `Schema::detect` does, and `djmd_lenses` read
nothing on this body until then, so its tracks ran on a guessed equidistant
lens (r(93 deg) 110 px short at 3840) and an exact half turn between the
lenses. Slots filled on the clips read: 1-2, 11-12 and the ladder 13-24; the
reader takes telemetry-parser's order, rung 11 (17, 18), then 1-2, then 3-4,
and the guard or underwater pair first when `extri_lens_mode` (2.7) says so.
The master lens (yaw near 0) is on video track 1 here, the other way round
from the Avata 360 and the Osmo 360 II. Measured on two clips, SIFT matches
across the seam (rim annuli of both tracks at one instant), one rotation
fitted per binding: master on track 1 puts the stated lens-to-lens turn 0.29
and 0.47 deg from the fitted one, swapped 1.56 and 2.03 deg; an exact half
turn is 0.70 and 0.87 deg off. The stated turn (Ry(yaw) Rz(roll)
Rx(pitch - 90), camera from body, OpenCV axes) is now the rig's for every
DJI body. With it the per-frame accelerometer scales the track: gravity
votes agree to 0.2-0.6 deg (4.5 before), and a 2-minute walk's track fits a
reference model to 1.7 % of its extent (18.6 % before, its unit shrinking
x21 along the clip). `docs/notes/slam-pass.md` section 5.

**Xtra 360** (`.XTV`, added 2026-12-04, issue #466) is the Osmo 360's file
with other names: the metadata tracks are tagged `xtmd` instead of `djmd`
(also inside the trailing `camd` box), the clip header declares
`dvtm_dh2501.proto` and product "XTRA 360". The `.XRF` beside it is a one-track
2048 x 1024 proxy with the same metadata, as the `.LRF` is.
Field for field it is `dvtm_oq101` on two clips (31.6 and 57 s, 29.97 fps,
two 3840 px HEVC tracks): rate `1.10.1` 1000 Hz, fps `1.11.1`, focal
`1.8.1`, accel `3.2.10`, wrapped attitude `3.3.2.1`, lenses at StreamMeta
`2.6` with slots 1-2 and 11-24 filled, colour mode at `2.4` (19, D-Log M).
No GPS. The master lens is on track 1, as on the Osmo: by the seam method
above at four instants of one clip, master on track 1 puts the stated turn
0.22-0.48 deg from the fitted one, swapped 0.63-1.12 deg.

**Proxies** (`.LRF`, `.XRF`, read as two-lens inputs since 2026-12-04): one
2048 x 1024 H.264 track holds both lenses side by side, track 0's on the left
(OpenOSV's FORMAT.md: left slave, right master on the Osmo 360), each half its
track's picture resized. On an `.XRF` and its `.XTV`, frame i is frame i (equal
djmd capture stamps, no drift); a scale-and-shift fit on three frame pairs,
200-800 SIFT inliers per lens, gave scale 0.26667 (1024/3840) to 0.02 % and a
shift of -0.12 to -0.28 px, against -0.37 for a resize about pixel centres and
0 for one about corners. `video_lenses` resizes the factory lenses about pixel
centres, so a proxy's `cam0`/`cam1` get the original's calibration. No DJI
`.LRF` was public to check; an Avata 360 or Osmo 360 II proxy is taken to keep
track 0's lens on the left as well.

spirula's fisheye models stop at k4, so `sfm/core/LensCalibration.h` refits
the radial curve (focal free) out to the inscribed circle: at worst 1.97 px
(master) and 1.22 px (slave), and 0.98 against 0.88 px median lens to lens.
A lens folder gets it as a #119 params override only when no setting a
person gave covers it; the run prints which, and why not.

### 2.4 Kandao QooCam 3 Ultra (`.mp4`)

Added 2026-10-12, from one 106 s handheld clip (unstitched 3840x7680, firmware
V1.1.2.15); six more clips below.

| stream | rate | span | notes |
|---|---|---|---|
| gyro | 1000 Hz | starts 2.0 s before the first frame, ends 0.7 s after the last | raw int16 at 2000 deg/s full scale |
| accel | 1000 Hz | same record | raw int16 at 16 g full scale; norm median 9.77 |
| frame times | per frame | | `PTS`, microseconds on the IMU's clock |
| GPS | none in this clip | | `GPS_CAPTIME` is 0 and no `GPS` field is written; see below for clips that have one |

Two top-level boxes follow `moov`: `kfix` (what holds for the clip: model,
serial, firmware, exposure settings) and `kvar` (what varies: the logs). Both
are a little-endian u32 field count, then per field a 32-byte name, an 8-byte
type (`CHAR`, `U8`, `U32`, `U64`, `DOUBLE`, ...), a u32 element count and the
values. A log is one `U8` field holding its records. No track refers to either
box, so ffprobe and the demuxer never see them, and a file that was re-muxed
by something else can be expected to lose them as an `.insv` loses its trailer
(not tried).

`IMU` is 20-byte records: a u64 timestamp, three int16 of gyro, three of
accelerometer. The ranges are in `kvar`'s `INFO` string (`V_G_RANGE=2000
V_A_RANGE=16 V_IMU_F=6 V_IMU_MODEL=sh3001`), and the reader scales by range
over 32768. Two checks on that: the accelerometer norm comes out at 9.77
m/s^2, and the gyro's rotation angle between consecutive frames of an existing
reconstruction of the clip (186 pairs per lens) is 1.016 of the poses' at the
median. telemetry-parser divides the gyro counts by 1000 and calls the result
rad/s, which is 6 per cent smaller and gives 0.953 on the same pairs.

**Time:** every record is 1000 apart with no gap, and `PTS` holds one stamp
per frame on the same clock (39983 apart at 25.01 fps), so IMU time relative
to the first frame is a subtraction. `PTS_UNIT` is 1 here; ExifTool lists 0 as
milliseconds and 2 as nanoseconds, which the reader honours without having
seen either.

**Frame:** the IMU's own. telemetry-parser gives the 3 Ultra the orientation
`yXZ`, or `yxz` when `kfix`'s `LENS_INDEX` starts with 1; neither is applied,
for the reason `offset_v3` is not (section 5.1).

**Gyro bias.** The counts are not bias-corrected. A constant rotation fitted
between the gyro's and the poses' relative rotations over 197 consecutive
frames of one lens (0.53 s apart, 9.4 deg mean) leaves a 1.80 deg median
residual; fitting a constant bias with it gives (2.1, 2.6, -1.0) deg/s and
0.20 deg. No clock offset from -80 to +80 ms does better than 1.80, and the
`PTS` table and index over frame rate give the same numbers, so it is not
timing. `SensorPriors.h` budgets 0.03 deg/s, so on this clip the calibration
before mapping is refused ("the gyro and the poses disagree") and no rotation
prior reaches verification or registration. At 2 fps the gauge fit still
runs: up over 398 frames with the votes agreeing to 2.35 deg, accelerometer
scale at 2.2 per cent, gyro pairs to 2.71 deg where an X5 gives 0.43. At 1 fps
the bias has twice as long to act between frames and the gauge's own
calibration is refused as well, so the model gets no up and no scale from its
sensors; the reconstruction is the one a run without them builds (210 of 212
images either way).

What the gauge is worth where it runs, on frames cut from the clip with ffmpeg
(no masks), at 3 fps (662 images) and 4 fps (882): 658 and 876 register, and
the two models agree on the room. The largest plane in the points is level to
0.5 and 0.6 deg, the best wall at 4 fps is 0.5 deg off plumb, floor to ceiling
is 2.40 m in both and the camera's median height 1.30 and 1.29 m, which is
where the operator's hands hold it in the first frame. With `--sensor-gauge
none` the 3 fps model is levelled on a plane that is not the floor, 107 deg
from the IMU's up.

**Not read:** `LENS` (a 534-character hex string, the two lenses'
calibration), `ISP`, `FRAME_ISP` and the `GAINMAP`s. ExifTool also mentions an
optional magnetometer triple after the accelerometer; `V_IMU_F` is 6 in every
clip here, and a file that says anything else has its IMU left unread rather
than read at a guessed stride.

**Other models.** telemetry-parser reads the same two boxes and the same
20-byte record for the QooCam EGO and the QooCam 3, and the `INFO` string its
source quotes carries `V_A_RANGE=4`, so the range does differ between
cameras. No file from either was read here.

### 2.5 What the reader does with all this

`telemetry_read` picks the carrier by content, never by extension: SubRip
text (a DJI drone's `.SRT`, section 2.7), else the
Insta360 magic at the end of the file, else an MP4 whose sample table has a
`gpmd`, `camm` or `djmd` entry, else a top-level `kvar` box; by path, a
video with none of these takes an Android app's logs beside it (section 2.8). CAMM (Google's camera-motion track, what a
phone app such as Insta360's own or Google's Street View writes) is
implemented from the spec and covered by the synthetic test, but no file here
uses it. Every reading comes out in SI units with a time in seconds from the
first video frame.

`telemetry_check` decides whether the readings look like a sensor rather
than whether they are precise:

- coverage of the video, sample-rate regularity, monotonic time, finite values
- accelerometer norm after a 0.5 s average, against 9.81: a reading in g is
  flagged, and so is a scale that is off (this is how the 1024-vs-1000
  question above was settled)
- gyro norm median under 10 rad/s, which catches deg/s mislabelled as rad/s
- quaternion norm and step size
- cross-stream gravity: GRAV against the accelerometer, and the accelerometer
  rotated by the attitude in both senses, reporting which sense holds
- GPS: fix fraction, distinct positions, the longest time one position was
  held (over 30 s or a fifth of the clip is stale), DOP and implied-speed
  outliers, spread and path length of what is left

A sample at exactly latitude 0, longitude 0 is what a receiver without a fix
writes, and the reader drops it before any of this (`Telemetry::gps_zero`
counts them); an EXIF position of 0, 0 is not a position either
(`ExifData::gps_zero`).

`imu_usable` and `gps_usable` are the summary; the warnings say why not.

### 2.6 Looking at it

`viewer/telemetry.html` is a browser page over the same reader (compiled to
its own WASM module), for when the text report is not enough: drop files or
folders and get the GPS track over a street-level basemap in a 3D viewport
with real altitude, the attitude drawn along the track, and every stream as a
plot on a shared, scrubbable time axis. It reads a file in place through the
File API rather than buffering it, so a 4 GB capture is fine, and a
screenshot-safe toggle hides everything that says where the capture was taken.
`viewer/README.md` has the details. The GUI's dataset screen draws the same
reader's output for the selected input, on a metric map without tiles, beside
the video's frames (docs/notes/source-preview.md).

### 2.7 DJI drones: the `.SRT` beside the video

Added 2026-12-09 (`src/sfm/core/DjiSrt.h`). With "Video Subtitles" on, a DJI
drone writes `DJI_<stamp>_<n>_D.SRT` beside each video: SubRip subtitles, one
cue per frame (one per second on 2016-2017 bodies), each holding the flight
controller's position and altitudes and the exposure. There is no IMU in it.
Most current drone MP4s carry a `djmd` track as well, but its layout goes by
product and this reader knows only the 360 cameras' (section 2.3); the SRT is
the one format every DJI drone shares.

`telemetry_read(path)` reads `<stem>.SRT` (or `.srt`) beside a video that
yields no GPS of its own: the SRT's GPS, and its exposure where the video has
none. The carrier is `DJI SRT subtitles` unless the video had one; a note names
the file. A video's own GPS always wins, so an Avata 360 `.OSV` keeps its
djmd fixes. An `.SRT` given alone is read too (`sfm_telemetry_test FILE.SRT`,
the telemetry page); a film's subtitles read as empty, not as an error.

The dialects, as the two references' sample files show them (body names are
theirs):

| samples | cue text | position | altitudes | exposure |
|---|---|---|---|---|
| Phantom 4, Mavic Pro, 1 s cues | `HOME(lon,lat) 2017.08.05 14:11:51`, `GPS(lon,lat,16) BAROMETER:1.9` (or `Hb:1.9`), `ISO:100 Shutter:60 EV: Fnum:2.2` (or `TV:60`, `IR:F2.8`) | longitude first; the third value is satellites, or altitude as `12.3m` | `BAROMETER`, `Hb`: above take-off | `Shutter:60` is 1/60 s |
| Mavic Mini, Phantom 4 RTK, 1 s cues | `F/2.8, SS 30.15, ISO 260, EV -1.7, GPS (lon, lat, 17), D 221.21m, H 200.70m, H.S 0.00m/s, F.PRY (...), G.PRY (...)` | longitude first | `H`: above take-off; `H.S` m/s | `SS` is the denominator |
| Matrice 300, 1 s cues | `GPS(lat,lon,0.0M) BAROMETER:0.3M` | latitude first, told by the `M` | `BAROMETER` | none |
| Mavic 2, Mavic Air 2, Air 2S | `<font size="36">SrtCnt : 1, DiffTime : 33ms`, `[iso : 100] [shutter : 1/80.0] [fnum : 280] [ct : 5744] ... [latitude : x] [longtitude : y] [altitude: z]` | degrees; `longtitude` (sic) on a Mavic 2 | `altitude`: above sea level or above take-off, by body | f-number x100 |
| Mavic 3, Mini 5 Pro, Air 3S, Mavic 4 Pro, Avata 360, Neo, Neo 2 | `<font size="28">FrameCnt: 1, DiffTime: 33ms`, `[iso: 220] [shutter: 1/100.0] [fnum: 2.8] [ev: 0] [ct: 5555] ... [latitude: x] [longitude: y] [rel_alt: r abs_alt: a]` | degrees | `abs_alt` and `rel_alt` | literal |

Rather than a pattern per dialect, the reader strips the tags and scans each
cue for `key: value`, `key value`, `key(a, b, c)` and `F/value` items, then
looks quantities up by every name a dialect gives them. What else holds:

- A fix is at its cue's start on the video's clock: cue k is frame k-1. The
  1 s dialects start at 00:00:01. The wall-clock line is local time with no
  zone, so `unix_time` stays 0.
- 0, 0 is no fix and is dropped, as for every carrier (section 2.5). Fewer
  than four satellites in `GPS(lon,lat,n)` clears `fix`.
- A Mavic Air 2 firmware wrote radians under the degree keys (DJI_SRT_Parser's
  `deduceRadians`). When every bracketed fix is within +-pi/2 and +-pi and
  within 0.001 of the others, they are converted; in degrees that box is open
  sea in the Gulf of Guinea.
- DJI_SRT_Parser multiplies a DJI FPV's `[altitude]` by 10, which it says the
  drone writes a tenth too small. No FPV file was seen here, so that is not
  done.
- Not read: gimbal angles (`gb_yaw`/`gb_pitch`/`gb_roll`, `G.PRY`; a note
  counts the cues that have them), the aircraft's `F.PRY`, the stabiliser
  quaternions `pp_target`/`pp_current` of a Neo 2 or Avata 360, focal length
  and digital zoom.
- `--metric-gps auto` counts an SRT whose every fix has an altitude as DJI
  telemetry, `full`, as it does a djmd track. The 1 s dialects give only the
  height above take-off and get `horizontal`.
- Exposure reaches extracted frames as EXIF, aperture included: this is the
  one video source that logs an f-number (`docs/datasets.md`).

**Checked on a DJI Neo** (fw 01.00.04.00): a 9.6 s take-off clip and a 63 s
flight, 289 and 1886 frames at 29.97 fps. The cue counts equal the frame
counts and every cue starts within 1 ms of i / 29.97. The MP4's own
`dvtm_dji_neo.proto` djmd track holds the same readings at the Avata 360's
paths, except that latitude and longitude at `3.4.4.1.{2,3}` are radians.
Against it, frame by frame, the SRT's position agrees within 5e-7 deg (its six
decimals), both altitudes within 1 mm, ISO and colour temperature exactly, and
shutter within the SRT's 1/3-stop rounding. The flight passes the GPS check
(382 distinct positions, 44.6 m of path). The take-off clip does not, with a
0.2 m spread, which is the right answer. The djmd layout itself is not read.
From the flight's MP4 as `--telemetry` (188 frames at 3 fps, half size,
`sfm auto --quality medium --sequence .`), auto picks `full`, every frame
registers at 0.60 px, and the GPS scale fits to 1.6 % with all 188 cameras
within 1 m of their fixes (RMS 0.50 m); `gauge.txt` says `alt_source dji-srt`.
The extracted frames carry EXIF shutter, f-number and ISO.

Every sample in both references parses, except DJI_SRT_Parser's
`mavic_2_style.SRT`, which has no time ranges and is not SubRip; its Mini SE
sample stamps every cue 00:00:00 and yields one instant. References:
[DJI_SRT_Parser](https://github.com/JuanIrache/DJI_SRT_Parser/tree/b6ed7901b0f77dc8864eaeaf153914482bfba6da)
(`index.js`, `samples/`) and dji-drone-metadata-embedder's
[SRT_FORMATS.md](https://github.com/CallMarcus/dji-drone-metadata-embedder/blob/32e37d5c8a55c199a250536ddde6f0907af545e9/docs/SRT_FORMATS.md)
and `samples/`. Its own table puts longitude second in old `GPS(...)` lines;
the real Phantom and Mavic Pro files say otherwise.

### 2.8 Android capture apps: the logs beside a phone video

Added 2026-12-17 (`src/sfm/core/AndroidCapture.h`). A phone's own camera app
writes no IMU into its video, so research and capture apps log the sensors to
files beside it. `telemetry_read(path)` reads three of them for a video whose
container has no telemetry of its own, so SfM's `--telemetry`, the GUI's
Sensors tab, frame extraction and the SLAM pass all take them. All three stamp
samples and frames on the one boot clock (`elapsedRealtimeNanos`, which Camera2
also uses for `SENSOR_TIMESTAMP`), so every frame is timed exactly.

| app | beside the video | IMU | per frame | GPS |
|---|---|---|---|---|
| OpenCamera Sensors | a `<stamp>/` folder beside `VID_<stamp>.mp4` holding `VID_<stamp>{gyro,accel,magnetic}.csv` (`x,y,z,t_ns`) and `VID_<stamp>_imu_timestamps.csv` | the calibrated Android sensors, at the rate set in the app | a stamp | none read (one fix in the MP4's `©xyz`) |
| VideoIMUCapture | `video_meta.pb3` beside `video_recording.mp4`: `VideoCaptureData` messages, concatenated (the app's `protobuf/recording.proto`) | uncalibrated gyro and accelerometer with the phone's drift and bias estimates; the reader subtracts them | stamp, exposure, ISO, readout, focal | none |
| AI Capture | `camera_0.mp4`, `camera_0_frames.csv`, `camera_0_captures.csv`, `sensors.csv`, `location.csv`, `capture_info.json`, `capture_results.json` | whichever sensors the session turned on, all in `sensors.csv` | stamp; from the capture result: exposure, ISO, aperture, rolling-shutter skew, crop, factory intrinsics | `location.csv`: fused fixes at 1 Hz with their accuracy |

What holds:

- Frames are paired with the MP4's own samples, not with i / fps:
  - OpenCamera Sensors writes 1 to 3 more stamps than the video has frames,
    all at the start. The reader picks the shift under which the stamps keep
    the video's frame spacing; each frame's jitter is what identifies it.
  - VideoIMUCapture numbers a record by the sample the encoder wrote it as;
    the MP4 has a frame or two without a record at either end.
  - AI Capture's `frames.csv` has one row per sample, stamped on
    `System.nanoTime`. `capture_results.json`'s `clock.meanDifferenceNanos`
    moves it onto the sensors' clock to about 1 us. If the clocks differ and
    the offset is missing or fails to align the logs, the reader skips the sidecars.
  - OpenCamera Sensors and VideoIMUCapture need frame stamps within 2 ms of
    the video timing, allowing up to two missing matches or 5% of the clip,
    whichever is greater. A pairing with remaining outliers adds a note.
- AI Capture's `Sensor` column is a run id. `capture_info.json` names each
  run under `sensor.captureConfig.sensors` (`LSM6DSO Gyroscope@4#1`), with the
  Android sensor type after the `@`. The reader takes:
  - the calibrated gyro (type 4), else the uncalibrated one less its drift
    (16); the same for the accelerometer (1, else 35) and the magnetometer
    (2, else 14);
  - the game rotation vector (15), else the rotation vector (11), as a
    sensor-to-world attitude in a z-up world;
  - nothing else: gravity, linear acceleration, the old orientation sensor
    and screen orientation are derived from the others or say nothing new.
- Every log is in the phone's axes: x right, y up, z out of the screen in
  the portrait the phone is built for. The rotation into the lens is fitted
  from the reconstruction (section 5.1), as for every carrier. AI Capture
  stores a portrait video landscape with no rotation tag, which changes only
  that rotation.
- Exposure is shutter and ISO per frame (for AI Capture,
  `SENSOR_SENSITIVITY` times `CONTROL_POST_RAW_SENSITIVITY_BOOST` / 100, plus
  the aperture). Frame extraction writes it as EXIF, as it does for any
  carrier.
- Focal: VideoIMUCapture's intrinsics are already in video pixels. AI
  Capture's `LENS_INTRINSIC_CALIBRATION` is on the active array, so the
  reader scales it by how the video crops `SCALER_CROP_REGION` (3000 px on a
  4000x3000 array is 1440 px in 1920x1080). Its principal point and
  distortion were zero on the phone tried, so only the focal is used.
- Not read: OpenCamera Sensors' `_recsync_*` stamps and its JPEG every 60th
  frame; VideoIMUCapture's OIS samples and focus; AI Capture's focus
  distance and `camera_0_requests.csv`. A plain OpenCamera MP4 holds only the
  one `©xyz` location.
- The telemetry page (section 2.6) reads each file on its own, so it shows
  none of these.
- In the GUI, a VideoIMUCapture or AI Capture session folder dropped or
  picked stands for its video (`sfm/core/AndroidSession.h`), named after the
  folder; so does a folder of sessions with no photos in it.
- A note says when optical or electronic stabilisation was on: the picture
  then turns less than the phone does.

**Checked on a Samsung S21 FE** (Android 12, LSM6DSO), the same walk around a
statue with each app, 30-35 s per clip. Frame times agree with a separate
derivation from the raw files to 1 us. The frames found for OpenCamera
Sensors' extra stamps (1 to 3) and VideoIMUCapture's numbering are the ones
the stamps' jitter picks. For every 10th frame at half size
(`sfm auto --quality medium --sequence . --telemetry VIDEO`):

| clip | registered | IMU clock | gyro pairs | scale: accelerometer / GPS |
|---|---|---|---|---|
| OpenCamera Sensors, 408 Hz | 99/99, 0.34 px | 16.6 ms | 0.20 deg | 1.005 (2.5 %) / - |
| VideoIMUCapture, 102 Hz | 99/99, 0.35 px | -6.1 ms | 0.20 deg | 1.227 (2.1 %) / - |
| AI Capture, 204 Hz, OIS off | 93/93, 0.36 px | 2.6 ms | 0.20 deg | 1.332 (2.0 %) / 1.273 (8.0 %) |
| AI Capture, 204 Hz, OIS on | 103/103, 0.69 px | not found | 1.30 deg | 3.822 (4.4 %) / 3.721 (5.8 %) |

The scales are in each model's own units, so only the two on one row compare;
they agree within their uncertainty. AI Capture's frames stand sideways, which
the sign rule in section 5.6 has to allow for. With OIS on, the camera's rotation
between frames matches the integrated gyro to 0.35 deg RMS, against 0.04 to
0.05 deg for the other clips: the lens moves against the shake, and the clock
fit finds no offset.

## 3. Background: what the sensors measure

**A gyroscope** measures angular velocity of the body it is bolted to, in its
own axes, in rad/s. Integrating it gives orientation change, and the
integration drifts: every MEMS gyro has a **bias** (a constant offset of
order 0.01-0.1 deg/s that changes slowly with temperature) that integrates
into a linearly growing heading error, plus white noise that integrates into
a random walk. Over a second the drift is negligible; over a minute it is a
few degrees; over a capture it is not usable on its own. The camera makers
fuse the gyro with the accelerometer to hold roll and pitch (GoPro's CORI,
DJI's attitude); yaw has nothing to correct it and drifts.

**An accelerometer** measures **specific force**: acceleration minus gravity,
in body axes. At rest it reads +g pointing up (the reaction to gravity), so
its low-frequency content is the direction of "down" in the sensor's frame,
which is what sections 4 and 5 use. Its high-frequency content is real motion
plus vibration; on the MAX bike ride the raw norm had a median of 12.6 m/s^2
and a 0.5 s average brought it to 9.9. The accelerometer also has a bias (of
order 0.01-0.05 m/s^2) and a scale error (of order 0.1-1 percent); both
matter for double integration and neither matters for finding "down".

**Double integration** of the accelerometer gives position and is the thing
people expect to work and it does not: a 0.02 m/s^2 bias becomes 0.01 m after
1 s, 1 m after 10 s and 36 m after 60 s. Every usable inertial pipeline
therefore either integrates only over short windows between images (this is
**pre-integration**, section 5.2) or fuses with something that observes
position (GPS, or the images themselves).

**Scale from an IMU** comes from the fact that the accelerometer is metric:
if the cameras moved 1 m in the reconstruction's units and the integrated
accelerometer says 0.5 m, the reconstruction's unit is 0.5 m. This needs the
camera to actually accelerate: a camera moving at constant velocity, or not
at all, gives the accelerometer nothing to say beyond gravity. Handheld and
walking captures accelerate constantly (a walking step is a 1-2 m/s^2 event
at 2 Hz) and are the good case; a smooth dolly or a gimbal on a vehicle is
the bad one.

**GPS** gives position on the Earth to a few metres (consumer receivers, open
sky; the MAX reports a DOP around 2, which with a typical 3-5 m range error
means 6-10 m horizontal), updated at 1-18 Hz. Altitude is the worst
component, two to three times the horizontal error, which is why the existing
`--metric-gps horizontal` exists (D75). GPS error is **correlated** over
seconds to minutes (the same satellites, the same atmosphere), so consecutive
fixes agree with each other far better than with the truth; a fit's residual
under-states its error, which `MetricGauge.h` already records at 3.9-4.5x.

**Time synchronisation.** The IMU and the video run on the same clock inside
the camera, but the reading that corresponds to a frame is not at that
frame's timestamp: the exposure is spread over the readout (12-24 ms here),
the sensor pipeline has latency, and each stream has its own offset (30 ms
between GoPro streams in section 2.2). For gravity alignment a 30 ms error is
nothing (the camera turns less than a degree in that time). For scale from
pre-integration it matters: 30 ms at a walking pace's 1.5 m/s^2 is 2 mm of
position error per step, small, but the same offset applied to a rotating
camera moves where the accelerometer's gravity component lands, and that is
the limiting term. The standard fix is to estimate the offset as one more
parameter (Qin and Shen, "Online temporal calibration for monocular VIO",
2018), which section 5.2 includes.

**Frames and extrinsics.** Three frames matter: the IMU's, the lens's, and
the world's. IMU-to-lens is a fixed rotation (and a translation of a few
centimetres that only matters for pre-integration at high angular rates); it
is what none of the makers document in a usable form and what section 5.1
calibrates. World is whatever gravity and, if GPS is present, north define.
A right-handed/left-handed mismatch, which section 2.2 found between GoPro's
own streams, cannot be fixed by any rotation and has to be resolved once per
camera model.

## 4. What the reconstruction needs, and what each sensor can give

`spirula sfm` today writes a model in an arbitrary gauge and then fixes it
one of two ways: `--orient` (default) makes the mean camera up axis +Z and
the scene unit-sized, a statistical guess about how the camera was held; or
`--metric-gps` / `--metric-positions` fit a Sim(3) from camera centres to
reference positions (`map/MetricGauge.h`, D74/D75). What is missing:

| want | source | needs sync | needs a moving camera | what it replaces |
|---|---|---|---|---|
| **up** (2 DOF: roll and pitch of the world) | accelerometer average, or GRAV/attitude | no | no | the `--orient` guess, which fails on a capture tilted on purpose or carried upside down |
| **heading** (1 DOF: yaw) | GPS track, magnetometer, CORI on cameras that init to north | loose | GPS: yes | nothing today |
| **scale** (1 DOF) | GPS over a path, or accelerometer pre-integration | GPS: loose; IMU: tight | yes | `--metric-positions` from an outside source |
| **place** (3 DOF) | GPS | loose | no | `--metric-gps` |

Everything in the table is a **gauge** fix: it changes how the finished model
is written, not how it is built, and it plugs into the point where
`Orient.h` and `MetricGauge.h` already act. That is the low-risk half. The
high-risk half, using the sensors to change what the mapper does, is section
6 and is out of the present scope.

## 5. Metric scale and orientation: the approaches, in build order

### 5.1 Gravity alignment (up), and the IMU-to-lens calibration it needs

**What it does.** Replaces `--orient`'s "mean camera up" with "measured
down". For each registered frame, take the gravity direction in the IMU
frame (the accelerometer averaged over the half-second around the frame; or
GRAV; or the attitude's third column), rotate it into the lens frame with
the calibrated extrinsic `R_ci`, and into the world with the frame's pose
`R_wc`. Every frame now votes for the world's down direction; the votes
should agree to a degree or two, and their mean is the axis `Orient.h`
rotates to -Z. Frames whose vote is far from the consensus are frames whose
pose is wrong, which is a free registration audit.

**What it costs.** No time synchronisation to speak of (a 30 ms error is
under a degree of camera rotation), no requirement on motion, one extrinsic
rotation per camera model. It works on a single frame in principle and on
the whole model in practice.

**The calibration.** `R_ci` is unknown for every camera here. It is
observable from any reconstruction of a capture that was not held level:
with `g_i(k)` the gravity vector in the IMU frame at frame k and `R_wc(k)`
the frame's pose, `R_wc(k) R_ci g_i(k)` must be one constant vector for all
k. That is an orthogonal Procrustes problem in `R_ci` once the constant is
eliminated (pairs of frames: `R_wc(j) R_ci g_i(j) = R_wc(k) R_ci g_i(k)`), and
a handful of frames with different roll and pitch solve it; a capture that
also revisits the same orientations lets a left-handed hypothesis be told
from a right-handed one because only one of them fits with a proper rotation.
Do it once per model on a capture chosen for it (tilt the camera every way
for a minute), store the result keyed on the camera model string the file
carries ("Insta360 X5", "GoPro Max", "Osmo 360"), and ship it. The Insta360
`offset_v3` yaw/pitch/roll and telemetry-parser's per-model axis tables are
starting guesses to be verified, not answers.

**Where it lands.** `map/Orient.h`: `uprightTransform` takes an optional
per-image down vector; the manifest (`sfm/core/Manifest.h` already reserves
the slot) carries one per image, computed at extraction time from the
telemetry and the frame's source index (the frame files are named by that
index, `%05d`, so the time is index over fps). The extraction side is
`app/FrameExtract.cpp` and its ffmpeg fallback, both of which know the
source index of every frame they write.

**Expected accuracy.** The accelerometer's low-pass direction on the X5
holds to about a degree over a step; averaged over hundreds of frames the
world's up should be good to well under a degree, against the several
degrees a mean-camera-up guess is off on any capture that looks up or down a
lot.

### 5.2 Metric scale from the accelerometer (IMU pre-integration)

**What it does.** Between consecutive registered frames j and k, integrate
the gyro to get the rotation `ΔR`, then integrate the accelerometer, rotated
by the running gyro orientation, twice to get `Δv` and `Δp` in the frame of
j, with gravity subtracted. This is the pre-integration of Forster et al.
("On-manifold preintegration for real-time visual-inertial odometry", 2017),
and its point is that `Δp` depends only on the IMU readings between the two
frames plus the biases, not on the absolute pose, so it can be computed once
and reused while the poses and the scale are being solved.

With the reconstruction's poses `(R_wc(k), p_wc(k))` in unknown units and
the lens-IMU extrinsics, the relation for every pair is

    s (p(k) - p(j)) = R(j) Δp_jk + v(j) Δt + 0.5 g Δt^2

with `s` the scale, `v(j)` the velocity at frame j and `g` gravity in the
world frame, all unknown, all linear. Stacking every consecutive pair gives a
linear least squares problem in `s`, the velocities and `g` (Mur-Artal and
Tardós, "Visual-inertial monocular SLAM with map reuse", 2017, section IV),
which also yields the gyro bias from the rotation residuals and, with a second
pass, the accelerometer bias. Gravity comes out of it too, so 5.1 is
subsumed, but 5.1 is worth having on its own because it works where this
does not.

**What it costs.**
- Time synchronisation to a few milliseconds, or the offset as an unknown:
  add `t_d` and linearise (Qin and Shen 2018). The Insta360 and DJI files
  stamp the IMU on the video clock; GoPro's 30 ms inter-stream offset is the
  kind of thing this absorbs.
- Rolling shutter: a frame's pose is the pose at mid-readout, which the
  readout time in the file (12-24 ms) places.
- Motion: the camera must accelerate. Walking captures are fine; a smooth
  pan from a fixed spot has no baseline and no scale to recover and the
  linear system says so through its conditioning, which must be reported
  the way `MetricGauge.h` reports collinearity, not silently accepted.
- A raw gyro. The DJI writes none, and the fused attitude stands in for the
  rotation part (it is the camera's own gyro integration with gravity
  correction), which leaves no gyro bias to estimate. `SensorTimeline`
  pre-integrates from it directly at the accelerometer's own instants.
- A sample rate the position integral can live with. A per-frame
  accelerometer aliases the vibration a 1 kHz stream resolves and integrates
  away, and that noise lands in the *regressor*: 0.06 (m/s^2)/sqrt(Hz) on
  the DJI, which over 1 s pairs attenuates the fitted 1/s by 10 per cent.
  The noise density is measured per capture from the second differences of
  the accelerometer, and its own contribution to the normal matrix is taken
  back out (corrected least squares) in both the closed form and the joint
  solve. Decimating an X5 log to 30 Hz is the check: the attenuation is 0.83
  per cent measured against the full-rate answer, 0.86 predicted.
- Frame rate: the pair spacing in a dataset is 2-10 fps after extraction,
  and pre-integration over 0.1-0.5 s is well inside where biases are
  harmless. Extraction keeps the source index so the exact interval is known.

**Expected accuracy.** VIO literature reports 1-3 percent scale error from
initialisation windows of a few seconds; over a whole capture with hundreds
of pairs it should be under one percent when the motion is good, and the
residuals say when it is not. GPS over a 100 m walk gives 0.2 percent (the
number in the README) but only outdoors and only with a real receiver, so
the two are complementary: IMU scale for every indoor X5 capture, GPS scale
for the outdoor ones as a check.

**Where it lands.** A new `map/InertialGauge.h` next to `MetricGauge.h`,
producing the same `Sim3` and the same "refused with a reason" contract; the
pre-integration itself is a self-contained header on `Telemetry.h`'s types.
Nothing in the mapper changes.

### 5.3 Metric scale and place from GPS, through what exists

`--metric-gps` already reads per-image EXIF GPS and fits a Sim(3) with
LO-RANSAC. Video frames have no EXIF, so the change is a way to hand the
fit a position per image from the telemetry: interpolate the GPS log at each
frame's time and write it into the manifest, and let `MetricGauge.h` do what
it does. Two things learned here should go in with it:

- The reader's `gps_usable` and its outlier gate should decide whether to
  offer a fix at all; the stale-fix X5 logs would otherwise put every frame
  at one point, which the existing spread gate refuses, but the two-point
  lobby file would pass the spread gate with a nonsense scale.
- The 1 Hz update behind the 10 Hz log means a position is up to a second
  old; at walking pace that is 1.5 m, on the order of the receiver's own
  error, and interpolating between distinct positions (by their first
  appearance) rather than between samples halves it.

`horizontal` should stay the default for the same reason as before
(D75); with 5.1 giving the vertical from gravity, the GPS never needs to.

### 5.4 Heading (which way is north)

Gravity fixes two of the three orientation degrees of freedom; the last, yaw,
needs a direction reference. Options, none urgent:

- **GPS track** over a walk: the direction of travel, which the GPS speed
  and track fields (both recorded by the X5 log and the MAX) or the fitted
  Sim(3) from 5.3 give. Free once 5.3 exists.
- **Magnetometer**: GoPro writes MAGN at 25 Hz. A magnetometer inside a
  camera next to a motor and a battery reads the camera as much as the
  Earth, and needs a hard/soft-iron calibration; a project that does not
  need true north should not start here.
- **CORI**: GoPro's attitude has a yaw origin that is either the start of the
  clip or north depending on the model and firmware; not verified here.

For splatting, heading only matters when a model has to sit in a map; the
GPS route is the one to take then.

### 5.5 Which to build

1. **5.1** first: smallest, no sync, no motion requirement, fixes a real
   weakness, and the calibration step it needs is the same one 5.2 needs.
2. **5.3** second, because it is plumbing on an existing path, and because
   the outdoor X5 walks and every MAX file get a metric scale from it that
   5.2 can then be validated against.
3. **5.2** third, for the indoor captures, which are most of them.

### 5.6 What was built, and what it measured

The three of 5.1-5.3 shipped together as one estimator rather than three
passes, because they share the calibration and the same unknowns:

- `core/SensorTimeline.h` answers time-indexed queries over one file's
  telemetry: the IMU rotation between two instants (from the gyro, or from the
  fused attitude where there is no gyro), the up direction at an instant (the
  specific force averaged over half a second after each sample is de-rotated
  into the frame at that instant), a pre-integration over an interval
  (`core/Preintegration.h`, Forster et al. with first-order bias Jacobians),
  and the GPS position at an instant, interpolated between the first
  appearances of distinct fixes. Frame time is the source frame index in the
  stem over the file's frame rate, plus half the readout.
- `map/ImuExtrinsic.h` calibrates the IMU-to-lens rotation per camera group
  from the reconstruction: the hand-eye constraint `A X = X B` between the
  poses' relative rotations and the gyro's, and the gravity-pair constraint
  `R_j^T X g_j = R_k^T X g_k`, are both linear in the nine entries of `X`; the
  null vector of the stacked system, projected onto the orthogonal matrices,
  is the answer. Two things the note above got wrong: the constraints cannot
  tell `X` from `-X`, so handedness is not observable from them alone (the
  sign is settled by the images' up axis, then by the sign of the
  accelerometer scale, which must be positive); and a left-handed sensor frame
  needs the gyro integrated with the opposite sign, so the two signs are run
  as hypotheses and compared on the gyro pairs' residual in degrees. The
  images' up settles it only when the frames stand within 60 deg of upright
  or upside down on average. Frames held sideways (a phone's portrait video
  stored landscape) or a lens looking straight down leave that up horizontal,
  and the old rule then picked a side at random: half the time a mirrored `X`
  with up turned over, which a camera that only pans carried into the
  finished model. Such frames take the IMU's handedness instead: `X` proper
  for a right-handed IMU, improper for a gyro that fit integrated negated
  (`settleExtrinsicSign`). The IMU
  clock offset against the video is searched for first, on the rotation angle
  between consecutive frames, which is invariant to `X`.
- `map/SensorGauge.h` puts it together: up as the robust mean of the frames'
  votes; scale from the accelerometer through the velocity-free triple form
  of Mur-Artal and Tardos, solved linearly together with both biases (on a
  gentle walk the bias error is as large as the position signal, so scale
  alone comes out 50 percent wrong); scale, heading and place from the GPS
  through `fitMetricGauge` in horizontal mode; then one Levenberg-Marquardt
  solve over the Sim(3), the biases, a lever arm and an extrinsic increment
  per group, with Huber weights, numerical Jacobians and a per-family sigma
  taken from the closed forms' residuals. Two scale sources combine by
  information; beyond three sigma of disagreement the more certain one wins
  and the run says so.

Measured on a 118 s Insta360 X5 walk (231 frames, two lenses, 1 fps):
0.26 s for the whole fit; IMU clock offset -14.6 ms; the extrinsic from 114
frames with the gyro pairs agreeing to 0.43 deg; up votes agreeing to 4.9
deg median with 24 of 231 outliers over 10 deg; accelerometer scale 7.30 at
0.3 percent with the solved gravity at 9.83 m/s^2 and 0.3 deg from up; GPS
scale 6.32 at 19 percent (the phone's fix, 146 of 195 within 5 m), so the
joint answer 7.42 is the IMU's. The two lenses' centres in the metric model
sit 2.9 cm apart at the same source index, which is the camera body. The
cameras' mean up axis came out 11 deg from the IMU's, which is the error
`--orient` was making on this capture.

On a 146 s DJI Osmo 360 clip (292 frames, two lenses, 1 fps, attitude and
a 30 Hz accelerometer, no gyro, no GPS): the extrinsic from the attitude
agrees to 0.20 deg on the rotation pairs and 1.0 deg on the gravity votes,
and the 292 up votes agree to 0.23 deg with no outlier. The two lenses'
accelerometer scales, fitted separately, are 31.01 and 30.93 at 1.5 per cent
each (0.27 per cent apart) with the solved gravity at 9.83 m/s^2 and 0.0 deg
from up; the joint solve, with each lens's IMU lever arm free, ends at 28.91
at 1.1 per cent. The levers come out 4.7 and 4.3 cm and place the IMU within
1.4 cm of one point, which is a camera body 2.1 cm across; that lever is
worth 6.6 per cent of the scale here. Nothing outside the capture measures
it: the camera sits 1.9 m over the ground on a stick above the operator's
head, and 94.6 m of path over 146 s is the stroll the video shows.

On a GoPro MAX handheld walk (78 s, ten seam-free views per
frame at 2 fps, 1237 of 1550 registered): every view calibrates with the
gyro pairs agreeing to 0.2 deg; the IMU clock is 11 ms off the video from
1077 pairs; up over 1237 votes agrees to 3.1 deg. This capture is what found
the regression direction: the ten views' centres scatter 5 cm about their
frame's mean (the mapper places each view on its own), the second difference
of position over half a second is about 6 cm, and a slope fitted with that
noise in the regressor came out 10-50 percent low per view. Fitting the
INVERSE scale with the centres as the response (the pre-integrated prediction
is the precise side) put every view at 1.02-1.09 of the GPS scale, combined
1.046 at 0.7 percent against the GPS's 1.000 at 0.3 percent (18 Hz receiver,
1237 of 1237 within 5 m, 1.6 m RMS). The remaining 4.6 percent is flagged as
a disagreement and the GPS wins; whether it is the stick's vibration (8 m/s^2
RMS on the accelerometer) coupling into the 200 Hz accelerometer's
integration, or the receiver, is open.

On a GoPro MAX bike ride (11 m/s, 2 fps) the reconstruction
itself collapses into single-lens fragments whose centres sit on two points,
so the GPS fit is refused on every fragment and the calibration is
yaw-degenerate (the ride turns about the vertical only): up is still taken,
the accelerometer scale is withheld, and the handedness flag is not reported
because the two gyro signs cannot be told apart there. That case is what
added the `degenerate` path.

Synthetic coverage (`sfm_sensor_gauge_test`): IMU + GPS, IMU alone, a stale
GPS with mirrored IMU axes and a 37 ms clock offset (recovered to 41 ms), a
camera that only pans (up, no scale), the same with its frames held sideways
(a proper extrinsic), a camera that never moves (declined),
GPS alone. Scale within 0.05 percent, up within 0.35 deg, the extrinsic
within 0.25 deg.

### 5.7 What the result says about itself

The fit is worth nothing to a viewer that cannot tell it happened. Every
written model now carries `sparse/N/gauge.txt` — `oriented`, `metric`, and
which source settled each — and the same two bits travel in the progress
snapshot the GUI draws while a run is going (`model.bin` version 3).

Two things read it. The dataset parsers fill `ParsedDataset::gauge_oriented`
/ `gauge_metric`, and the viewport uses the first to default its **auto-level**
switch off: the parsers rotate every dataset so the mean camera up axis
becomes +Z, which on the X5 walk is 11.4 deg from the IMU's answer, and that
rotation is what turntable and first-person navigation orbit about. The switch
is offered wherever the rotation is not the identity, and undoes only that
rotation — an `applied_transform` a file came with is left alone. Next to it
sits the **center** menu, which picks what the view orbits about (camera
position median by default; `src/data/SceneCenter.h`) and moves only the
camera. All three viewers offer it: the native viewport reads the table off
`ViewerRenderConfig`, and the browser clients ask for it — `/scene` for the
training viewer, `ssv_ds_fit_sphere` for the standalone one. The second bit
puts the grid's cell size on screen as a length, so a metric model can be
measured by looking at it.

The GUI also stopped hiding the inputs. Each video row says whether the file
carries IMU, GPS, both or nothing (read on its own thread, `TelemetryProbe`),
each photo folder says how many of its files have an EXIF position, and a
**Sensors** block under Advanced holds both controls: `--sensor-gauge` for the
video track and `--metric-gps` for the photographs.

## 6. Improving the reconstruction itself

**Implemented 2026-09-25** as `docs/notes/sensor-priors.md`: the first,
second, fourth and fifth items below, plus the accelerometer's scale as a
bundle-adjustment factor. The list is kept as the plan it was; the third item
(full visual-inertial BA with velocity states) and the sixth are still open.

- **Gyro-predicted relative rotation for pair verification and seeding.**
  Two frames a second apart have a relative rotation the gyro knows to a
  fraction of a degree. Handing it to the two-view estimator turns the
  5-point essential problem into a 2-point translation-only one (Kneip et
  al., "Robust real-time visual odometry with a single camera and an IMU",
  2011), which is faster, needs far fewer inliers, and cannot pick the wrong
  rotation on a scene of repeated texture. This is the cheapest robustness
  gain available: it touches `geometry/Essential.h` and the verification
  worker, and nothing in BA.
- **Rotation priors in bundle adjustment.** A residual per consecutive pair
  penalising the difference between the BA relative rotation and the gyro's,
  weighted by the gyro's noise over that interval. Holds a sequence together
  across textureless stretches and fixes drift-free the thing monocular BA
  drifts on. Needs the residual type `sfm-rig-constraints.md` item 3
  describes, and the same pair-Schur ownership care.
- **Full visual-inertial BA** with pre-integrated IMU factors between every
  consecutive frame (velocity and bias states per frame): the VINS/ORB-SLAM3
  formulation. Gives metric scale and gravity inside the optimisation rather
  than after it, and makes a sequence survive frames with no features at all.
  It is a different solver (per-frame velocity and bias columns, IMU factors
  with their own Jacobians) and belongs after `sfm-port-plan.md` §9's
  constant-parameter masks.
- **GPS in pair selection.** Frames within 20 m of each other are candidate
  pairs regardless of appearance, which is loop closure for free on an
  outdoor walk; the pair-selection stage already has a shortlist mechanism
  to union into.
- **GPS as a weak position prior in BA.** A residual per frame with a
  covariance of the receiver's error, which removes the long-baseline drift
  of a kilometre-long sequence. The correlated-error caveat applies twice
  over here: a prior that trusts consecutive fixes' agreement will pull the
  model into the receiver's slow wander.
- **Dual-fisheye rig timing.** The rig note's caveat about the two `.insv`
  tracks choosing frames tens of milliseconds apart is exactly what the
  telemetry can resolve: the IMU gives the rotation between the two chosen
  instants, so the rig constraint can be applied with the offset compensated
  instead of declined.

## 7. Open questions

- The IMU-to-lens rotation for each camera model (5.1's calibration). Until
  measured, every frame-dependent claim above is a plan.
- Whether GoPro's CORI yaw origin is north on the MAX (5.4).
- What the DJI `dbgi` track holds; if it is the raw IMU, 5.2 becomes
  available on the Osmo 360.
- Whether the X5's `gyro_timestamp` field (1.6 ms on the sample file) is the
  IMU-to-frame offset the synchronisation needs, or something else.
