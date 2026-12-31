#pragma once
// Materials and textures carried through editing. The glTF definitions and the encoded image files are
// kept exactly as they were loaded, so normal, roughness and other maps survive a round trip too.
#include "bwgf/json.hpp"
#include <cstdint>
#include <memory>

namespace bwgf {

struct MaterialSet {
    Json materials, textures, samplers, images;   // glTF arrays; an image has bytes here or its own "uri"
    std::vector<std::vector<uint8_t>> image_bytes;  // parallel to `images`; empty for "uri" images
    Json extensions_used;                         // only the ones that describe materials or textures

    // Which image supplies a material's base color, or -1.
    int BaseColorImage(size_t material) const {
        const auto& info = materials[material]["pbrMetallicRoughness"]["baseColorTexture"];
        if (!info) return -1;
        const auto& source = textures[info["index"].Index()]["source"];
        if (!source || source.Index() >= image_bytes.size()) return -1;
        return static_cast<int>(source.Index());
    }
    bool HasTextures() const { return images.Size() > 0 && textures.Size() > 0; }
};

// Shared and never modified, so copying a mesh (undo, modifiers) does not copy its images.
using MaterialSetPtr = std::shared_ptr<const MaterialSet>;

} // namespace bwgf
