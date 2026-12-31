#pragma once
// Plain-struct BDB1 loader, for code that does not want the half-edge mesh. Throws std::runtime_error.
#include "bwgf/bdb_bridge.hpp"

namespace bwgf::modeler {

struct ModelerVec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct LoadedBdbManifold {
    std::vector<ModelerVec3>             vertices;
    std::vector<std::array<uint32_t, 3>> faces;
    std::array<float, 3>                 bbox_min{};
    std::array<float, 3>                 bbox_max{};
};

class BdbManifoldImporter {
public:
    [[nodiscard]] static LoadedBdbManifold load_bdb_file(const std::string& path) {
        HalfEdgeMesh mesh;
        std::string error;
        if (!BriansDBBridge::ImportBDB(path, mesh, &error)) throw std::runtime_error(path + ": " + error);
        LoadedBdbManifold out;
        for (const auto& v : mesh.vertices) out.vertices.push_back({v.position.x, v.position.y, v.position.z});
        out.faces = mesh.Triangles();
        const auto [lo, hi] = mesh.Bounds();
        for (int k = 0; k < 3; ++k) { out.bbox_min[k] = lo[k]; out.bbox_max[k] = hi[k]; }
        return out;
    }
};

} // namespace bwgf::modeler
