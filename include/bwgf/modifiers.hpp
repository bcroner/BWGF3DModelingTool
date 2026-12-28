#pragma once
#include "bwgf/half_edge_mesh.hpp"
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>

namespace bwgf {

class MeshModifier {
public:
    bool enabled = true;
    virtual ~MeshModifier() = default;
    virtual std::string Name() const = 0;
    virtual HalfEdgeMesh Apply(const HalfEdgeMesh& input) const = 0;
};

class MirrorModifier : public MeshModifier {
public:
    int axis = 0; // 0=X, 1=Y, 2=Z
    float merge_threshold = 0.001f;

    std::string Name() const override { return "Mirror"; }

    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled) return input;
        HalfEdgeMesh out = input;
        int32_t orig_v_count = static_cast<int32_t>(input.vertices.size());
        std::vector<int32_t> mirror_map(orig_v_count, -1);

        for (int32_t i = 0; i < orig_v_count; ++i) {
            glm::vec3 p = input.vertices[i].position;
            if (std::abs(p[axis]) <= merge_threshold) {
                out.vertices[i].position[axis] = 0.0f;
                mirror_map[i] = i;
            } else {
                p[axis] = -p[axis];
                mirror_map[i] = out.AddVertex(p, input.vertices[i].uv);
            }
        }

        for (int32_t f = 0; f < static_cast<int32_t>(input.faces.size()); ++f) {
            auto fv = input.GetFaceVertices(f);
            std::vector<int32_t> rev_loop;
            rev_loop.reserve(fv.size());
            for (auto it = fv.rbegin(); it != fv.rend(); ++it) {
                rev_loop.push_back(mirror_map[*it]);
            }
            out.AddPolygonFace(rev_loop);
        }

        out.LinkTwins();
        out.RecomputeNormals();
        return out;
    }
};

class ExtrudeFaceModifier : public MeshModifier {
public:
    int32_t target_face = 0;
    float distance = 0.5f;
    float inset = 0.0f;

    std::string Name() const override { return "Extrude Face"; }

    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled || target_face < 0 || target_face >= static_cast<int32_t>(input.faces.size())) {
            return input;
        }
        HalfEdgeMesh out;
        for (const auto& v : input.vertices) out.AddVertex(v.position, v.uv);

        auto fv = input.GetFaceVertices(target_face);
        glm::vec3 normal = input.faces[target_face].normal;
        glm::vec3 center = input.GetFaceCentroid(target_face);

        std::vector<int32_t> top_loop;
        for (int32_t vi : fv) {
            glm::vec3 pos = input.vertices[vi].position;
            pos = glm::mix(pos, center, std::clamp(inset, 0.0f, 0.95f)) + normal * distance;
            top_loop.push_back(out.AddVertex(pos, input.vertices[vi].uv));
        }

        for (int32_t f = 0; f < static_cast<int32_t>(input.faces.size()); ++f) {
            if (f == target_face) continue;
            out.AddPolygonFace(input.GetFaceVertices(f));
        }

        out.AddPolygonFace(top_loop);
        size_t n = fv.size();
        for (size_t i = 0; i < n; ++i) {
            size_t next = (i + 1) % n;
            out.AddPolygonFace({fv[i], fv[next], top_loop[next], top_loop[i]});
        }

        out.LinkTwins();
        out.RecomputeNormals();
        return out;
    }
};

class BevelEdgeModifier : public MeshModifier {
public:
    float width = 0.12f;

    std::string Name() const override { return "Bevel All Edges"; }

    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled || width <= 1e-5f) return input;
        HalfEdgeMesh out;
        float t = std::clamp(width, 0.01f, 0.45f);

        std::vector<std::vector<int32_t>> face_corner_verts(input.faces.size());
        std::unordered_map<int32_t, int32_t> he_to_new_v;

        for (int32_t f = 0; f < static_cast<int32_t>(input.faces.size()); ++f) {
            int32_t start = input.faces[f].half_edge;
            int32_t curr = start;
            do {
                int32_t v0 = input.half_edges[input.half_edges[curr].prev].vertex;
                int32_t v1 = input.half_edges[curr].vertex;
                glm::vec3 p = glm::mix(input.vertices[v0].position, input.vertices[v1].position, t);
                int32_t nv = out.AddVertex(p, input.vertices[v0].uv);
                face_corner_verts[f].push_back(nv);
                he_to_new_v[curr] = nv;
                curr = input.half_edges[curr].next;
            } while (curr != start);
            out.AddPolygonFace(face_corner_verts[f]);
        }

        // Edge bevel quads
        for (int32_t he = 0; he < static_cast<int32_t>(input.half_edges.size()); ++he) {
            int32_t twin = input.half_edges[he].twin;
            if (twin > he) {
                int32_t he_next = input.half_edges[he].next;
                int32_t twin_next = input.half_edges[twin].next;
                out.AddPolygonFace({
                    he_to_new_v[he],
                    he_to_new_v[he_next],
                    he_to_new_v[twin],
                    he_to_new_v[twin_next]
                });
            }
        }

        // Vertex corner faces
        for (int32_t v = 0; v < static_cast<int32_t>(input.vertices.size()); ++v) {
            int32_t start = input.vertices[v].half_edge;
            if (start < 0) continue;
            std::vector<int32_t> corner_loop;
            int32_t curr = start;
            bool closed = true;
            do {
                corner_loop.push_back(he_to_new_v[curr]);
                int32_t prev_he = input.half_edges[curr].prev;
                if (input.half_edges[prev_he].twin < 0) { closed = false; break; }
                curr = input.half_edges[prev_he].twin;
            } while (curr != start && corner_loop.size() < 32);

            if (closed && corner_loop.size() >= 3) {
                std::reverse(corner_loop.begin(), corner_loop.end());
                out.AddPolygonFace(corner_loop);
            }
        }

        out.LinkTwins();
        out.RecomputeNormals();
        return out;
    }
};

