#include "data/rosbag/RosImage.h"

#include "external/stb_image.h"

#include <algorithm>
#include <cstring>

namespace spirula::rosbag {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

uint8_t clamp8(float v) { return (uint8_t)std::min(255.0f, std::max(0.0f, v + 0.5f)); }

// Bilinear demosaic; `pattern` names the 2x2 tile's colours row by row.
void debayer(const uint8_t* src, size_t step, int w, int h, const std::string& pattern, uint8_t* out) {
    int colour[4];
    for (int i = 0; i < 4; i++) colour[i] = pattern[i] == 'r' ? 0 : pattern[i] == 'g' ? 1 : 2;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float sum[3] = {0, 0, 0};
            int cnt[3] = {0, 0, 0};
            const int own = colour[(y & 1) * 2 + (x & 1)];
            for (int dy = -1; dy <= 1; dy++) {
                const int yy = y + dy;
                if (yy < 0 || yy >= h) continue;
                for (int dx = -1; dx <= 1; dx++) {
                    const int xx = x + dx;
                    if (xx < 0 || xx >= w) continue;
                    const int c = colour[(yy & 1) * 2 + (xx & 1)];
                    // The pixel's own colour is its own value, never averaged.
                    if (c == own && (dx || dy)) continue;
                    sum[c] += src[(size_t)yy * step + xx];
                    cnt[c]++;
                }
            }
            uint8_t* o = out + ((size_t)y * w + x) * 3;
            for (int c = 0; c < 3; c++) o[c] = cnt[c] ? clamp8(sum[c] / cnt[c]) : 0;
        }
}

void yuv(int Y, int U, int V, uint8_t* o) {
    const float c = 1.164f * (float)(Y - 16), d = (float)(U - 128), e = (float)(V - 128);
    o[0] = clamp8(c + 1.596f * e);
    o[1] = clamp8(c - 0.392f * d - 0.813f * e);
    o[2] = clamp8(c + 2.017f * d);
}

}  // namespace

bool picture_encoding(const std::string& enc_in) {
    const std::string e = lower(enc_in);
    static const char* kOk[] = {"mono8", "8uc1", "mono16", "rgb8", "bgr8", "rgba8", "bgra8", "8uc3",
                                "8uc4", "rgb16", "bgr16", "rgba16", "bgra16", "16uc3", "yuv422",
                                "uyvy", "yuv422_yuy2", "yuyv", "yuy2"};
    for (const char* k : kOk)
        if (e == k) return true;
    return e.rfind("bayer_", 0) == 0;
}

std::string sniff_codec(const uint8_t* d, size_t n) {
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return "jpeg";
    if (n >= 8 && std::memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0) return "png";
    if (n >= 5 && ((d[0] == 0 && d[1] == 0 && d[2] == 1) || (d[0] == 0 && d[1] == 0 && d[2] == 0 && d[3] == 1))) {
        const size_t at = d[2] == 1 ? 3 : 4;
        const uint8_t nal = d[at];
        // H.265 NAL types sit in bits 1-6 (VPS 32 .. SPS 33); H.264 in bits 0-4.
        const int h265 = (nal >> 1) & 0x3F, h264 = nal & 0x1F;
        if ((nal & 0x81) == 0 && h265 >= 32 && h265 <= 40) return "h265";
        if (h264 >= 1 && h264 <= 23) return "h264";
        return "h264";
    }
    return "";
}

bool decode_rgb8(const CompressedImageMsg& m, Rgb8& out, std::string& error) {
    const std::string codec = sniff_codec(m.data, m.size);
    const std::string fmt = lower(m.format);
    if (fmt.find("compresseddepth") != std::string::npos) {
        error = "a compressed depth image";
        return false;
    }
    if (codec != "jpeg" && codec != "png") {
        error = codec.empty() ? "unknown picture format '" + m.format + "'"
                              : codec + " video in a CompressedImage is not read yet";
        return false;
    }
    int w = 0, h = 0, comp = 0;
    unsigned char* px = stbi_load_from_memory(m.data, (int)m.size, &w, &h, &comp, 3);
    if (!px) {
        error = std::string("undecodable ") + codec + ": " + (stbi_failure_reason() ? stbi_failure_reason() : "?");
        return false;
    }
    out.width = w;
    out.height = h;
    out.rgb.assign(px, px + (size_t)w * h * 3);
    stbi_image_free(px);
    return true;
}

