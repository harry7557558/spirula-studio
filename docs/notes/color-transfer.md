# The output transfer

A colour space is two independent halves: the **primaries** (which the trainer
calls the gamut) and the **transfer** — how a stored number relates to light.
`--image-color-gamut` / `--splat-color-gamut` answer the first. The second
splits again, into two flags that do different jobs:

| flag | question |
|---|---|
| `--image-color-is-linear`, `--splat-color-is-linear` | does the buffer *store* linear light? |
| `--image-color-transfer`, `--splat-color-transfer` | which curve turns that light into a display value? |

Keeping them apart is what lets a run train in linear light and still land
exactly on its photographs (`is-linear` on, transfer `srgb`), or train in
display values and still carry high dynamic range (`is-linear` off, transfer
`uncharted2`). One expression covers every combination:

```
display = TONE( M · (is_linear ? c : EOTF_sRGB(c)) )
```

`TONE` is the transfer:

| value | display encode |
|---|---|
| `none` (unset) | image side: `srgb`. splat side: whatever the image side resolved to |
| `srgb` | sRGB OETF, clipped at black and open above — the default, and what matches a photograph |
| `srgb-clamped` | clipped to `[0,1]`, then the OETF |
| `aces` | Narkowicz ACES fit, clipped, then the OETF |
| `filmic` | Hejl / Burgess-Dawson (its gamma is baked in) |
| `uncharted2` | Hable, white at 11.2, clipped, then the OETF |

One function does all of it, forward and backward, on both backends:
`working_to_display` in `src/shaders/pixel_wise.slang`, with the host mirror
(`tone_encode` / `tone_decode`) in `src/core/ColorSpace.h`. Transfer and
linearity are both compile-time axes — template parameters in CUDA,
specialization constants in Vulkan — so the curve and its decode fold away.
`colorspace::Transfer` fixes the numbering and every layer passes it as that
`int`: the engine API, the GUI viewport combo and the web viewer's `uTransfer`
uniform all agree on it.

## What each flag decides

**`*-color-is-linear`** is a statement about the buffer.

- On the image side it says how to read the files. `auto` takes it from an
  EXR, which declares itself scene-linear, and assumes display-encoded
  otherwise.
