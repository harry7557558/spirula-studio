# Icon themes: ideas not taken

Brainstormed from three angles (rendering style, mathematical form, design
movement) for round one, then from geometry and pose for round two. These
looked promising but did not make it, with the reason.

## Round one (superseded)

Thirteen designs on one spiral (b = 0.18, k = 0.30) from one three-quarter
camera, mostly hand-shaded. Review: too alike in geometry and pose, and a
protoconch ball capped the inner end. Each technique could return on its
own geometry:

- **porcelain** -- cutaway through the coiling plane, glazed, siphuncle shown.
- **splat** -- rings of flat Gaussians, peak response, viewed from below.
- **glass** -- zero-thickness glass sheets, Fresnel per wall crossing.
- **synthwave** -- neon wires as glow accumulated along the ray, grid floor.
- **blueprint** -- x-ray wireframe with log-polar construction lines.
- **bauhaus** -- primary-coloured chambers, two-tone cel shading, ink seams.
- **deco** -- ribbed gold on a sunburst with arcs one whorl apart.
- **voxel** -- exact DDA through a voxel grid of the shell's SDF.
- **phosphor** -- a lattice of 3D points ringed by camera frusta.
- **nacre** -- thin-film interference on the whole shell; now in `pearls` and `specimen`.
- **stained** -- panes cut along the tube's coordinates, leaded.
- **fossil** -- endless outward whorls smooth-blended into a slab.

## Round two: parked concepts

- **Hanging lamp.** The shell inverted as a porcelain lampshade lit from
  inside, growth lines as a lithophane. Too close to `abyss`.
- **Rose window.** Spiral tracery throwing coloured shafts into a dusty nave.
  The tracery repeats `neon`'s pattern.
- **Amber or ice inclusion.** Too close to `paperweight`.
- **Raked zen garden.** Grooves along the spiral at low sun. Grey on grey
  at 32 px, and another top-down view.
- **Ukiyo-e woodblock.** Indigo wave bands, red sun, keylines. Still the
  first stylised design to add if a slot opens.
- **Latte art.** A cream spiral in a cup. Charming but kitsch.

## Round two: variants tried and dropped

- `stairwell`: unbounded upward the stair blocked all light, so it ends at an
  opening; a sun near the zenith flattened the funnel.
- `quilling`: a long open living chamber left an empty white crescent.
- `specimen`: a full-strength thin film looked like holographic foil, not
  nacre; a frontal view was flat; grey or beige backdrops lost it at 32 px.
  Turned to show its outside, a white coil with sutures, it lost the septa;
  it is turned 180 degrees in its own plane instead, aperture to the left.
- `paperweight`: on bare walnut the dome refracted the dark desk and went
  muddy brown, so a white letter lies under it. A uniform dye left the inner
  whorls clear: optical depth scales with whorl size.
- `abyss`: fine caustics averaged away along each ray; the shafts need broad
  beams. Backlit by the sun the shell went black.
- `galaxy`: products of sines in arm coordinates made combs and dashes;
  jittered Gaussian clusters replaced them. A warm disc under blue arms
  mixed to grey.
- `beach`: lying flat the shell looked squashed from a low camera; fine
  growth lines aliased into ribs; a backlit shell went dull lilac.
- `armillary`: a window alone left the brass reflecting darkness.
- `ribbon`: polished bronze reflected the blue sky and vanished at small
  sizes; matte weathering steel reads.
- `neon`: without haze in the air the tubes read as flat white lines.
- `engraving`: apex-on from above it duplicated `stairwell`.
- `jetty`: sine ripples on water or bed read as a zigzag maze; regular
  boulder lattices read as knitting; rounded sine-crossing lumps read as
  river stones under flat light. Faceted blocks on hashed lattices, dark
  basalt and a stronger sun replaced them. Ripple normals on the brine
  read as golf-ball dimples; patches of roughness replaced them.

## Shipping format

Choosing each file's encoding by PSNR against the render failed: the
render is noisy, and JPEG's smoothing of that noise counted as error. An
8-bit palette blotched the icons' gradients.

## Mathematical forms

- **Log-polar Droste lattice.** Shear `ln z` so the spiral is straight,
  domain-repeat one chamber cell, scale the distance back by `r`. Reads as
  the classic fractal again.
- **Phyllotaxis / Doyle spiral of spheres.** Spheres at golden-angle steps
  shrinking geometrically. Reads as a pine cone or sunflower before a shell;
  `pearls` keeps the single geometric strand.
- **Möbius / inversion unwrapping.** A straight ringed rod sent through a
  sphere inversion into a nested spiral. The Lipschitz factor blows up near
  the centre, and it reads as abstract chrome.
- **Helico-spiral parameter sweep.** Raup's coiling space across the banner
  width. The icon and banner would stop being the same object.
- **Hopf fibration rings.** Reads as rings, not a coil.
- **Gyroid-filled cutaway.** Fine cells alias at icon size.
- **Stacked translucent slices (CT stack).** Moiré at grazing angles.

## Rendering styles

- **Solid dispersive glass rod.** A solid rod is a cylindrical lens and
  showed only an inverted dark studio, like black chrome.
- **Self-reflecting mirror ("mercury").** Bland against a plain studio.
- **Risograph / two-ink halftone.** Halftone dots alias below 64 px.
- **Volumetric density march (micro-CT).** Soft and low-contrast at 16 px.

## Design movements

- **Lacquer and kintsugi.** Red lacquer, gold-filled septa seams on black.
- **Y2K chrome.** Pale sky, liquid chrome, pink-blue Fresnel.
- **Memphis pop.** Busy background shapes do not survive 32 px.
- **Brutalist concrete.** Grey on grey; the weakest at small sizes.