bool decode_rgb8(const ImageMsg& m, Rgb8& out, Depth16& depth16, std::string& error) {
    const std::string e = lower(m.encoding);
    const int w = (int)m.width, h = (int)m.height;
    if (w <= 0 || h <= 0) {
        error = "empty image";
        return false;
    }
    int bpp = 0;   // bytes per pixel in the message
    if (e == "mono8" || e == "8uc1" || e.rfind("bayer_", 0) == 0) bpp = e.find("16") != std::string::npos ? 2 : 1;
    else if (e == "mono16") bpp = 2;
    else if (e == "rgb8" || e == "bgr8" || e == "8uc3") bpp = 3;
    else if (e == "rgba8" || e == "bgra8" || e == "8uc4") bpp = 4;
    else if (e == "rgb16" || e == "bgr16" || e == "16uc3") bpp = 6;
    else if (e == "rgba16" || e == "bgra16") bpp = 8;
    else if (e == "yuv422" || e == "uyvy" || e == "yuv422_yuy2" || e == "yuyv" || e == "yuy2") bpp = 2;
    else {
        error = "image encoding '" + m.encoding + "' is not a picture this reads";
        return false;
    }
    const size_t step = m.step ? m.step : (size_t)w * bpp;
    if (step < (size_t)w * bpp || m.size < step * (size_t)(h - 1) + (size_t)w * bpp) {
        error = "image data shorter than its size";
        return false;
    }
    out.width = w;
    out.height = h;
    out.rgb.resize((size_t)w * h * 3);
    uint8_t* o = out.rgb.data();
    const uint8_t* s = m.data;

    // 16-bit samples down to 8 bits, by the shift the first frame settled.
    std::vector<uint8_t> narrowed;
    size_t nstep = step;
    if (bpp == 2 && e != "yuv422" && e != "uyvy" && e != "yuv422_yuy2" && e != "yuyv" && e != "yuy2") {
        auto at = [&](const uint8_t* p) { return m.big_endian ? (int)(p[0] << 8 | p[1]) : (int)(p[1] << 8 | p[0]); };
        if (depth16.shift < 0) {
            int top = 0;
            for (int y = 0; y < h; y += 4)
                for (int x = 0; x < w; x += 4) top = std::max(top, at(s + (size_t)y * step + 2 * (size_t)x));
            int bits = 0;
            while ((1 << bits) <= top && bits < 16) bits++;
            depth16.shift = std::max(0, bits - 8);
        }
        narrowed.resize((size_t)w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                narrowed[(size_t)y * w + x] =
                    (uint8_t)std::min(255, at(s + (size_t)y * step + 2 * (size_t)x) >> depth16.shift);
        s = narrowed.data();
        nstep = (size_t)w;
        bpp = 1;
    }
    if (bpp == 6 || bpp == 8) {   // 16-bit colour: the high byte
        const int ch = bpp / 2;
        const bool bgr = e[0] == 'b';
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const uint8_t* p = s + (size_t)y * step + (size_t)x * bpp;
                uint8_t* q = o + ((size_t)y * w + x) * 3;
                for (int c = 0; c < 3; c++) {
                    const int src = bgr ? 2 - c : c;
                    q[c] = m.big_endian ? p[2 * src] : p[2 * src + 1];
                }
                (void)ch;
            }
        return true;
    }
    if (e.rfind("bayer_", 0) == 0) {
        const std::string pattern = e.substr(6, 4);
        if (pattern.size() != 4 || pattern.find_first_not_of("rgb") != std::string::npos) {
            error = "unknown Bayer pattern in '" + m.encoding + "'";
            return false;
        }
        debayer(s, nstep, w, h, pattern, o);
        return true;
    }
    if (bpp == 1) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint8_t* q = o + ((size_t)y * w + x) * 3;
                q[0] = q[1] = q[2] = s[(size_t)y * nstep + x];
            }
        return true;
    }
    if (bpp == 2) {   // packed 4:2:2, two pixels per four bytes
        const bool uyvy = e == "yuv422" || e == "uyvy";
        for (int y = 0; y < h; y++)
            for (int x = 0; x + 1 < w; x += 2) {
                const uint8_t* p = s + (size_t)y * step + (size_t)x * 2;
                const int y0 = uyvy ? p[1] : p[0], u = uyvy ? p[0] : p[1], y1 = uyvy ? p[3] : p[2],
                          v = uyvy ? p[2] : p[3];
                yuv(y0, u, v, o + ((size_t)y * w + x) * 3);
                yuv(y1, u, v, o + ((size_t)y * w + x + 1) * 3);
            }
        return true;
    }
    // 3 or 4 bytes: RGB or BGR, alpha dropped. OpenCV's 8UC3 is BGR.
    const bool bgr = e[0] == 'b' || e == "8uc3" || e == "8uc4";
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t* p = s + (size_t)y * step + (size_t)x * bpp;
            uint8_t* q = o + ((size_t)y * w + x) * 3;
            q[0] = bgr ? p[2] : p[0];
            q[1] = p[1];
            q[2] = bgr ? p[0] : p[2];
        }
    return true;
}

bool decode_rgb8(const Connection& c, const uint8_t* data, size_t n, Rgb8& out, Depth16* depth16,
                 std::string& error, Header* header) {
    if (c.type == "sensor_msgs/msg/Image") {
        ImageMsg m;
        if (!decode_image(c, data, n, m)) {
            error = "malformed Image message";
            return false;
        }
        if (header) *header = m.header;
        Depth16 local;
        return decode_rgb8(m, out, depth16 ? *depth16 : local, error);
    }
    if (c.type == "sensor_msgs/msg/CompressedImage" || c.type == "foxglove_msgs/msg/CompressedVideo") {
        CompressedImageMsg m;
        if (!decode_compressed_image(c, data, n, m)) {
            error = "malformed CompressedImage message";
            return false;
        }
        if (header) *header = m.header;
        return decode_rgb8(m, out, error);
    }
    error = c.type + " is not an image";
    return false;
}

}  // namespace spirula::rosbag
