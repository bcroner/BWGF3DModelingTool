#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace bwgf::modeler {

struct Vec3f {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3f operator+(const Vec3f& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    Vec3f operator-(const Vec3f& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    Vec3f operator*(float s) const noexcept        { return {x * s, y * s, z * s}; }
};

inline float dot(Vec3f a, Vec3f b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3f cross(Vec3f a, Vec3f b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vec3f v) noexcept { return std::sqrt(dot(v, v)); }
inline Vec3f normalize(Vec3f v) noexcept {
    float len = length(v);
    return (len > 1e-6f) ? (v * (1.0f / len)) : Vec3f{0.0f, 1.0f, 0.0f};
}

struct SculptMesh {
    std::vector<Vec3f>                   vertices;
    std::vector<std::array<uint32_t, 3>> faces;
};

// Discrete Differential Geometry Mesh Sculptor & Laplacian Fairing Engine
class DdgMeshSculptor {
public:
    static float cotan(Vec3f a, Vec3f b) noexcept {
        float c = dot(a, b);
        float s = length(cross(a, b));
        return (s > 1e-6f) ? (c / s) : 0.0f;
    }

    // Applies radial smooth-falloff brush displacement along discrete area-weighted vertex normals
    static void apply_brush_stroke(
        SculptMesh& mesh,
        Vec3f brush_center,
        float brush_radius,
        float strength) noexcept
    {
        if (brush_radius <= 1e-6f || mesh.vertices.empty()) return;

        std::vector<Vec3f> normals(mesh.vertices.size(), Vec3f{});
        for (const auto& f : mesh.faces) {
            Vec3f fn = cross(mesh.vertices[f[1]] - mesh.vertices[f[0]], mesh.vertices[f[2]] - mesh.vertices[f[0]]);
            normals[f[0]] = normals[f[0]] + fn;
            normals[f[1]] = normals[f[1]] + fn;
            normals[f[2]] = normals[f[2]] + fn;
        }

        for (size_t i = 0; i < mesh.vertices.size(); ++i) {
            float d = length(mesh.vertices[i] - brush_center);
            if (d < brush_radius) {
                float t = 1.0f - (d / brush_radius);
                float falloff = t * t * (3.0f - 2.0f * t); // Smoothstep kernel
                mesh.vertices[i] = mesh.vertices[i] + normalize(normals[i]) * (strength * falloff);
            }
        }
    }

    // Explicit Cotangent Laplace-Beltrami Fairing (Smoothing) step
    static void laplacian_smooth_step(SculptMesh& mesh, float lambda = 0.25f) {
        const size_t nv = mesh.vertices.size();
        if (nv == 0) return;

        std::unordered_map<uint64_t, float> weights;
        auto key = [](uint32_t a, uint32_t b) -> uint64_t {
            if (a > b) std::swap(a, b);
            return (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
        };

        for (const auto& f : mesh.faces) {
            Vec3f p0 = mesh.vertices[f[0]], p1 = mesh.vertices[f[1]], p2 = mesh.vertices[f[2]];
            weights[key(f[1], f[2])] += 0.5f * cotan(p1 - p0, p2 - p0);
            weights[key(f[2], f[0])] += 0.5f * cotan(p2 - p1, p0 - p1);
            weights[key(f[0], f[1])] += 0.5f * cotan(p0 - p2, p1 - p2);
        }

        std::vector<Vec3f> disp(nv, Vec3f{});
        std::vector<float> w_sum(nv, 0.0f);

        for (const auto& [k, w] : weights) {
            uint32_t u = static_cast<uint32_t>(k >> 32);
            uint32_t v = static_cast<uint32_t>(k & 0xFFFFFFFFu);
            float cw = std::max(0.01f, w);
            disp[u] = disp[u] + (mesh.vertices[v] - mesh.vertices[u]) * cw;
            disp[v] = disp[v] + (mesh.vertices[u] - mesh.vertices[v]) * cw;
            w_sum[u] += cw;
            w_sum[v] += cw;
        }

        for (size_t i = 0; i < nv; ++i) {
            if (w_sum[i] > 1e-6f) {
                mesh.vertices[i] = mesh.vertices[i] + disp[i] * (lambda / w_sum[i]);
            }
        }
    }
};

} // namespace bwgf::modeler
