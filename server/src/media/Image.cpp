// Image pipeline for untrusted uploads: libjpeg(-turbo), libpng (simplified API), libwebp.
#include "media/Image.h"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <memory>

#include <jpeglib.h>
#include <png.h>
#include <webp/decode.h>

namespace vc::media {
namespace {

struct Rgb {
    int w = 0, h = 0;
    std::vector<uint8_t> px; // RGB, 3 bytes per pixel
};

void checkDims(int64_t w, int64_t h, const ImageLimits& lim) {
    if (w <= 0 || h <= 0) throw ImageError(422, "invalid image dimensions");
    if (w > lim.maxSide || h > lim.maxSide) throw ImageError(422, "image side larger than " + std::to_string(lim.maxSide) + " px");
    if (w * h > lim.maxPixels) throw ImageError(422, "image has too many pixels");
}

// ---- EXIF orientation (APP1 "Exif\0\0" + TIFF) -------------------------------------------------
int exifOrientation(const uint8_t* d, size_t n) {
    if (n < 14 || std::memcmp(d, "Exif\0\0", 6) != 0) return 1;
    const uint8_t* t = d + 6;
    size_t tn = n - 6;
    bool le;
    if (t[0] == 'I' && t[1] == 'I') le = true;
    else if (t[0] == 'M' && t[1] == 'M') le = false;
    else return 1;
    auto u16 = [&](size_t o) -> uint32_t { if (o + 2 > tn) return 0; return le ? (t[o] | (t[o + 1] << 8)) : ((t[o] << 8) | t[o + 1]); };
    auto u32 = [&](size_t o) -> uint32_t {
        if (o + 4 > tn) return 0;
        return le ? (t[o] | (t[o + 1] << 8) | (t[o + 2] << 16) | (static_cast<uint32_t>(t[o + 3]) << 24))
                  : ((static_cast<uint32_t>(t[o]) << 24) | (t[o + 1] << 16) | (t[o + 2] << 8) | t[o + 3]);
    };
    if (u16(2) != 42) return 1;
    size_t ifd = u32(4);
    if (ifd + 2 > tn) return 1;
    uint32_t count = u16(ifd);
    for (uint32_t i = 0; i < count && i < 512; ++i) {
        size_t e = ifd + 2 + i * 12;
        if (e + 12 > tn) break;
        if (u16(e) == 0x0112) {
            uint32_t v = u16(e + 8);
            return v >= 1 && v <= 8 ? static_cast<int>(v) : 1;
        }
    }
    return 1;
}

Rgb applyOrientation(Rgb in, int o) {
    if (o <= 1) return in;
    bool swap = o >= 5;
    Rgb out;
    out.w = swap ? in.h : in.w;
    out.h = swap ? in.w : in.h;
    out.px.resize(static_cast<size_t>(out.w) * out.h * 3);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            int sx = 0, sy = 0;
            switch (o) {
            case 2: sx = in.w - 1 - x; sy = y; break;               // mirror horizontal
            case 3: sx = in.w - 1 - x; sy = in.h - 1 - y; break;    // rotate 180
            case 4: sx = x; sy = in.h - 1 - y; break;               // mirror vertical
            case 5: sx = y; sy = x; break;                          // transpose
            case 6: sx = y; sy = in.h - 1 - x; break;               // rotate 90 CW
            case 7: sx = in.w - 1 - y; sy = in.h - 1 - x; break;    // transverse
            case 8: sx = in.w - 1 - y; sy = x; break;               // rotate 270 CW
            default: sx = x; sy = y;
            }
            std::memcpy(&out.px[(static_cast<size_t>(y) * out.w + x) * 3], &in.px[(static_cast<size_t>(sy) * in.w + sx) * 3], 3);
        }
    return out;
}

// ---- JPEG ---------------------------------------------------------------------------------------
#ifdef _MSC_VER
// libjpeg reports errors with longjmp (its documented API). C4611: setjmp + C++ objects - safe here because every object
// that lives across setjmp is on the heap (JpegState). C4324: jmp_buf is over-aligned on x64, padding is expected.
#pragma warning(disable : 4611 4324)
#endif
struct JpegErr {
    jpeg_error_mgr pub;
    std::jmp_buf jb;
    char msg[JMSG_LENGTH_MAX];
};
void jpegErrorExit(j_common_ptr c) {
    auto* e = reinterpret_cast<JpegErr*>(c->err);
    (*c->err->format_message)(c, e->msg);
    std::longjmp(e->jb, 1);
}
void jpegNoOutput(j_common_ptr) {}

// All state that must survive a longjmp lives on the heap (never in registers/locals modified after setjmp).
struct JpegState {
    jpeg_decompress_struct cinfo{};
    JpegErr err{};
    Rgb img;
    std::vector<uint8_t> row;
    int orientation = 1;
    bool cmyk = false, created = false;
};

Rgb decodeJpeg(std::string_view data, const ImageLimits& lim, int& orientation) {
    auto st = std::make_unique<JpegState>();
    JpegState* s = st.get();
    s->cinfo.err = jpeg_std_error(&s->err.pub);
    s->err.pub.error_exit = jpegErrorExit;
    s->err.pub.output_message = jpegNoOutput;
    if (setjmp(s->err.jb)) {
        std::string m = s->err.msg;
        if (s->created) jpeg_destroy_decompress(&s->cinfo);
        throw ImageError(422, "invalid JPEG: " + m);
    }
    jpeg_create_decompress(&s->cinfo);
    s->created = true;
    jpeg_mem_src(&s->cinfo, reinterpret_cast<const unsigned char*>(data.data()), static_cast<unsigned long>(data.size()));
    jpeg_save_markers(&s->cinfo, JPEG_APP0 + 1, 0xffff);
    jpeg_read_header(&s->cinfo, TRUE);
    checkDims(s->cinfo.image_width, s->cinfo.image_height, lim);
    for (auto m = s->cinfo.marker_list; m; m = m->next)
        if (m->marker == JPEG_APP0 + 1) { s->orientation = exifOrientation(m->data, m->data_length); break; }
    if (s->cinfo.jpeg_color_space == JCS_CMYK || s->cinfo.jpeg_color_space == JCS_YCCK) {
        s->cinfo.out_color_space = JCS_CMYK;
        s->cmyk = true;
    } else {
        s->cinfo.out_color_space = JCS_RGB;
    }
    // Let libjpeg downscale large photos while decoding (fast, low memory).
    unsigned maxSide = std::max(s->cinfo.image_width, s->cinfo.image_height);
    s->cinfo.scale_num = 1;
    s->cinfo.scale_denom = 1;
    for (unsigned d : {8u, 4u, 2u})
        if (maxSide / d >= static_cast<unsigned>(lim.displayMaxSide)) { s->cinfo.scale_denom = d; break; }
    jpeg_start_decompress(&s->cinfo);
    s->img.w = static_cast<int>(s->cinfo.output_width);
    s->img.h = static_cast<int>(s->cinfo.output_height);
    int comps = s->cinfo.output_components;
    s->img.px.resize(static_cast<size_t>(s->img.w) * s->img.h * 3);
    s->row.resize(static_cast<size_t>(s->img.w) * comps);
    while (s->cinfo.output_scanline < s->cinfo.output_height) {
        JSAMPROW rp = s->row.data();
        size_t y = s->cinfo.output_scanline;
        jpeg_read_scanlines(&s->cinfo, &rp, 1);
        uint8_t* dst = &s->img.px[y * s->img.w * 3];
        for (int x = 0; x < s->img.w; ++x) {
            if (s->cmyk) { // Adobe CMYK JPEGs are stored inverted
                unsigned c = s->row[x * 4], m = s->row[x * 4 + 1], yy = s->row[x * 4 + 2], k = s->row[x * 4 + 3];
                dst[x * 3] = static_cast<uint8_t>(c * k / 255);
                dst[x * 3 + 1] = static_cast<uint8_t>(m * k / 255);
                dst[x * 3 + 2] = static_cast<uint8_t>(yy * k / 255);
            } else if (comps == 3) {
                std::memcpy(dst + x * 3, &s->row[x * 3], 3);
            } else {
                dst[x * 3] = dst[x * 3 + 1] = dst[x * 3 + 2] = s->row[x * comps];
            }
        }
    }
    jpeg_finish_decompress(&s->cinfo);
    jpeg_destroy_decompress(&s->cinfo);
    s->created = false;
    orientation = s->orientation;
    return std::move(s->img);
}

// ---- PNG (simplified API handles its own error recovery) ---------------------------------------
Rgb decodePng(std::string_view data, const ImageLimits& lim) {
    png_image img;
    std::memset(&img, 0, sizeof img);
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&img, data.data(), data.size())) {
        std::string m = img.message;
        png_image_free(&img);
        throw ImageError(422, "invalid PNG: " + m);
    }
    try {
        checkDims(img.width, img.height, lim);
    } catch (...) {
        png_image_free(&img);
        throw;
    }
    img.format = PNG_FORMAT_RGB;
    Rgb out;
    out.w = static_cast<int>(img.width);
    out.h = static_cast<int>(img.height);
    out.px.resize(PNG_IMAGE_SIZE(img));
    png_color bg{255, 255, 255}; // transparent areas -> white
    if (!png_image_finish_read(&img, &bg, out.px.data(), 0, nullptr)) {
        std::string m = img.message;
        png_image_free(&img);
        throw ImageError(422, "invalid PNG: " + m);
    }
    return out;
}

