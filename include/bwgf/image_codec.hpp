#pragma once
// PNG and JPEG reading, PNG writing. Implemented in src/image_codec.cpp; link bwgf_model_images.
#include <cstdint>
#include <vector>

namespace bwgf {

struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;  // top row first
    bool Empty() const { return rgba.empty(); }
};

Image DecodeImage(const std::vector<uint8_t>& file);      // empty if the format is not PNG or JPEG
std::vector<uint8_t> EncodePng(const Image& image);       // drops the alpha channel when it is all opaque

} // namespace bwgf
