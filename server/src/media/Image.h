#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace vc::media {

struct ImageError : std::runtime_error {
    int httpStatus; // 415 unsupported type, 422 undecodable / limits
    ImageError(int st, const std::string& m) : std::runtime_error(m), httpStatus(st) {}
};

struct ImageLimits {
    int maxSide = 8000;
    int64_t maxPixels = 24'000'000;
    int displayMaxSide = 1280, thumbMaxSide = 320;
    int displayQuality = 85, thumbQuality = 80;
};

struct ProcessedImage {
    std::string format;           // source format: jpeg | png | webp
    int srcWidth = 0, srcHeight = 0;
    std::string display, thumb;   // re-encoded JPEG bytes (no metadata)
    int width = 0, height = 0;    // display size
    int thumbWidth = 0, thumbHeight = 0;
};

// Validates, decodes (honouring EXIF orientation), downscales and re-encodes an untrusted image.
// Throws ImageError. Never returns any byte of the original file.
ProcessedImage processImage(std::string_view data, const ImageLimits& lim);

std::string detectFormat(std::string_view data); // "jpeg" | "png" | "webp" | ""

} // namespace vc::media
