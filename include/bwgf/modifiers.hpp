#pragma once
#include "bwgf/ddg.hpp"
#include "bwgf/half_edge_mesh.hpp"
#include "bwgf/uv_unwrap.hpp"
#include <memory>
#include <string>
#include <vector>

namespace bwgf {

class MeshModifier {
public:
    bool enabled = true;
    virtual ~MeshModifier() = default;
    virtual std::string Name() const = 0;
    virtual HalfEdgeMesh Apply(const HalfEdgeMesh& input) const = 0;
    virtual std::unique_ptr<MeshModifier> Clone() const = 0;
};

template <class Derived>
class ClonableModifier : public MeshModifier {
public:
    std::unique_ptr<MeshModifier> Clone() const override {
        return std::make_unique<Derived>(static_cast<const Derived&>(*this));
    }
};

class MirrorModifier : public ClonableModifier<MirrorModifier> {
public:
    int axis = 0;                   // 0=X, 1=Y, 2=Z
    float merge_threshold = 0.001f; // vertices this close to the plane are snapped and shared
    bool bisect = true;             // drop what lies on the negative side before mirroring

    std::string Name() const override { return "Mirror"; }

    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled) return input;
        HalfEdgeMesh half = input;
        for (auto& v : half.vertices) {
            if (std::abs(v.position[axis]) <= merge_threshold) v.position[axis] = 0.0f;
        }
        if (bisect) half = ClipPositive(half);

        HalfEdgeMesh out;
        out.CopyVerticesFrom(half);
        std::vector<int32_t> twin_of(half.vertices.size());
        const auto other_side = half.rig ? half.rig->MirroredJoints(axis) : std::vector<uint16_t>{};
        for (size_t i = 0; i < half.vertices.size(); ++i) {
            glm::vec3 p = half.vertices[i].position;
            if (p[axis] == 0.0f) { twin_of[i] = static_cast<int32_t>(i); continue; }
            p[axis] = -p[axis];
            twin_of[i] = out.AddVertexLike(p, half.vertices[i]);
            for (auto& j : out.vertices[twin_of[i]].skin.joints) if (j < other_side.size()) j = other_side[j];
        }
        for (int32_t f = 0; f < static_cast<int32_t>(half.faces.size()); ++f) {
            auto loop = half.GetFaceVertices(f);
            auto uv = half.GetFaceUVs(f);
            // A face lying in the mirror plane would become an internal double wall.
            if (std::all_of(loop.begin(), loop.end(), [&](int32_t v) { return twin_of[v] == v; })) continue;
            out.AddPolygonFace(loop, uv, half.faces[f].material);
            for (auto& v : loop) v = twin_of[v];
            std::reverse(loop.begin(), loop.end());
            std::reverse(uv.begin(), uv.end());
            out.AddPolygonFace(loop, uv, half.faces[f].material);
        }
        out.RemoveUnusedVertices();
        out.Finalize();
        return out;
    }

private:
    HalfEdgeMesh ClipPositive(const HalfEdgeMesh& m) const {
        HalfEdgeMesh out;
        out.CopyVerticesFrom(m);
        std::map<std::pair<int32_t, int32_t>, int32_t> split;
        for (int32_t f = 0; f < static_cast<int32_t>(m.faces.size()); ++f) {
            const auto loop = m.GetFaceVertices(f);
            const auto uv = m.GetFaceUVs(f);
            std::vector<int32_t> keep;
            std::vector<glm::vec2> keep_uv;
            for (size_t i = 0; i < loop.size(); ++i) {
                const size_t j = (i + 1) % loop.size();
                const float a = m.vertices[loop[i]].position[axis], b = m.vertices[loop[j]].position[axis];
                if (a >= 0.0f) { keep.push_back(loop[i]); keep_uv.push_back(uv[i]); }
                if ((a > 0.0f && b < 0.0f) || (a < 0.0f && b > 0.0f)) {
                    const auto key = std::minmax(loop[i], loop[j]);
                    auto [it, fresh] = split.try_emplace({key.first, key.second}, -1);
                    if (fresh) {
                        const glm::vec3 p = m.vertices[key.first].position, q = m.vertices[key.second].position;
                        glm::vec3 x = glm::mix(p, q, p[axis] / (p[axis] - q[axis]));
                        x[axis] = 0.0f;
                        it->second = out.AddVertex(x);
                        const float t = p[axis] / (p[axis] - q[axis]);
                        SkinWeights::Blend skin;
                        skin.Add(m.vertices[key.first].skin, 1.0f - t);
                        skin.Add(m.vertices[key.second].skin, t);
                        out.vertices[it->second].skin = skin.Result();
                    }
                    keep.push_back(it->second);
                    keep_uv.push_back(glm::mix(uv[i], uv[j], a / (a - b)));
                }
            }
            out.AddPolygonFace(keep, keep_uv, m.faces[f].material);
        }
        out.RemoveUnusedVertices();
        return out;
    }
};