// ---- WebP ---------------------------------------------------------------------------------------
Rgb decodeWebp(std::string_view data, const ImageLimits& lim) {
    int w = 0, h = 0;
    auto* d = reinterpret_cast<const uint8_t*>(data.data());
    if (!WebPGetInfo(d, data.size(), &w, &h)) throw ImageError(422, "invalid WebP");
    checkDims(w, h, lim);
    uint8_t* rgba = WebPDecodeRGBA(d, data.size(), &w, &h);
    if (!rgba) throw ImageError(422, "invalid WebP");
    Rgb out;
    out.w = w;
    out.h = h;
    out.px.resize(static_cast<size_t>(w) * h * 3);
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) {
        unsigned a = rgba[i * 4 + 3];
        for (int c = 0; c < 3; ++c) out.px[i * 3 + c] = static_cast<uint8_t>((rgba[i * 4 + c] * a + 255 * (255 - a)) / 255);
    }
    WebPFree(rgba);
    return out;
}

// ---- resize (area average, separable) -----------------------------------------------------------
Rgb downscale(const Rgb& in, int maxSide) {
    int big = std::max(in.w, in.h);
    if (big <= maxSide) return in;
    double s = static_cast<double>(maxSide) / big;
    int ow = std::max(1, static_cast<int>(in.w * s + 0.5)), oh = std::max(1, static_cast<int>(in.h * s + 0.5));
    auto pass = [](const std::vector<float>& src, int sw, int sh, int dw, bool horiz) {
        // horizontal: sw -> dw on each of sh rows; vertical: transposed logic
        int srcLen = horiz ? sw : sh, dstLen = dw, lines = horiz ? sh : sw;
        std::vector<float> out(static_cast<size_t>(horiz ? dw * sh : sw * dw) * 3, 0.f);
        double ratio = static_cast<double>(srcLen) / dstLen;
        for (int d = 0; d < dstLen; ++d) {
            double a = d * ratio, b = (d + 1) * ratio;
            int i0 = static_cast<int>(a), i1 = std::min(srcLen, static_cast<int>(std::ceil(b)));
            for (int l = 0; l < lines; ++l) {
                float acc[3] = {0, 0, 0};
                double wsum = 0;
                for (int i = i0; i < i1; ++i) {
                    double w = std::min<double>(i + 1, b) - std::max<double>(i, a);
                    if (w <= 0) continue;
                    size_t si = horiz ? (static_cast<size_t>(l) * sw + i) * 3 : (static_cast<size_t>(i) * sw + l) * 3;
                    for (int c = 0; c < 3; ++c) acc[c] += static_cast<float>(src[si + c] * w);
                    wsum += w;
                }
                size_t di = horiz ? (static_cast<size_t>(l) * dw + d) * 3 : (static_cast<size_t>(d) * sw + l) * 3;
                for (int c = 0; c < 3; ++c) out[di + c] = static_cast<float>(acc[c] / wsum);
            }
        }
        return out;
    };
    std::vector<float> f(in.px.begin(), in.px.end());
    auto h1 = pass(f, in.w, in.h, ow, true);   // ow x in.h
    auto v1 = pass(h1, ow, in.h, oh, false);   // ow x oh
    Rgb out;
    out.w = ow;
    out.h = oh;
    out.px.resize(v1.size());
    for (size_t i = 0; i < v1.size(); ++i) out.px[i] = static_cast<uint8_t>(std::clamp(v1[i] + 0.5f, 0.f, 255.f));
    return out;
}

