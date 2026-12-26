# Checkpoint PLY and SuperSplat export

Each save writes one PLY and one TAR directly into the run folder:

```text
outputs/example/
  config.json
  example.ply
  example.tar
```

With `save_only_latest_checkpoint=false`, each pair includes its step:
`example_step-000030000.ply` and `example_step-000030000.tar`. There are no
PLY copies, hard links or per-step checkpoint directories. The latest-only
mode replaces the named pair and prunes retained step pairs and legacy
checkpoint directories after the new save succeeds.

Enable `--export-refinement-score true` (or **Export refinement score** in
advanced run settings) to add a float `refinement_score` property to each
vertex in training PLY saves. It uses the same per-splat value as the training
viewport, before display normalization and color mapping, and follows the same
filtering and order as the exported splats. Scores depend on the training
step and densification settings; they are not a permanent quality metric.
Before the first training step, the property is zero.

Except with `--densify-learned-score`, the score covers only the steps since
the last refine step (at most `--refine-every`), reduced by
`--densify-score-mode`. A splat no view drew in those steps scores zero. A
save made right after a refine step is all zeros, or with a transformed score
(below) the scores that refine drew from. Densification stops at
`max(--refine-stop-iter, steps - --refine-stop-num-iter)` and later saves keep
the window before it: a default 30k run's final PLY scores steps 27,401 to
27,499.

The extra property uses four bytes per exported splat. A transformed score
(`--densify-final-score-power` other than 1, `--split-weight-by-renders`, a
clipped learned score or `--roi-region`) also makes densification hold
eight bytes a splat of `--cap-max` for a separate sampling-weight buffer. This
option applies to training saves, not exports from an existing PLY or
checkpoint. Spirula's PLY reader and `spirula export` drop this property when
rewriting a model.

With `--export-y-up false` (default), the PLY uses native coordinates.
Enable `--export-y-up true` or **Export Y-up PLY** to save that same file for
SuperSplat. Geometry, SH and spherical-beta lobe axes rotate together.

The desired viewer transform is `Rz(180 degrees) * Rx(+90 degrees)` (equivalently
`Ry(180 degrees) * Rx(-90 degrees)`), mapping `(x,y,z)` to `(-x,z,y)` to match
SuperSplat's X+90 degree export convention. PlayCanvas applies `Rz(180 degrees)`
when importing PLY, so the export bakes `Rx(+90 degrees)`: `(x,y,z) -> (x,-z,y)`.
The composition on import is `(-x,z,y)`, keeping native +Z upright and aligned
with SuperSplat's default heading.

The header marks this convention with
`comment spirula_coordinate_system supersplat_y_up`. Spirula's shared PLY
reader reverses it while decoding, including when meshing or initializing a
new training run. Unmarked PLY files retain their existing interpretation.
Positions and quaternions use direct formulas; SH uses the nonzero terms of
fixed band matrices, and lobe axes use the same axis swap. No general
similarity transform or second file pass is needed.

A skybox run's `background.webp` has its own setting,
`--background-export-y-up` (**Export Y-up background**, on by default), and
does not depend on `--export-y-up`. When it is on, the panorama is upright in
the world SuperSplat shows the Y-up PLY in, native (-x, z, y): native +Z at
the top, native +Y at the centre and native +X to its right, which is how
SuperSplat's skybox samples an equirectangular image (+Y up, +Z at the centre,
-X to the right). A Z-up PLY turned upright by X +90 degrees in SuperSplat
(keeping the import's Z 180 degrees baseline) shares both the up direction and
the heading. Off, the image keeps the training axes (+Y at the top,
+Z at the centre). Either image ends with a private WebP chunk, `SPRL`,
holding `sky_frame supersplat_y_up` or `sky_frame training_axes`, so viewers
can tell the two apart; the GUI and the web viewer read it, and take an older
untagged `background.webp` as training axes. The trained sky in the TAR stays
in native coordinates either way.

Saving stages bounded GPU chunks and overlaps packing/device transfers with
disk writes. Reading overlaps disk reads with decoding. Training state in the
TAR, cameras, `scene_transform.json` and `gauge.txt` remain in native coordinates.
Resume reads the TAR directly, without a PLY conversion or loss of filtered
splats and optimizer state.

Run-folder resolution selects the greatest saved step from archive metadata;
an explicit TAR or paired PLY selects that checkpoint. Legacy `state.tar`,
`splat.ply` and `step-*.ckpt` folders remain readable.