class ExtrudeFaceModifier : public ClonableModifier<ExtrudeFaceModifier> {
public:
    int32_t target_face = 0;
    float distance = 0.5f;
    float inset = 0.0f;

    std::string Name() const override { return "Extrude Face"; }

    // The extruded cap keeps the index `target_face`.
    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled || target_face < 0 || target_face >= static_cast<int32_t>(input.faces.size())) return input;
        HalfEdgeMesh out;
        out.CopyVerticesFrom(input);
        const auto base = input.GetFaceVertices(target_face);
        const auto uv = input.GetFaceUVs(target_face);
        const glm::vec3 center = input.GetFaceCentroid(target_face);
        const glm::vec3 offset = input.faces[target_face].normal * distance;
        std::vector<int32_t> cap;
        for (int32_t v : base) {
            cap.push_back(out.AddVertexLike(
                glm::mix(input.vertices[v].position, center, std::clamp(inset, 0.0f, 0.95f)) + offset, input.vertices[v]));
        }
        for (int32_t f = 0; f < static_cast<int32_t>(input.faces.size()); ++f) {
            if (f == target_face) out.AddPolygonFace(cap, uv, input.faces[f].material);
            else out.AddPolygonFace(input.GetFaceVertices(f), input.GetFaceUVs(f), input.faces[f].material);
        }
        for (size_t i = 0; i < base.size(); ++i) {
            const size_t j = (i + 1) % base.size();
            out.AddPolygonFace({base[i], base[j], cap[j], cap[i]}, {uv[i], uv[j], uv[j], uv[i]},
                               input.faces[target_face].material);
        }
        out.Finalize();
        return out;
    }
};

class BevelEdgeModifier : public ClonableModifier<BevelEdgeModifier> {
public:
    float width = 0.12f;  // fraction of each edge's length, 0.01 .. 0.45

