#pragma once
#include "bwgf/material.hpp"
#include "bwgf/rig.hpp"
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bwgf {

struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    int32_t half_edge{-1};      // one outgoing half-edge, or -1 when unused
    uint8_t atomic_number{0};   // carried through BDB1 crystal files; 0 = not an atom
    SkinWeights skin;           // which joints of HalfEdgeMesh::rig move this vertex
};

// `vertex` is the DESTINATION. The origin is half_edges[prev].vertex.
// `uv` belongs to the face corner at the origin, so UV seams need no duplicate vertices.
struct HalfEdge {
    int32_t vertex{-1};
    int32_t twin{-1};           // -1 on a boundary (or non-manifold) edge
    int32_t next{-1};
    int32_t prev{-1};
    int32_t face{-1};
    glm::vec2 uv{0.0f};
};

struct Face {
    int32_t half_edge{-1};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    int32_t material{-1};       // index into HalfEdgeMesh::materials, or -1
};

// Triangulated buffers: one render vertex per distinct (vertex, uv, shading normal).
struct RenderBuffers {
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<glm::vec2> uvs;
    std::vector<uint32_t> indices;
    std::vector<int32_t> triangle_material;
    std::vector<int32_t> source_vertex;
};

class HalfEdgeMesh {
public:
    std::vector<Vertex> vertices;
    std::vector<HalfEdge> half_edges;
    std::vector<Face> faces;
    MaterialSetPtr materials;   // null when the mesh has none

    RigPtr rig;                 // null when nothing is animated

    bool HasTextures() const { return materials && materials->HasTextures(); }

    void RemoveMaterials() {
        materials.reset();
        for (auto& f : faces) f.material = -1;
    }

    void Clear() {
        materials.reset();
        rig.reset();
        vertices.clear();
        half_edges.clear();
        faces.clear();
    }

    int32_t Origin(int32_t he) const { return half_edges[half_edges[he].prev].vertex; }

    int32_t AddVertex(const glm::vec3& pos, uint8_t atomic_number = 0) {
        Vertex v;
        v.position = pos;
        v.atomic_number = atomic_number;
        vertices.push_back(v);
        return static_cast<int32_t>(vertices.size()) - 1;
    }

    // A new vertex at `pos` that keeps the atom and joints of `like`.
    int32_t AddVertexLike(const glm::vec3& pos, const Vertex& like) {
        const int32_t v = AddVertex(pos, like.atomic_number);
        vertices[v].skin = like.skin;
        return v;
    }

    void InheritFrom(const HalfEdgeMesh& src) {
        materials = src.materials;
        rig = src.rig;
    }

    // Returns the new face index, or -1 if the loop is degenerate or out of range.
    int32_t AddPolygonFace(const std::vector<int32_t>& loop, const std::vector<glm::vec2>& uvs = {}, int32_t material = -1) {
        const int32_t n = static_cast<int32_t>(loop.size());
        if (n < 3) return -1;
        for (int32_t v : loop) {
            if (v < 0 || v >= static_cast<int32_t>(vertices.size())) return -1;
        }
        std::vector<int32_t> sorted = loop;
        std::sort(sorted.begin(), sorted.end());
        if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) return -1;

