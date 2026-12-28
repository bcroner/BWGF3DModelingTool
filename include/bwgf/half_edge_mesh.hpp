#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <cstdint>
#include <cmath>

namespace bwgf {

struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
    int32_t half_edge{-1};
};

struct HalfEdge {
    int32_t vertex{-1};     // Target vertex
    int32_t twin{-1};       // Opposite half-edge
    int32_t next{-1};       // Next half-edge around face
    int32_t face{-1};       // Incident face
};

struct Face {
    int32_t half_edge{-1};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
};

class HalfEdgeMesh {
public:
    std::vector<Vertex> vertices;
    std::vector<HalfEdge> half_edges;
    std::vector<Face> faces;

    static HalfEdgeMesh CreateBox(float size = 1.0f) {
        HalfEdgeMesh mesh;
        float h = size * 0.5f;
        glm::vec3 pts[8] = {
            {-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h},
            {-h, -h, -h}, { h, -h, -h}, { h,  h, -h}, {-h,  h, -h}
        };
        for (const auto& p : pts) {
            mesh.vertices.push_back(Vertex{p});
        }
        const uint32_t quads[6][4] = {
            {0, 1, 2, 3}, {1, 5, 6, 2}, {5, 4, 7, 6},
            {4, 0, 3, 7}, {3, 2, 6, 7}, {4, 5, 1, 0}
        };
        for (int f = 0; f < 6; ++f) {
            int32_t base_he = static_cast<int32_t>(mesh.half_edges.size());
            int32_t f_idx = static_cast<int32_t>(mesh.faces.size());
            mesh.faces.push_back(Face{base_he});
            for (int i = 0; i < 4; ++i) {
                HalfEdge he;
                he.vertex = quads[f][(i + 1) % 4];
                he.next = base_he + ((i + 1) % 4);
                he.face = f_idx;
                mesh.half_edges.push_back(he);
                mesh.vertices[quads[f][i]].half_edge = base_he + i;
            }
        }
        mesh.RecomputeNormals();
        return mesh;
    }

    void RecomputeNormals() {
        for (auto& v : vertices) v.normal = glm::vec3(0.0f);
        for (auto& f : faces) {
            if (f.half_edge < 0) continue;
            int32_t h0 = f.half_edge;
            int32_t h1 = half_edges[h0].next;
            int32_t h2 = half_edges[h1].next;
            glm::vec3 p0 = vertices[half_edges[h0].vertex].position;
            glm::vec3 p1 = vertices[half_edges[h1].vertex].position;
            glm::vec3 p2 = vertices[half_edges[h2].vertex].position;
            f.normal = glm::normalize(glm::cross(p1 - p0, p2 - p0));
        }
    }
};

} // namespace bwgf