    std::string Name() const override { return "Bevel All Edges"; }

    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled || width <= 1e-5f) return input;
        const float t = std::clamp(width, 0.01f, 0.45f);
        const auto& H = input.half_edges;
        HalfEdgeMesh out;
        out.InheritFrom(input);
        std::vector<int32_t> corner(H.size(), -1);  // half-edge -> inset vertex at its origin
        std::vector<glm::vec2> inset_uv(H.size());

        // Each face shrinks away from its interior edges; open boundary edges stay where they are.
        for (int32_t f = 0; f < static_cast<int32_t>(input.faces.size()); ++f) {
            std::vector<int32_t> loop;
            std::vector<glm::vec2> uv;
            for (int32_t h : input.GetFaceHalfEdges(f)) {
                const int32_t prev = H[h].prev;
                const float along_next = H[prev].twin >= 0 ? t : 0.0f;
                const float along_prev = H[h].twin >= 0 ? t : 0.0f;
                const auto& o = input.vertices[input.Origin(h)];
                const glm::vec3 p = o.position + along_next * (input.vertices[H[h].vertex].position - o.position)
                                    + along_prev * (input.vertices[input.Origin(prev)].position - o.position);
                corner[h] = out.AddVertexLike(p, o);
                if (input.rig) {
                    SkinWeights::Blend skin;
                    skin.Add(o.skin, 1.0f - along_next - along_prev);
                    skin.Add(input.vertices[H[h].vertex].skin, along_next);
                    skin.Add(input.vertices[input.Origin(prev)].skin, along_prev);
                    out.vertices[corner[h]].skin = skin.Result();
                }
                loop.push_back(corner[h]);
                inset_uv[h] = H[h].uv + along_next * (H[H[h].next].uv - H[h].uv) + along_prev * (H[prev].uv - H[h].uv);
                uv.push_back(inset_uv[h]);
            }
            out.AddPolygonFace(loop, uv, input.faces[f].material);
        }
        // One strip per interior edge. Across a UV seam it stays in this face's part of the texture.
        auto across = [&](int32_t from, int32_t to) { return H[from].uv == H[to].uv ? inset_uv[to] : H[from].uv; };
        for (int32_t h = 0; h < static_cast<int32_t>(H.size()); ++h) {
            const int32_t w = H[h].twin;
            if (w <= h) continue;
            const int32_t hn = H[h].next, wn = H[w].next;
            out.AddPolygonFace({corner[hn], corner[h], corner[wn], corner[w]}, {inset_uv[hn], inset_uv[h], across(h, wn), across(hn, w)},
                               input.faces[H[h].face].material);
        }
        // One cap per fan of faces around each original vertex.
        std::vector<char> done(H.size(), 0);
        for (int32_t s = 0; s < static_cast<int32_t>(H.size()); ++s) {
            if (done[s]) continue;
            int32_t start = s;
            while (H[start].twin >= 0) {  // rewind to the open end, if there is one
                start = H[H[start].twin].next;
                if (start == s) break;
            }
            std::vector<int32_t> loop;
            std::vector<glm::vec2> uv;
            int32_t h = start;
            do {
                done[h] = 1;
                loop.push_back(corner[h]);
                uv.push_back(across(start, h));
                h = H[H[h].prev].twin;
            } while (h >= 0 && h != start);
            out.AddPolygonFace(loop, uv, input.faces[H[start].face].material);
        }
        out.Finalize();
        return out;
    }
};

class CatmullClarkModifier : public ClonableModifier<CatmullClarkModifier> {
public:
    int levels = 1;

    std::string Name() const override { return "Catmull-Clark Subdivision"; }

    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled) return input;
        HalfEdgeMesh m = input;
        for (int i = 0; i < std::min(levels, 5); ++i) m = SubdivideOnce(m);
        return m;
    }

