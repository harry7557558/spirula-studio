# The SLAM pass: following the camera before reconstructing

Written 2026-11-27, revised 2026-12-03. Status: **implemented, off by default**, set per
video ("SLAM" under "Frames to keep" on the dataset screen, `spirula sam extract
--slam`). This note is the design, what each part measured, and what is still open.

## 1. What it is for

A capture walked through a large place -- every room of a building, a trail,
a tunnel -- is a long video whose frames mostly look like other frames taken
somewhere else. Reconstruction from extracted frames alone has two problems
with it:

- **Which frames.** A fixed rate keeps too many where the camera stood and
  too few where it rushed. "Adapt to motion" redistributes a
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

**A video cut from a longer recording** keeps the whole of its sensor log. One
5.7-minute `.insv` carries 664 s of gyro and 19,910 frame stamps for 10,222
frames: its first frame is the log's sixtieth. The fit above looks a fifth of
a second either way, found nothing, and the file tracked as images alone --
no gyro, no metres, a track the reconstruction then had to take on trust.
Where the log outlasts the video by a second or more
(`TrackerOptions::video_seconds`) the whole of it is now searched for the
place the keyframes' turns fit (`estimateTimeOffsetFrom`, `ahead`): once, at a
hundred turn pairs, taken only if the best place fits to a degree and three
times better than any other a second or more away. That clip: 1.994 s,
rotations to 0.20 degrees, scale 0.4 %. The offset is written to the track
(`imu`), and the reconstruction starts its own sensor log there
(`trackClockOffset`), where its own fit also reaches only a fifth of a second.

It also showed that the frames the accelerometer is read between were spaced
on two clocks at once -- 0.18 s plus the offset -- which is nothing at 20 ms
and no frames at all at two seconds. Spaced on one, two of the seven
regression files moved: an X4's metres by 1.9 % (its offset is -20 ms), an
unscaled clip by 3 cm.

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
(and so not firm); `sfm_slam_test` walks a track whose unit grows twentyfold.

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

### Images alone

A video with no IMU -- a phone clip, most of what people have -- has nothing
but the map to carry it across a pan, a smeared second or a wall that fills
the frame. Tracked as above, eight hand-held clips of five to ten minutes
came out in up to 117 chunks, and where the lens search missed (section 5)
one never started at all. Five things changed that -- the wider radius
wherever a single lens was guessed, the rest only where no IMU was read --
and the tracks of seven 360 and IMU files are the same to the byte:

- **The chunk stays open** when the map stops posing frames. The turn is
  then read from the features alone (the rotation most of them agree on
  since the last keyframe), or, where a smear left too few, from the one
  shift that lays the whole of the last picture on this one (`coarseShift`,
  on the coarsest pyramid level, then refined). The camera is held where it
  was. A keyframe that only turned is taken when the last one's view has
  gone, so there is always something to detect from; it places no point,
  because where it stood is assumed, not measured.
- **The map is found again** where it can be: by the points still followed,
  or by the last well-posed frame's picture -- its features carried into the
  new frame from one shift of the whole picture, then posed against the map.
  That is what recovers a hand across the lens or a few blurred frames. Four
  dozen older such frames are kept too, one each time the camera has turned
  12 degrees or two seconds have passed, and the two that look nearest the
  way the camera now does are tried the same way: a pan back to where it
  looked a minute ago finds that map, in that map's scale.
- **Otherwise a map is started again** once the camera has moved: the same
  two-view start a chunk begins with. Its scale is the one thing two views
  cannot say. Where it can be *read* -- from where the old keyframes saw the
  same features, when that is decisive, or from the old map's points still
  in view when eight of them agree -- the new map is laid in place at that
  scale. Where it cannot, it is laid in place at a guess. Either way the
  chunk goes on as a path in **pieces**, the track saying which map posed
  each frame (`TrackedFrame::piece`); whether the pieces are one path is
  decided when the chunk closes (below). **The chunk ends** as it is
  followed only where the pictures themselves stop saying how the camera
  turned, thirty frames running (`Tracker::abandon`): then nothing ties what
  comes after to what came before. The new one is drawn where the camera
  was held, facing as it turned -- for the picture's sake, and nothing
  downstream reads it so. A start must show four inlier radii of parallax,
  as wide as the frame's are just then: under that, a smeared pan passes for
  a camera that moved.
- **The inlier radius follows the picture.** A searched lens is a pinhole to
  a few pixels at best and sits behind a rolling shutter: 2.5 px, not 1.5,
  and up to three times that as the picture's own motion passes 8 px a frame.
  Losses on these clips sat at the fastest 1-10 % of the motion (a median of
  21 px a frame where the map was lost, against 4.5 over the clip).
- **A pose needs twelve points, not twenty**, a point 0.7 degrees of
  parallax, not 1, and a phone's frame gets the fourth pyramid level its
  height had been denying it. At 0.4 degrees a slow pan across a far hall
  made points of noise, each lot nearer than the last, and the map shrank a
  thousandfold in a minute; 0.7 is where that stopped.

| clip, hand-held, no IMU | before | now |
|---|---|---|
| close work indoors, much blur, 5 min | 6893 of 9805 frames, 59 chunks | 7725, one chunk |
| a forest path, 7 min | none (the lens came out tenfold) | 12465 of 12561, one |
| a courtyard, 6 min | 9932 of 10107, 3 | 9997, one |
| a hall of desks, 11 min | 18893 of 19192, 6 | 19090, one |
| a large dark hall, far walls, fast pans, 8 min | 13691 of 15178, 35 | 14773, one |
| the same hall, 5 min | 6618 of 8987, 20 | 7635, one |
| the same hall, 6 min | 7295 of 10577, 117 | 9738, one |
| a beach, the operator turning on the spot, 10 min | 11665 of 18159, 22 | 16833, one |

That table is the version that kept every clip in one chunk, each restart
laid in place at a guessed scale. It read well and was wrong where the
camera had been blind for long: a guess joined two places it had not been
followed between, and the reconstruction could use none of those tracks
(section 5). The version after it ended the chunk at every restart whose
scale could not be read, and was wrong the other way: twenty chunks of the
close work, sixteen of them a pile at the origin a hundredth the size of
the first, where the eye sees one path with a handful of breaks.

The version after that drew the line at two seconds of blindness. It was
a clock where a measure was wanted: eight chunks of the close work, where
the camera sweeps a painted panel for four seconds and carries on round the
same object; and the hall's eight minutes all but unbroken, a stretch of
them drawn at under half size.

The version after that held the gap's distance against how far the path
reached on either side, and joined almost everything: a map set down after
fifteen blind seconds and a turn of 143 degrees stayed in its chunk because
the path before it was long. A long path does not make a wrong join right.