// ---- JPEG encode --------------------------------------------------------------------------------
struct JpegEncState {
    jpeg_compress_struct cinfo{};
    JpegErr err{};
    unsigned char* buf = nullptr;
    unsigned long size = 0;
    bool created = false;
};

std::string encodeJpeg(const Rgb& img, int quality, bool progressive) {
    auto st = std::make_unique<JpegEncState>();
    JpegEncState* s = st.get();
    s->cinfo.err = jpeg_std_error(&s->err.pub);
    s->err.pub.error_exit = jpegErrorExit;
    s->err.pub.output_message = jpegNoOutput;
    if (setjmp(s->err.jb)) {
        if (s->created) jpeg_destroy_compress(&s->cinfo);
        if (s->buf) std::free(s->buf);
        throw ImageError(500, std::string("JPEG encode failed: ") + s->err.msg);
    }
    jpeg_create_compress(&s->cinfo);
    s->created = true;
    jpeg_mem_dest(&s->cinfo, &s->buf, &s->size);
    s->cinfo.image_width = static_cast<JDIMENSION>(img.w);
    s->cinfo.image_height = static_cast<JDIMENSION>(img.h);
    s->cinfo.input_components = 3;
    s->cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&s->cinfo);
    jpeg_set_quality(&s->cinfo, quality, TRUE);
    s->cinfo.optimize_coding = TRUE;
    s->cinfo.write_JFIF_header = TRUE;
    if (progressive) jpeg_simple_progression(&s->cinfo);
    jpeg_start_compress(&s->cinfo, TRUE);
    while (s->cinfo.next_scanline < s->cinfo.image_height) {
        JSAMPROW rp = const_cast<JSAMPROW>(&img.px[static_cast<size_t>(s->cinfo.next_scanline) * img.w * 3]);
        jpeg_write_scanlines(&s->cinfo, &rp, 1);
    }
    jpeg_finish_compress(&s->cinfo);
    jpeg_destroy_compress(&s->cinfo);
    s->created = false;
    std::string out(reinterpret_cast<char*>(s->buf), s->size);
    std::free(s->buf);
    s->buf = nullptr;
    return out;
}

} // namespace

