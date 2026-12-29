#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace bwgf {

struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
    int32_t half_edge{-1};
};

struct HalfEdge {
    int32_t vertex{-1};
    int32_t twin{-1};
    int32_t next{-1};
    int32_t prev{-1};
    int32_t face{-1};
};

struct Face {
    int32_t half_edge{-1};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
};

struct RenderBuffers {
    std::vector<float> vertices;      // pos(3) + normal(3) + uv(2)
    std::vector<uint32_t> indices;
    std::vector<float> wireframe_pts; // line pairs pos(3)
};

class HalfEdgeMesh {
public:
    std::vector<Vertex> vertices;
    std::vector<HalfEdge> half_edges;
    std::vector<Face> faces;

    void Clear() {
        vertices.clear();
        half_edges.clear();
        faces.clear();
    }

    int32_t AddVertex(const glm::vec3& pos, const glm::vec2& uv = glm::vec2(0.0f)) {
        int32_t idx = static_cast<int32_t>(vertices.size());
        vertices.push_back(Vertex{pos, glm::vec3(0.0f, 1.0f, 0.0f), uv, -1});
        return idx;
    }

    int32_t AddPolygonFace(const std::vector<int32_t>& loop) {
        if (loop.size() < 3) return -1;
        int32_t f_idx = static_cast<int32_t>(faces.size());
        int32_t base_he = static_cast<int32_t>(half_edges.size());
        int32_t n = static_cast<int32_t>(loop.size());

        faces.push_back(Face{base_he});
        for (int32_t i = 0; i < n; ++i) {
            HalfEdge he;
            he.vertex = loop[(i + 1) % n];
            he.next = base_he + ((i + 1) % n);
            he.prev = base_he + ((i - 1 + n) % n);
            he.face = f_idx;
            half_edges.push_back(he);
            if (vertices[loop[i]].half_edge < 0) {
                vertices[loop[i]].half_edge = base_he + i;
            }
        }
        return f_idx;
    }

    void LinkTwins() {
        std::unordered_map<uint64_t, int32_t> edge_map;
        edge_map.reserve(half_edges.size());
        for (int32_t i = 0; i < static_cast<int32_t>(half_edges.size()); ++i) {
            half_edges[i].twin = -1;
            int32_t u = half_edges[half_edges[i].prev].vertex;
            int32_t v = half_edges[i].vertex;
            uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(u)) << 32) | static_cast<uint32_t>(v);
            edge_map[key] = i;
        }
        for (int32_t i = 0; i < static_cast<int32_t>(half_edges.size()); ++i) {
            int32_t u = half_edges[half_edges[i].prev].vertex;
            int32_t v = half_edges[i].vertex;
            uint64_t twin_key = (static_cast<uint64_t>(static_cast<uint32_t>(v)) << 32) | static_cast<uint32_t>(u);
            auto it = edge_map.find(twin_key);
            if (it != edge_map.end()) {
                half_edges[i].twin = it->second;
            }
        }
    }

    std::vector<int32_t> GetFaceVertices(int32_t f_idx) const {
        std::vector<int32_t> result;
        if (f_idx < 0 || f_idx >= static_cast<int32_t>(faces.size())) return result;
        int32_t start = faces[f_idx].half_edge;
        if (start < 0) return result;
        int32_t curr = start;
        do {
            result.push_back(half_edges[half_edges[curr].prev].vertex);
            curr = half_edges[curr].next;
        } while (curr != start && result.size() < 64);
        return result;
    }

    glm::vec3 GetFaceCentroid(int32_t f_idx) const {
        auto fv = GetFaceVertices(f_idx);
        glm::vec3 c(0.0f);
        if (fv.empty()) return c;
        for (int32_t vi : fv) c += vertices[vi].position;
        return c / static_cast<float>(fv.size());
    }

    void RecomputeNormals() {
        for (auto& v : vertices) v.normal = glm::vec3(0.0f);
        for (int32_t f_idx = 0; f_idx < static_cast<int32_t>(faces.size()); ++f_idx) {
            auto fv = GetFaceVertices(f_idx);
            if (fv.size() < 3) continue;
            glm::vec3 n = glm::cross(vertices[fv[1]].position - vertices[fv[0]].position,
                                     vertices[fv[2]].position - vertices[fv[0]].position);
            float len = glm::length(n);
            faces[f_idx].normal = (len > 1e-6f) ? (n / len) : glm::vec3(0.0f, 1.0f, 0.0f);
            for (int32_t vi : fv) {
                vertices[vi].normal += faces[f_idx].normal;
            }
        }
        for (auto& v : vertices) {
            float len = glm::length(v.normal);
            v.normal = (len > 1e-6f) ? (v.normal / len) : glm::vec3(0.0f, 1.0f, 0.0f);
        }
    }

    RenderBuffers BuildRenderBuffers() const {
        RenderBuffers rb;
        for (const auto& v : vertices) {
            rb.vertices.insert(rb.vertices.end(), {v.position.x, v.position.y, v.position.z,
                                                    v.normal.x, v.normal.y, v.normal.z,
                                                    v.uv.x, v.uv.y});
        }
        for (int32_t f = 0; f < static_cast<int32_t>(faces.size()); ++f) {
            auto fv = GetFaceVertices(f);
            for (size_t i = 1; i + 1 < fv.size(); ++i) {
                rb.indices.push_back(static_cast<uint32_t>(fv[0]));
                rb.indices.push_back(static_cast<uint32_t>(fv[i]));
                rb.indices.push_back(static_cast<uint32_t>(fv[i + 1]));
            }
            for (size_t i = 0; i < fv.size(); ++i) {
                const auto& p0 = vertices[fv[i]].position;
                const auto& p1 = vertices[fv[(i + 1) % fv.size()]].position;
                rb.wireframe_pts.insert(rb.wireframe_pts.end(), {p0.x, p0.y, p0.z, p1.x, p1.y, p1.z});
            }
        }
        return rb;
    }

    static HalfEdgeMesh CreateBox(float size = 1.0f) {
        HalfEdgeMesh m;
        float h = size * 0.5f;
        glm::vec3 pts[8] = {
            {-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h},
            {-h, -h, -h}, { h, -h, -h}, { h,  h, -h}, {-h,  h, -h}
        };
        for (const auto& p : pts) m.AddVertex(p);
        const std::vector<std::vector<int32_t>> quads = {
            {0, 1, 2, 3}, {1, 5, 6, 2}, {5, 4, 7, 6},
            {4, 0, 3, 7}, {3, 2, 6, 7}, {4, 5, 1, 0}
        };
        for (const auto& q : quads) m.AddPolygonFace(q);
        m.LinkTwins();
        m.RecomputeNormals();
        return m;
    }
};

} // namespace bwgf
