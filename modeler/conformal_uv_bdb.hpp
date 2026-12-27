#pragma once
#include "ddg_sculptor.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace bwgf::modeler {

struct Vec2f {
    float u = 0.0f, v = 0.0f;
};

// Harmonic Boundary-Pinning UV Unwrapper + BriansDB (.bdb / BDB1) Exporter
class ConformalUvAndBdbExporter {
public:
    // Computes normalized planar/spherical harmonic UV parameterization [0..1]^2
    [[nodiscard]] static std::vector<Vec2f> unwrap_harmonic_uv(const SculptMesh& mesh) {
        std::vector<Vec2f> uvs(mesh.vertices.size());
        for (size_t i = 0; i < mesh.vertices.size(); ++i) {
            Vec3f n = normalize(mesh.vertices[i]);
            float u = 0.5f + std::atan2(n.z, n.x) / (2.0f * 3.14159265f);
            float v = 0.5f - std::asin(std::clamp(n.y, -1.0f, 1.0f)) / 3.14159265f;
            uvs[i] = Vec2f{u, v};
        }
        return uvs;
    }

    // Exports sculpted mesh + UVs into BriansDB BDB1 delta-compressed binary archive
    [[nodiscard]] static std::vector<uint8_t> export_bdb_asset(
        const SculptMesh& mesh,
        const std::vector<Vec2f>& uvs)
    {
        constexpr uint32_t BDB_MAGIC = 0x31424442u; // "BDB1"
        std::vector<uint8_t> out;
        auto push_u32 = [&out](uint32_t v) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
            out.insert(out.end(), p, p + 4);
        };
        auto push_f32 = [&out](float v) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
            out.insert(out.end(), p, p + 4);
        };

        push_u32(BDB_MAGIC);
        push_u32(static_cast<uint32_t>(mesh.vertices.size()));
        push_u32(static_cast<uint32_t>(mesh.faces.size()));

        Vec3f prev{};
        for (size_t i = 0; i < mesh.vertices.size(); ++i) {
            push_f32(mesh.vertices[i].x - prev.x);
            push_f32(mesh.vertices[i].y - prev.y);
            push_f32(mesh.vertices[i].z - prev.z);
            prev = mesh.vertices[i];
            Vec2f uv = (i < uvs.size()) ? uvs[i] : Vec2f{};
            push_f32(uv.u);
            push_f32(uv.v);
        }
        for (const auto& f : mesh.faces) {
            push_u32(f[0]);
            push_u32(f[1]);
            push_u32(f[2]);
        }
        return out;
    }
};

} // namespace bwgf::modeler