std::string detectFormat(std::string_view d) {
    auto u = [&](size_t i) { return static_cast<uint8_t>(d[i]); };
    if (d.size() >= 3 && u(0) == 0xFF && u(1) == 0xD8 && u(2) == 0xFF) return "jpeg";
    if (d.size() >= 8 && std::memcmp(d.data(), "\x89PNG\r\n\x1a\n", 8) == 0) return "png";
    if (d.size() >= 12 && std::memcmp(d.data(), "RIFF", 4) == 0 && std::memcmp(d.data() + 8, "WEBP", 4) == 0) return "webp";
    return "";
}

ProcessedImage processImage(std::string_view data, const ImageLimits& lim) {
    ProcessedImage out;
    out.format = detectFormat(data);
    if (out.format.empty()) throw ImageError(415, "unsupported image type (JPEG, PNG or WebP required)");
    Rgb img;
    int orientation = 1;
    if (out.format == "jpeg") img = decodeJpeg(data, lim, orientation);
    else if (out.format == "png") img = decodePng(data, lim);
    else img = decodeWebp(data, lim);
    img = applyOrientation(std::move(img), orientation);
    out.srcWidth = img.w;
    out.srcHeight = img.h;
    Rgb display = downscale(img, lim.displayMaxSide);
    Rgb thumb = downscale(display, lim.thumbMaxSide);
    out.display = encodeJpeg(display, lim.displayQuality, true);
    out.thumb = encodeJpeg(thumb, lim.thumbQuality, false);
    out.width = display.w;
    out.height = display.h;
    out.thumbWidth = thumb.w;
    out.thumbHeight = thumb.h;
    return out;
}

} // namespace vc::media
