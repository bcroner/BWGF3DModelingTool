#pragma once
#include "bwgf/half_edge_mesh.hpp"

namespace bwgf {

enum class BrushType { Clay = 0, Smooth, Inflate, Grab, Flatten, Pinch };
inline constexpr const char* kBrushNames[] = {"Clay", "Smooth", "Inflate", "Grab", "Flatten", "Pinch"};

struct SculptSettings {
    bool enabled = false;
    BrushType brush = BrushType::Clay;
    float radius = 0.35f;
    float strength = 0.03f;
    bool invert = false;        // carve instead of build (Clay, Inflate, Pinch)
    bool mirror_x = true;
    bool mirror_y = false;
    bool mirror_z = false;
};

class SculptEngine {
public:
    static float Falloff(float dist, float radius) {
        if (dist >= radius || radius <= 1e-6f) return 0.0f;
        const float t = 1.0f - dist / radius;
        return t * t * (3.0f - 2.0f * t);
    }

    // Applies one dab, plus its mirror images. Every displacement is computed from the positions before
    // the dab, and overlapping images are blended, so results are symmetric and do not double at the seam.
    static bool ApplyStroke(HalfEdgeMesh& mesh, const glm::vec3& hit_pos, const glm::vec3& hit_normal,
                            const glm::vec3& drag_delta, const SculptSettings& cfg) {
        struct Dab { glm::vec3 c, n, d; };
        std::vector<Dab> dabs{{hit_pos, hit_normal, drag_delta}};
        const bool mirror[3] = {cfg.mirror_x, cfg.mirror_y, cfg.mirror_z};
        for (int axis = 0; axis < 3; ++axis) {
            if (!mirror[axis]) continue;
            for (size_t i = 0, n = dabs.size(); i < n; ++i) {
                Dab m = dabs[i];
                m.c[axis] = -m.c[axis];
                m.n[axis] = -m.n[axis];
                m.d[axis] = -m.d[axis];
                dabs.push_back(m);
            }
        }

        const size_t nv = mesh.vertices.size();
        std::vector<float> weight(dabs.size() * nv, 0.0f);
        std::vector<glm::vec3> plane(dabs.size(), glm::vec3(0.0f));
        bool touched = false;
        for (size_t s = 0; s < dabs.size(); ++s) {
            float total = 0.0f;
            for (size_t i = 0; i < nv; ++i) {
                const float w = Falloff(glm::length(mesh.vertices[i].position - dabs[s].c), cfg.radius);
                if (w <= 0.0f) continue;
                weight[s * nv + i] = w;
                plane[s] += w * mesh.vertices[i].position;
                total += w;
                touched = true;
            }
            if (total > 0.0f) plane[s] /= total;
        }
        if (!touched) return false;

        std::vector<glm::vec3> ring;
        std::vector<int> ring_n;
        if (cfg.brush == BrushType::Smooth) {
            ring.assign(nv, glm::vec3(0.0f));
            ring_n.assign(nv, 0);
            for (int32_t h = 0; h < static_cast<int32_t>(mesh.half_edges.size()); ++h) {
                const int32_t a = mesh.Origin(h), b = mesh.half_edges[h].vertex;
                ring[a] += mesh.vertices[b].position;
                ++ring_n[a];
                if (mesh.half_edges[h].twin < 0) { ring[b] += mesh.vertices[a].position; ++ring_n[b]; }
            }
        }

        const float sign = cfg.invert ? -1.0f : 1.0f;
        const float blend = std::clamp(cfg.strength * 2.5f, 0.0f, 1.0f);
        std::vector<glm::vec3> move(nv, glm::vec3(0.0f));
        for (size_t i = 0; i < nv; ++i) {
            const glm::vec3 p = mesh.vertices[i].position;
            float sum = 0.0f, peak = 0.0f;
            for (size_t s = 0; s < dabs.size(); ++s) {
                const float w = weight[s * nv + i];
                if (w <= 0.0f) continue;
                const Dab& b = dabs[s];
                glm::vec3 d(0.0f);
                switch (cfg.brush) {
                    case BrushType::Clay:    d = b.n * (cfg.strength * sign); break;
                    case BrushType::Inflate: d = mesh.vertices[i].normal * (cfg.strength * sign); break;
                    case BrushType::Grab:    d = b.d; break;
                    case BrushType::Smooth:  if (ring_n[i]) d = (ring[i] / static_cast<float>(ring_n[i]) - p) * blend; break;
                    case BrushType::Flatten: d = b.n * (glm::dot(plane[s] - p, b.n) * blend); break;
                    case BrushType::Pinch: {
                        const glm::vec3 to = b.c - p;
                        d = (to - b.n * glm::dot(to, b.n)) * (0.5f * blend * sign);
                        break;
                    }
                }
                move[i] += w * d;
                sum += w;
                peak = std::max(peak, w);
            }
            if (sum > 0.0f) move[i] *= peak / sum;
        }
        for (size_t i = 0; i < nv; ++i) mesh.vertices[i].position += move[i];
        mesh.RecomputeNormals();
        return true;
    }
};

} // namespace bwgf