**What a gap asks to be taken on trust, measured.** A map started again is
set down where the last one lost the camera, facing as the pictures said it
had turned, at a size nothing measured. How wrong that is was measured
against reconstructions: 80 such joins of four clips (the atrium's 36
minutes, the close work, a drone's flight, and three small reconstructions
made about one clip's losses for the purpose), each compared with where the
reference has the camera a few seconds either side.

| what the camera did unseen | joins | turn off, median (upper quartile) | place off, in scene depths |
|---|---|---|---|
| turned 15 degrees or less | 16 | 5 (9) degrees | 0.13 |
| 15 to 45 | 35 | 6 to 10 (18 to 24) | 0.13 to 0.19 |
| 45 to 90 | 18 | 22 to 29 (29 to 41) | 0.23 to 0.28 |
| over 90 | 11 | 17 (49), one of them 154 | 0.52 |
| moved under 0.15 of the scene's depth | 17 | 5 (9) | 0.11 |
| 0.3 to 0.5 | 19 | 11 (22) | 0.19 |
| 0.5 to 1 | 13 | 21 (31) | 0.36 |
| over 1 | 10 | 45 (56) | 0.69 |

"Moved" is the most it can have: the blind seconds at the pace it had, over
the depth of what it was looking at -- the parallax the gap is worth. The
turn through a gap is read from smeared pictures, and a picture that slides
because the camera stepped sideways reads as a turn, so both columns grow
with both rows. The path's own shape is no check: asked whether a kink in
the direction of travel flags a bad join, the references say the operator
truly changes heading across most of these gaps (92 degrees at the median,
under 45 in 16 of 70) -- that is when a map is lost.

So a gap is bridged where the camera can have moved under half the scene's
depth and turned under 60 degrees, and where it goes on about as fast
against about as deep a scene -- speed over depth within a factor of two
either side, which needs no unit (`slam/Gaps.h`, `GapRule`;
`TrackerOptions::bridge_parallax`, `bridge_turn_deg`). The last is the size:
where the pace and the depth disagree by more, the size the pace gives was
1.75 times off, not 1.15. The 38 joins the rule keeps are 6 degrees and 0.13
of a depth off at the median, the 42 it parts 20 degrees and 0.34; a fifth
of the kept are still over 20 degrees, and no test found says which. The
gap that asks least is taken first; two groups that each posed three
seconds or more join across specks neither would take alone, judged by the
seconds and the turn from the one's end to the other's start; and a speck
left over is given up where anything of the chunk stands. Runs of one map
(found again after another was tried) are tied whatever lies between, and
so are the two sides of a scale that was read. Each group is written as a
chunk, with how often its size was taken on trust (`TrackedChunk::joins`,
`slips`).

| clip, no IMU | a chunk a restart | two seconds | against the path's reach | now: chunks, restarts | off its reference, a chunk at a time |
|---|---|---|---|---|---|
| close work indoors, much blur | 20 chunks | 8 | 3 | 8, 24 | 7.0 % of each chunk's extent (10.7 %) |
| a large dark hall, 8 min | 5 | 2 | 1 | 6, 5 | no reference |
| the same hall, 5 min | 10 | 6 | 1 | 6, 13 | |
| the same hall, 6 min | 16 | 5 | 1 | 4, 15 | |
| the same hall through a net, 4 min | | | 3 | 4, 5 | the join kept: 8 degrees; the one parted: 154 |
| a drone through a classroom, 12 min | 6 | 1 | 1 | 3, 5 | 9.9 % (24.4 %) |
| an atrium walked for 36 min | 70 | 16 | 3 | 26, 70 | 8.1 % (17.5 %) |

The last column is each chunk laid on the reference by its own similarity,
weighted by frames, with what the rule before gave in brackets. The five
walks and the two orbits are one chunk of one map each, as before.

**Two flaws in starting again** showed once chunks lived longer; both had
been hidden by ending the chunk, which threw the old map away:

- A feature that still followed a point of the old map kept that point in
  the new one. A map is lost because it bent, so those points were the
  bend: on the 36-minute clip a new map was lost at its second frame 600
  times in 809 starts. A point is now kept only where the new map's two
  views agree with it to two inlier radii; otherwise the feature gets the
  point the new map makes. 70 starts, and 61,034 frames posed for 55,871.
- A guessed scale rests on the depth the old map last saw, and a map that
  shrank before it died hands that on: 809 guesses in a row took the unit
  down ten orders, past the absolute tolerances in the code. A guess is now
  held within eight times of what the pace of the chunk's longest-lived
  piece makes of the new baseline.

A map started again is also anchored where the map before last had the
camera (the last frame it posed), not where a later window solve left the
new map's first keyframe -- that shift is in the new map's unit, and scaled
by the old map's factor it was a dash 86 units long across a chunk 70
across.

Four things make the path one the eye can read, all where no IMU is read:

- **Frames go with their keyframes.** A frame is posed against the map as
  it stands; when the next window solve moves the keyframes either side of
  it -- most of all in the second after a map starts, while its scale
  settles tenfold -- the frame was left where it had been, and the path had
  a sawtooth at every start. Each now takes its two keyframes' corrections
  by its share of the way between (`follow_keyframes`). Steps over eight
  times the local median: 78 to 10 in the close work, 50 to 13 in the
  hall's five minutes, 60 to 17 in the drone's twelve.
- **A map started again goes on at the pace the one before had.** Guessed
  scales compound, so maps are brought to one camera speed when a chunk
  ends (`evenPieces`): each to the pace of the eight seconds before it,
  taken over its own first eight. Against 63 joins with a reference that
  leaves the size 1.15 times off at the median and 1.8 at the worst tenth;
  each whole map brought to one speed, as before, 1.22 and 2.4; the depth
  carried across, 1.34 and 2.3; the guess as made, 1.6 and 5.5. Blends of
  pace and depth did no better than pace. Where the two ends disagree with
  the whole maps' paces by over four times, one of them is a map that
  shrank as it died (below), and the whole maps stand. Each group is then
  brought to one unit a second -- capped where the camera hardly moves, a
  scene drawn at most twenty units deep -- so that chunks with no scale
  between them are drawn at one size, each where the last left the camera.
- **A unit that slips is taken out where the depth says so** (`slam/Slips.h`).
  Along a wall of bricks, each like the next, a map's points come out
  nearer by the keyframe and its unit falls: a thousandfold in ten seconds
  once, and then it tracks on for a quarter minute at that size. Speed and
  depth fall together. In the atrium's 36 minutes there are eleven
  stretches where a map's speed is four times off its usual for a second or
  more; in every one the depth is off by the same factor (0.18 and 0.18,
  0.00057 and 0.00064, 100 and 116), and the reference has the unit there
  too. A drone that hovers shows the other case: four slow stretches, three
  with the depth where it was. So a step in a map's speed -- four times or
  more between the ten seconds before and after -- is a step of its unit
  where the depth follows by half as much in the same direction, and what
  comes after is scaled back; a pause is left as it is. Parting the chunk
  at the step instead was tried: the atrium's 26 chunks became 33 and fit
  their reference better (8.1 % of each one's extent to 5.4 %), and its
  reconstruction lost two stretches the step taken out had placed (section
  5, "Which chunks are gone by"), so the step is taken out. A burst over four
  times the usual speed is still drawn at the usual, however short. One of
  the four on the drone would pass that test on its depth alone (the camera
  turned to something near and slowed); it lasted four seconds of ten, and
  a step has to hold. The atrium's chunks wander 1.5 times inside
  themselves, weighted by frames, for 2.1 before, and the window solves are not
  where the unit goes: their effect on the size of what they hold was
  logged, and is 1.000 through a collapse. New points are made nearer than
  the old ones beside them, and the map is carried by the new.
- **And one that wanders, at the usual pace** (`evenPace`). Inside one map
  the unit still drifts -- a walk's by 1.8 over ten minutes, the hall's by
  4.7. No picture measures that, but the operator's pace is steadier than
  the unit is: within a piece, each stretch is brought to the chunk's
  usual speed taken over two minutes (the upper quartile of half-second
  speeds, so a pause of up to ninety seconds does not count as a change of
  unit), and over thirty seconds only where the pace is more than 1.3 times
  off, fully from 1.6, eight times at most. Every point moves with the
  keyframe that made it. Against full reconstructions of four walks, the
  track's fit after one similarity went from 2.2, 1.7, 2.0 and 4.4 % of
  the path's extent to 0.9, 1.3, 1.5 and 3.0 %, and the atrium's chunks
  from 3.0 times of wander inside to 1.5; nothing measured got worse. This
  is a prior on the operator, not a measurement: someone who creeps for a
  minute and then strides has the creep drawn too large, and the close
  work's reference shows its operator at a third of the pace for a minute.
- **A busy machine tracks the same.** The span solve stopped after a quarter
  of a second by the clock, so a machine doing something else solved less:
  the atrium came out in 13 chunks on one run and 17 on the next, and three
  runs side by side wrote three tracks. It now stops by the sightings it
  has solved over (`ChunkBundleOptions::max_work`), and three runs at once
  write the same file.

One bug surfaced with them: a chunk's first frame kept the piece number of
the chunk before, which is out of range in the new one, and bringing
pieces to one speed then wrote past an array: one of two runs of the
36-minute clip aborted at its end.

Two more things, from the round before, also where no IMU is read:

- **Keyframes three times as far apart** (3.6 degrees of parallax for 1.2,
  `plain_keyframe_parallax_deg`), except where the view is thinning, which
  takes one as soon as it did. The unit of a camera-only map grows *by the
  keyframe* -- see below -- and the walks have a third to a half the
  keyframes they had, in a third less time.
- **Points are found again** (`Tracker::findAgain`). At each keyframe the two
  remembered views (now 96) that faced most nearly this way from near here,
  from before the bundle's window, lend their points: each is laid into the
  picture by this pose and followed from the remembered picture to it. Ten or
  more that one small turn (4 degrees at most) explains, three in five of
  those followed, are taken: they become features again, and the window
  bundle holds them where the older map has them (`LocalBundleOptions::held`)
  so that the newest keyframes come to its scale and heading. A camera
  turned round on the spot, an orbit, a pan back across a room: the map stops
  being made twice. A place come back to from elsewhere after minutes is not
  found this way -- the pose has drifted further than a window can take up,
  and such hits are refused.

The pass takes 22 s for ten minutes of such video and 8 to 30 s over the
nine clips (800 frames a second; 35 s before the keyframes were spread
out): the bundle runs a third as often, and finding points again adds a
few per cent.

### How far an image-only track's scale wanders

Against a reconstruction of one minute of each clip, a seven-second stretch
of track lies within 0.2-1 % of its extent of the model and turns with it to
0.3-2.5 degrees. Over a whole clip it is another matter, and a minute had
hidden it. Each track below is laid on a reconstruction of the same clip's
kept frames by one similarity; "off" is its RMS distance from the model's
cameras as a share of their extent, and "unit" how far the track's unit
moves against the model's along the clip (the 5th to the 95th percentile,
over windows of a dozen kept frames).

| clip, hand-held, no IMU | off, at first | lens solved | now | unit, at first | lens solved | now |
|---|---|---|---|---|---|---|
| a plate on a table, six times round, 89 s | 3.0 % | 1.6 % | 0.5 % | x1.16 | x1.10 | x1.01 |
| a courtyard, 6 min | 6.0 % | 2.5 % | 1.9 % | x1.38 | x1.47 | x1.19 |
| a hall of desks, 11 min | 11.0 % | 3.9 % | 2.6 % | x3.5 | x1.6 | x1.22 |
| a walk indoors, ending under a dome, 10 min | 18.8 % | 11.0 % | 6.8 % | x13 | x3.1 | x1.9 |
| a ride along a forest path, 7 min | 5.0 % | 5.3 % | 2.2 % | x3.7 | x3.2 | x1.56 |

"Lens solved" is the lens found with the poses (section 5) and pieces at one
speed; "now" adds wider keyframes and points found again. The four clips
that break into chunks are in the table above, chunk by chunk: one
similarity over a whole such clip means nothing.

Five things were found in it:

- **The lens.** With the reconstruction's own lens held from the first frame
  the indoor walk's unit wanders 2.8-fold where it had 13-fold, and the hall
  of desks' 1.7-fold for 3.5: a focal 3-4 % long, no radial term and a
  centre 8 px off the middle did the rest. The focal alone does not do it
  (the courtyard, true focal and no radial term: no better). So the lens is
  solved for as the track goes, radial terms and centre with it (section 5).
  A longer window for the keyframe bundle (20 and 40 keyframes for 10) and
  the triangulation angle (0.4 to 2.5 degrees) changed nothing.
- **Pieces.** Each restart's guess multiplies the last, and nineteen maps
  of one hall ended 139,000-fold apart. What cannot compound is the camera's
  own speed: a hand moves it at much one pace. When the chunk ends each
  piece is scaled, about where it began, to the usual speed (the upper
  quartile over half-second steps) of the piece most frames are of, and a
  piece that began inside another moves with the place it began at
  (`Tracker::evenPieces`). The same nineteen: 7.6-fold, most within a third.
- **No bundle takes it out.** Solved to convergence (250 dense iterations)
  the courtyard's keyframes keep a 1.4-fold wander, while the same bundle
  started from the path laid on the reconstruction stays within 1.1 of it at
  a cost 0.2 % lower. The same holds one level up: a model seeded from the
  forest ride's track keeps 2.6-fold of the track's 3.4 through every solve
  of the reconstruction and through 400 more iterations after it. A long
  thin path seen through points near it has a freedom close to exact --
  its unit may change smoothly along it if the path bends a little to suit,
  as a map of angles may -- and what it costs falls with the square of how
  far a point is seen along the path. Where such a solve ends is where it
  began.
- **So the unit grows by the keyframe.** In that flat valley any small
  one-sidedness adds up, and the window bundle has one: every clip's unit
  *rises* along it, 0.07 to 0.29 % a second. On the forest ride: 3.2-fold at
  a keyframe every 1.2 degrees of parallax, 5.6-fold at 0.6, 2.1 at 2.4, 1.6
  at 3.6; a window of 20 or 30 keyframes for 10 gives 2.8 and 2.5; the
  triangulation angle (1.5, 3 degrees) nothing. Keyframes are now 3.6
  degrees apart where the view is not thinning: fewer solves, each over as
  long a stretch. The courtyard went 1.47 to 1.25, the forest 3.2 to 1.56.
- **And what would pin it is a point seen again.** A minute under a dome's
  ceiling, turning, made the indoor walk's unit double: features lived three
  keyframes and the same ceiling was mapped over and over, each time a
  little larger. With its older points found again (above) that clip's unit
  wanders 1.9-fold for 3.0 and lies 6.8 % off the model for 10.9; the orbit
  is at 0.5 % and 1.01. A path that never looks at anything twice -- the
  forest ride -- gains nothing from it.

Looked for and not found: a rolling shutter (the residuals, regressed on
row times image velocity, give 0.2 ms: the phone takes it out), and a lag of
the followed corners under zoom (0.14 % of their flow on a synthetic zoom,
a constant factor, which does not compound). Tried and dropped: laying a
*piece* into an older one when its points come back into view. With nothing
to say where a corner should fall, following a remembered view's corners
into the frame worked for 3 of 3,034 views tried in one hall, and the scale
read off corners both maps held was once 20-fold out. Inside one map the
pose says where each should fall, and it works (above).

**Descriptors.** The obvious other way to see a point again is to describe
corners (ORB, BRIEF) and match keyframe to keyframe. A first cut did that:
a 256-bit BRIEF of the half-size picture at each corner, old points laid
into the keyframe and matched to corners with no point within 24 px. It
found one point a keyframe (351 over 348 keyframes of one hall): the
tracker keeps 350 corners a lens, spaced out, and a corner detected at the
second look is rarely the one detected at the first, which a descriptor
cannot mend. Matching by descriptor wants a thousand or two corners a frame
to make the same ones turn up twice, and extracting those is the cost the
tracker exists to avoid. Following the point itself from the remembered
picture needs no corner to repeat, found thirty a keyframe on the same
clips, and adds a few per cent to the pass.

What descriptors do buy is a place come back to from elsewhere, where no pose
says where to look, and a frame that moved too far for a window to follow.
Both are now had from the SIFT the reconstruction already runs on the GPU
(`SiftKeys.h`, `FrameKeys.h`: up to 2000 keypoints of the small grey frame;
without Vulkan the tracker does without). It is run only where it is wanted:

- **On places**, one every 0.15 scene depths or 15 degrees, for "Loops" below.
- **On a frame that outran the corners.** Where corner following keeps under
  half of forty features or more, keypoints of the two frames say how each
  part of the picture moved, and the lost features are followed again from
  there (`Tracker.cpp`, `followByKeys`).
- **On a lost map.** The frame is posed on points made from the keypoints of
  the last six spaced keyframes (`RecentViews.h`), before the map is given up
  and at every second frame after.

Against the same binary with `SS_SLAM_NO_SIFT=1`, loops off: one walk through
a hall 7,698 to 8,631 frames posed and 6 chunks to 2, a second 9,528 to 10,044
and 4 to 3, a third 14,767 to 14,891 and 6 to 5, a street at night 7,153 to
8,042 with one chunk more (8 to 9). 0 to 10 s on passes of 32 to 49 s. A clip
that is never lost is tracked as before. SIFT *instead of* corners was tried
first, and followed the same clips less accurately than corners do.

So an image-only track is right from frame to frame and looser in scale
over minutes: a fifth to a half where the camera keeps looking at new
things, a per cent or two where it looks back. What that means for the
reconstruction is section 4: its poses are seeded, as a path whose unit
wanders.

### Loops (`TrackLoops.h`)

At the end of the pass every place is looked for among the earlier ones and
the path relaxed onto what is found (`map/PoseChain.h`); chunks that saw the
same place become one. Candidates are the six most alike by words (a two-level
vocabulary learnt from the clip itself) and three nearest by the track. A
candidate is posed by PnP on the landmarks its neighbouring places put in space.

What looks the same is mostly *not* the same place, so nothing is closed on
looks. In order:

1. **A match has to be the best in the whole map.** A keypoint counts only
   if it is plainly nearer (0.64 of the squared distance) than any landmark
   standing somewhere else. A door like every other door says nothing,
   however well it fits. A fixed threshold for "repeated" flagged 79 to 88 %
   of all landmarks and was dropped.
2. Twenty-five such points must agree, over half of the view's sectors, and
   they must be a fair share of what should be seen from there.
3. Three places running must say the same.
4. The path must be able to have drifted that far, height apart from level,
   by the cheapest way through loops already closed; the least demanding
   are closed first.
5. A second place that fits about as well (0.6) leaves both unbelieved.
6. A closing under which fewer than two thirds of a run's ties hold is undone.

Only then are places matched again by everything they show, within a quarter
of the scene's depth of where the closed track has them, and the path
relaxed once more. Checked against finished reconstructions, no accepted
run on four clips was false; the false sightings refused were up to 17 m
out, or exactly one storey.

| clip | path error before (RMS) | after |
|---|---|---|
| phone, several rounds of one block | 0.37 m | 0.075 m |
| night walk, 4 min | 0.46 m | 0.22 m |
| storey building, 15 min | 1.33 m | 0.28 m |
| second building, 15 min | 0.86 m | 0.91 m |

The last gains nothing though its loops are true (they agree with the
reconstruction to 4 cm at the median); why is not known. The pass takes 0.4
to 4 s, 7 to 14 s on fifteen minutes of a dual fisheye.

What a chunk may be moved by (`TrackLoopOptions::firm`) is apart from how
stiff it is while being moved (`give`, `step_rot`): softening the second
from 0.5 to 2 % of a step took the storey building from 0.41 to 0.28 m, and
the first guards against look-alikes.

### The IMU across a gap (`ImuBridge.h`)

Where the picture shows nothing for up to 6 s the chunk still ends, but two
chunks in metres are joined afterwards. Each side's velocity is read from its
last second of poses with the accelerometer, the biases from twenty; the gap
is integrated from both ends, and the ends must meet to 0.25 m/s and 0.08 more
a second, and stand 3 degrees apart in tilt at most. The mean of the two ends
cancels a constant bias. Eighteen gaps of 1 to 5 s blanked into two clips:
eleven joined, landing 0.03 to 0.31 m off after 2 to 9 m walked; the seven
left apart would have landed 0.12 to 0.82 m off.

### The IMU in the window (`MotionPrior.h`)

Off (`SS_SLAM_MOTION=1`). Every three keyframes of the window are also held to
the accelerometer, velocity-free, in the scale, up and biases read from the
last 25 s. It about halves how far the unit drifts while tracking (0.13 to
0.52 over fifteen minutes becomes 0.27 to 0.53), and the finished track is no
better for it: 1.33 to 1.22 m on one clip, 0.84 to 0.89 on another, and as
mixed on three-minute ones, at a sixth of the frame rate and through blanked
seconds. The alignment at the chunk's end already takes that drift out.

## 3. Which frames (`planByOverlap`)

One number, **overlap**: the share of its view each kept frame has in common
with the next. A frame is kept once the camera has moved `1 - overlap` of the
distance to what is near it from the last kept one. "Near" is the lower
quartile of the distances to the tracked points, not the median: what is
close moves first, and on a walk through corridors the quartile is two
thirds of the median. At 0.8 that walk keeps a frame every 0.4 m (3 a second
at walking pace) and an open beach one every metre or so; standing still
keeps nothing; a stretch nothing could be tracked through falls back to two
frames a second, because that is where the reconstruction most needs
pictures.

Three things were wrong with that alone, found on a plate filmed round and
round on a table and on half a minute from a drone:

- **A turn that keeps the subject in view is not a change of view.** A lens
  that does not see the whole sphere counted the camera's turn as a share of
  its field, on top of the distance. Circling a thing turns the camera all
  the way round it while the thing never leaves the middle of the frame, so
  an orbit was counted nearly twice. The turn now counts only for what takes
  the subject out of view: how far the point the last kept frame looked at
  (its axis, at the scene's depth) lies off this frame's axis, less what the
  move alone put there. A pan on the spot counts as before; an orbit, by the
  way round only.
- **A short path past something far is too few frames.** The drone flew 1.6
  of the scene's depths in all and kept 8 frames, 17 at 0.9: neighbours
  overlap, and nothing is seen often enough to reconstruct or to train on. A
  chunk that stays about one place -- six of its depths across -- is cut
  finer until it gives `12 / (1 - overlap)` frames, sixty at 0.8, though
  never finer than a fortieth of the depth, where frames stop differing.
  Between six depths across and twelve the two rules are blended; a walk
  that goes on is past that and is spaced as before. A chunk owes the
  video's sixty by its share of the video.
- **Of the frames that would do, the one the picture moved least in.** The
  tracker knows how far its features went each frame (their median, in its
  own pixels), which is what smears a picture. Any frame from 0.85 of the
  way to 1.15 serves, for half a second; the calmest is kept if it is
  clearly calmer than the one that is due, and where even that one moved
  more than 6 px the search reaches from 0.6 to 1.4. The sharpest of a short
  window about it is still the one written, now with that frame in the
  window's middle.

| | old rule | new | two a second |
|---|---|---|---|
| a plate on a table, six times round, 89 s (phone) | 261 (202 with its lens right) | 146 | 179 |
| a drone's pass over a river, 36 s (360) | 8 | 61 | 72 |
| a night walk through two floors, 7 min (360) | 1326 | 1344 | 867 |
| an outdoor walk, 4 min (360) | 214 | 217 | 511 |
| a ten-minute walk indoors (phone) | 761 | 633 | 1182 |

The plate's 146 frames all register (0.72 px) and map in 10 s; its 261 took
62 s to the same end. Trained 10,000 steps with every eighth frame held out,
the 146 score 25.7 dB (SSIM 0.890, LPIPS 0.261) on views twice as far from
their neighbours as the 261's, which score 25.9 dB (0.899, 0.261). The drone's 62 instants all register with 49,000
points, where 8 gave 7,000. The phone walk registers whole either way, and
so does the night walk (2688 images, one seeded model, its loop closed).
Blur among the kept frames, as the width of their edges: the worst thirtieth
is a fifth narrower on two clips with fast pans (26 to 22 px and 11.7 to
9.5 px), the median within a few per cent.

What the tracker follows is the scene. Something turned over in the hand in
front of a still camera has not moved the camera, and such a clip is spaced
by the floor alone.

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
- **A turn to refuse by.** A chunk that is not firm gives no rotation to
  fit a pair with, but inside one of its maps it knows how the camera
  turned (`PriorSource::pairRotation`): to a degree, 0.15 degrees for each
  second between the two frames, and 6 % of the turn itself, the lens having
  been solved to a few per cent. A pair whose own two-view geometry is
  turned more than five such sigmas from that (ten degrees at least), and
  which cannot be fitted near the track's turn either, faces a place the
  camera was not turned towards: the far side of something symmetric, the
  next pillar of a row. It is dropped, and a pair that passes keeps its own
  geometry untouched. The fitted estimate is only run for pairs that turned.
  One clip is why: a symmetric architectural model walked round four times
  on three sides. Its track is a clean U, four lanes of it; its seed was
  refused for holding places twice (the ties were to the opposite side, and
  relaxing the path onto 27 of them left 67 more, seven times further off),
  and mapped from two views instead it folded. 1,608 of its 3,199 pairs go
  this way, nine in ten of them turned over 45 degrees and resting on some
  17 matches; the seed then stands, all 130 images register and the model
  is the U. On five ordinary walks and an orbit 5 to 17 % of the checked
  pairs go too -- the appearance shortlist's weak guesses -- and every
  image still registers.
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
  mapper then refused every earlier frame against the gyro. What follows in
  this list is a firm chunk's; a chunk that is not firm is seeded and no
  more (section 5, "Which tracks are built on, and how far").
- **Odometry factors.** Consecutive frames of a lens are tied by the step the
  track saw, re-expressed in the model's own rotation and scale before each
  solve, so a stretch the features cannot hold is held by the path. An image
  the path holds is not dropped for seeing too few points.
- **One walk, whatever its pairs say.** The assembly cuts a model where its
  own verified pairs stop holding it together (`Mapper::splitInconsistent`),
  which is how a weld through look-alike rooms comes apart. A firm chunk is
  not such a weld: it was followed. On an eleven-minute walk a bare stairwell
  landing, crossed twice, left a handful of frames whose pairs were the
  operator's jacket and a lamp; the model was cut there into 1,314 images, 634
  and smaller, and nothing could weld them back -- that is where the pairs
  fail. A firm chunk's frames are now one group in that test, each tied to
  the next the model holds (`PriorSource::nextOnPath`, `holds`): 2,154 of
  2,154, in 43 s for 1 min 40. The split still parts what no track ties:
  other videos, photographs, a chunk from another.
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

The tracker closes what it can by appearance before frames are chosen
(section 2, "Loops"), within one video. What it leaves, and every revisit
across videos, is found among the pairs the track's positions propose (drift
allowed for) and those the appearance shortlist proposes, by the matcher and
verifier the reconstruction runs anyway.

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

### What the pictures say of a seeded image

A seed takes its poses from the track, and where the track is wrong bundle
adjustment does not mend it. One panorama clip followed without metres began
with the scene at 37 units and went on at 5; its second image was seeded 9.6 m
from its place and stayed there, holding 262 points of which all but one were
seen by only one other image. The audit (`Mapper::audit`) sees that at once --
0 of 329 matches explained where it stood, 199 elsewhere -- but only ran where
asked for.

`settleOnPaths` now asks it of every image of a model a track helped to
place, once, at the end. Two things differ from the audit proper. An image's
own points count as evidence once two others see them: judged on unused
matches alone, one to three sound images in 200 were moved in good models.
And images the track itself has elsewhere (`PriorSource::offPath`: over 0.15
depths or 5 degrees from where the six either side put it, on a lens the
file calibrates, scaled or not), with the ones beside them, are moved on 1.5
times the evidence instead of 3. The track only names them: where it and the
model disagree, either may be wrong, and the pictures decide.

That clip: 0.71 to 0.09 m RMS from the reference (0.17 with no track). Models
that were right, up to 1,258 images, come back as they were. Tracks spoilt on
purpose (24 to 144 frames knocked 0.8 depths and 20 degrees aside) did no harm
before or after: a seed that does not fit is given up already.

An unscaled track of a calibrated lens needs no ties of its own in bundle
adjustment: with the accelerometer ignored, two dual-fisheye clips of 242 and
1,258 images came out 2 and 3 mm from the reconstruction the scaled track gave.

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

### A DJI Osmo 360 followed on a guessed lens

Reported against master: an Osmo 360's tracks drift in scale far more than
an Insta360's. Three walks with one did the same here.
The reader looked for the lens block where the Avata 360 keeps it, and the
Osmo 360 keeps it one field on (`imu-gps-for-sfm.md` §2.3), so the pass ran
on its guess: equidistant, the header's nominal 1061.6 px, an exact half
turn between the lenses. The lens is 1039-1043 px with k1 0.07, 110 px
further out than the guess at 93 degrees. Read where telemetry-parser reads
it (its slot order, its track binding, its turn from yaw, pitch and roll):

| walk | | gravity votes | scale | fit to a reference, one similarity | unit along the clip, p5-p95 |
|---|---|---|---|---|---|
| 2 min | guessed | 4.5 deg apart | none | 18.6 % of extent | x16.7, falling 21-fold |
| | file's lens | 0.6 deg | accelerometer, +-0.8 % | 1.7 % | x1.06 |
| 3 min | guessed | | none | 19.9 % | x28 |
| | file's lens | 0.2 deg | +-0.7 % | 0.9 % | x1.05 |

The references are the same clips at a fixed step (every 6th and 8th frame,
both lenses, the rig, no track): 952 and 1,098 images, all registered, 1.10
and 1.04 px. The per-frame accelerometer (24-30 Hz) was blamed before for
the scale it could not give; with the right lens it gives it, and the camera
stands 1.9 m over the ground the track's own points show on all three walks
(1.4 m handheld on another clip). Drawn as before, the guessed walks spiral
inward; with the lens, a walk's two loops are one size.

The fisheye border was the other suspect. The lens's field (98 % of where
its radius meets the frame, 97.8 degrees) ends on the rim, and the lit
barrel ring is just outside it. Keeping features 4 or 8 grey pixels further
in moved the fit 1.9/1.8 % and 1.6/0.8 % (1.7 and 0.9 % without): noise, so
it is not done. The camera body each lens states as an outline (fields 22,
23; 93-95 degrees down the bottom of both frames, where the hand and stick
are too) is now taken out of where features sit: 1.7 and 0.9 %, the same,
and kept because it costs nothing and is the vendor's statement. The Avata
360's half turn was 1.27 degrees off what its seam shows (the stated turn
0.16): its flight's track, against a reference of every third frame (724
images, all registered), went from 3.0 % of its extent and a unit
wandering x2.17 to 0.4 % and x1.12. Its GPS, never good, now fits the
track worse (18 m against 13.8 over 246 m), so the track no longer takes
its scale from it.

