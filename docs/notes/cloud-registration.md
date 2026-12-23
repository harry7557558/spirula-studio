# Placing one model onto another

`src/data/CloudRegistration.{h,cpp}` finds the similarity (or the rigid motion)
that puts one reconstruction of a scene onto another, given nothing but points:
sparse SfM points, splat centres, or samples of a mesh. The model viewer's
[Auto-align](compare-view.md) is what calls it. For a model against a laser
scan, where photos can be matched instead, see
[lidar-alignment.md](lidar-alignment.md).

The two clouds have no common point, no common scale and no common up. Worse,
they spend their points differently: SfM points sit on texture, splats go where
the image is busy, a mesh has two triangles for a floor and a million for a
shrub. Every step below is there to make the two comparable.

## Steps

1. **Normalise.** Middle: the per-axis median. Unit: the median distance from
   it. Both kinds of model put most points on what the photos were taken of, so
   the unit follows the subject. On the test pairs the two units disagree by up
   to 6.5x, which is why the search covers a factor of `exp(2)` either way.
2. **Thin** to one centroid per voxel, equal weight to equal area. Voxels grow
   with distance from the subject, and so does the tolerance of a match: far
   geometry is reconstructed less precisely. Without that, a forest behind the
   subject outvotes it.
3. **Search.** Up to four planes are found in each cloud. A plane of one is laid
   on a plane of the other, either way up, which leaves a turn, a shift in the
   plane and a scale. Each cloud becomes an image seen from above the plane,
   with height as the phase of a complex number, and an FFT tries every shift
   at once, for 36 turns and the scale range, on 32x32 images and then on 64x64
   around the best. The images are high-pass filtered: their largest features
   are where the cloud ends, which partial captures do not share.
4. **Refine** the best 60 on 2500 points, the best 8 of those on 16000, with
   plane-to-plane ICP in both directions, and then once more with the subject
   weighted above the background. Reconstructions are slightly bent far out, and
   the subject is what anyone compares.
5. **Judge.** The overlap is the share of each cloud with a neighbour in the
   other that faces the same way (geometric mean of the two directions).

When no plane pair explains the scene, step 3 runs again over 200 directions of
"up" in place of planes. That is what a lone object without a flat side takes,
and what a pair that does not match costs: about 1.4 s, against 0.5 s.

## Saying no

A wrong placement is worse than none, so the answer is refused when

- the overlap is under 0.23. Unrelated scenes reached 0.19, right answers start
  at 0.25; or
- another placement scores within 10%. A square room fits itself four ways, and
  half a room fits the whole one in more ways than one.

98 ordered pairs from 17 scenes (mip-NeRF 360, Tanks and Temples, Deep Blending
and object captures; sparse clouds of two SfM programs, splats and meshes), one
side moved by a random similarity. Right is within 3% of the scene's radius of
what the SfM tracks the two share say. "Before" is the RANSAC, correlation and
point-to-point ICP this replaced.

| | right | refused | wrong | median time, 8 threads |
|---|---:|---:|---:|---:|
| before | 70 | 4 | 24 | 4.6 s |
| now | 98 | 0 | 0 | 0.56 s |

The median error is 0.16%. Of 59 pairs of different scenes none is accepted.

## Known limits

- **Partial overlap.** With a quarter of each model cut off, from opposite
  sides, 18 of 49 pairs are placed, 29 refused and 2 placed wrong; one of those
  two is half a room laid on the wrong half.
- **Scale beyond `exp(2)`** between the two units, such as one model of the
  subject alone and one that is mostly background.
- **Scale locked** means locked: two models 5% apart in size are placed as well
  as a rigid motion can.

## Mesh samples

`surface_samples()` draws three quarters of its points by triangle and one
quarter by area. By vertex, a floor of two triangles has four points; by area
alone, the coarse shell that closes an outdoor mesh takes nearly all of them.
