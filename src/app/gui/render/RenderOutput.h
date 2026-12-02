#pragma once

// What an export of a RenderProject writes and with what: how many frames,
// at what size, which encoder, and the sink they go into. Shared by the
// render mode and `spirula render`.

#include "app/gui/render/FrameSink.h"
#include "app/gui/render/RenderProject.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace gui::render {

// Frames the output has: one a photo, a loop's last left out.
int frame_count(const RenderProject& p);
// The size frames are rendered at: at least 16, even for an encoder.
void output_size(const Output& o, int& W, int& H);
bool output_is_mp4(const Output& o);
// What a render would replace: frame files in the folder for frames, else 1
// when the file is there.
int existing_output(const Output& o);

// Blocking until done or `cancel`. What `spirula encode --probe` says this GPU
// encodes: a bit per Codec up to Av1 and each one's largest frame; else 0.
int probe_builtin_encoder(int max[3][2], const std::atomic<bool>& cancel);
// ffmpeg's encoders, empty when there is no ffmpeg.
std::vector<std::string> probe_ffmpeg_encoders(const std::string& ffmpeg,
                                               const std::atomic<bool>& cancel);
bool builtin_encodes(int codecs, const int max[3][2], Codec codec, int width, int height);

// `gpu`: the built-in encoder takes this output. `ffmpeg_encoders` null when
// not known yet, which assumes the usual first choice.
Encoder pick_encoder(const Output& o, bool gpu, const std::string& ffmpeg,
                     const std::vector<std::string>* ffmpeg_encoders);

// The sink for `p`'s output: an encoder for an MP4 or WebM (`e`), a GIF,
// numbered frames in a folder, or one photo.
std::unique_ptr<FrameSink> open_output_sink(const RenderProject& p, const Encoder& e, int frames);

}  // namespace gui::render