class CatmullClarkModifier : public MeshModifier {
public:
    int levels = 1;

    std::string Name() const override { return "Catmull-Clark Subdivision"; }

    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled || levels <= 0) return input;
        HalfEdgeMesh current = input;
        for (int step = 0; step < std::min(levels, 4); ++step) {
            current = SubdivideOnce(current);
        }
        return current;
    }

private:
    static HalfEdgeMesh SubdivideOnce(const HalfEdgeMesh& m) {
        HalfEdgeMesh out;
        int32_t num_v = static_cast<int32_t>(m.vertices.size());
        int32_t num_f = static_cast<int32_t>(m.faces.size());
        int32_t num_he = static_cast<int32_t>(m.half_edges.size());

        std::vector<int32_t> face_pts(num_f, -1);
        for (int32_t f = 0; f < num_f; ++f) {
            face_pts[f] = out.AddVertex(m.GetFaceCentroid(f));
        }

        std::vector<int32_t> edge_pts(num_he, -1);
        for (int32_t he = 0; he < num_he; ++he) {
            if (edge_pts[he] >= 0) continue;
            int32_t v0 = m.half_edges[m.half_edges[he].prev].vertex;
            int32_t v1 = m.half_edges[he].vertex;
            int32_t twin = m.half_edges[he].twin;
            glm::vec3 ep;
            if (twin >= 0) {
                glm::vec3 f0 = out.vertices[face_pts[m.half_edges[he].face]].position;
                glm::vec3 f1 = out.vertices[face_pts[m.half_edges[twin].face]].position;
                ep = (m.vertices[v0].position + m.vertices[v1].position + f0 + f1) * 0.25f;
            } else {
                ep = (m.vertices[v0].position + m.vertices[v1].position) * 0.5f;
            }
            int32_t idx = out.AddVertex(ep);
            edge_pts[he] = idx;
            if (twin >= 0) edge_pts[twin] = idx;
        }

        std::vector<int32_t> vert_pts(num_v, -1);
        for (int32_t v = 0; v < num_v; ++v) {
            glm::vec3 P = m.vertices[v].position;
            glm::vec3 F_sum(0.0f);
            glm::vec3 R_sum(0.0f);
            int n = 0;
            for (int32_t he = 0; he < num_he; ++he) {
                int32_t u = m.half_edges[m.half_edges[he].prev].vertex;
                if (u == v) {
                    int32_t w = m.half_edges[he].vertex;
                    F_sum += out.vertices[face_pts[m.half_edges[he].face]].position;
                    R_sum += (P + m.vertices[w].position) * 0.5f;
                    n++;
                }
            }
            if (n >= 3) {
                glm::vec3 F = F_sum / static_cast<float>(n);
                glm::vec3 R = R_sum / static_cast<float>(n);
                glm::vec3 new_p = (F + 2.0f * R + (static_cast<float>(n) - 3.0f) * P) / static_cast<float>(n);
                vert_pts[v] = out.AddVertex(new_p, m.vertices[v].uv);
            } else {
                vert_pts[v] = out.AddVertex(P, m.vertices[v].uv);
            }
        }

        for (int32_t f = 0; f < num_f; ++f) {
            int32_t start = m.faces[f].half_edge;
            int32_t curr = start;
            do {
                int32_t prev_he = m.half_edges[curr].prev;
                int32_t v_orig = m.half_edges[prev_he].vertex;
                out.AddPolygonFace({
                    vert_pts[v_orig],
                    edge_pts[curr],
                    face_pts[f],
                    edge_pts[prev_he]
                });
                curr = m.half_edges[curr].next;
            } while (curr != start);
        }

        out.LinkTwins();
        out.RecomputeNormals();
        return out;
    }
};

class ModifierStack {
public:
    std::vector<std::shared_ptr<MeshModifier>> modifiers;

    HalfEdgeMesh Evaluate(const HalfEdgeMesh& base) const {
        HalfEdgeMesh current = base;
        for (const auto& mod : modifiers) {
            if (mod && mod->enabled) {
                current = mod->Apply(current);
            }
        }
        return current;
    }
};

} // namespace bwgf
