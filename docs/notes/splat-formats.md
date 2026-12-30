# Splat file formats

Besides its own PLY, Spirula reads and writes the four formats that
PlayCanvas's `splat-transform` both reads and writes, plus OpenUSD
`ParticleField3DGaussianSplat` (`.usdc`, `.usd`, `.usdz`):

| format | written as | 1M splats, SH 3 | write time | reads |
|---|---|---|---|---|
| PLY | `.ply` | 247 MB | — | everything |
| compressed PLY | `.compressed.ply` | 61 MB | 0.5 s | SuperSplat, PlayCanvas |
| SPZ v4 (v2, v3 too) | `.spz` | 20 MB | 0.9 s | most web viewers |
| GLB, `KHR_gaussian_splatting` | `.glb` | 239 MB | 1.0 s | glTF engines |
| SOG v2 (v3 too) | `.sog`, or loose files beside a `meta.json` | 19 MB | 5.2 s | SuperSplat, PlayCanvas |
| USD (`ParticleField3DGaussianSplat`) | `.usdc`, `.usd`, or uncompressed `.usdz` | ~236 MB | 1.1 s | OpenUSD v26.03+ |

(8 threads, warm cache.) The code is `src/checkpoint/SplatFormats.h` (sniffing, row loop,
`write_splat`), one file per format behind `SplatCodecs.h`, and
`src/app/ModelExport.h` (what a model may be written as). Users reach it
through `spirula export <run|checkpoint|tar|model> <output>` and the GUI's
Export dialog: **File > Export Model...** (the viewer's model, or a finished
run), a splat pane's **Export** button, **Export the model** after training,
and a recent model's menu. The export runs in the background; Activity lists
it, and a note with a folder button says when it ends. Any of these files also
opens in the desktop viewer and the web viewer.

PLY imports accept SuperSplat's `opacity_linear`, including when `opacity` is
also present, and SOG v3 imports accept opacity bytes above 204 (decimated
scenes, up to 1.5625). Values above 1 are clamped to 1, as the SOG spec asks of
a renderer without its opaque-core profile: Spirula cannot represent it.

## Frames

A reader returns rows in the frame the training ran in. A file that carries
Spirula's SuperSplat Y-up tag is turned back, exactly as for a PLY
(`SplatYUp.h`): the tag is a PLY comment, a SOG `meta.json` `comments` entry,
or a GLB `asset.extras` field. GLB's 180° turn about Z, which every
`KHR_gaussian_splatting` writer applies, is undone in the GLB decoder. SPZ
records the coordinate system Adobe's extension names, and the decoder undoes
it; SPZ has no place for the Y-up tag, so an SPZ written Y-up opens turned (the
export warns). The export keeps the source's frame unless `--y-up` (or the
dialog's Up axis) says otherwise.

## What each format refuses or changes

A model whose primitive a format cannot tag is written as the nearest one it
can, with a warning (`export_primitive`):

- 3DGUT: PLY keeps it; every other format gets mip;
- 2DGS: PLY, compressed PLY and SOG keep it; SPZ, GLB and USD get 3D splats whose
  every axis is at least `--disc-thickness` (default 0.01) × the median disc
  axis, since a 2DGS disc's normal axis is near zero (log scale −20) and would
  vanish as a 3D Gaussian;
- mip: GLB and USD have no tag for it, so they get plain 3DGS (and so do 3DGUT and 2DGS).

What would lose more than that is an error:

