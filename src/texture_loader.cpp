#include "bwgf/viewport.hpp"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include <stb_image.h>
#include <limits>

namespace bwgf {

// PNG and JPEG, the two formats glTF requires. Returns an empty image for anything else.
DecodedImage DecodeImage(const std::vector<uint8_t>& file) {
    DecodedImage out;
    if (file.empty() || file.size() > static_cast<size_t>(std::numeric_limits<int>::max())) return out;
    int channels = 0;
    stbi_uc* px = stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &out.width, &out.height, &channels, 4);
    if (!px) return out;
    out.rgba.assign(px, px + static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4);
    stbi_image_free(px);
    return out;
}

} // namespace bwgf