private:
    static HalfEdgeMesh SubdivideOnce(const HalfEdgeMesh& m) {
        const auto& H = m.half_edges;
        const size_t nv = m.vertices.size(), nf = m.faces.size();
        HalfEdgeMesh out;
        out.InheritFrom(m);
        std::vector<glm::vec3> centroid(nf);
        for (size_t f = 0; f < nf; ++f) centroid[f] = m.GetFaceCentroid(static_cast<int32_t>(f));

        std::vector<glm::vec3> face_sum(nv, glm::vec3(0.0f)), edge_sum(nv, glm::vec3(0.0f)), rim_sum(nv, glm::vec3(0.0f));
        std::vector<int> valence(nv, 0), rim(nv, 0);
        for (int32_t h = 0; h < static_cast<int32_t>(H.size()); ++h) {
            const int32_t a = m.Origin(h), b = H[h].vertex;
            face_sum[a] += centroid[H[h].face];
            edge_sum[a] += 0.5f * (m.vertices[a].position + m.vertices[b].position);
            ++valence[a];
            if (H[h].twin < 0) {
                rim_sum[a] += m.vertices[b].position;
                rim_sum[b] += m.vertices[a].position;
                ++rim[a];
                ++rim[b];
            }
        }
        for (size_t v = 0; v < nv; ++v) {
            glm::vec3 p = m.vertices[v].position;
            if (rim[v] == 2) p = 0.75f * p + 0.125f * rim_sum[v];           // boundary follows a cubic B-spline
            else if (rim[v] == 0 && valence[v] >= 3) {
                const float n = static_cast<float>(valence[v]);
                p = (face_sum[v] / n + 2.0f * edge_sum[v] / n + (n - 3.0f) * p) / n;
            }
            out.AddVertexLike(p, m.vertices[v]);
        }
        std::vector<int32_t> face_pt(nf), edge_pt(H.size(), -1);
        for (size_t f = 0; f < nf; ++f) {
            face_pt[f] = out.AddVertex(centroid[f]);
            if (!m.rig) continue;
            SkinWeights::Blend skin;
            for (int32_t v : m.GetFaceVertices(static_cast<int32_t>(f))) skin.Add(m.vertices[v].skin, 1.0f);
            out.vertices[face_pt[f]].skin = skin.Result();
        }
        for (int32_t h = 0; h < static_cast<int32_t>(H.size()); ++h) {
            if (edge_pt[h] >= 0) continue;
            const int32_t t = H[h].twin;
            const glm::vec3 ends = m.vertices[m.Origin(h)].position + m.vertices[H[h].vertex].position;
            edge_pt[h] = out.AddVertex(t >= 0 ? 0.25f * (ends + centroid[H[h].face] + centroid[H[t].face]) : 0.5f * ends);
            if (t >= 0) edge_pt[t] = edge_pt[h];
            if (m.rig) {
                SkinWeights::Blend skin;
                skin.Add(m.vertices[m.Origin(h)].skin, 0.5f);
                skin.Add(m.vertices[H[h].vertex].skin, 0.5f);
                out.vertices[edge_pt[h]].skin = skin.Result();
            }
        }
        for (int32_t f = 0; f < static_cast<int32_t>(nf); ++f) {
            glm::vec2 mid(0.0f);
            const auto hs = m.GetFaceHalfEdges(f);
            for (int32_t h : hs) mid += H[h].uv;
            mid /= static_cast<float>(hs.size());
            for (int32_t h : hs) {
                const int32_t prev = H[h].prev;
                out.AddPolygonFace({m.Origin(h), edge_pt[h], face_pt[f], edge_pt[prev]},
                                   {H[h].uv, 0.5f * (H[h].uv + H[H[h].next].uv), mid, 0.5f * (H[h].uv + H[prev].uv)},
                                   m.faces[f].material);
            }
        }
        out.Finalize();
        return out;
    }
};

class FairModifier : public ClonableModifier<FairModifier> {
public:
    FairSettings settings;
    std::string Name() const override { return "Laplacian Fairing"; }
    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled) return input;
        HalfEdgeMesh out = input;
        return FairImplicit(out, settings) ? out : input;
    }
};

// Skips textured models, whose textures would have to be repainted on every edit; see UnwrapAndRebake().
// Place last: modifiers that add faces after an unwrap can only stretch the UVs they were given.
class UnwrapModifier : public ClonableModifier<UnwrapModifier> {
public:
    std::string Name() const override { return "UV Unwrap (harmonic)"; }
    HalfEdgeMesh Apply(const HalfEdgeMesh& input) const override {
        if (!enabled) return input;
        HalfEdgeMesh out = input;
        UnwrapHarmonic(out);  // leaves the UVs alone if it cannot run
        return out;
    }
};

class ModifierStack {
public:
    std::vector<std::unique_ptr<MeshModifier>> modifiers;

    ModifierStack() = default;
    ModifierStack(ModifierStack&&) = default;
    ModifierStack& operator=(ModifierStack&&) = default;
    ModifierStack(const ModifierStack& o) { for (const auto& m : o.modifiers) modifiers.push_back(m->Clone()); }
    ModifierStack& operator=(const ModifierStack& o) {
        ModifierStack copy(o);
        modifiers.swap(copy.modifiers);
        return *this;
    }

    HalfEdgeMesh Evaluate(const HalfEdgeMesh& base) const {
        HalfEdgeMesh current = base;
        for (const auto& mod : modifiers) if (mod->enabled) current = mod->Apply(current);
        return current;
    }
};

} // namespace bwgf