        const int32_t f_idx = static_cast<int32_t>(faces.size());
        const int32_t base = static_cast<int32_t>(half_edges.size());
        Face face;
        face.half_edge = base;
        face.material = material;
        faces.push_back(face);
        for (int32_t i = 0; i < n; ++i) {
            HalfEdge he;
            he.vertex = loop[(i + 1) % n];
            he.next = base + (i + 1) % n;
            he.prev = base + (i + n - 1) % n;
            he.face = f_idx;
            if (static_cast<int32_t>(uvs.size()) == n) he.uv = uvs[i];
            half_edges.push_back(he);
            if (vertices[loop[i]].half_edge < 0) vertices[loop[i]].half_edge = base + i;
        }
        return f_idx;
    }

    // Pairs opposite half-edges. An edge is paired only when exactly one half-edge runs each way;
    // anything else is left open. Returns the number of non-manifold directed edges found.
    int32_t LinkTwins() {
        struct Slot { int32_t he; int32_t count; };
        std::unordered_map<uint64_t, Slot> edges;
        edges.reserve(half_edges.size() * 2);
        auto key = [](int32_t a, int32_t b) {
            return (static_cast<uint64_t>(static_cast<uint32_t>(a)) << 32) | static_cast<uint32_t>(b);
        };
        const int32_t n = static_cast<int32_t>(half_edges.size());
        int32_t non_manifold = 0;
        for (int32_t i = 0; i < n; ++i) {
            half_edges[i].twin = -1;
            auto [it, fresh] = edges.try_emplace(key(Origin(i), half_edges[i].vertex), Slot{i, 1});
            if (!fresh && ++it->second.count == 2) ++non_manifold;
        }
        for (int32_t i = 0; i < n; ++i) {
            auto self = edges.find(key(Origin(i), half_edges[i].vertex));
            auto opp = edges.find(key(half_edges[i].vertex, Origin(i)));
            if (opp != edges.end() && opp->second.count == 1 && self->second.count == 1) {
                half_edges[i].twin = opp->second.he;
            }
        }
        return non_manifold;
    }

    std::vector<int32_t> GetFaceHalfEdges(int32_t f) const {
        std::vector<int32_t> out;
        if (f < 0 || f >= static_cast<int32_t>(faces.size())) return out;
        const int32_t start = faces[f].half_edge;
        int32_t curr = start;
        do {
            out.push_back(curr);
            curr = half_edges[curr].next;
        } while (curr != start && out.size() <= half_edges.size());
        return out;
    }

    std::vector<int32_t> GetFaceVertices(int32_t f) const {
        auto out = GetFaceHalfEdges(f);
        for (auto& h : out) h = Origin(h);
        return out;
    }

    std::vector<glm::vec2> GetFaceUVs(int32_t f) const {
        std::vector<glm::vec2> out;
        for (int32_t h : GetFaceHalfEdges(f)) out.push_back(half_edges[h].uv);
        return out;
    }

    glm::vec3 GetFaceCentroid(int32_t f) const {
        const auto fv = GetFaceVertices(f);
        glm::vec3 c(0.0f);
        if (fv.empty()) return c;
        for (int32_t v : fv) c += vertices[v].position;
        return c / static_cast<float>(fv.size());
    }

    // Newell's method: correct for non-planar and concave polygons. Length = 2 * area.
    glm::vec3 GetFaceAreaVector(int32_t f) const {
        glm::vec3 n(0.0f);
        const auto fv = GetFaceVertices(f);
        if (fv.empty()) return n;
        const glm::vec3 o = vertices[fv[0]].position;
        for (size_t i = 0; i < fv.size(); ++i) {
            n += glm::cross(vertices[fv[i]].position - o, vertices[fv[(i + 1) % fv.size()]].position - o);
        }
        return n;
    }

    void RecomputeNormals() {
        std::vector<glm::vec3> acc(vertices.size(), glm::vec3(0.0f));
        for (int32_t f = 0; f < static_cast<int32_t>(faces.size()); ++f) {
            const glm::vec3 n = GetFaceAreaVector(f);
            const float len = glm::length(n);
            faces[f].normal = (len > 1e-20f) ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
            for (int32_t v : GetFaceVertices(f)) acc[v] += n;
        }
        for (size_t i = 0; i < vertices.size(); ++i) {
            const float len = glm::length(acc[i]);
            vertices[i].normal = (len > 1e-20f) ? acc[i] / len : glm::vec3(0.0f, 1.0f, 0.0f);
        }
    }

    void Finalize() {
        LinkTwins();
        RecomputeNormals();
    }

    // Fan triangulation, in face order: a face with n corners yields n-2 triangles.
    std::vector<std::array<int32_t, 3>> TriangleCorners() const {
        std::vector<std::array<int32_t, 3>> out;
        for (int32_t f = 0; f < static_cast<int32_t>(faces.size()); ++f) {
            const auto h = GetFaceHalfEdges(f);
            for (size_t i = 1; i + 1 < h.size(); ++i) out.push_back({h[0], h[i], h[i + 1]});
        }
        return out;
    }

    std::vector<std::array<uint32_t, 3>> Triangles() const {
        std::vector<std::array<uint32_t, 3>> out;
        for (const auto& t : TriangleCorners()) {
            out.push_back({static_cast<uint32_t>(Origin(t[0])), static_cast<uint32_t>(Origin(t[1])),
                           static_cast<uint32_t>(Origin(t[2]))});
        }
        return out;
    }

    size_t EdgeCount() const {
        size_t twinned = 0, open = 0;
        for (const auto& he : half_edges) (he.twin >= 0 ? twinned : open)++;
        return twinned / 2 + open;
    }

    size_t BoundaryEdgeCount() const {
        return static_cast<size_t>(std::count_if(half_edges.begin(), half_edges.end(),
                                                 [](const HalfEdge& h) { return h.twin < 0; }));
    }

    bool IsClosed() const { return !faces.empty() && BoundaryEdgeCount() == 0; }

    // V - E + F over vertices that are actually used by a face.
    int64_t EulerCharacteristic() const {
        const auto used = std::count_if(vertices.begin(), vertices.end(),
                                        [](const Vertex& v) { return v.half_edge >= 0; });
        return static_cast<int64_t>(used) - static_cast<int64_t>(EdgeCount()) + static_cast<int64_t>(faces.size());
    }

    bool HasUVs() const {
        return std::any_of(half_edges.begin(), half_edges.end(),
                           [](const HalfEdge& h) { return h.uv != glm::vec2(0.0f); });
    }

    std::pair<glm::vec3, glm::vec3> Bounds() const {
        if (vertices.empty()) return {glm::vec3(0.0f), glm::vec3(0.0f)};
        glm::vec3 lo = vertices[0].position, hi = lo;
        for (const auto& v : vertices) {
            lo = glm::min(lo, v.position);
            hi = glm::max(hi, v.position);
        }
        return {lo, hi};
    }

    // Signed volume (positive when faces point outward); meaningful for closed meshes.
    double Volume() const {
        double vol = 0.0;
        for (const auto& t : Triangles()) {
            const glm::dvec3 a(vertices[t[0]].position), b(vertices[t[1]].position), c(vertices[t[2]].position);
            vol += glm::dot(a, glm::cross(b, c)) / 6.0;
        }
        return vol;
    }

    double SurfaceArea() const {
        double area = 0.0;
        for (const auto& t : Triangles()) {
            const glm::dvec3 a(vertices[t[0]].position), b(vertices[t[1]].position), c(vertices[t[2]].position);
            area += 0.5 * glm::length(glm::cross(b - a, c - a));
        }
        return area;
    }

    // Structural check of every link. Empty string means the mesh is consistent.
    std::string Validate() const {
        const int32_t nh = static_cast<int32_t>(half_edges.size());
        const int32_t nv = static_cast<int32_t>(vertices.size());
        const int32_t nf = static_cast<int32_t>(faces.size());
        for (int32_t i = 0; i < nh; ++i) {
            const auto& h = half_edges[i];
            const std::string at = " at half-edge " + std::to_string(i);
            if (h.vertex < 0 || h.vertex >= nv) return "bad vertex" + at;
            if (h.next < 0 || h.next >= nh || half_edges[h.next].prev != i) return "bad next/prev" + at;
            if (h.prev < 0 || h.prev >= nh || half_edges[h.prev].next != i) return "bad prev/next" + at;
            if (h.face < 0 || h.face >= nf || half_edges[h.next].face != h.face) return "bad face" + at;
            if (h.twin >= nh) return "bad twin" + at;
            if (h.twin >= 0 && (half_edges[h.twin].twin != i || half_edges[h.twin].vertex != Origin(i) ||
                                Origin(h.twin) != h.vertex)) return "mismatched twin" + at;
        }
        for (int32_t v = 0; v < nv; ++v) {
            const auto& p = vertices[v].position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                return "non-finite position at vertex " + std::to_string(v);
            }
            if (vertices[v].half_edge >= nh || (vertices[v].half_edge >= 0 && Origin(vertices[v].half_edge) != v)) {
                return "bad outgoing half-edge at vertex " + std::to_string(v);
            }
        }
        return {};
    }

    // Shading normal for every half-edge's origin corner: smooth across gentle edges, sharp across
    // edges that bend by more than 40 degrees.
    std::vector<glm::vec3> CornerNormals() const {
        constexpr float kCos = 0.766f;
        std::vector<glm::vec3> area(faces.size()), out(half_edges.size());
        for (size_t f = 0; f < faces.size(); ++f) area[f] = GetFaceAreaVector(static_cast<int32_t>(f));
        std::vector<std::vector<int32_t>> around(vertices.size());
        for (int32_t h = 0; h < static_cast<int32_t>(half_edges.size()); ++h) around[Origin(h)].push_back(half_edges[h].face);
        for (int32_t h = 0; h < static_cast<int32_t>(half_edges.size()); ++h) {
            const glm::vec3 own = faces[half_edges[h].face].normal;
            glm::vec3 n(0.0f);
            for (int32_t f : around[Origin(h)]) if (glm::dot(own, faces[f].normal) > kCos) n += area[f];
            const float len = glm::length(n);
            out[h] = len > 1e-20f ? n / len : own;
        }
        return out;
    }

    RenderBuffers BuildRenderBuffers() const {
        RenderBuffers rb;
        const auto normals = CornerNormals();
        std::vector<std::vector<uint32_t>> made(vertices.size());
        for (const auto& tri : TriangleCorners()) {
            rb.triangle_material.push_back(faces[half_edges[tri[0]].face].material);
            for (int32_t h : tri) {
                const int32_t v = Origin(h);
                uint32_t idx = UINT32_MAX;
                for (uint32_t r : made[v]) if (rb.uvs[r] == half_edges[h].uv && glm::dot(rb.normals[r], normals[h]) > 0.9999f) { idx = r; break; }
                if (idx == UINT32_MAX) {
                    idx = static_cast<uint32_t>(rb.positions.size());
                    rb.positions.push_back(vertices[v].position);
                    rb.normals.push_back(normals[h]);
                    rb.uvs.push_back(half_edges[h].uv);
                    rb.source_vertex.push_back(v);
                    made[v].push_back(idx);
                }
                rb.indices.push_back(idx);
            }
        }
        return rb;
    }

    // Bakes a transform into the vertices and the skeleton; mirroring transforms also flip the winding.
    void Transform(const glm::mat4& m) {
        if (rig && std::abs(glm::determinant(m)) > 0.0f) {
            auto moved = std::make_shared<Rig>(*rig);
            const glm::mat4 undo = glm::inverse(m);
            moved->root = m * moved->root;
            for (auto& j : moved->joints) j.inverse_bind = j.inverse_bind * undo;
            rig = moved;
        }
        for (auto& v : vertices) v.position = glm::vec3(m * glm::vec4(v.position, 1.0f));
        if (glm::determinant(glm::mat3(m)) < 0.0f) FlipOrientation();
        else RecomputeNormals();
    }

    void FlipOrientation() {
        HalfEdgeMesh out;
        out.CopyVerticesFrom(*this);
        for (int32_t f = 0; f < static_cast<int32_t>(faces.size()); ++f) {
            auto loop = GetFaceVertices(f);
            auto uv = GetFaceUVs(f);
            std::reverse(loop.begin(), loop.end());
            std::reverse(uv.begin(), uv.end());
            out.AddPolygonFace(loop, uv, faces[f].material);
        }
        out.Finalize();
        *this = std::move(out);
    }

    void CopyVerticesFrom(const HalfEdgeMesh& src) {
        vertices = src.vertices;
        InheritFrom(src);
        for (auto& v : vertices) v.half_edge = -1;
    }

    void DeleteFace(int32_t face) {
        if (face < 0 || face >= static_cast<int32_t>(faces.size())) return;
        HalfEdgeMesh out;
        out.CopyVerticesFrom(*this);
        for (int32_t f = 0; f < static_cast<int32_t>(faces.size()); ++f) {
            if (f != face) out.AddPolygonFace(GetFaceVertices(f), GetFaceUVs(f), faces[f].material);
        }
        out.RemoveUnusedVertices();
        out.Finalize();
        *this = std::move(out);
    }

    void RemoveUnusedVertices() {
        std::vector<int32_t> remap(vertices.size(), -1);
        std::vector<Vertex> kept;
        for (size_t i = 0; i < vertices.size(); ++i) {
            if (vertices[i].half_edge < 0) continue;
            remap[i] = static_cast<int32_t>(kept.size());
            kept.push_back(vertices[i]);
        }
        for (auto& h : half_edges) h.vertex = remap[h.vertex];
        vertices = std::move(kept);
    }

    // The mesh as it looks at one moment of an animation (-1 = the skeleton's rest pose).
    HalfEdgeMesh Posed(int animation, float time) const {
        HalfEdgeMesh out = *this;
        if (!rig) return out;
        const auto joints = rig->JointMatrices(animation, time);
        for (auto& v : out.vertices) {
            if (!v.skin.Any()) continue;
            glm::mat4 m(0.0f);
            for (int k = 0; k < 4; ++k) if (v.skin.weights[k] > 0.0f && v.skin.joints[k] < joints.size()) m += v.skin.weights[k] * joints[v.skin.joints[k]];
            v.position = glm::vec3(m * glm::vec4(v.position, 1.0f));
        }
        out.RecomputeNormals();
        return out;
    }

    // Merges vertices at identical positions (as split by UV seams in GLB files). UVs stay per corner.
    void WeldCoincident() {
        using Key = std::array<uint32_t, 9>;  // position and joints, so parts that move apart stay apart
        struct Hash {
            size_t operator()(const Key& k) const {
                uint64_t h = 1469598103934665603ull;
                for (uint32_t x : k) h = (h ^ x) * 1099511628211ull;
                return static_cast<size_t>(h ^ (h >> 29));
            }
        };
        std::unordered_map<Key, int32_t, Hash> seen;
        HalfEdgeMesh out;
        out.InheritFrom(*this);
        std::vector<int32_t> remap(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const glm::vec3 p = vertices[i].position + glm::vec3(0.0f); // -0 -> +0
            Key k{};
            std::memcpy(k.data(), &p.x, 4);
            std::memcpy(k.data() + 1, &p.y, 4);
            std::memcpy(k.data() + 2, &p.z, 4);
            std::memcpy(k.data() + 3, vertices[i].skin.joints.data(), 8);
            std::memcpy(k.data() + 5, vertices[i].skin.weights.data(), 16);
            auto [it, fresh] = seen.try_emplace(k, static_cast<int32_t>(out.vertices.size()));
            if (fresh) out.AddVertexLike(p, vertices[i]);
            remap[i] = it->second;
        }
        for (int32_t f = 0; f < static_cast<int32_t>(faces.size()); ++f) {
            auto loop = GetFaceVertices(f);
            for (auto& v : loop) v = remap[v];
            out.AddPolygonFace(loop, GetFaceUVs(f), faces[f].material);
        }
        out.Finalize();
        *this = std::move(out);
    }

    // ---- Primitives -------------------------------------------------------------------------

    static HalfEdgeMesh CreateBox(float size = 1.0f) {
        const float h = size * 0.5f;
        return Build({{-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h},
                      {-h, -h, -h}, {h, -h, -h}, {h, h, -h}, {-h, h, -h}},
                     {{0, 1, 2, 3}, {1, 5, 6, 2}, {5, 4, 7, 6}, {4, 0, 3, 7}, {3, 2, 6, 7}, {4, 5, 1, 0}});
    }

    static HalfEdgeMesh CreateGrid(float size = 2.0f, int segments = 8) {
        const int n = std::clamp(segments, 1, 512);
        std::vector<glm::vec3> pts;
        std::vector<std::vector<int32_t>> polys;
        for (int z = 0; z <= n; ++z) {
            for (int x = 0; x <= n; ++x) {
                pts.emplace_back(size * (static_cast<float>(x) / n - 0.5f), 0.0f, size * (static_cast<float>(z) / n - 0.5f));
            }
        }
        for (int z = 0; z < n; ++z) {
            for (int x = 0; x < n; ++x) {
                const int a = z * (n + 1) + x;
                polys.push_back({a, a + n + 1, a + n + 2, a + 1});
            }
        }
        return Build(pts, polys);
    }

    static HalfEdgeMesh CreateIcosphere(float radius = 1.0f, int subdivisions = 3) {
        const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
        std::vector<glm::vec3> pts = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                                      {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
        std::vector<std::vector<int32_t>> tris = {
            {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
            {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
            {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
        for (int s = 0; s < std::clamp(subdivisions, 0, 7); ++s) {
            std::unordered_map<uint64_t, int32_t> mid;
            auto midpoint = [&](int32_t a, int32_t b) {
                const uint64_t k = (static_cast<uint64_t>(std::min(a, b)) << 32) | static_cast<uint32_t>(std::max(a, b));
                auto [it, fresh] = mid.try_emplace(k, static_cast<int32_t>(pts.size()));
                if (fresh) pts.push_back(glm::normalize(pts[a]) + glm::normalize(pts[b]));
                return it->second;
            };
            std::vector<std::vector<int32_t>> next;
            for (const auto& f : tris) {
                const int32_t a = midpoint(f[0], f[1]), b = midpoint(f[1], f[2]), c = midpoint(f[2], f[0]);
                next.push_back({f[0], a, c});
                next.push_back({f[1], b, a});
                next.push_back({f[2], c, b});
                next.push_back({a, b, c});
            }
            tris = std::move(next);
        }
        for (auto& p : pts) p = glm::normalize(p) * radius;
        return Build(pts, tris);
    }

    static HalfEdgeMesh CreateCylinder(float radius = 0.5f, float height = 1.0f, int sides = 24, float top_scale = 1.0f) {
        const int n = std::clamp(sides, 3, 512);
        const bool cone = top_scale <= 1e-6f;
        std::vector<glm::vec3> pts;
        std::vector<std::vector<int32_t>> polys;
        std::vector<int32_t> bottom, top;
        for (int i = 0; i < n; ++i) {
            const float a = 6.28318530718f * i / n;
            pts.emplace_back(radius * std::cos(a), -height * 0.5f, -radius * std::sin(a));
            bottom.insert(bottom.begin(), i);
        }
        polys.push_back(bottom);
        if (cone) {
            pts.emplace_back(0.0f, height * 0.5f, 0.0f);
            for (int i = 0; i < n; ++i) polys.push_back({i, (i + 1) % n, n});
        } else {
            for (int i = 0; i < n; ++i) {
                pts.emplace_back(pts[i].x * top_scale, height * 0.5f, pts[i].z * top_scale);
                top.push_back(n + i);
                polys.push_back({i, (i + 1) % n, n + (i + 1) % n, n + i});
            }
            polys.push_back(top);
        }
        return Build(pts, polys);
    }

    static HalfEdgeMesh CreateTorus(float major = 0.75f, float minor = 0.25f, int rings = 32, int sides = 16) {
        const int n = std::clamp(rings, 3, 512), m = std::clamp(sides, 3, 512);
        std::vector<glm::vec3> pts;
        std::vector<std::vector<int32_t>> polys;
        for (int i = 0; i < n; ++i) {
            const float u = 6.28318530718f * i / n;
            for (int j = 0; j < m; ++j) {
                const float v = 6.28318530718f * j / m;
                const float r = major + minor * std::cos(v);
                pts.emplace_back(r * std::cos(u), minor * std::sin(v), -r * std::sin(u));
                const int i1 = (i + 1) % n, j1 = (j + 1) % m;
                polys.push_back({i * m + j, i1 * m + j, i1 * m + j1, i * m + j1});
            }
        }
        return Build(pts, polys);
    }

    static HalfEdgeMesh Build(const std::vector<glm::vec3>& pts, const std::vector<std::vector<int32_t>>& polys) {
        HalfEdgeMesh m;
        for (const auto& p : pts) m.AddVertex(p);
        for (const auto& q : polys) m.AddPolygonFace(q);
        m.Finalize();
        return m;
    }
};

} // namespace bwgf