- On the splat side it is also the optimizer switch: linear storage turns on
  the encoded colour steps and the colour trust region
  (`OptimConfig::color_is_linear`), described
  [below](#linear-storage-and-the-optimizer).
- Unset on the splat side follows the images.

**`*-color-transfer`** is a statement about the curve out of that buffer, and
it does not reach the optimizer at all. Unset on the splat side follows the
image side, which is what keeps the render matching the photographs.

## Linear storage and the optimizer

Linear coefficients are what gets stored and exported, but Adam does not step
them all in linear units: no one step size suits a shadow at 0.005 and a lamp
at 5.

- **DC** is stepped on `x = splat_dc_encode(dc)`, a log of the colour, so a
  step is a relative change. A rail of `kSh0 * sqrt(2 * eps_tr / opacity)` in
  `x` bounds it, and `eps_tr` falls 100x over the run. At the default rate the
  rail starts about 10x under `--features-dc-lr` and ends 100x under it, so
  the rail sets the DC's pace more than the rate does.
- **SH** is stepped in that encoded space too, linearized about the splat's
  DC colour and paced against the DC: `--sh-relative-step`, on by default.

### `--sh-relative-step`

Off, SH takes coefficient steps at `--features-sh-lr`, clipped to
`kSh0 * sqrt(4 * eps_tr * c / opacity)` with `c` the DC colour. That law and
the DC's scale differently with brightness: the DC's step shrinks as `c`, the
SH clip only as `sqrt(c)`. Where both are clipped an SH coefficient moves
`16 / sqrt(c)` times further against the DC colour than it does in
display-encoded training, about 70x at `c = 0.05`. On a dark splat the SH
takes over colour the DC should hold. Seen from a narrow range of directions
(a walk past a surface rather than an orbit around it) every SH band is close
to constant, so nothing resists: the DC drifts to a tint that the SH cancels
along the trained directions only, and views off the capture path show patches
of false colour on dark surfaces. The tell is a model whose render with SH
switched off is tinted at the training poses.

On, with `k = d(dc)/dx` (`splat_dc_encode_inv_grad`, per channel, taken no
darker than the black floor), the SH gradient is multiplied by `k`, Adam runs
on that behind the DC rail times `features_sh_lr / features_dc_lr`
(`ColorTrustState::for_sh`), and the step is multiplied by `k` on the way
back. Both steps ride their rails for most of a run, so an SH coefficient
moves that ratio of the DC coefficient's step at every brightness, and
`--features-sh-lr` matters only through the ratio.

Display-encoded training's own ratio, 0.05 at the default rates, is too tight
in linear light: a view-dependent change of x% of a display value is 2.4x% of
the linear one, more across a highlight, and the rails leave a coefficient
of an opaque splat about 0.4 of its colour to travel in 30k steps. The `hdr`
preset sets `--features-sh-lr 0.001`: ratio 0.2, about 1.7 of the colour. At
ratio 0.8 the false colour is back. Turning the option off also takes that
rate down to 1e-4, where the old law was tuned, unless it was set by hand; a
checkpoint from before the option resumes with it off.

`hdr` preset, 30k steps, measured 2026-12-06. Held-out `alcc_psnr` and LPIPS-A
(`alcc_lpips_alex`); "SH chroma" is the mean CIELAB chroma difference between
renders with and without SH at training poses. The walks hold out whole
positions. One run each unless marked; the ACES capture's 15 views move
0.5 dB between identical runs, the bracketed walks up to 0.1:

| capture | alcc_psnr off / on | LPIPS-A off / on | SH chroma off / on |
|---|---|---|---|
| night street walk, 5 brackets (2 runs) | 25.16 / 25.16 | 0.359 / 0.357 | 6.7 / 4.6 |
| night alley walk, 5 brackets | 32.61 / 32.55 | 0.185 / 0.186 | 5.5 / 3.0 |
| daytime square walk, 5 brackets (2 runs) | 19.48 / 19.43 | 0.398 / 0.400 | 9.2 / 6.2 |
| interior walk | 24.08 / 24.06 | 0.293 / 0.296 | 3.9 / 2.8 |
| 16-bit ACES2065-1 interior (2 and 4 runs) | 24.81 / 24.68 | 0.244 / 0.250 | 2.6 / 2.3 |
| room | 32.60 / 32.28 | 0.141 / 0.144 | 2.7 / 2.0 |
| garden | 28.32 / 28.18 | 0.117 / 0.120 | 3.6 / 3.2 |
| bonsai | 33.19 / 32.78 | 0.115 / 0.118 | 3.2 / 2.6 |
| kitchen | 32.27 / 32.17 | 0.088 / 0.089 | 3.8 / 3.4 |

The walks are level within that noise, and the densely covered scenes give up
0.1 to 0.4 dB of view-dependent detail, which is what `--sh-relative-step 0`
buys back for a capture that orbits its subject. Off the street walk's path,
the stray chroma in raised views (band-passed, blotches a few percent of the
frame wide) falls from 2.8 to 2.1, where the `3dgs` preset has 2.15.

What the rate does, and why lowering it under the old law is not the same
thing (street walk: `alcc_psnr`, SH chroma, stray chroma; interior walk and
bonsai: `alcc_psnr`, LPIPS-A):

| | street walk | interior walk | bonsai |
|---|---|---|---|
| on, 2.5e-4 | 25.13, 2.6, 1.9 | 23.87, 0.303 | 32.31, 0.120 |
| on, 1e-3 | 25.16, 4.6, 2.1 | 24.06, 0.296 | 32.78, 0.118 |
| on, 4e-3 | 25.20, 6.0, 2.9 | | |
| off, 1e-4 | 25.16, 6.7, 2.8 | 24.08, 0.293 | 33.19, 0.115 |
| off, 1e-5 | 25.24, 3.8, 2.0 | 23.99, 0.298 | 32.51, 0.118 |

Left out, on bonsai (`alcc_psnr`: 33.19 off, 32.31 on at ratio 0.05, where
these ran) and the street walk:

- relative steps without the SH rail: 32.85, and the DC stays tinted (6.2);
- no rail on the DC either: 32.55;
- an sRGB-shaped encode for DC and SH with no rails, which is display-encoded
  training's own law: 30.57;
- the old law instead, with its SH regularizer scaled to display units:
  32.92, and the tint does not move (6.9).

Bracketed captures need whole positions held out to judge any of this. With
every eighth image held out the other brackets of a position stay in
training, and SH overfit to it scores as a gain: about 0.15 dB on the street
walk.

## Why a tone curve is worth having

Under `srgb`, the OETF is monotone and unbounded above, so a photograph whose pixel
reads 0.99 is explained by a splat at linear 0.977 and nothing more. Every
capture that nearly clipped is reconstructed as if it had not been bright.

A shouldered curve moves the same 0.99 much further out:

| transfer | display 0.5 -> | display 0.99 -> | display 1.0 -> |
|---|---|---|---|
| `srgb` | 0.214 | 0.977 | 1.0 |
| `aces` | 0.149 | 4.29 | 7.24 |
| `filmic` | 0.174 | 11.2 (capped) | 11.2 (capped) |
| `uncharted2` | 0.646 | 10.1 | 11.2 |

(scene-linear values, for `is-linear` storage.) So
`--splat-color-transfer uncharted2` buys about 3.5 stops of headroom above
what a display-referred fit can represent. Two consequences:

- **The model must be viewed with the transfer it was trained with.** The
  numbers above are also the rescaling of every mid-tone, so the wrong choice
  in the viewer is a visibly wrong exposure, not a subtle shift. The GUI
  viewport and `viewer/` both offer the same list beside a linear toggle.
- **`--overexposure-reg` pulls the other way.** It penalizes working-space
  values outside `[0,1]`, which is exactly the range a tone curve exists to
  escape. It is 0 by default; leave it there (the `meshing` preset sets it to
  10 and should stay on `srgb`).

The `hdr` preset deliberately stays on `srgb`: its point is to train in linear
light and reproduce the input images, which a tone curve would break.

## The clip is straight-through

Where a curve is clipped, the forward value is clipped and the gradient is
not (`xfer_clamp01`, `xfer_max0`). A true clip has zero gradient above white,
which strands any splat that overshoots in a view where the target is *below*
white — it can never be pulled back. Straight-through is strictly better:
where the target is at white the loss gradient is zero either way, and where
it is below white the splat still gets pushed down.

`filmic` reaches 1.0 only at infinity, so its inverse is capped at
`kTransferWhite` (11.2, borrowed from Hable) rather than diverging. That is
the only place the curves are not exact inverses of each other.

## What else the pair decides

- **Seed colours.** The point cloud has its own triple,
  `--point-color-is-linear` / `-transfer` / `-gamut`, each following the
  image side when unset, since a reconstruction samples its colours from the
  photographs. Where it differs from the splat side, `PointToSplat`
  (`TrainerCore.cpp`) takes each seed to its display value and back out
  through the splat side; the tone round trip is skipped when the two
  transfers match, because the clipped curves do not invert. An `--init-ply`
  DC goes through the same conversion.
- **The noise background.** `--background-transparency-suppression noise` draws in display space
  and inverts both halves per pixel, so mid-grey stays mid-grey on screen.
  `--background-match-luminance` first raises the draw to a per-image power,
  computed on the host each step from the photo's mean luma and its current
  PPISP exposure (`_bg_luma_exponent`), that puts the draw's median on that
  luma ahead of the exposure, so a night capture is not plugged with haze to
  hide a mid-grey background. The draw's 0 and 1 are fixed points, so the
  `pseudorandom` corners are unaffected once the warm-up is over.

## `none` is unset, everywhere

Both front ends spell an unset string field `none`, and the GUI writes it
literally when a preset gave the field a value. `resolve_color` treats `""`
and `"none"` alike for all four colour fields; `colorspace::transfer_or` takes
the fallback the caller wants for that case.
