#pragma once
#include "bwgf/half_edge_mesh.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <limits>

namespace bwgf {

enum class SelectMode { Object = 0, Vertex = 1, Edge = 2, Face = 3 };

struct OrbitCamera {
    float yaw = 0.78f;
    float pitch = 0.52f;
    float distance = 4.5f;
    glm::vec3 target{0.0f};

    glm::vec3 Position() const {
        return target + distance * glm::vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));
    }
    glm::mat4 ViewMatrix() const { return glm::lookAt(Position(), target, glm::vec3(0.0f, 1.0f, 0.0f)); }
    glm::mat4 ProjMatrix(float aspect) const {
        return glm::perspective(glm::radians(45.0f), aspect, distance * 0.01f, distance * 100.0f);
    }
    void Orbit(float dx, float dy) {
        yaw -= dx * 0.008f;
        pitch = std::clamp(pitch + dy * 0.008f, -1.55f, 1.55f);
    }
    void Pan(float dx, float dy, float viewport_height) {
        const glm::mat4 v = ViewMatrix();
        const float s = 2.0f * distance * std::tan(glm::radians(22.5f)) / std::max(viewport_height, 1.0f);
        target += s * (-dx * glm::vec3(v[0][0], v[1][0], v[2][0]) + dy * glm::vec3(v[0][1], v[1][1], v[2][1]));
    }
    void Zoom(float steps) { distance = std::clamp(distance * std::pow(0.9f, steps), 1e-3f, 1e6f); }
    void Frame(const glm::vec3& lo, const glm::vec3& hi) {
        target = 0.5f * (lo + hi);
        distance = std::max(1e-3f, 1.9f * glm::length(hi - lo));
    }
};

struct Ray { glm::vec3 origin, dir; };

// `ndc` is x right, y up, both -1..1. `model` maps the mesh to the world; the ray comes back in mesh space.
inline Ray MakeRay(const glm::vec2& ndc, const glm::mat4& view, const glm::mat4& proj, const glm::mat4& model) {
    const glm::mat4 inv = glm::inverse(proj * view * model);
    glm::vec4 a = inv * glm::vec4(ndc, -1.0f, 1.0f), b = inv * glm::vec4(ndc, 1.0f, 1.0f);
    a /= a.w;
    b /= b.w;
    return {glm::vec3(a), glm::normalize(glm::vec3(b) - glm::vec3(a))};
}

inline bool RayTriangleIntersect(const glm::vec3& orig, const glm::vec3& dir, const glm::vec3& v0,
                                 const glm::vec3& v1, const glm::vec3& v2, float& t_out) {
    const glm::vec3 e1 = v1 - v0, e2 = v2 - v0, h = glm::cross(dir, e2);
    const float a = glm::dot(e1, h);
    if (a == 0.0f) return false;
    const float f = 1.0f / a;
    const glm::vec3 s = orig - v0;
    const float u = f * glm::dot(s, h);
    if (!(u >= 0.0f && u <= 1.0f)) return false;
    const glm::vec3 q = glm::cross(s, e1);
    const float v = f * glm::dot(dir, q);
    if (!(v >= 0.0f && u + v <= 1.0f)) return false;
    const float t = f * glm::dot(e2, q);
    if (!(t > 0.0f)) return false;
    t_out = t;
    return true;
}

struct MeshHit {
    int32_t face = -1;
    float t = std::numeric_limits<float>::max();
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f};  // always faces the viewer
};

inline MeshHit PickFace(const HalfEdgeMesh& m, const Ray& ray) {
    MeshHit hit;
    for (const auto& c : m.TriangleCorners()) {
        float t = 0.0f;
        if (RayTriangleIntersect(ray.origin, ray.dir, m.vertices[m.Origin(c[0])].position, m.vertices[m.Origin(c[1])].position,
                                 m.vertices[m.Origin(c[2])].position, t) && t < hit.t) {
            hit.t = t;
            hit.face = m.half_edges[c[0]].face;
        }
    }
    if (hit.face >= 0) {
        hit.position = ray.origin + ray.dir * hit.t;
        hit.normal = m.faces[hit.face].normal;
        if (glm::dot(hit.normal, ray.dir) > 0.0f) hit.normal = -hit.normal;
    }
    return hit;
}

// Nearest corner / edge of the face under the cursor, so hidden elements are never picked.
inline int32_t PickVertex(const HalfEdgeMesh& m, const Ray& ray) {
    const MeshHit hit = PickFace(m, ray);
    int32_t best = -1;
    float best_d = std::numeric_limits<float>::max();
    for (int32_t v : m.GetFaceVertices(hit.face)) {
        const float d = glm::length(m.vertices[v].position - hit.position);
        if (d < best_d) { best_d = d; best = v; }
    }
    return best;
}

inline int32_t PickEdge(const HalfEdgeMesh& m, const Ray& ray) {
    const MeshHit hit = PickFace(m, ray);
    int32_t best = -1;
    float best_d = std::numeric_limits<float>::max();
    for (int32_t h : m.GetFaceHalfEdges(hit.face)) {
        const glm::vec3 a = m.vertices[m.Origin(h)].position, e = m.vertices[m.half_edges[h].vertex].position - a;
        const float t = std::clamp(glm::dot(hit.position - a, e) / std::max(glm::dot(e, e), 1e-20f), 0.0f, 1.0f);
        const float d = glm::length(a + t * e - hit.position);
        if (d < best_d) { best_d = d; best = h; }
    }
    return best;
}

inline std::vector<int32_t> SelectedVertices(const HalfEdgeMesh& m, SelectMode mode, int32_t index) {
    if (index < 0) return {};
    if (mode == SelectMode::Vertex && index < static_cast<int32_t>(m.vertices.size())) return {index};
    if (mode == SelectMode::Edge && index < static_cast<int32_t>(m.half_edges.size())) return {m.Origin(index), m.half_edges[index].vertex};
    if (mode == SelectMode::Face) return m.GetFaceVertices(index);
    return {};
}

} // namespace bwgf