**Areas drawn as never scene** (an input's fixed areas in the app, `sam
extract --slam-mask`) are kept out of the lens masks too, and kept through
a guessed lens's rebuilt mask. On a motorcycle clip they cost the track: at
46 km/h and 25 fps, with the gyro not yet calibrated, about 85 % of the
scene's corners are lost from one frame to the next, and the rider's, which
ride with the camera, are what keeps the start going until it finds
parallax. Drawn out, the start resets every frame and nothing is posed
(226 of 258 frames without, GPS 0.23 m off). Drawing what rides with the
camera is right for the reconstruction; for the track it is right only
where the scene itself can be followed.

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
is taken, at its refined focal, and the tracker starts under it; synthetic
lenses of each family come back within 1 % of their field of view
(`sfm_slam_test`).

On real clips eight frames are too few. On eight videos of one phone the
search was 11 % short to 22 % long on five, twice the focal on one and ten
times on another (their tracks ran out before the eighth frame, and a
reconstruction of twenty points fits any focal). With the lens right, four
of those eight track whole; so the search is now only a first guess -- a
usual lens (0.9 of the frame) where it has no answer in three seconds or an
unbelievable one -- and **the map corrects it** (`Tracker::fitLens`):

- At a keyframe, the last forty keyframes (every other one) and up to 400 of
  their points are bundled again under the lens at a spread of focals, half
  to twice, and under the other two shapes; the least cost wins and the
  window is re-solved under it. The focal is **profiled, not stepped**: a
  bundle left to move its own focal follows the reconstruction it started
  from, and from too long a focal it went longer.
- Each trial starts from its neighbour's solution with depth stretched by
  the focal's ratio, which is what a longer lens does to a reconstruction to
  first order; started two steps away, a bundle does not arrive.
- Trials are scored in pixels through the trial's own lens. Scored as the
  bundle sees them -- angles, read at the centre's focal -- an error at a
  wide lens's edge counts a third of itself, and every short focal won.
- A long lens's profile is flat towards longer still. Lenses are taken to be
  likelier near 0.8 of the frame, by 12 % of the cost at e times that either
  way, which only decides where the data does not; and a fisheye shape is
  not considered under 80 degrees, where the shapes cannot be told apart.
- Once two looks in a row leave it within 6 % (or after eight) it is
  settled, and profiling stops.

**A settled lens is solved for** with the poses and the points
(`ChunkBundle.h`): one focal, two radial terms and the principal point, over
the last 300 keyframes, every sighting a pixel residual. Profiling is what
finds the lens from anywhere; this is what makes it right. The points go by
elimination and what is left over the poses is a band along the path, wider
where the camera came back to points it had lost, factored as a skyline;
assembly is threaded in fixed shares, so the answer does not depend on the
machine. Four things keep it honest:

- It runs again after half as many keyframes more, and twice as long after
  that each time a solve leaves the focal within 2 % of the last. While
  solves agree, what each learnt of the lens is carried to the next as
  information (half its share, since half its keyframes are shared, fading
  by a tenth a solve). When one disagrees the information is dropped: on a
  hall's far wall, panned, the first solves were twice the focal out and as
  sure of it as any.
- The keyframe bundle's own residual is watched. A quarter above its usual
  for three keyframes running, and the lens is solved for at once: things
  disagree, which is what a lens that changed, or was never right, looks
  like from inside.
- A lens that comes out a quarter from the last focal, or at the end of
  what is allowed -- a radial term 0.15 from the shape's own -- with a focal
  that moved 5 % to get there, is a far scene panned, which fits half the
  field of view and a k1 of a half as well as it fits the truth. Nothing is
  taken from such a solve and the focal is profiled again, until motion that
  can tell arrives. One clip spends its first 34 seconds this way and ends
  0.7 % from its reconstruction's focal; an earlier cut of this, with no
  such refusal, ended 27 % long with k1 at 0.19. A radial term at its end
  under a focal that has *not* moved is a lens more bent than is allowed
  for, and is taken as it stands: a wide lens orbiting a plate put k2 at
  -0.150 with its focal steady to 0.1 %, was refused, profiled twice, solved,
  and refused again, every 24 keyframes for the rest of the clip -- 31 of
  the pass's 57 seconds. Each refusal now also doubles the wait to the next
  look, so no scene is asked at every turn.
- **What a solve may cost is counted before it is made.** The reduced system
  is a band only where the camera does not come back. An orbit sees old
  points at every keyframe (`findAgain`), each row then reaches back to the
  start, and factoring 300 keyframes dense took 0.25 s an iteration: the
  same solve grew from 0.27 s to 3.4 s over one clip as its loops filled.
  Sightings of a point from more than 60 keyframes after its first are a
  loop closed, not a track followed, and they are kept only at every so
  many keyframes -- the fewest apart for which the factoring (each row's
  width squared) stays under a budget, tried at 1, 2, 4 and on; past that
  the keyframes are thinned as before. The stopping rule counts the
  factoring with the sightings. The orbit's solves are now 0.07 to 0.27 s,
  seven of them, and the pass 23 s; it poses the same 6,456 frames, keeps
  298 at 0.8 for 292, and ends on a focal 1 % from the one it had.
- When the chunk ends it is solved once more for its lens alone, on 400
  keyframes spread over all of it: the lens the track file carries.

| clip | focal, before | focal, now | k1, k2 now (reconstruction's) | centre off, px of 674 |
|---|---|---|---|---|
| a courtyard | +4.2 % | -0.4 % | -0.010, -0.006 (-0.004, -0.007) | 1.7 |
| close work indoors (main lens) | -3.8 % | +0.4 % | 0.053, -0.057 (0.047, -0.041) | 4.7 |
| a forest path (phone upright) | +5.9 % | +1.4 % | -0.003, -0.010 (-0.008, -0.008) | 6.9 |
| a hall of desks | +3.5 % | +0.7 % | -0.006, -0.008 (-0.005, -0.007) | 1.4 |
| a walk indoors | +3.4 % | 0.0 % | -0.009, -0.006 (-0.006, -0.006) | 1.1 |
| a large dark hall, three clips | +4.3 to +5.3 % | +0.5 to +0.7 % | -0.006..0.000, -0.009 (-0.005, -0.007) | 2.7 to 3.8 |
| a plate on a table | -3.2 % | -3.6 % | 0.001, -0.016 (0.017, -0.043) | 8.8 |

The centres found lie 4 to 10 px from the middle of the frame, as the
reconstructions' do. An orbit of one thing is where the focal stays loose:
depth and focal trade against each other there for any solver. Centre
crops, lenses of 28 to 60 degrees, were within 17 % short to 4 % long under
profiling alone; one lens of a 360 camera, handed over as a plain video,
comes out an equidistant fisheye 2 % from its 190 degrees. The solves cost
1 to 3 s over a ten-minute clip.

The lens found is written into the track and starts that folder's camera in
the reconstruction where no setting covers it: its focal, and its two
radial terms where the folder's model begins with those. Asked whether that
start is worth having: on three clips, reconstructed from their frames with
it and with the ordinary guess (1.2 of the width), the models, the final
intrinsics (focal within 0.02 %) and the registered counts are the same, and
the mapping is 21 s for 23, 37 for 50 and 20 for 20: the focal search is
what it saves. It stays. A 360 file's factory lens reaches the
reconstruction the same way, as section 5 began.

**The last solve and the path.** Each solve as the track goes is a full
bundle of the last 300 keyframes and rewrites them, their points and the
frames between. The one at the chunk's end is of the whole chunk, for the
lens alone. Letting it rewrite the path too, at 6 iterations or 25, moved
nothing that could be measured on four clips (1.56 for 1.57, 1.26 for 1.25,
0.8 % both ways; one clip 2.4 to 3.1 % against 2.8 over three runs): the
keyframes were already solved under a lens within a per cent of the last.
It is left for the lens.

**A lens somebody gave.** Where the file calibrates nothing, a focal entered
by hand is the track's lens to begin with (`StatedLens`: the dataset
screen's lens model with the focal of the input's first row in the
"Starting intrinsics" table under Advanced; `--slam-focal` and
`--slam-fisheye`): nothing is searched for, the first seconds are not
spent on it, and it is solved for with the poses as a found one is -- 898 px
of 1,920 comes out 314.7 px of the tracker's 674 with its radial terms,
1,100 px (a fifth long) comes back to 315.1. Marked **exact**
(`--slam-lens-exact`, "Exact" beside the focal), it is held: the track
treats it as a file's calibration, and the reconstruction holds that
camera's intrinsics in every solve (`CameraSetup::held`, a manifest
camera's `exact: true` or `--exact-intrinsics`; a camera group with no free
intrinsics, as a spherical one already is -- 1,450 px given so comes out
1,450.0000 from the GPU and the CPU solver alike). A bare focal held is a pinhole held: the same
clip tracks 3.5 % off its model with it for 1.7 % with the focal as a start,
which is the radial term and the centre it may not find. Exact is for a lens
that was calibrated, and says so on the screen.

**A phone held upright** records a landscape picture and a tag that says to
turn it. The tracker follows the picture as stored; the dataset's frames are
the turned ones. The track's lens is therefore restated as the one a turned
picture is taken through (`turnPictures`: the lens's place on the rig a
quarter turn about its axis, width and height and the centre swapped), so a
frame's pose in the file is the written picture's -- under either decoder,
ffmpeg turning the picture by itself. Before, such a track's poses were a
quarter turn from its images (17 degrees off, step by step, on a walk
filmed upright), which did not matter while nothing was built on them.

### Which tracks are built on, and how far

A **firm** chunk -- followed through the file's own lens calibration *and*
put in metres by its accelerometer, or failing that its GPS (a scale fit
within 3 %) -- is built on as section 4 has it: its poses seed a model, its
steps are tied through every solve, its images are held, its pairs are
vetoed against it, and the model's metres are its own.

**Any other chunk seeds too, and nothing more.** A phone clip, a 360 file
with no usable accelerometer: its poses are right from frame to frame and
loose in scale over minutes (section 2). They are worth starting from -- the
mapper is spared finding each image's place one at a time, and a stretch
nothing matched over is still one walk -- and not worth believing past what
the matches bear out. So:

- **Only the frames a map posed** are placed. A frame the track held in
  place while it had no map, or laid between two poses, is left to growth.
- **It is seeded as a path whose unit wanders** (`SeedDrift::scale_step`).
  Where it came back to a place its two passes disagree by a tenth or a
  half of the way round, not by the half per cent a firm chunk does, so the
  loops are closed before the first solve, which poses that far out would
  bend, and the chain is relaxed with a scale at every node
  (`map/PoseChain.h`): centres under the scales, then each node's scale
  from its own step and the ties stated from it, in turn. Solved together in
  the path's own unit they do something else: ties that disagree are met
  most cheaply by shrinking the whole path onto a point, and one model came
  out fifty times smaller than its track. An error counts as a share of
  its own stretch.
- **A piece's first frame is a join**: free in place by a few steps, in
  heading (what was carried across a blur is a turn read off features), and
  in scale altogether. A path in pieces closes join by join, each one closed
  showing the next, so up to six passes are taken and one is undone only
  when it leaves half as many ties open again as it found.
- **Nothing is tied or held.** No step of it enters a solve, no image is
  kept for the track's sake, no pair is vetoed against it, and it says
  nothing of metres or of up. An image the solves cannot keep is dropped
  and offered a place again by growth, as any image is.
- **It is kept only as far as the pictures bear it out**: half its images
  or more still registered, no more than a tenth of them still tied to
  structure elsewhere, and then it is cut where its own verified pairs do
  not hold it together (`Mapper::splitInconsistent`, the test the assembly
  applies later anyway). Each sound part is a unit of its own (below), the
  rest is left to growth, and with under half of the path in sound parts the
  chunk does not stand: where it has more than one map it is seeded again
  map by map, and else mapped as if it had no track. Passes whose ties ask
  twice what the last ones did are stopped: one clip turning on the spot
  went 26, 393, 2,234.
- **Where no pair says how two stretches lie, the path does.** That test
  groups images by the pairs the model reproduces. Two groups that are
  consecutive frames of one piece, with not one tested pair between them,
  are one walk past something nothing matched across, and are left
  together; where pairs speak against it, they stand. (A firm chunk is one
  walk whatever its pairs say: section 4.)
- **A cut along a path is mended where the pictures allow.** Seeded poses
  leave kinks -- two consecutive frames a few centimetres from where their
  own 94 matches put them -- and a kink is a cut. Parts cut from one path
  take up to 24 of each other's images across the cut by ordinary growth
  (`AssembleOptions::mend_images`), in the seeding and again where the
  assembly's own split finds one, and the merge that follows welds them on
  the images both now hold, against the seam test, for as many levels as
  there are cuts. One ride's 645-image part came apart at a different frame
  each run (330 and 323, or 512 and 141) and went back to 653 each time,
  the weld on 21 shared images to 0.9 px.
- **Only a chunk that went somewhere.** A chunk seeds where its path is at
  least half as long across as the scene is deep: a camera turned on the
  spot gives a path whose size against the scene's is not in the pictures,
  and one such chunk seeded moved the whole model a fifth of its extent
  from the mapper's own.
- **Solved loose alone.** A seed that wanders is triangulated at four times
  the tolerance, its loops closed without a solve each, and solved once;
  what is built on it solves it tight. Solved down to the tolerance with a
  solve a loop pass -- nineteen solves for a stretch of 715 images -- it
  cost as much an image as registering them one by one (30 a second).

**Which chunks are gone by at all** is a setting (`--track-use`, "Use SLAM
tracks" under Advanced > Mapping): `all`, the default; `none`, the run as if nothing
had been tracked, the lens the track found apart; `firm`; and `auto` --
firm chunks, and any other in which no slip of scale was found (section 2:
speed and depth stepping together fourfold). A slip is drift detected, not
drift supposed: a camera that goes from a hall to a small thing and circles
it changes its depth and not its speed, or its speed and not its depth,
and is not one. Maps joined across a gap do not count against a chunk:
the seed leaves every join free in scale. The setting is applied where the
tracks are read (`loadTracks`): a chunk left out has its frames un-posed,
so no pair is proposed, vetoed or seeded from it.

Whether a track helps was asked of fourteen clips with no IMU, each
extracted once and reconstructed from the same frames with its track and
without (`all`, `none`; flat mapper):

| clip | chunks | images registered, with the track | without | shape |
|---|---|---|---|---|
| a forest path | 1 | 959 of 959 | 309 | |
| a plate orbited, wide lens | 1 | 296 of 297 | 264 | |
| a hall of desks | 1 | 731 of 731 | 726 | |
| a courtyard, a walk indoors, two orbits | 1 each | all | all | mapping 4 to 55 s for 6 to 69 |
| close work indoors | 8 | 483 of 645 | 467 | |
| a hall of gates through a net | 4 | 370 of 379 | 370 | a loop with its inside confused; without, folded throughout |
| the hall, 5 min | 6 | 312 of 343 (`auto`: 307, a chunk with two slips left out) | 301 | |
| the hall, 6 min | 4 | 338 of 372 (`auto`: 339) | 346 | a loop with one stretch misplaced; without, folded throughout |
| the hall, 8 min | 6 | 1,033 of 1,066 | 1,035 | folded both ways |
| a drone through a classroom | 3 | 1,191 of 1,203 | 1,162 | the same; a few frames flung without |
| an atrium walked for 36 min | 26 | 4,588 of 4,670 (`auto`: 4,474, five chunks with slips left out) | 4,471 | mapping 5:54 for 6:09 |

Parting chunks at their slips instead of taking the step out (tried, and
not kept: section 2) was asked of the atrium the same way, mapping alone on
one set of 4,697 frames, twice for the two that matter:

| track | images registered | models | corridor after a slip (22 + 20 images) | a loop late in the walk (~185) |
|---|---|---|---|---|
| last round's, every chunk (slips taken out in place) | 4,590; 4,539 | 1 | 0.1-0.5 % of the extent off | 6.2 % |
| the same, `auto` (five chunks with slips left out) | 4,511 | 5 | 5.7-7.2 % | 0.0 % |
| parted at its slips | 4,542; 4,543 | 2 | 6.7-8.1 % | 20.1 % |
| none | 4,430 | 6 | 0.0 % | 0.0 % |

Off is against an older reconstruction of the clip, with which the untracked
model agrees in these stretches; elsewhere all four agree with each other
and differ from it alike. Parting was no worse in count than keeping, and
worse in shape: the corridor after the slip is placed as when its chunk is
left out, and the late loop (in a chunk whose unit wanders x2 inside, the
same frames either way) further off. The step taken out in place was right
(eleven of eleven by the reference), and it carried the path across; parted,
the two sides are joined by matching alone, among seeded neighbours.

No clip here does better without its track; the hall's eight minutes do no
better with it. Nor does one do better for leaving its slipped chunks out:
the atrium loses with five of them what it loses with all twenty-six. A
slip is the one thing the tracker knows it got wrong and patched by a
prior, so `auto` is there for the capture that patch does harm to, and
`all` is what a run does unasked. The times were taken with other work on
the machine.

### Stretches as units

A long video seldom stays in one chunk, and for a while a chunk seeded only
as half of its video or more: twenty small models of the close work, merged
by the assembly on ten shared images at a time, had put 67 images up to
47 % of the scene from where they belonged. That left a twelve-minute flight
in six chunks, and a 36-minute walk in seventy, mapped from nothing.

Chunks are now what a mapper *registers*, the way it registers images
(`map/PathSeed.h`, over `PriorSource::stretches`; every mapper and every
bottom-up atom starts there):

1. **Each chunk that went somewhere is seeded alone**, largest first: a
   model publishes its lens and the next starts from it. One that does not
   stand as a path -- its joins were guesses, and some guess was wrong -- is
   seeded again map by map.
2. **The units are laid beside one another.** The largest starts. Each
   other is aligned to what is already laid by the similarity the points
   both triangulated agree on (`Mapper::alignByStructure`: RANSAC over the
   shared points, scored in pixels in the images that saw them; forty at
   least), the strongest link first and those next on the path before any
   other, and merged into it under the ordinary merge's tests, as a model
   is. The atrium's units agreed on 240 to 5,800 points each.
3. **What no unit covers is grown into** from the result, image by image:
   the frames of a blind stretch, a chunk that turned on the spot. Then the
   assembly, as for any models.

Laying units together by solving all of them again as one path with free
joints -- what joins firm chunks -- was tried first and gave the same model
at several times the cost: 3 min 20 s for the atrium's 4,334 images, where
the merges take 15 to 36 s.

**Where the frames were declared in order**, look-alikes are expected, and
the rules tighten as they do for images. Three clips of one hall with a
dozen identical gates: four in five of its verified pairs are of one gate
against another.

- Only units the path passes straight between are laid together, on what
  was seen within twenty frames of the passage, and no further than fifteen
  steps from where the path left off: over all two parts of one chunk
  share, 36 points of 6,000 agreed.
- A path's ties to structure elsewhere are not held against it. The largest
  chunk kept 766 of them open over 1,029 images and was right.
- Only the largest model starts; the rest is grown into along the sequence.
  Every sound chunk kept as a model, the assembly refused 61 merges -- a
  merge is judged on the pairs across it -- and left four models, the
  largest with 1,335 images of 1,772.

Mapped unseeded, that capture's cameras come out folded: consecutive frames
on opposite sides of the hall, the path a tangle through its middle. From
the largest chunk the same frames give the loops that clip flew, to 0.07 %
of the extent between two runs; the two shorter clips -- a camera turned on
the spot, their chunks the poorest here -- are still added image by image
around it, and many of theirs still jump between gates.

The mapping alone, on one set of frames, features and matches each:

| capture | unseeded | from its chunks |
|---|---|---|
| a drone through a classroom, 1 chunk of 7 maps | 1,160 of 1,194, 49 s | 1,185, 31 s |
| three clips of a hall of gates, in order, 13 chunks | 1,646 to 1,652 of 1,772, folded, 2 min | 1,642 to 1,648, the largest chunk's path whole, 1 min 33 s to 2 min 11 s |
| an atrium walked for 36 min, 16 chunks of 75 maps | 4,445 of 4,697 in the largest of five models, 3 min 42 s | 4,461 to 4,622, 5 min 35 s |

The atrium is the cost: its chunks take a minute to seed and half a minute
to lay together, and the one model of 4,600 images that results is then
grown and finished for longer than the five the mapper alone leaves. Its
count moves between runs of one build with what the finishing passes do to
that model: six runs gave 4,542 to 4,622, and one, a stretch cut out of it
as a fold, 4,461 and four small models. End to end the capture takes what
it did, 14 min 36 s for 14 min 22 s, matching being most of it.

From each clip's video, end to end (the track chooses the frames, so the
counts of images differ a little between builds):

| clip | registered, the round before | now | mapping |
|---|---|---|---|
| a courtyard | 456 of 456 | 455 of 455 | 19 s |
| a hall of desks | 737 of 737 | 738 of 738 | 30 s |
| a walk indoors | 630 of 630 | 628 of 628 | 53 s |
| a plate on a table | 148 of 148 | 148 of 148 | 13 s |
| a ride along a forest path | 960 of 960 | 959 of 959 | 31 s |
| close work indoors, 8 chunks for 20 | 484 of 706, not seeded | 482 of 651 | 18 s |
| a large dark hall, 2 chunks for 5 | 1,038 of 1,066, not seeded | 1,020 of 1,053 | 1 min 49 s |
| the same hall, 6 for 10 | 301 of 348, not seeded | 310 of 334 | 22 s |
| the same hall, 5 for 16 | 356 of 410, not seeded | 348 of 385 | 23 s |

The five single chunks seed as before and map a little faster for being
solved loose alone. The four clips in chunks register what they did
unseeded: what they lack is frames nothing can place -- the close work's
smears -- and their chunks start the model instead of a seed pair.

**The other mappers.** `--mapper bottom-up` cuts its atoms about the chunks
(`partitionAboutStretches`): a chunk is whole in one atom, never cut; a
short chunk and the frames of a blind stretch ride with the chunk they match
most, each reaching it through the others, up to a leaf's worth; an atom
borrows the images outside it that match it most, which a merge aligns on,
and there a chunk is loose images. Each atom starts from its own chunks as
above, eight at a time: the atrium's fifteen atoms (67 to 760 images) were
built in 72 s, and the merge tree then took longer than the flat mapper's
growth does -- 4,409 images in the largest of two models in 10 min 15 s,
where bottom-up with no track gives 4,451 in 5 min 37 s: nothing gained
there.

**The global mapper** used to start from the seeded chunks exactly as the
flat mapper does, which made it the flat mapper. It now keeps its own
schedule -- pair geometry for every pair at once, one rotation average, one
position solve on the GPU, one refinement -- and takes from the chunks what
makes that schedule safe and short (`map/GlobalPaths.h`):

- The path's own turns are edges of the rotation average and the tree it is
  first laid through. Afterwards the average is checked against the track
  where the track is surest, between frames one and four apart: a map on
  which a tenth of those turns differ by over 6 degrees keeps the track's
  turns, and the average only says how that map lies in the world. Pairs
  are then accepted or not by the rotations as they stand.
- The position solve starts from the chunks. Each map is turned onto the
  rotations and laid as it was followed; the next is set beside what is
  laid by one scale and one shift, fitted to the rays from its cameras to
  points already placed (three rounds, rays far off weighed down); cameras
  on no map are placed from the points they see. On the drone's flight the
  solve then starts at a cost of 2,168 where a random start has 46,947,
  and reaches 250.8 in 40 rounds where 150 reach 250.1: it is capped at 50.
- The pairs a path contradicts are gone before any of it (section 4).

It was tried with more hold on the chunks and that was worse: each camera
tied to where its chunk put it (a tenth of the chunk's reach, levelling
off) cost the drone's flight nine images and a longer solve, since a map
laid a fifth too large was then kept from being corrected; and whole
chunks laid as the tracker set their maps down, rather than map by map,
cost the close work 66 images.

On the same matches, mapping alone, a quiet machine:

| clip, no IMU | flat, from its chunks | global, from its chunks |
|---|---|---|
| a symmetric model walked round, 1 min | 130 of 130, 3.4 s | 130, 3.6 s |
| close work indoors, 5 min | 564 of 685, 34 s | 614 in the larger of two models, 13 s |
| a drone through a classroom, 12 min | 1,193 of 1,199, 27 s | 1,192, 18 s |
| a walk indoors, 10 min | 629 of 629, 55 s | 629, 46 s |
| a courtyard, 6 min | 455 of 455, 19 s | 455, 14 s |
| a hall of desks, 11 min | 738 of 738, 25 s | 738, 21 s |
| a forest path, 7 min | 959 of 959, 28 s | 959, 21 s |
| an orbit of a plate | 148 of 148, 10 s | 148, 10 s |
| an atrium walked for 36 min | 4,639 of 4,712 in the larger of two, 8:24 | 4,570 in the largest of three, 4:17 |
| three clips of a hall of gates, in order | 1,599 of 1,713, 1:47 | yields: 1,620, 2:01 |

A **firm** chunk is built on under the global mapper as under the flat
one: it is in metres and held through every solve, and a global solve can
only find it again. On the stairwell walk it found 2,136 of 2,154 images
in 84 s, where the chunk as followed gives all of them in 42.

**Where it yields.** Three clips of a hall of identical gates are the case
this cannot carry. Look-alike pairs there face alike as well -- the next
gate along, seen from the same side -- so no test of rotation refuses them;
the rotation average disagreed with the track on 17 of its 20 maps, and
with every variant above the position solve drew the longest clip's laps
into a blob a thirtieth of their size. So where the average contradicts
the track on over half the path's frames, the global mapper builds on the
chunks as the flat mapper does and says so. That is the fallback this
change set out to remove, kept for the one kind of capture where the pairs
cannot be believed at all; what it would take is in section 8.

A track read by a build from before pieces were written says nothing of
them and is not seeded unless it is firm. What earlier decided for
"advisory" stands as history: a phone clip then tracked in a dozen chunks or
more, each seeded as rigid, and a mixed capture came out as 18 models where
the mapper alone builds one.

## 6. Cost

Night walk, 434 s of dual 1920² video (10409 frames), RTX 5070 and 8 cores:

| | seconds |
|---|---|
| decode both lenses to grey, no tracking | ~12 |
| the existing motion pass (one lens, every other frame) | 20 |
| **tracking pass** | 28 |
| SIFT + matching + verification, 1774 kept images | 227 |
| seeded mapping, loops closed | 75 |
| ... the same capture mapped incrementally, 1734 images at a fixed rate | 170 |

(The frame plan has since moved to the nearer depth and keeps 2,654 images of
this walk; their seeded mapping takes 107 s.)

The window's solve was 70 % of the tracker's time while it ran on one thread,
13 ms a keyframe and 82 s for the pass. On the worker pool it is 2 ms, a third
of the pass. It forms only the half of the reduced system the factoring
reads, a task a frame's rows, and each row is summed in point order, so the
track is the same to the byte on any number of threads. Solving in the
background instead would gain little: this walk makes a keyframe every two and
a half frames, and each solve starts from the last.

A frame's features are guessed, followed and unprojected in one pooled pass,
eight to a task. Inverting the factory lens for each was 3 s of this walk on one
thread, and at thirty-two to a task threads sat idle. The gyro-aided pose
scores its trials on the pool and judges them in their order, so it too is one
thread's to the bit (267 to 161 us). The full PnP stays on one thread: three
quarters of it is refits, each from the last one's inliers, and with its trials
pooled it went from 193 to 208 us at best on a phone clip's 150 points.

The building, three clips, 60 minutes of the same video in all (86,400
frames), 13,114 kept images:

| | minutes |
|---|---|
| tracking, the two 30-minute clips, the solve on one thread | 6 and 7 |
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
| a walk of eleven minutes through a stairwell, twice (360) | all 2,154 images, one model, 1.2 px; was 1,316, the model cut at a bare landing (section 4) | -- |
| a 360 clip cut from a longer recording, 5.7 min | all 1,116, in metres (0.4 %); was refused as a seed, its gyro never found (section 2, "The clock") | -- |
| six clips of one site, in and out of a round hall | all 5,216 in one model, 0.67 px; the hall 40 m across, as the accelerometer has it | an earlier model had the hall at an eighth of its size |
| four clips of a gallery, dozens of rooms | all 8,778 images in one model, 0.60 px, continuous across every chunk break | an earlier model: a third of the images, folded |
| three clips of an eight-storey building | 13,076 of 13,114 in one model, 0.71 px, nine levels 4 m apart | 14 models, floors folded |
| 360 walk + phone clip + photographs | 2,148 of 2,164 | 2,148 |
| 360 clips with a 24 Hz accelerometer + two plain videos + photographs | 1,128 of 1,140 | 1,130 |
| a drone through a classroom, 12 min, no IMU | 1,193 of 1,199, one model | 1,160 |
| an atrium walked for 36 min with a phone | 4,639 of 4,712 in the larger of two models (4,461 to 4,622 of 4,697 before the chunk rule changed) | 4,445 in the largest of five |
| three phone clips of a hall of identical gates, in order | 1,599 to 1,607 of 1,713, the longest clip's path whole | 1,646, folded |
| a symmetric architectural model walked round four times, 1 min | all 130, the path a U as tracked | 129, folded: the seed was refused |
| close work indoors, 5 min | 564 of 685 (flat), 614 (global); 482 of 651 before | -- |

The two mixed captures had tracks that only proposed pairs when those
numbers were taken (two images either way between runs). With chunks as
units (section 5) the first came to 2,134 of 2,164 and ten more in a model
of their own, and with the chunk rule and the turn veto of this round it
is back at 2,148 in one model (mapped in 4:23); the second is at 1,134 of
1,140 (3:25), its chunks laid together into the one model. The night
walk, firm, is as it was (2,654 of 2,654, 0.53 px, mapped in 1:25), and so
is the stairwell walk (2,154 of 2,154).

Before the gauge sets a model's metres from its tracks, the model is already
within 0.2-1.1 % of them on these captures, and the sensor gauge's own scale
(the accelerometer between kept frames) within 0.3-3 % of the track's.

## 6b. Which cameras

The pass reads the lens pictures a file gives it in one of three ways
(`TrackShape`): each video track a lens; one track holding several lenses
side by side or stacked, cut apart (an `.lrv`, a `.prx`, a DJI `.LRF`, an unstitched QooCam
`.mp4`, each known by the same test whoever asks -- `file_packed_lenses`,
which the GUI's source list, the extraction and this pass all call -- and
any other file by `--lenses 2`); or a 360
packing resampled into two 190-degree fisheyes back to back (a GoPro `.360`),
which is exact, since the packing is a projection the camera computed. The
dataset's views of a `.360` are then lenses of the track, at their own turns.

| file | lens | IMU | GPS | tracked | in metres |
|---|---|---|---|---|---|
| Insta360 `.insv` | the trailer's | gyro + accelerometer, 1 kHz | phone's, when paired | yes | accelerometer |
| Insta360 `.lrv`, `.prx` | the trailer's, for the packed track | the original's | the original's | yes | accelerometer, else GPS |
| GoPro MAX `.360` (cube map) | exact | gyro 800 Hz, accelerometer 200 Hz | yes | 2322 of 2330 frames | accelerometer (0.8 %) |
| GoPro MAX 2 `.360` (cube map) | exact | gyro 794 Hz, accelerometer 198 Hz | yes | 1785 of 1799 frames | the lens calibration |
| GoPro MAX 2 `.360` (panoramas) | exact | gyro does not calibrate to it | yes | 2166 of 2270 | no |
| DJI Osmo 360 `.OSV` | not in the file | attitude, accelerometer 24 Hz | no | yes | no (5-7 %) |
| DJI Osmo 360 II, Avata 360 `.OSV` | the file's | Osmo II: raw 1 kHz; Avata: attitude only | yes | yes | Osmo II: GPS |
| DJI `.LRF`, Xtra `.XRF` | the file's, resized to each half | as its `.OSV` / `.XTV` | as its `.OSV` | 906 of 948 frames, one chunk (an `.XRF`) | as its `.OSV` |
| Kandao QooCam `.mp4` | not read | gyro with a large bias | firmware 1.0.1 on | 13315 of 13369 | no (13 %) |
| phone video | searched for, then corrected from the map | none | none | yes, restarted in place | no |

An `.lrv` was followed as one picture, both circles in it, unless the count
was passed by hand; and with the count, through the hardware decoder, it was
followed badly: 315 of 1,001 frames posed in 28 chunks where ffmpeg's frames
gave 991 in one. The proxy is H.264 with B-frames, and the reader handed
pictures over ordered by picture-order count alone, which starts again at
every IDR: the last B-frames of each GOP waited behind the whole next GOP
(frame 23 after frame 46). Extraction never noticed, since it files frames
by their number; a tracker does. Pictures are now ordered by coded sequence
first (`VideoPipeline::next`), and a sequence that has ended is shown out
at once. The two decoders' tracks of that file are the same to the byte,
with or without the count, in the GUI as on the command line.

A GoPro MAX 2 that writes panoramas tracks but its gyro never calibrates to
the track: they may be levelled by the camera, which nothing here undoes. One
that writes the cube map (docs/datasets.md "The MAX 2's two layouts") tracks
like a MAX. A track that is
not in metres seeds the reconstruction as far as the matches bear it out
and no further (section 5, "Which tracks are built on, and how far").

The pass plans each frame where the picture moved least (section 3), and the
frame written is the sharpest of a short window about it (the dataset
screen's sharpness window, three frames); "Skip blurry frames" then leaves
out a pick still blurred past its limit -- never two in a row -- which
leaves that gap wider than the overlap asked for.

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
- The view moves by the path's size. A model's view is of a frame
  normalised to about one, and the panel's pan, keys and fly wheel were a
  fixed 0.002 of that a pixel; a track is in metres or in units of a
  second's walk, a tabletop or a flight, so a 100-pixel drag moved a path
  7 % of its half-extent on one clip, 0.6 % on a walk in metres, and
  nothing visible on a flight. The track view now gives the camera a unit
  of its own (`NavCamera::unit`): 0.45 of the distance it looks from, which
  is the radius of what a framed view shows. A hundred pixels move the
  picture about a fifth of that, zoomed in on a corner or out on the whole,
  following the last twenty seconds or showing all of an hour.
- With the pass on, each video's rate reads "N/A fps": no rate is read, and
  the one typed comes back when it is off. The source preview's Details say
  whether the file calibrates its lens and what its track will be used for.

- `SS_SLAM_SCAN=DIR spirula sam extract VIDEO -o X` follows the camera,
  writes `DIR/track.ply` (centres and map points, chunks side by side),
  `DIR/track.txt` (one line a frame), `DIR/scan.track` and `DIR/plan.txt`
  (the frames 0.8 would keep), prints the count each overlap keeps and a
  line per chunk, and stops before extracting anything.
- `SS_SLAM_TRACE=1` prints each lost frame and how the map came back (found
  again, started again and at what scale, or given up), the lens search's
  verdict, each look at the lens with its costs, and the accelerometer fit
  per chunk; `=2` adds a line per keyframe (what was triangulated, and why
  not) and the scale along the chunk.
- `SS_SLAM_DUMP=DIR` with `SS_SLAM_DUMP_RANGE=a:b` writes the first lens of
  those frames as PPMs with the features drawn: green on a point the pose
  agreed with, red on one it did not, yellow with no point yet. The quickest
  way to see why a map was lost.
- `SS_SLAM_FOCAL=0.47` starts an unknown lens as a pinhole of that share of
  the frame's long side, unsearched; `SS_SLAM_LENS=k1,k2,cx,cy` beside it
  gives the lens its radial terms and its centre (grey pixels); with
  `SS_SLAM_LENS_HELD=1` it is not corrected either. That is how the lens was
  shown to be what the scale's wander hung on.
- `SS_SLAM_NO_LOOPS=1`, `SS_SLAM_NO_SIFT=1`, `SS_SLAM_NO_BRIDGE=1`: without
  loops, without any keypoints, without joining across gaps by the IMU.
  `SS_SLAM_MOTION=1`: with the accelerometer in the window.
- `SS_SLAM_NO_ACCEL=1` leaves a track unscaled; `SS_SLAM_STRIDE=N` hands the
  tracker every Nth frame, a camera so many times as fast; `SS_SLAM_BLIND=a:b,c:d`
  blanks those source frames.
- `SS_SLAM_NO_REUSE=1`: older points are not looked for at keyframes
  (`findAgain`), to see what that is worth on a clip.
- `SS_SLAM_WINDOW`, `SS_SLAM_KF_DEG`, `SS_SLAM_TRI_DEG`, `SS_SLAM_INIT_DEG`,
  `SS_SLAM_ERR_PX` override the bundle window, the keyframe, triangulation
  and starting parallaxes and the inlier radius. The window is the one that
  moves the scale's inflation (1.64x, 1.45x and 1.35x over 200 s at 5, 10
  and 20 keyframes); the triangulation angle does not, down to 0.7 degrees.

## 8. Open

- **A far scene, panned.** Where nothing has parallax a point cannot be
  placed, and the image-only track holds its place and restarts (section 2).
  Such features could be held as directions -- far points that fix a frame's
  turn and say nothing of where it stood, placed once they have the
  parallax -- and the map would then pose those frames itself. A first cut
  put them 200 depths off among the others and the pose solver, which mixes
  the two, came apart; it wants a pose solved on placed points alone, the
  far ones only refining its turn. It would not carry scale across the pan:
  nothing seen before it is seen after.
- **An image-only track's scale** still wanders where the camera never
  looks at anything twice (section 2): 1.2 to 1.9-fold over the walks here
  as tracked, 1.13 to 1.27 once each stretch is drawn at the usual pace --
  which is a prior on the operator, and measures nothing; across a kept
  join it is 1.15 off at the median and twice at the worst tenth. Points found again need the pose to say where to
  look, so a place come back to after minutes, from elsewhere, is not
  recognised; that wants appearance (descriptors on a thousand corners a
  frame, or a remembered picture searched for with no guess), and a
  correction spread along the whole loop rather than taken up by a window.
  Such places are now closed at the end ("Loops"). A seeded model of a path with no
  loop keeps the track's proportions along it (the forest ride's lay 2.1 %
  of its extent from the unseeded model's when both were built on the same
  matches), and no solve tells the two apart.
- **A camera turned on the spot** under far walls (three clips of one dark
  hall) is tracked in chunks that lie a tenth to a fifth of their own small
  extent off the reconstruction, their unit moving 1.7 to 3.3-fold inside a
  chunk. Its path is a metre across twenty from what it sees, and such a
  chunk is not seeded (section 5).
- **Look-alikes that face alike.** In the hall of gates the longest clip's
  chunk carries its clip, and the two shorter clips are still registered
  image by image around it, many onto the wrong gate; the global mapper
  yields to the chunks there (section 5). A turn refuses a pair facing
  elsewhere, not the next gate seen from the same side. What could: where a
  map has two cameras several scene depths apart, their matches must show
  the parallax of that baseline (the firm chunks' "standing still" test, at
  an image-only map's looser sigma), and across maps and videos, what is
  seen *between* the gates.
- **Laying chunks together costs time on a long capture**: the atrium maps
  in 8 min 24 s under the flat mapper -- 85 s of it a seed of its largest
  chunk whole that is then given up for its maps one by one -- and in 4 min
  17 s under the global one, for 69 images fewer in its largest model. The
  seeds could be built eight at a time, as bottom-up builds its atoms, and
  are not; a chunk's sound parts could be kept instead of seeding its maps
  again. Bottom-up itself gained nothing there when last measured.
- **A place a unit comes back to** is closed inside its own seed and by the
  bundle after the merge, not across units: laid together by merges, units
  keep their own drift until the solves take it up.
- **A refused seed costs its attempt**: 3 to 21 s on these clips, where
  the mapping takes 15 to 75, and 85 s for the atrium's 24-minute chunk,
  seeded whole before it is seeded map by map. Nothing says beforehand
  that it will be refused.
- **A join that is kept is still taken on trust.** A fifth of those the gap
  rule keeps are over 20 degrees off by their references, and nothing found
  tells them from the rest: not the kink in the path (the operator does
  turn about there), not pace against depth. Measuring a join wants the two
  maps matched by appearance, which is what the reconstruction then does;
  the tracker's corners do not repeat (section 2, "Descriptors").
- **Why a map shrinks** is known only by its effect. The window solves do
  not move what they hold; new points come out nearer than their
  neighbours and carry the map with them, the keyframes then arrive every
  few frames, and it runs away. The slip is taken out after the fact, by
  pace with depth as witness. A camera that walks up to something, slows
  fourfold and stays is the case that would be read as one, and no clip
  here has it for ten seconds.
- **A camera that rushes forward before its gyro is placed** (a motorcycle
  at 46 km/h, 25 fps) loses about 85 % of the scene's corners from one
  frame to the next; what rides with the camera keeps its start alive, and
  with that drawn out nothing is posed (section 5). The gyro's turn, before
  its place on the body is known, is not used to guess where corners went.
- **A lens more bent than allowed** stops at k2 0.15 from its shape's and
  stays there (0.8 px left where 0.7 would do).
- **One thing circled closely** maps in ten seconds unseeded and gains
  nothing from its track.
- **A long lens** (under 35 degrees or so) is measured poorly by any forty
  keyframes; the prior decides it, a fifth short at worst here. The solve
  that follows was not run on those crops.
- **A lens that changes** part-way (a zoom) is what the watch on the
  keyframe bundle's residual is for, and no clip here has one.
- **The camera-only scale drifts** (see "Which tracks are built on"), and it
  is a bias, not a walk: the unit grows steadily, 0.2 % a second on the night
  walk. It is the window solve itself -- each one lengthens the newest step
  (0.04 % on average) and moves the newest points out -- and it shrinks with
  the span of the window (keyframes or their spacing), not with the gyro's
  weight (x0.2 to x50) or the triangulation angle (1 to 4 degrees). The
  accelerometer removes it; without one the track is not firm, and seeds as
  a path whose unit wanders.
- **Re-localisation** while tracking is against the last six keyframes only;
  an older place is recognised at the end of the pass ("Loops"). Chunks of
  different videos are not joined by the tracker.
- **Loops that do not help.** One fifteen-minute building clip closes sixteen
  true loops and ends no nearer its reconstruction ("Loops").
- **The two lenses are treated as one centre.** 3 cm apart, that is a pixel
  at 3 m once the camera has turned 30 degrees between sightings; the
  reconstruction refines with the real rig, the tracker does not.
- **Rolling shutter** is ignored (9-21 ms on these cameras); on a phone it
  is met with a wider inlier radius where the picture moves fast, not with a
  model. The one phone here shows none in its video (section 2).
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
