# Reading camera RAW

`src/core/RawImage.{h,cpp}` reads camera RAW files through LibRaw
(LGPL-2.1 / CDDL-1.0), so a scan of NEF, CR2, CR3, ARW, RAF, ORF, RW2, PEF,
NRW or DNG photos trains without a develop step and its intermediate copies (a
16-bit PNG of a 45 MP sensor is ~50 MB; a scene of a thousand is 50 GB).

LibRaw is optional. `SS_LIBRAW=AUTO` (default) uses it when `libraw_r` (or
`libraw`) is found, `ON` insists, `OFF` never. LibRaw is linked dynamically.
Without it a RAW file is refused with "this build of Spirula cannot read those
(built without LibRaw)", and a DNG keeps the TIFF reader's "develop it first".

## What the reader returns

16-bit RGB, linear, Rec.709 primaries, white balance as shot. It reaches the
trainer as `UINT16` and declares itself linear (`imagefile::declared_color_space`,
format "RAW"), which is how a linear 16-bit TIFF or EXR is already recognised;
nothing else needs setting.

| LibRaw setting | value | why |
|---|---|---|
| `use_camera_wb` | 1 | colour as shot; a grey card in the take is a later fit |
| `output_color`, `gamm` | 1 (sRGB), 1/1 | linear Rec.709 |
| `no_auto_bright` | 1 | no per-image brightness |
| `adjust_maximum_thr` | 0 | the sensor's white point is 1.0 in every file; LibRaw would otherwise rescale to the file's own brightest value and exposures stop being comparable |
| `highlight` | 0 | clip; no reconstruction |
| `user_qual` | 3 (AHD), `half_size` 0 | full resolution; half size is faster and 7 % less sharp. The trainer's area resize does the shrinking |
| `user_flip` | 0 | stored orientation, as for TIFF and PNG; the EXIF Orientation is not applied, so portrait photos stay sideways, consistently |

A 45.7 MP Z8 file takes 2.3-3.1 s and peaks at about 700 MB (~15 bytes per
pixel: LibRaw's working image, then the developed copy; LibRaw is recycled
before the result is copied out). LibRaw demosaics with OpenMP when it was
built with it (6.3 s CPU in 2.5 s here), so several loader workers decoding at
once share the cores rather than add to them; `threads` only sets the sRGB8
conversion.

At most 4 decodes run at once, and together they may hold a quarter of the
machine's RAM (`core/DecodeGate.h`; 16 bytes per pixel counted, a bigger file
still runs, alone). 16 loader threads on one 45.7 MP file: 9.9 GB peak without
the limit, 2.7 GB with it, in the same 12 s. The cores were already full.

The EXIF focal length reaches the SfM as it does for a JPEG: NEF and the other
TIFF-based formats carry their EXIF in the first directory, which `readExif`
reads (`FocalLengthIn35mmFilm`, else focal length and focal-plane resolution).

Against `dcraw_emu -w -q 3 -4 -o 1 -c 0` at full size the result is
bit-identical. Against its half-size output (area-shrunk to match) the red and
green medians differ by under 0.01 stop after one common gain (-0.005); blue
by 0.04-0.08 stop in the dark tungsten-lit frames tested, where blue is near
0.003, which is the difference between binning and demosaicing, not a scale.
`dcraw_emu` leaves `adjust_maximum_thr` at 0.75, so its own brightness moves
0.15-0.38 stop between frames of one scene; `-c 0` matches this reader.

## Test

`raw_decode` builds a flat DNG and checks the white point, a neutral patch and
the size. `SPIRULA_TEST_RAW=<file>` decodes a real file, prints size, time and
channel means; `SPIRULA_TEST_RAW_OUT=<file.ppm>` also writes it as a 16-bit
linear PPM for comparison with another developer.
