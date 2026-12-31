#pragma once
// UV unwrapping and BDB1 export for the plain SculptMesh type, built on the half-edge core.
#include "bwgf/bdb_bridge.hpp"
#include "bwgf/uv_unwrap.hpp"
#include "ddg_sculptor.hpp"

namespace bwgf::modeler {

struct Vec2f {
    float u = 0.0f, v = 0.0f;
};

class ConformalUvAndBdbExporter {
public:
    // One UV per vertex. Open, disk-shaped meshes get a true harmonic map. A closed mesh has no seamless
    // per-vertex map, so it gets a spherical projection; use bwgf::UnwrapHarmonic for per-corner UVs there.
    [[nodiscard]] static std::vector<Vec2f> unwrap_harmonic_uv(const SculptMesh& mesh) {
        std::vector<Vec2f> uvs(mesh.vertices.size());
        HalfEdgeMesh he = to_half_edge(mesh);
        const auto result = UnwrapHarmonic(he);
        if (result.ok && result.seam_edges == 0) {
            for (int32_t h = 0; h < static_cast<int32_t>(he.half_edges.size()); ++h) {
                uvs[he.Origin(h)] = {he.half_edges[h].uv.x, he.half_edges[h].uv.y};
            }
            return uvs;
        }
        for (size_t i = 0; i < uvs.size(); ++i) {
            const Vec3f n = normalize(mesh.vertices[i]);
            uvs[i] = {0.5f + std::atan2(n.z, n.x) / (2.0f * 3.14159265f),
                      0.5f - std::asin(std::clamp(n.y, -1.0f, 1.0f)) / 3.14159265f};
        }
        return uvs;
    }

    // Returns a complete BDB1 0x0044 file image, readable by BDB1 loaders in the sibling projects.
    [[nodiscard]] static std::vector<uint8_t> export_bdb_asset(const SculptMesh& mesh, const std::vector<Vec2f>& uvs) {
        HalfEdgeMesh he = to_half_edge(mesh);
        for (int32_t h = 0; h < static_cast<int32_t>(he.half_edges.size()); ++h) {
            const size_t v = static_cast<size_t>(he.Origin(h));
            if (v < uvs.size()) he.half_edges[h].uv = {uvs[v].u, uvs[v].v};
        }
        return BriansDBBridge::Encode(he);
    }

    [[nodiscard]] static HalfEdgeMesh to_half_edge(const SculptMesh& mesh) {
        HalfEdgeMesh he;
        for (const auto& v : mesh.vertices) he.AddVertex({v.x, v.y, v.z});
        for (const auto& f : mesh.faces) {
            he.AddPolygonFace({static_cast<int32_t>(f[0]), static_cast<int32_t>(f[1]), static_cast<int32_t>(f[2])});
        }
        he.Finalize();
        return he;
    }
};

} // namespace bwgf::modeler
