#include "bwgf/image_codec.hpp"
#include <limits>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

namespace bwgf {

Image DecodeImage(const std::vector<uint8_t>& file) {
    Image out;
    if (file.empty() || file.size() > static_cast<size_t>(std::numeric_limits<int>::max())) return out;
    int channels = 0;
    stbi_uc* px = stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &out.width, &out.height, &channels, 4);
    if (!px) return {};
    out.rgba.assign(px, px + static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4);
    stbi_image_free(px);
    return out;
}

std::vector<uint8_t> EncodePng(const Image& image) {
    int channels = 3;
    for (size_t i = 3; i < image.rgba.size(); i += 4) if (image.rgba[i] != 255) { channels = 4; break; }
    std::vector<uint8_t> rgb;
    if (channels == 3) {
        rgb.reserve(image.rgba.size() / 4 * 3);
        for (size_t i = 0; i < image.rgba.size(); i += 4) rgb.insert(rgb.end(), image.rgba.begin() + static_cast<std::ptrdiff_t>(i), image.rgba.begin() + static_cast<std::ptrdiff_t>(i + 3));
    }
    std::vector<uint8_t> out;
    stbi_write_png_to_func([](void* ctx, void* data, int size) {
        auto* p = static_cast<uint8_t*>(data);
        static_cast<std::vector<uint8_t>*>(ctx)->insert(static_cast<std::vector<uint8_t>*>(ctx)->end(), p, p + size);
    }, &out, image.width, image.height, channels, channels == 3 ? rgb.data() : image.rgba.data(), image.width * channels);
    return out;
}

} // namespace bwgf