- spherical-beta lobes: PLY only;
- colour that is not Rec.709 with an sRGB transfer: PLY only, and linear
  Rec.709 also to GLB (`KHR_gaussian_splatting`'s `colorSpace` says so); a PLY
  of a linear or HDR model is written with a warning, since a PLY reader
  outside Spirula takes it for sRGB;
- SH degree 4: PLY, SPZ, SOG v3 and USD; compressed PLY, GLB and SOG v2 (the
  default) stop at 3;
- SPZ positions must stay within ±2048 units (24-bit fixed point, 12
  fractional bits).

A skybox is a warning: the splat file is written without it, and `spirula
export-bg` writes the background beside it ([WebP export](webp-export.md)).

## SOG

Version 3 as splat-transform writes it (`--sog-version 3`): means are 16-bit per axis after
`sign(x) log(1 + |x|)`, split across two WebPs (rounded rather than
truncated, which halves splat-transform's error); rotations are an exp map in
8 bits per axis; scales and the DC colour are 256-entry codebooks
(`quantize_1d`); opacity is the DC image's alpha as `(byte / 204)²`; higher SH
bands are a palette.

Version 2 is the default, because SuperSplat's editor refuses version 3. It
costs about 2% in size (19.0 MB against 18.6 MB for 1M splats) and nothing in
time. It differs from version 3 in three places:
rotations are smallest-three quaternions (the largest component dropped and
made positive, its index in alpha as 252 + index), opacity is linear
(`byte / 255`), and palette labels are 16-bit, so the palette stops at 65536
entries and SH at degree 3. splat-transform reads it back to the same floats.

The palette is the costly part: one k-means over 45-dimensional vectors (SH 3)
for every splat. Its size follows splat-transform's CPU default,
`min(64, 2^floor(log2(n / 1024))) × 1024` entries (64k for 1M splats); its
GPU path searches for a size by colour error instead, which lands smaller. The
fit is two-level so it fits on the CPU in seconds:

1. a coarse k-means of `sqrt(size)` groups on a sample;
2. groups larger than `max(8192, 4 n / groups)` split by a short k-means;
3. each group gets entries in proportion to its weighted error, and its points
   are gathered contiguously and fitted with k-means++ seeding and ten Lloyd
   steps, wide groups one at a time with OpenMP inside, the rest in parallel.

Points are weighted by opacity and a soft footprint term
(`sh_palette_weights`), so faint or tiny splats do not take entries from
visible ones. The output is byte-identical at any thread count.

Against splat-transform 3.13.1 on a 1M-splat SH 3 model: 5.0 s here versus
4.9 s for its WebGPU path, whose smaller palette leaves a higher SH error. Every decoder matches
splat-transform's reading of the same file to float rounding in both
directions, and the SPZ and GLB bytes are identical to its output for the same
rows.

## USD

`src/checkpoint/SplatUsd.cpp` writes and reads OpenUSD
`ParticleField3DGaussianSplat` in binary Crate (`.usdc`, v0.8.0) and
uncompressed, 64-byte-aligned `.usdz` packages without external USD libraries.
Scales are stored linear (`exp`), opacities linear (`sigmoid`), orientations as
`GfQuatf` (`(x, y, z, w)`), and SH coefficients per particle (`[dc, rest...]`,
degree 0..4). Readers also accept half-precision (`positionsh`, `orientationsh`,
`scalesh`, `opacitiesh`, `radiance:sphericalHarmonicsCoefficientsh`).
OpenUSD packs a scalar array with few distinct values, such as 8-bit
opacities, as integers or table indexes; the reader takes both. A file without
an SH degree has the schema's 3. Non-Crate layers (`.usda`) are refused.

The reader takes one splat prim, the default one or else the first by path, and
leaves out other splat prims, transforms on the prim or its parents, `upAxis`
and `metersPerUnit`. Each that matters is a warning in the viewer and in
`spirula export` (`UsdIgnored`, `splat_read_warnings`); an identity transform is
not. A file without `upAxis` counts as Y-up, OpenUSD's fallback. Only the layer
that holds the splats is read, so a transform in a USDZ's `.usda` root goes
unnoticed.

A `.usdz` has to stay under 4 GiB (18.2M splats at SH 3), since OpenUSD reads no
Zip64; past that the export asks for a `.usdc`, which has no limit.

`upAxis` is `Y` for Y-up exports and `Z` otherwise. SuperSplat's frame has Y
down until its viewer turns it, so a Y-up USD gets GLB's half turn about Z as
well. It carries no Spirula tag and opens turned in Spirula (the export warns,
as with SPZ). Desktop viewer and CLI support USD; the standalone web
viewer does not wire `SplatUsd.cpp` yet.

## Web viewer

`viewer/src/splat_bridge.cpp` compiles the same decoders into the WASM
module: JavaScript writes the file (or a loose SOG's `meta.json` and WebPs) to
MEMFS, the decoder fills the viewer's packed splat store row by row, and the
Morton reorder runs as it does after a PLY. A `.glb` goes to the decoder when
its `extensionsUsed` names `KHR_gaussian_splatting`, and a `.ply` when its
header has `element chunk` and `packed_position`. The writers share those
files and drop out at link time. The primitive select's **Auto** follows the
file's tag in every format: mip, 2DGS, or 3DGS when there is none.

## Tests

`splat_formats_test` writes every format and reads it back through the
generic reader with per-attribute tolerances derived from each format's
quantization (SOG v2 among them), plus Y-up and primitive tags, chunked
reads, sniffing, and the codec-level refusals. It also reads `.usdc` files that
OpenUSD wrote (`usd_fixtures.h`, from `tools/gen_usd_fixtures.py`).
`webp_reader_test` covers the
lossless WebP decoder SOG needs. The primitive fallbacks live in
`ModelExport.cpp`; check them with `spirula export` on a 2DGS PLY (scale_2 at
−20) and read the output back.
