#pragma once
#include "bwgf/half_edge_mesh.hpp"
#include <glm/glm.hpp>
#include <vector>
#include <cmath>
#include <algorithm>

namespace bwgf {

enum class BrushType { Clay = 0, Smooth = 1, Inflate = 2, Grab = 3 };

struct SculptSettings {
    bool enabled = false;
    BrushType brush = BrushType::Clay;
    float radius = 0.45f;
    float strength = 0.08f;
    bool mirror_x = true;
    bool mirror_y = false;
    bool mirror_z = false;
};

class SculptEngine {
public:
    static float Falloff(float dist, float radius) {
        if (dist >= radius || radius <= 1e-6f) return 0.0f;
        float t = 1.0f - (dist / radius);
        return t * t * (3.0f - 2.0f * t); // Smoothstep falloff
    }

    static std::vector<std::vector<int32_t>> BuildAdjacency(const HalfEdgeMesh& mesh) {
        std::vector<std::vector<int32_t>> adj(mesh.vertices.size());
        for (const auto& he : mesh.half_edges) {
            if (he.prev < 0 || he.vertex < 0) continue;
            int32_t u = mesh.half_edges[he.prev].vertex;
            int32_t v = he.vertex;
            adj[u].push_back(v);
            adj[v].push_back(u);
        }
        return adj;
    }

    static bool ApplyStroke(HalfEdgeMesh& mesh,
                            const glm::vec3& hit_pos,
                            const glm::vec3& hit_normal,
                            const glm::vec3& drag_delta,
                            const SculptSettings& cfg) {
        if (mesh.vertices.empty()) return false;

        std::vector<glm::vec3> centers = {hit_pos};
        std::vector<glm::vec3> normals = {hit_normal};
        std::vector<glm::vec3> deltas  = {drag_delta};

        auto add_mirror = [&](int axis) {
            size_t n = centers.size();
            for (size_t i = 0; i < n; ++i) {
                glm::vec3 c = centers[i]; c[axis] = -c[axis];
                glm::vec3 nm = normals[i]; nm[axis] = -nm[axis];
                glm::vec3 dl = deltas[i]; dl[axis] = -dl[axis];
                centers.push_back(c);
                normals.push_back(nm);
                deltas.push_back(dl);
            }
        };

        if (cfg.mirror_x) add_mirror(0);
        if (cfg.mirror_y) add_mirror(1);
        if (cfg.mirror_z) add_mirror(2);

        std::vector<std::vector<int32_t>> adj;
        std::vector<glm::vec3> orig_positions;
        if (cfg.brush == BrushType::Smooth) {
            adj = BuildAdjacency(mesh);
            orig_positions.resize(mesh.vertices.size());
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                orig_positions[i] = mesh.vertices[i].position;
            }
        }

        bool modified = false;
        for (size_t s = 0; s < centers.size(); ++s) {
            const glm::vec3& c = centers[s];
            const glm::vec3& n = normals[s];
            const glm::vec3& d = deltas[s];

            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                float dist = glm::length(mesh.vertices[i].position - c);
                float w = Falloff(dist, cfg.radius);
                if (w <= 0.0f) continue;

                modified = true;
                float weight = w * cfg.strength;

                if (cfg.brush == BrushType::Clay) {
                    mesh.vertices[i].position += n * weight;
                } else if (cfg.brush == BrushType::Inflate) {
                    mesh.vertices[i].position += mesh.vertices[i].normal * weight;
                } else if (cfg.brush == BrushType::Grab) {
                    mesh.vertices[i].position += d * w;
                } else if (cfg.brush == BrushType::Smooth && !adj[i].empty()) {
                    glm::vec3 avg(0.0f);
                    for (int32_t nb : adj[i]) avg += orig_positions[nb];
                    avg /= static_cast<float>(adj[i].size());
                    mesh.vertices[i].position = glm::mix(mesh.vertices[i].position, avg, std::clamp(weight * 2.5f, 0.0f, 1.0f));
                }
            }
        }

        if (modified) {
            mesh.RecomputeNormals();
        }
        return modified;
    }
};

} // namespace bwgf
